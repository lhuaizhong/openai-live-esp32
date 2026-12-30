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
esp_err_t capture_photo(void *, uint8_t *, size_t, size_t *);
void display_init();
void init_boot();
bool poll_boot(uint32_t now);
#ifdef S3CAM_OFFLINE
void display_test(const char *audio, const char *camera);
void display_preview(uint16_t *image);
#endif
void display_poll(const live_esp32_status_t &state);
} // namespace board
