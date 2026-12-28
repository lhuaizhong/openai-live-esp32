#pragma once
#include "cJSON.h"
#include "esp_transport.h"

namespace proxy {
bool valid(const cJSON *config);
void configure(const cJSON *config);
bool enabled();
bool route_mcp(const char *url);
esp_transport_handle_t transport(bool secure);
const char *test(const cJSON *config, const char *base);
} // namespace proxy
