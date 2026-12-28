#pragma once
#include "StandaloneWifi.hpp"
#include "live_esp32.h"

namespace board {
void audio_init();
void alarm_frame(int64_t elapsed_us);
void alarm_stop();
void wake_init();
void wake_pause();
bool wake_poll();
bool wake_listening();
bool take_audio_activity(bool muted, bool &speaking);
enum class Cue { Wake, Listening, Standby };
esp_err_t play_cue(Cue cue);
esp_err_t audio_open(void *);
void audio_close(void *);
esp_err_t audio_read(void *, int16_t *, size_t);
esp_err_t audio_write(void *, const int16_t *, size_t);
uint32_t audio_starvations(void *);
void audio_volume(unsigned percent);
struct VolumeChange;
unsigned change_volume(VolumeChange change);
unsigned audio_volume();
void display_init();
void display_update(const live_esp32_status_t &state, bool charging);
} // namespace board
