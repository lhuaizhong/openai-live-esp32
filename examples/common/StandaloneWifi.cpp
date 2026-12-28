#include "StandaloneWifi.hpp"
#include "WifiSelection.hpp"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/idf_additions.h"
#include "live_esp32.h"
#include "live_voice_secrets.h"
#include <algorithm>
#include <atomic>
#include <cstring>
#include <sys/time.h>

namespace board {
namespace {
constexpr const char *TAG = "LiveWifi";
std::atomic<bool> ready{false}, next{false}, synced{false};
std::atomic<uint32_t> associated_at{0};
esp_netif_t *station;
WifiIPv4 addresses{};
const LiveWifiProfile *profiles = LIVE_WIFI_PROFILES;
unsigned profile_count = LIVE_WIFI_PROFILE_COUNT;

esp_err_t set_dns() {
  esp_netif_dns_info_t dns{};
  dns.ip.type = ESP_IPADDR_TYPE_V4;
  dns.ip.u_addr.ip4.addr = addresses.dns;
  auto result = esp_netif_set_dns_info(station, ESP_NETIF_DNS_MAIN, &dns);
  if (result == ESP_OK && addresses.backup_dns) {
    dns.ip.u_addr.ip4.addr = addresses.backup_dns;
    result = esp_netif_set_dns_info(station, ESP_NETIF_DNS_BACKUP, &dns);
  }
  return result;
}

esp_err_t set_static_ip() {
  esp_netif_ip_info_t info{};
  info.ip.addr = addresses.ip;
  info.netmask.addr = addresses.mask;
  info.gw.addr = addresses.gateway;
  const auto result = esp_netif_set_ip_info(station, &info);
  return result == ESP_OK ? set_dns() : result;
}

void event(void *, esp_event_base_t base, int32_t id, void *data) {
  if (base == WIFI_EVENT && id == WIFI_EVENT_STA_CONNECTED) {
    associated_at = uint32_t(esp_timer_get_time() / 1000) | 1;
  } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
    if (static_cast<ip_event_got_ip_t *>(data)->esp_netif != station)
      return;
    // Restore DNS before allowing the SDK to preconnect.
    if (addresses.ip && set_dns() != ESP_OK) {
      ESP_LOGE(TAG, "Static DNS setup failed");
      esp_wifi_disconnect();
      return;
    }
    ready = true;
    live_esp32_network_changed(true);
    ESP_LOGI(TAG, "IP acquired; ready");
  } else if ((base == WIFI_EVENT && (id == WIFI_EVENT_STA_DISCONNECTED ||
                                     id == WIFI_EVENT_STA_STOP)) ||
             (base == IP_EVENT && id == IP_EVENT_STA_LOST_IP)) {
    ready = false;
    associated_at = 0;
    live_esp32_network_changed(false);
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED)
      ESP_LOGW(TAG, "Disconnected reason=%u",
               static_cast<wifi_event_sta_disconnected_t *>(data)->reason);
  }
}
void run(void *) {
  auto *aps =
      static_cast<wifi_ap_record_t *>(calloc(64, sizeof(wifi_ap_record_t)));
  ESP_ERROR_CHECK(aps ? ESP_OK : ESP_ERR_NO_MEM);
  int attempt = -1;
  int64_t retry[live_wifi::MAX_PROFILES]{};
  int64_t next_scan = 0;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(250));
    const int64_t now = esp_timer_get_time() / 1000;
    live_esp32_status_t status{};
    live_esp32_status(&status);
    if (status.busy) {
      if (status.network_required && !ready)
        live_esp32_stop();
      continue;
    }
    bool cycle = next.exchange(false);
    if (ready && !cycle) {
      if (attempt >= 0)
        retry[attempt] = 0;
      continue;
    }
    if (!cycle && (now < next_scan ||
                   live_wifi::waiting_for_dhcp(uint32_t(now), associated_at)))
      continue;
    if (attempt >= 0)
      retry[attempt] = now + 30000;
    attempt = -1;
    // This worker is the only writer of Wi-Fi configuration. No scan runs
    // during an active call or while a successful association awaits DHCP.
    esp_wifi_disconnect();
    vTaskDelay(pdMS_TO_TICKS(100));
    uint16_t count = 64;
    wifi_scan_config_t scan{};
    scan.show_hidden = true;
    auto result = esp_wifi_scan_start(&scan, true);
    if (result == ESP_OK)
      result = esp_wifi_scan_get_ap_records(&count, aps);
    next_scan = esp_timer_get_time() / 1000 + 5000;
    if (result != ESP_OK) {
      esp_wifi_clear_ap_list();
      ESP_LOGW(TAG, "Scan failed: %s", esp_err_to_name(result));
      continue;
    }
    int rssi[live_wifi::MAX_PROFILES];
    for (auto &value : rssi)
      value = -127;
    for (unsigned p = 0; p < profile_count; ++p)
      for (unsigned a = 0; a < count; ++a)
        if (!strncmp(reinterpret_cast<const char *>(aps[a].ssid),
                     profiles[p].ssid, sizeof(aps[a].ssid)))
          rssi[p] = std::max(rssi[p], int(aps[a].rssi));
    const int selected = live_wifi::select(rssi, retry, profile_count,
                                           esp_timer_get_time() / 1000);
    if (selected < 0) {
      ESP_LOGI(TAG, "No available saved network (%u APs)", count);
      continue;
    }
    const auto &profile = profiles[selected];
    wifi_config_t config{};
    memcpy(config.sta.ssid, profile.ssid, strlen(profile.ssid));
    memcpy(config.sta.password, profile.password, strlen(profile.password));
    config.sta.pmf_cfg.capable = true;
    config.sta.threshold.authmode =
        *profile.password ? WIFI_AUTH_WPA2_PSK : WIFI_AUTH_OPEN;
    config.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    config.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    result = esp_wifi_set_config(WIFI_IF_STA, &config);
    // lwIP clears the cached address on disconnect. Apply the saved values
    // while the interface is down so ESP-NETIF emits GOT_IP on association.
    if (result == ESP_OK && addresses.ip)
      result = set_static_ip();
    if (result == ESP_OK)
      result = esp_wifi_connect();
    ESP_LOGI(TAG, "Profile %d rssi=%d: %s", selected + 1, rssi[selected],
             esp_err_to_name(result));
    attempt = selected;
    next_scan = esp_timer_get_time() / 1000 + 30000;
  }
}
} // namespace
void wifi_init(const WifiIPv4 &settings, const WifiAccessPoint *ap) {
  static_assert(LIVE_WIFI_PROFILE_COUNT > 0 &&
                LIVE_WIFI_PROFILE_COUNT <= live_wifi::MAX_PROFILES);
  ESP_ERROR_CHECK(esp_netif_init());
  ESP_ERROR_CHECK(esp_event_loop_create_default());
  station = esp_netif_create_default_wifi_sta();
  ESP_ERROR_CHECK(station ? ESP_OK : ESP_ERR_NO_MEM);
  if (ap) {
    ESP_ERROR_CHECK(esp_netif_create_default_wifi_ap() ? ESP_OK : ESP_ERR_NO_MEM);
    profiles = ap->profiles;
    profile_count = ap->count;
  }
  addresses = settings;
  if (addresses.ip) {
    const auto result = esp_netif_dhcpc_stop(station);
    if (result != ESP_OK) {
      ESP_LOGE(TAG, "Static IPv4 setup failed: %s", esp_err_to_name(result));
      addresses = {};
    }
  }
  wifi_init_config_t config = WIFI_INIT_CONFIG_DEFAULT();
  ESP_ERROR_CHECK(esp_wifi_init(&config));
  ESP_ERROR_CHECK(esp_wifi_set_storage(WIFI_STORAGE_RAM));
  ESP_ERROR_CHECK(esp_wifi_set_mode(ap ? WIFI_MODE_APSTA : WIFI_MODE_STA));
  if (ap) {
    wifi_config_t hotspot{};
    hotspot.ap.ssid_len = strlen(ap->name);
    memcpy(hotspot.ap.ssid, ap->name, hotspot.ap.ssid_len);
    memcpy(hotspot.ap.password, ap->password, strlen(ap->password));
    hotspot.ap.authmode = WIFI_AUTH_WPA2_PSK;
    hotspot.ap.max_connection = 4;
    hotspot.ap.channel = 1;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_AP, &hotspot));
  }
  ESP_ERROR_CHECK(
      esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, event, nullptr));
  ESP_ERROR_CHECK(
      esp_event_handler_register(IP_EVENT, ESP_EVENT_ANY_ID, event, nullptr));
  ESP_ERROR_CHECK(esp_wifi_start());
  ESP_ERROR_CHECK(esp_wifi_set_ps(WIFI_PS_NONE));
  esp_sntp_config_t sntp = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
  sntp.sync_cb = [](timeval *) { synced = true; };
  ESP_ERROR_CHECK(esp_netif_sntp_init(&sntp));
  TaskHandle_t worker;
  ESP_ERROR_CHECK(xTaskCreatePinnedToCoreWithCaps(
                      run, "live_wifi", 8192, nullptr, 2, &worker, 1,
                      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS
                      ? ESP_OK
                      : ESP_ERR_NO_MEM);
}
bool wifi_ready() { return ready; }
bool clock_synced() { return synced; }
bool seed_clock(int64_t utc) {
  if (synced)
    return true;
  if (utc < 1704067200 || utc >= 4102444800)
    return false;
  timeval tv{time_t(utc), 0};
  if (settimeofday(&tv, nullptr))
    return false;
  synced = true;
  return true;
}
void wifi_next() { next = true; }
void wifi_ip_status() {
  esp_netif_ip_info_t info{};
  esp_netif_dns_info_t dns{}, backup{};
  esp_netif_get_ip_info(station, &info);
  esp_netif_get_dns_info(station, ESP_NETIF_DNS_MAIN, &dns);
  esp_netif_get_dns_info(station, ESP_NETIF_DNS_BACKUP, &backup);
  ESP_LOGI(TAG, "mode=%s ready=%d ip=" IPSTR " mask=" IPSTR " gateway=" IPSTR
                " dns=" IPSTR " backup=" IPSTR,
           addresses.ip ? "static" : "dhcp", bool(ready), IP2STR(&info.ip),
           IP2STR(&info.netmask), IP2STR(&info.gw), IP2STR(&dns.ip.u_addr.ip4),
           IP2STR(&backup.ip.u_addr.ip4));
}
void wifi_status() {
  wifi_ap_record_t ap{};
  const bool associated = esp_wifi_sta_get_ap_info(&ap) == ESP_OK;
  ESP_LOGI(TAG, "ready=%d associated=%d rssi=%d channel=%u profiles=%u",
           bool(ready), associated, associated ? ap.rssi : -127, ap.primary,
           profile_count);
}
} // namespace board
