#pragma once
#include "Board.hpp"
#include "cJSON.h"

namespace console {
void configure(live_esp32_config_t &config, board::WifiIPv4 previous);
void start();
const cJSON *servers();
bool wake_enabled();
unsigned idle_seconds();
unsigned memory_bytes();
esp_err_t save_ip(board::WifiIPv4 addresses);
esp_err_t import_defaults();
void show_access();
bool access_visible();
const char *setting(const char *name);
} // namespace console
