#pragma once
#include <cstdint>

// Shared Wi-Fi ownership for standalone ESP-IDF examples. Launcher-based apps
// can continue using their own network manager and notify live_esp32 directly.
struct LiveWifiProfile;
namespace board {
// IPv4 addresses in network byte order. Zero IP selects DHCP.
struct WifiIPv4 {
  uint32_t ip, mask, gateway, dns, backup_dns;
};
struct WifiAccessPoint {
  const char *name, *password;
  const LiveWifiProfile *profiles;
  unsigned count;
};
void wifi_init(const WifiIPv4 &addresses = {}, const WifiAccessPoint *ap = nullptr);
void wifi_ip_status();
bool wifi_ready();
bool clock_synced();
bool seed_clock(int64_t utc);
void wifi_next();
void wifi_status();
} // namespace board
