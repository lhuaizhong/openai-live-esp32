#pragma once
#include "esp_transport.h"

namespace live_https {
// Set before controller startup. A configured proxy must never fall back to direct.
inline esp_transport_handle_t (*proxy_factory)() = nullptr;
bool configure_endpoint(const char *base_url);
const char *offer_url(bool preparing);
struct TlsTransport {
  esp_transport_handle_t handle = nullptr;
  bool begin();
  int poll();
  bool healthy();
  void close();
  esp_transport_handle_t release();
};
// Owns the transferred TLS transport. Destroy after HTTP client cleanup.
esp_transport_handle_t wrap(esp_transport_handle_t tls);
} // namespace live_https
