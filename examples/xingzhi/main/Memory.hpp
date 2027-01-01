#pragma once
#include "live_esp32.h"
#include <string>

namespace memory {
void init(live_esp32_config_t &config, unsigned bytes);
void poll();
struct Edit {
  const char *text = nullptr; // null reads, an empty string clears
  uint32_t version = 0;
  std::string content;
  unsigned capacity = 0;
};
enum class Result { Ok, Unavailable, Busy, Conflict, TooLong, Failed };
Result edit(Edit &request);
bool updating();
const char *status();
esp_err_t clear();
} // namespace memory
