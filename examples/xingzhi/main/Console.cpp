#include "Console.hpp"
#ifndef LIVE_S3CAM
#include "Memory.hpp"
#endif
#include "Alarm.hpp"
#include "Mcp.hpp"
#include "Proxy.hpp"
#include "../../../components/live_esp32/api_endpoint.hpp"
#include "NetworkSettings.hpp"
#include "cJSON.h"
#include "esp_app_desc.h"
#include "esp_flash.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "live_voice_secrets.h"
#include "mdns.h"
#include "nvs.h"
#include <atomic>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

extern const char page[] asm("_binary_console_html_start");
namespace console {
namespace {
constexpr size_t limit = 8192;
#ifdef LIVE_S3CAM
constexpr char TAG[] = "S3CamWeb", prefix[] = "S3CAM", hostname[] = "s3cam",
               service[] = "S3CAM";
constexpr int default_volume = 80;
#else
constexpr char TAG[] = "CubeWeb", prefix[] = "XIAOZHI", hostname[] = "xiaozhi",
               service[] = "Xingzhi Cube";
constexpr int default_volume = 20;
#endif
using Json = std::unique_ptr<cJSON, decltype(&cJSON_Delete)>;
cJSON *settings;
board::WifiIPv4 addresses{};
LiveWifiProfile profiles[8];
std::atomic<bool> saving{false};
int64_t visible_until;
char revision[17];
cJSON *field(const cJSON *obj, const char *key) {
  return cJSON_GetObjectItemCaseSensitive(obj, key);
}
const char *str(const cJSON *obj, const char *key) {
  auto *v = field(obj, key);
  return cJSON_IsString(v) ? v->valuestring : "";
}
bool flag(const cJSON *obj, const char *key) {
  return cJSON_IsTrue(field(obj, key));
}
void random_code(char *out) {
  uint32_t words[2];
  esp_fill_random(words, sizeof(words));
  snprintf(out, 17, "%08lX%08lX", (unsigned long)words[0],
           (unsigned long)words[1]);
}
void generate_access(cJSON *obj) {
  char code[9];
  cJSON_DeleteItemFromObjectCaseSensitive(obj, "apKey");
  cJSON_DeleteItemFromObjectCaseSensitive(obj, "admin");
  snprintf(code, sizeof(code), "%08lu", (unsigned long)(esp_random() % 100000000));
  cJSON_AddStringToObject(obj, "apKey", code);
  snprintf(code, sizeof(code), "%06lu", (unsigned long)(esp_random() % 1000000));
  cJSON_AddStringToObject(obj, "admin", code);
}
void ip_field(cJSON *obj, const char *key, uint32_t addr) {
  char text[16]{};
  if (addr) {
    esp_ip4_addr_t ip{addr};
    snprintf(text, sizeof(text), IPSTR, IP2STR(&ip));
  }
  cJSON_DeleteItemFromObjectCaseSensitive(obj, key);
  cJSON_AddStringToObject(obj, key, text);
}
void put_ip(cJSON *obj, const board::WifiIPv4 &ip) {
  ip_field(obj, "ip", ip.ip);
  ip_field(obj, "mask", ip.mask);
  ip_field(obj, "gateway", ip.gateway);
  ip_field(obj, "dns", ip.dns);
  ip_field(obj, "backup", ip.backup_dns);
  cJSON_DeleteItemFromObjectCaseSensitive(obj, "static");
  cJSON_AddBoolToObject(obj, "static", ip.ip != 0);
}
cJSON *defaults(board::WifiIPv4 previous) {
  auto *obj = cJSON_CreateObject();
  auto *networks = cJSON_AddArrayToObject(obj, "networks");
  for (unsigned i = 0; i < LIVE_WIFI_PROFILE_COUNT; ++i) {
    auto *row = cJSON_CreateObject();
    cJSON_AddStringToObject(row, "ssid", LIVE_WIFI_PROFILES[i].ssid);
    cJSON_AddStringToObject(row, "password", LIVE_WIFI_PROFILES[i].password);
    cJSON_AddItemToArray(networks, row);
  }
  put_ip(obj, previous);
  uint8_t mac[6];
  ESP_ERROR_CHECK(esp_read_mac(mac, ESP_MAC_WIFI_STA));
  char name[20];
  snprintf(name, sizeof(name), "%s%02X%02X%02X", prefix, mac[3], mac[4], mac[5]);
  cJSON_AddStringToObject(obj, "ap", name);
  generate_access(obj);
  cJSON_AddStringToObject(obj, "base", LIVE_BASE_URL);
  cJSON_AddStringToObject(obj, "key", LIVE_API_KEY);
  cJSON_AddStringToObject(obj, "model", LIVE_MODEL);
  cJSON_AddStringToObject(obj, "voice", "marin");
  cJSON_AddStringToObject(obj, "responses", LIVE_RESPONSES_MODEL);
  cJSON_AddStringToObject(obj, "tier", "priority");
  cJSON_AddStringToObject(obj, "instructions", "");
  cJSON_AddStringToObject(obj, "greeting", "");
  cJSON_AddStringToObject(obj, "backend",
                          "Use web search for questions needing current "
                          "information. Keep spoken replies concise.");
  cJSON_AddBoolToObject(obj, "search", true);
  cJSON_AddBoolToObject(obj, "wake", true);
  cJSON_AddBoolToObject(obj, "instant", false);
  cJSON_AddBoolToObject(obj, "preconnect", true);
  cJSON_AddNumberToObject(obj, "volume", default_volume);
  cJSON_AddNumberToObject(obj, "buffer", 120);
  cJSON_AddNumberToObject(obj, "idle", 30);
#ifndef LIVE_S3CAM
  cJSON_AddNumberToObject(obj, "memory", 1024);
#endif
  cJSON_AddNumberToObject(obj, "zone", 480);
  return obj;
}
esp_err_t persist(const cJSON *obj) {
  std::unique_ptr<char, decltype(&cJSON_free)> data(cJSON_PrintUnformatted(obj),
                                                    cJSON_free);
  if (!data || strlen(data.get()) >= limit)
    return ESP_ERR_INVALID_SIZE;
  nvs_handle_t h;
  auto err = nvs_open("cube_web", NVS_READWRITE, &h);
  if (err != ESP_OK)
    return err;
  err = nvs_set_blob(h, "config", data.get(), strlen(data.get()) + 1);
  if (err == ESP_OK)
    err = nvs_commit(h);
  nvs_close(h);
  return err;
}
bool number(cJSON *obj, const char *key, int low, int high) {
  auto *n = field(obj, key);
  return cJSON_IsNumber(n) && n->valuedouble == n->valueint &&
         n->valueint >= low && n->valueint <= high;
}
const char *validate(cJSON *obj, board::WifiIPv4 &ip) {
  if (!cJSON_IsObject(obj))
    return "配置格式错误";
  for (auto key : {"static", "search", "wake", "instant", "preconnect"})
    if (!cJSON_IsBool(field(obj, key)))
      return "开关设置无效";
  for (auto key : {"ip", "mask", "gateway", "dns", "backup", "base", "key",
                   "ap", "apKey", "admin", "model", "responses", "tier",
                   "instructions", "greeting", "backend"})
    if (!cJSON_IsString(field(obj, key)))
      return "配置字段缺失";
  ip = {};
  if (flag(obj, "static")) {
    uint32_t *parts[] = {&ip.ip, &ip.mask, &ip.gateway, &ip.dns,
                         &ip.backup_dns};
    unsigned i = 0;
    for (auto key : {"ip", "mask", "gateway", "dns", "backup"}) {
      auto text = str(obj, key);
      if (i == 4 && !*text)
        break;
      if (!board::parse_address(text, *parts[i]) || *text || !*parts[i])
        return "请检查 IP、掩码、网关和 DNS";
      ++i;
    }
    if (!board::valid_ipv4(ip))
      return "掩码或网关与设备地址不匹配";
    if (((ntohl(ip.ip) ^ 0xc0a80401u) & ntohl(ip.mask)) == 0)
      return "设备网段与热点 192.168.4.1 冲突";
  }
  auto *list = field(obj, "networks");
  int count = cJSON_GetArraySize(list);
  if (!cJSON_IsArray(list) || count < 1 || count > 8)
    return "请保留 1 至 8 个网络";
  for (int i = 0; i < count; ++i) {
    auto row = cJSON_GetArrayItem(list, i);
    auto ssid = str(row, "ssid");
    auto pass = str(row, "password");
    if (!*ssid || strlen(ssid) > 32 ||
        !cJSON_IsString(field(row, "password")) ||
        (*pass && strlen(pass) < 8) || strlen(pass) > 63)
      return "Wi-Fi 名称限 32 字节，密码为 8 至 63 字节或开放网络";
    for (int j = 0; j < i; ++j)
      if (!strcmp(ssid, str(cJSON_GetArrayItem(list, j), "ssid")))
        return "Wi-Fi 名称重复";
  }
  auto name = str(obj, "ap");
  if (!*name || strlen(name) > 20 ||
      strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789") != strlen(name))
    return "热点名限 1 至 20 位大写字母或数字";
  auto digits = [](const char *text, size_t size) {
    return strlen(text) == size && strspn(text, "0123456789") == size;
  };
  if (!digits(str(obj, "admin"), 6) || !digits(str(obj, "apKey"), 8))
    return "管理口令为 6 位数字，热点密码为 8 位数字";
  if (!*str(obj, "voice") || strlen(str(obj, "voice")) > 63)
    return "请填写语音名称（最多 63 字节）";
  if (!live_https::Endpoint{}.parse(str(obj, "base")))
    return "请检查 HTTPS API 地址";
  if (!*str(obj, "key") || strpbrk(str(obj, "key"), " \t\r\n") ||
      strlen(str(obj, "key")) > 1024)
    return "请检查 API Key";
  for (auto key : {"model", "responses"})
    if (!*str(obj, key) || strlen(str(obj, key)) > 127)
      return "请检查模型名称";
  if (strlen(str(obj, "tier")) > 31 || strlen(str(obj, "greeting")) > 256 ||
      strlen(str(obj, "instructions")) > 4096 ||
      strlen(str(obj, "backend")) > 4096)
    return "提示词、开场白或服务层级过长";
#ifndef LIVE_S3CAM
  if (field(obj, "memory")) {
    if (!number(obj, "memory", 0, 2048))
      return "记忆容量应为 0 至 2048 字节";
    int bytes = field(obj, "memory")->valueint;
    if (bytes && (bytes < 128 || strlen(str(obj, "instructions")) + bytes > 2944))
      return "记忆至少 128 字节，和语音提示词合计最多 2944 字节，设为 0 可关闭";
  }
#endif
  if (!number(obj, "zone", -720, 840))
    return "请检查时区偏移";
  if (!number(obj, "volume", 0, 100) || !number(obj, "buffer", 20, 300) ||
      !number(obj, "idle", 0, 60) ||
      (field(obj, "idle")->valueint && field(obj, "idle")->valueint < 5))
    return "请检查音量、缓冲或待机时间";
  if (flag(obj, "instant") && !flag(obj, "preconnect"))
    return "即时连接需要开启预连接";
  if (!proxy::valid(field(obj, "proxy"))) return "代理地址、端口或账号密码无效";
  std::string wire;
  return mcp::catalog(field(obj, "mcp"), wire);
}

esp_err_t reply(httpd_req_t *r, const char *status, const char *message) {
  httpd_resp_set_status(r, status);
  httpd_resp_set_type(r, "text/plain; charset=utf-8");
  return httpd_resp_sendstr(r, message);
}
esp_err_t json_reply(httpd_req_t *r, cJSON *obj) {
  std::unique_ptr<char, decltype(&cJSON_free)> text(cJSON_PrintUnformatted(obj),
                                                    cJSON_free);
  if (!text)
    return reply(r, "500 Internal Server Error", "内存不足");
  httpd_resp_set_type(r, "application/json");
  return httpd_resp_sendstr(r, text.get());
}

void system_info(cJSON *out) {
  auto *sta = esp_netif_get_handle_from_ifkey("WIFI_STA_DEF");
  esp_netif_ip_info_t info{};
  esp_netif_dns_info_t dns{}, backup{};
  esp_netif_get_ip_info(sta, &info);
  esp_netif_get_dns_info(sta, ESP_NETIF_DNS_MAIN, &dns);
  esp_netif_get_dns_info(sta, ESP_NETIF_DNS_BACKUP, &backup);
  put_ip(out, {info.ip.addr, info.netmask.addr, info.gw.addr,
               dns.ip.u_addr.ip4.addr, backup.ip.u_addr.ip4.addr});
  wifi_ap_record_t ap{};
  if (board::wifi_ready() && esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
    cJSON_AddStringToObject(out, "ssid", (char *)ap.ssid);
    cJSON_AddNumberToObject(out, "rssi", ap.rssi);
    cJSON_AddNumberToObject(out, "channel", ap.primary);
  }
  uint8_t mac[6];
  esp_wifi_get_mac(WIFI_IF_STA, mac);
  char label[24];
  snprintf(label, sizeof(label), "%02X:%02X:%02X:%02X:%02X:%02X", mac[0],
           mac[1], mac[2], mac[3], mac[4], mac[5]);
  cJSON_AddStringToObject(out, "mac", label);
  wifi_sta_list_t clients{};
  esp_wifi_ap_get_sta_list(&clients);
  auto *hotspot = esp_netif_get_handle_from_ifkey("WIFI_AP_DEF");
  esp_netif_ip_info_t ap_ip{};
  if (hotspot && esp_netif_is_netif_up(hotspot) &&
      esp_netif_get_ip_info(hotspot, &ap_ip) == ESP_OK)
    ip_field(out, "apIp", ap_ip.ip.addr);
  cJSON_AddNumberToObject(out, "clients", clients.num);
  cJSON_AddNumberToObject(out, "uptime", esp_timer_get_time() / 1000000);
  cJSON_AddNumberToObject(out, "heap",
                          heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
  cJSON_AddNumberToObject(out, "psram",
                          heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
  cJSON_AddNumberToObject(out, "ramTotal",
                          heap_caps_get_total_size(MALLOC_CAP_SPIRAM));
  uint32_t flash = 0;
  esp_flash_get_size(nullptr, &flash);
  cJSON_AddNumberToObject(out, "flash", flash);
  auto *desc = esp_app_get_description();
  cJSON_AddStringToObject(out, "version", desc->version);
  cJSON_AddStringToObject(out, "build", desc->date);
  cJSON_AddStringToObject(out, "idf", desc->idf_ver);
  live_esp32_status_t state{};
  live_esp32_status(&state);
  cJSON_AddBoolToObject(out, "busy", state.busy || state.active);
  cJSON_AddBoolToObject(out, "tls", state.preconnect_ready);
  cJSON_AddStringToObject(out, "status", state.status);
  cJSON_AddNumberToObject(out, "volume", board::audio_volume());
#ifndef LIVE_S3CAM
  cJSON_AddStringToObject(out, "memoryStatus", memory::status());
#endif
  alarms::status(out);
}

// Never send stored credentials to a different endpoint or back to the UI.
bool restore_token(cJSON *server) {
  if (!cJSON_IsObject(server) || !mcp::endpoint(server))
    return false;
  if (!*str(server, "token") && !flag(server, "clearToken")) {
    cJSON *old;
    cJSON_ArrayForEach(old, field(settings, "mcp")) {
      if (!strcmp(str(server, "url"), str(old, "url"))) {
        cJSON_DeleteItemFromObjectCaseSensitive(server, "token");
        cJSON_AddStringToObject(server, "token", str(old, "token"));
        break;
      }
    }
  }
  cJSON_DeleteItemFromObjectCaseSensitive(server, "clearToken");
  return true;
}

esp_err_t save(httpd_req_t *r) {
  if (!r->content_len || r->content_len > limit)
    return reply(r, "400 Bad Request", "配置过大，请缩短提示词");
  std::string body(r->content_len, '\0');
  for (size_t done = 0; done < body.size();) {
    int got = httpd_req_recv(r, body.data() + done, body.size() - done);
    if (got <= 0)
      return ESP_FAIL;
    done += got;
  }
  if (!mcp::shallow(body))
    return reply(r, "400 Bad Request", "配置格式错误或嵌套过深");
  Json obj(cJSON_ParseWithOpts(body.c_str(), nullptr, true), cJSON_Delete);
  auto *root = obj.get();
  if (!cJSON_IsObject(root) || body.find("\\u0000") != std::string::npos)
    return reply(r, "400 Bad Request", "无效配置");
  if (strcmp(str(root, "revision"), revision))
    return reply(r, "409 Conflict", "设备已重启，请刷新页面");
  cJSON_DeleteItemFromObjectCaseSensitive(root, "revision");
#ifndef LIVE_S3CAM
  if (!strcmp(r->uri, "/memory")) {
    memory::Edit edit;
    if (!strcmp(str(root, "action"), "save")) {
      if (!cJSON_IsString(field(root, "text")) ||
          !number(root, "version", 1, INT32_MAX))
        return reply(r, "400 Bad Request", "缺少记忆内容或版本");
      edit.text = str(root, "text");
      edit.version = field(root, "version")->valueint;
    } else if (strcmp(str(root, "action"), "read")) {
      return reply(r, "400 Bad Request", "无效的记忆操作");
    }
    switch (memory::edit(edit)) {
    case memory::Result::Unavailable:
      return reply(r, "409 Conflict", "记忆不可用，请检查概览和容量设置");
    case memory::Result::Busy:
      return reply(r, "409 Conflict", "请等待对话和总结结束再保存");
    case memory::Result::Conflict:
      return reply(r, "409 Conflict", "设备上的记忆已更新，请复制草稿后重新读取");
    case memory::Result::TooLong:
      return reply(r, "400 Bad Request", "内容超出当前记忆容量");
    case memory::Result::Failed:
      return reply(r, "500 Internal Server Error", "记忆文件写入失败");
    case memory::Result::Ok:
      break;
    }
    Json out(cJSON_CreateObject(), cJSON_Delete);
    if (!out || !cJSON_AddStringToObject(out.get(), "text", edit.content.c_str()) ||
        !cJSON_AddNumberToObject(out.get(), "version", edit.version) ||
        !cJSON_AddNumberToObject(out.get(), "capacity", edit.capacity))
      return reply(r, "500 Internal Server Error", "内存不足");
    return json_reply(r, out.get());
  }
#endif
  if (!strcmp(r->uri, "/alarm")) {
    char result[512]{};
    const bool ok = alarms::execute(root, result, sizeof(result));
    return reply(r, ok ? "200 OK" : "400 Bad Request", result);
  }
  if (!field(root, "zone"))
    cJSON_AddNumberToObject(root, "zone", field(settings, "zone")->valueint);
  auto proxy_cfg = field(root, "proxy");
  auto previous = field(settings, "proxy");
  if (proxy_cfg && cJSON_IsObject(proxy_cfg)) {
    if (!*str(proxy_cfg, "password") && *str(proxy_cfg, "user") && previous &&
        !strcmp(str(proxy_cfg, "host"), str(previous, "host")) &&
        !strcmp(str(proxy_cfg, "mode"), str(previous, "mode")) &&
        !strcmp(str(proxy_cfg, "user"), str(previous, "user")) &&
        cJSON_Compare(field(proxy_cfg, "port"), field(previous, "port"), true)) {
      cJSON_DeleteItemFromObjectCaseSensitive(proxy_cfg, "password");
      cJSON_AddStringToObject(proxy_cfg, "password", str(previous, "password"));
    }
    if (!strcmp(str(proxy_cfg,"mode"),"off")) {
      cJSON_DeleteItemFromObjectCaseSensitive(root,"proxy");
      proxy_cfg = nullptr;
    }
  }
  if (!strcmp(r->uri, "/proxy")) {
    if (!board::wifi_ready()) return reply(r,"409 Conflict","请先连接 Wi-Fi");
    if (auto error = proxy::test(proxy_cfg, str(root,"base")))
      return reply(r,"502 Bad Gateway",error);
    return reply(r,"200 OK", !strcmp(str(proxy_cfg,"mode"),"socks5") ?
      "TLS 握手和 UDP 关联成功，实际语音转发需通话验证" : "HTTP 隧道和 TLS 握手成功，实时语音直连");
  }
  if (!strcmp(r->uri, "/mcp")) {
    if (!restore_token(root))
      return reply(r, "400 Bad Request", "请检查 HTTP(S) 地址和令牌");
    if (!board::wifi_ready())
      return reply(r, "409 Conflict", "设备尚未连接 Wi-Fi");
    Json tools(cJSON_CreateArray(), cJSON_Delete);
    if (auto error = mcp::discover(root, tools.get()))
      return reply(r, "502 Bad Gateway", error);
    return json_reply(r, tools.get());
  }
  cJSON *server;
  cJSON_ArrayForEach(server, field(root, "mcp")) {
    if (!restore_token(server))
      return reply(r, "400 Bad Request", "请检查 MCP 地址和令牌");
    for (auto prior = field(root, "mcp")->child; prior != server; prior = prior->next)
      if (!strcmp(str(prior, "url"), str(server, "url")))
        return reply(r, "400 Bad Request", "MCP 地址不能重复");
  }
  if (strcmp(str(root, "base"), setting("base")) && !*str(root, "key"))
    return reply(r, "400 Bad Request", "更改 API 地址时请重新输入 API Key");
  for (auto key : {"admin", "apKey", "key"}) {
    if (!*str(root, key)) {
      cJSON_DeleteItemFromObjectCaseSensitive(root, key);
      cJSON_AddStringToObject(root, key, setting(key));
    }
  }
  cJSON *row;
  cJSON_ArrayForEach(row, field(root, "networks")) {
    if (!cJSON_IsObject(row))
      return reply(r, "400 Bad Request", "网络格式错误");
    if (flag(row, "open")) {
      cJSON_DeleteItemFromObjectCaseSensitive(row, "password");
      cJSON_AddStringToObject(row, "password", "");
    } else if (!*str(row, "password")) {
      cJSON *old;
      cJSON_ArrayForEach(old, field(settings, "networks")) {
        if (!strcmp(str(row, "ssid"), str(old, "ssid"))) {
          cJSON_DeleteItemFromObjectCaseSensitive(row, "password");
          cJSON_AddStringToObject(row, "password", str(old, "password"));
          break;
        }
      }
      if (!*str(row, "password"))
        return reply(r, "400 Bad Request", "新网络请填写密码或选择开放网络");
    }
    cJSON_DeleteItemFromObjectCaseSensitive(row, "open");
  }
  board::WifiIPv4 ip{};
  if (auto error = validate(root, ip))
    return reply(r, "400 Bad Request", error);
  put_ip(root, ip);
  live_esp32_status_t state{};
  live_esp32_status(&state);
  if (state.busy || state.active || saving.exchange(true))
    return reply(r, "409 Conflict", "请先结束会话或等待设备重启");
  if (persist(root) != ESP_OK) {
    saving = false;
    return reply(r, "500 Internal Server Error",
                 "写入失败，请检查存储空间或缩短提示词");
  }
  auto result = reply(r, "200 OK", "设置已保存，设备正在重启");
  vTaskDelay(pdMS_TO_TICKS(600));
  esp_restart();
  return result;
}

esp_err_t handler(httpd_req_t *r) {
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
  if (!strcmp(r->uri, "/")) {
    httpd_resp_set_type(r, "text/html; charset=utf-8");
    return httpd_resp_sendstr(r, page);
  }
  static unsigned failures = 0;
  static int64_t retry_at = 0;
  if (esp_timer_get_time() < retry_at)
    return reply(r, "429 Too Many Requests", "尝试次数过多，请稍后再试");
  char secret[7]{};
  if (httpd_req_get_hdr_value_str(r, "X-Cube-Admin", secret, sizeof(secret)) !=
          ESP_OK ||
      strcmp(secret, setting("admin"))) {
    if (*secret && ++failures >= 5) {
      retry_at = esp_timer_get_time() + 30000000;
      failures = 0;
    }
    return reply(r, "401 Unauthorized", "请检查管理口令");
  }
  failures = 0;
  if (r->method == HTTP_POST)
    return save(r);
  if (!strcmp(r->uri, "/status")) {
    Json info(cJSON_CreateObject(), cJSON_Delete);
    system_info(info.get());
    return json_reply(r, info.get());
  }
  Json copy(cJSON_Duplicate(settings, true), cJSON_Delete);
  if (!copy)
    return ESP_FAIL;
  for (auto key : {"admin", "apKey", "key"})
    cJSON_DeleteItemFromObjectCaseSensitive(copy.get(), key);
  cJSON *row;
  cJSON_ArrayForEach(row, field(copy.get(), "networks")) {
    cJSON_AddBoolToObject(row, "open", !*str(row, "password"));
    cJSON_DeleteItemFromObjectCaseSensitive(row, "password");
  }
  auto proxy_cfg = field(copy.get(), "proxy");
  while (field(proxy_cfg, "password"))
    cJSON_DeleteItemFromObjectCaseSensitive(proxy_cfg, "password");
  cJSON_ArrayForEach(row, field(copy.get(), "mcp")) {
    cJSON_AddBoolToObject(row, "hasToken", *str(row, "token") != 0);
    while (field(row, "token"))
      cJSON_DeleteItemFromObjectCaseSensitive(row, "token");
  }
  cJSON_AddStringToObject(copy.get(), "revision", revision);
  return json_reply(r, copy.get());
}
} // namespace

const cJSON *servers() { return field(settings, "mcp"); }
const char *setting(const char *key) { return str(settings, key); }
void show_access() { visible_until = esp_timer_get_time() + 30000000; }
bool access_visible() { return esp_timer_get_time() < visible_until; }

esp_err_t import_defaults() {
  live_esp32_status_t state{};
  live_esp32_status(&state);
  if (state.busy || state.active || saving.exchange(true))
    return ESP_ERR_INVALID_STATE;
  Json updated(cJSON_Duplicate(settings, true), cJSON_Delete);
  Json source(defaults(addresses), cJSON_Delete);
  if (updated && source) {
    for (auto key : {"networks", "base", "key", "model", "responses"}) {
      auto *item = cJSON_DetachItemFromObjectCaseSensitive(source.get(), key);
      if (!cJSON_ReplaceItemInObjectCaseSensitive(updated.get(), key, item)) {
        cJSON_Delete(item);
        saving = false;
        return ESP_ERR_NO_MEM;
      }
    }
    board::WifiIPv4 checked{};
    if (!validate(updated.get(), checked) && persist(updated.get()) == ESP_OK)
      esp_restart();
  }
  saving = false;
  return ESP_FAIL;
}

esp_err_t save_ip(board::WifiIPv4 ip) {
  if (saving.exchange(true))
    return ESP_ERR_INVALID_STATE;
  Json copy(cJSON_Duplicate(settings, true), cJSON_Delete);
  if (!copy) {
    saving = false;
    return ESP_ERR_NO_MEM;
  }
  put_ip(copy.get(), ip);
  auto err =
      validate(copy.get(), ip) ? ESP_ERR_INVALID_ARG : persist(copy.get());
  if (err != ESP_OK)
    saving = false;
  return err;
}

void configure(live_esp32_config_t &cfg, board::WifiIPv4 previous) {
  random_code(revision);
  nvs_handle_t h;
  if (nvs_open("cube_web", NVS_READONLY, &h) == ESP_OK) {
    std::string data(limit, '\0');
    size_t size = data.size();
    if (nvs_get_blob(h, "config", data.data(), &size) == ESP_OK)
      settings = cJSON_ParseWithLength(data.data(), size);
    nvs_close(h);
  }
  const bool migrate = settings && strlen(setting("admin")) >= 12;
  if (migrate)
    generate_access(settings);
#ifndef LIVE_S3CAM
  if (settings && !field(settings, "memory")) {
    size_t used = strlen(setting("instructions"));
    cJSON_AddNumberToObject(settings, "memory",
                            used <= 1920 ? 1024 : used <= 2816 ? 2944 - used : 0);
  }
#endif
  if (settings && !field(settings, "zone"))
    cJSON_AddNumberToObject(settings, "zone", 480);
  if (settings && !field(settings, "voice"))
    cJSON_AddStringToObject(settings, "voice", "marin");
  if (!settings || validate(settings, addresses)) {
    cJSON_Delete(settings);
    settings = defaults(previous);
    addresses = previous;
    if (persist(settings) != ESP_OK)
      ESP_LOGW(TAG, "Defaults not persisted");
  } else if (migrate && persist(settings) != ESP_OK) {
    ESP_LOGW(TAG, "Access codes not persisted");
  }
  auto *list = field(settings, "networks");
  unsigned count = cJSON_GetArraySize(list);
  for (unsigned i = 0; i < count; ++i) {
    auto row = cJSON_GetArrayItem(list, i);
    profiles[i] = {str(row, "ssid"), str(row, "password")};
  }
  static std::string wire;
  cfg.tools_json = mcp::catalog(servers(), wire) ? board::voice_tools : wire.c_str();
  alarms::init(field(settings, "zone")->valueint);
  cfg.api_key = setting("key");
  cfg.base_url = setting("base");
  cfg.model = setting("model");
  cfg.voice = setting("voice");
  cfg.responses_model = setting("responses");
  cfg.responses_service_tier = *setting("tier") ? setting("tier") : nullptr;
  cfg.instructions =
      *setting("instructions") ? setting("instructions") : nullptr;
  cfg.greeting = *setting("greeting") ? setting("greeting") : nullptr;
  cfg.responses_instructions =
      *setting("backend") ? setting("backend") : nullptr;
  cfg.responses_web_search = flag(settings, "search");
  // Local WakeNet starts a full session. Never request online standby.
  cfg.wake_on_speech = false;
  cfg.idle_timeout_s = 0;
  cfg.playout_buffer_ms = field(settings, "buffer")->valueint;
  proxy::configure(field(settings, "proxy"));
  cfg.instant_connect = !proxy::enabled() && flag(settings, "instant");
  board::audio_volume(field(settings, "volume")->valueint);
}

bool wake_enabled() { return flag(settings, "wake"); }
unsigned memory_bytes() {
  auto value = field(settings, "memory");
  return value ? value->valueint : 0;
}
unsigned idle_seconds() { return field(settings, "idle")->valueint; }

void start() {
  board::WifiAccessPoint ap{
      setting("ap"), setting("apKey"), profiles,
      unsigned(cJSON_GetArraySize(field(settings, "networks")))};
  board::wifi_init(addresses, &ap);
  live_esp32_preconnect(!proxy::enabled() && flag(settings, "preconnect"));
  if (mdns_init() == ESP_OK) {
    ESP_ERROR_CHECK_WITHOUT_ABORT(mdns_hostname_set(hostname));
    ESP_ERROR_CHECK_WITHOUT_ABORT(
        mdns_service_add(service, "_http", "_tcp", 80, nullptr, 0));
  }
  httpd_config_t server = HTTPD_DEFAULT_CONFIG();
  server.stack_size = 20480;
  server.max_open_sockets = 4;
  server.lru_purge_enable = true;
  server.recv_wait_timeout = 5;
  httpd_handle_t handle;
  if (httpd_start(&handle, &server) != ESP_OK) {
    ESP_LOGE(TAG, "HTTP server unavailable");
    return;
  }
  for (auto path : {"/", "/status", "/config", "/save", "/mcp", "/proxy", "/alarm",
#ifndef LIVE_S3CAM
                    "/memory",
#endif
                   }) {
    httpd_uri_t route{};
    route.uri = path;
    route.method = (!strcmp(path, "/") || !strcmp(path, "/status") ||
                    !strcmp(path, "/config")) ? HTTP_GET : HTTP_POST;
    route.handler = handler;
    ESP_ERROR_CHECK(httpd_register_uri_handler(handle, &route));
  }
  ESP_LOGI(TAG, "Web console http://%s.local/ AP=%s", hostname, setting("ap"));
}
} // namespace console
