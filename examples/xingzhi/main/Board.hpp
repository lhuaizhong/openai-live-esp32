#pragma once
#include "StandaloneWifi.hpp"
#include "live_esp32.h"

namespace board {
void audio_init();
esp_err_t audio_open(void *);
void audio_close(void *);
esp_err_t audio_read(void *, int16_t *, size_t);
esp_err_t audio_write(void *, const int16_t *, size_t);
uint32_t audio_starvations(void *);
void audio_volume(unsigned percent);
unsigned audio_volume();
void display_init();
void display_update(const live_esp32_status_t &state, bool charging);
} // namespace board
