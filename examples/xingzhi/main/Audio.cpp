#ifdef LIVE_S3CAM
#include "../../s3cam/main/AudioFormat.hpp"
#else
#include "AudioFormat.hpp"
#endif
#include "Board.hpp"
#include "VoiceTools.hpp"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_timer.h"
#include "esp_log.h"
#include "esp_wn_models.h"
#include "esp_vad.h"
#include "model_path.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>
#include "Alarm.hpp"

namespace board {
namespace {
constexpr size_t DESCRIPTORS = 6;
i2s_chan_handle_t tx = nullptr, rx = nullptr;
bool opened = false;
std::mutex speaker_lock;
bool alarm_only = false;
const esp_wn_iface_t *wake = nullptr;
model_iface_data_t *detector = nullptr;
char *model_name = nullptr;
bool listening = false;
vad_handle_t vad = nullptr;
std::atomic<bool> speech{false}, reply{false};
size_t chunk = 0;
constexpr size_t max_chunk = 1024;
int16_t previous = 0;
#ifdef LIVE_S3CAM
MicFilter filter;
std::atomic<unsigned> volume{80};
#else
std::atomic<unsigned> volume{20};
#endif
uint32_t starvations = 0;
portMUX_TYPE counter_lock = portMUX_INITIALIZER_UNLOCKED;
bool IRAM_ATTR tx_empty(i2s_chan_handle_t, i2s_event_data_t *, void *) {
  portENTER_CRITICAL_ISR(&counter_lock);
  ++starvations;
  portEXIT_CRITICAL_ISR(&counter_lock);
  return false;
}

} // namespace

bool take_audio_activity(bool muted, bool &speaking) {
  speaking = speech.exchange(false) && !muted;
  return reply.exchange(false) || speaking;
}

void audio_init() {
  vad = vad_create_with_param(VAD_MODE_3, 16000, 20, 200, 100);
  if (!vad)
    ESP_LOGW("Audio", "Speech detector unavailable, using transcripts");
  i2s_chan_config_t channel =
      I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  channel.dma_desc_num = DESCRIPTORS;
  channel.dma_frame_num = PLAYBACK;
  channel.auto_clear = true;
  ESP_ERROR_CHECK(i2s_new_channel(&channel, &tx, nullptr));
  channel.id = I2S_NUM_1;
  channel.dma_frame_num = CAPTURE;
  ESP_ERROR_CHECK(i2s_new_channel(&channel, nullptr, &rx));

  i2s_std_config_t format{};
  format.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(24000);
  format.slot_cfg = I2S_STD_PHILIP_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_32BIT,
                                                       I2S_SLOT_MODE_MONO);
#ifdef LIVE_S3CAM
  format.slot_cfg.slot_mask = I2S_STD_SLOT_BOTH;
  format.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  format.gpio_cfg.bclk = GPIO_NUM_40;
  format.gpio_cfg.ws = GPIO_NUM_41;
  format.gpio_cfg.dout = GPIO_NUM_39;
  format.gpio_cfg.din = I2S_GPIO_UNUSED;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &format));
  format.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
  format.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
  format.gpio_cfg.bclk = GPIO_NUM_2;
  format.gpio_cfg.ws = GPIO_NUM_1;
  format.gpio_cfg.dout = I2S_GPIO_UNUSED;
  format.gpio_cfg.din = GPIO_NUM_42;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &format));
  ESP_ERROR_CHECK(gpio_set_pull_mode(GPIO_NUM_42, GPIO_PULLDOWN_ONLY));
#else
  format.slot_cfg.slot_mask = I2S_STD_SLOT_LEFT;
  format.gpio_cfg.mclk = I2S_GPIO_UNUSED;
  format.gpio_cfg.bclk = GPIO_NUM_15;
  format.gpio_cfg.ws = GPIO_NUM_16;
  format.gpio_cfg.dout = GPIO_NUM_7;
  format.gpio_cfg.din = I2S_GPIO_UNUSED;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(tx, &format));
  format.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(16000);
  format.gpio_cfg.bclk = GPIO_NUM_5;
  format.gpio_cfg.ws = GPIO_NUM_4;
  format.gpio_cfg.dout = I2S_GPIO_UNUSED;
  format.gpio_cfg.din = GPIO_NUM_6;
  ESP_ERROR_CHECK(i2s_channel_init_std_mode(rx, &format));
#endif
  i2s_event_callbacks_t callbacks{};
  callbacks.on_send_q_ovf = tx_empty;
  ESP_ERROR_CHECK(i2s_channel_register_event_callback(tx, &callbacks, nullptr));
}

// Only app_main owns WakeNet. It releases RX before queuing any SDK job
// and waits for the SDK to become idle before calling wake_poll again.
void wake_init() {
  auto *models = esp_srmodel_init("model");
  auto *name = models && models->num > 0
                   ? esp_srmodel_filter(models, ESP_WN_PREFIX, "nihaoxiaozhi")
                   : nullptr;
  wake = name ? esp_wn_handle_from_name(name) : nullptr;
  detector = wake ? wake->create(name, DET_MODE_95) : nullptr;
  if (detector) {
    chunk = wake->get_samp_chunksize(detector);
    if (chunk && chunk <= max_chunk && wake->get_samp_rate(detector) == 16000 &&
        wake->get_channel_num(detector) == 1) {
      model_name = name;
      ESP_LOGI("WakeNet", "%s ready, %u samples", name, unsigned(chunk));
      return;
    }
    wake->destroy(detector);
    detector = nullptr;
  }
  ESP_LOGE("WakeNet", "Model unavailable, use BOOT. Check model partition");
}

bool wake_listening() { return listening; }

void wake_pause() {
  if (listening) {
    ESP_ERROR_CHECK_WITHOUT_ABORT(i2s_channel_disable(rx));
    listening = false;
    // ESP-SR 2.4.7 model_clean faults on this quantized WakeNet9 model.
    // Keep the flash mapping, but discard all acoustic history between calls.
    wake->destroy(detector);
    detector = nullptr;
  }
}

bool wake_poll() {
  if (!model_name)
    return false;
  if (!detector) {
    detector = wake->create(model_name, DET_MODE_95);
    if (!detector) {
      ESP_LOGE("WakeNet", "Cannot restart detector, use BOOT");
      model_name = nullptr;
      return false;
    }
  }
  if (!listening) {
    if (i2s_channel_enable(rx) != ESP_OK)
      return false;
#ifdef LIVE_S3CAM
    filter = {};
#endif
    listening = true;
    ESP_LOGI("WakeNet", "Listening locally");
  }
  static int32_t words[max_chunk];
  static int16_t pcm[max_chunk];
  size_t bytes = 0;
  const size_t wanted = chunk * sizeof(*words);
  if (i2s_channel_read(rx, words, wanted, &bytes, 100) != ESP_OK ||
      bytes != wanted) {
    wake_pause();
    return false;
  }
  for (size_t i = 0; i < chunk; ++i)
#ifdef LIVE_S3CAM
    pcm[i] = microphone(filter.process(words[i]));
#else
    pcm[i] = microphone(words[i]);
#endif
  return wake->detect(detector, pcm) > 0;
}

// WakeNet has released RX and the SDK audio tasks are stopped. Preload
// the whole cue and its silent tail before enabling the speaker.
esp_err_t play_cue(Cue cue) {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (opened || listening || alarm_only)
    return ESP_ERR_INVALID_STATE;
  static_assert(DESCRIPTORS == 6);
  const unsigned hz = cue == Cue::Listening ? 1500 : cue == Cue::Wake ? 1000 : 500;
  const unsigned level = volume.load();
  int32_t words[PLAYBACK];
  for (size_t frame = 0; frame < DESCRIPTORS; ++frame) {
    for (size_t i = 0; i < PLAYBACK; ++i) {
      const size_t n = frame * PLAYBACK + i;
      const size_t gain = cue_envelope(n, cue == Cue::Listening);
      const float phase = 6.2831853f * hz * n / 24000.0f;
      words[i] = speaker(int16_t(9000.0f * std::sin(phase) * gain / 240), level);
    }
    size_t loaded = 0;
    auto result = i2s_channel_preload_data(tx, words, sizeof(words), &loaded);
    if (result != ESP_OK || loaded != sizeof(words))
      return result == ESP_OK ? ESP_FAIL : result;
  }
  auto result = i2s_channel_enable(tx);
  if (result != ESP_OK)
    return result;
  vTaskDelay(pdMS_TO_TICKS(120));
  return i2s_channel_disable(tx);
}

esp_err_t audio_open(void *) {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (alarm_only) {
    i2s_channel_disable(tx);
    alarm_only = false;
  }
  if (opened)
    return ESP_ERR_INVALID_STATE;
  previous = 0;
#ifdef LIVE_S3CAM
  filter = {};
#endif
  // Replace all DMA buffers before enabling playback after a stop.
  static const int32_t silence[PLAYBACK]{};
  for (size_t i = 0; i < DESCRIPTORS; ++i) {
    size_t loaded = 0;
    auto result = i2s_channel_preload_data(tx, silence, sizeof(silence), &loaded);
    if (result != ESP_OK || loaded != sizeof(silence))
      return result == ESP_OK ? ESP_FAIL : result;
  }
  auto result = i2s_channel_enable(tx);
  if (result != ESP_OK)
    return result;
  result = i2s_channel_enable(rx);
  opened = result == ESP_OK;
  if (!opened)
    i2s_channel_disable(tx);
  return result;
}

void audio_close(void *) {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (!opened)
    return;
  opened = false;
  i2s_channel_disable(rx);
  i2s_channel_disable(tx);
}

esp_err_t audio_read(void *, int16_t *pcm, size_t samples) {
  if (!pcm || samples != PLAYBACK)
    return ESP_ERR_INVALID_ARG;
  int32_t words[CAPTURE];
  size_t read = 0;
  auto result = i2s_channel_read(rx, words, sizeof(words), &read, 250);
  if (result != ESP_OK || read != sizeof(words))
    return result == ESP_OK ? ESP_FAIL : result;
  if (alarms::ringing()) {
    std::fill_n(pcm, samples, 0);
    previous = 0;
    return ESP_OK;
  }
#ifdef LIVE_S3CAM
  for (auto &word : words)
    word = filter.process(word);
#endif
  resample(words, pcm, previous);
  // Use the native 20 ms frame before 24 kHz encoding. Some providers
  // deliver transcripts late or omit them entirely.
  if (vad) {
    int16_t frame[CAPTURE];
    for (size_t i = 0; i < CAPTURE; ++i)
      frame[i] = microphone(words[i]);
    if (vad_process_with_trigger(vad, frame) == VAD_SPEECH)
      speech = true;
  }
  return ESP_OK;
}

esp_err_t audio_write(void *, const int16_t *pcm, size_t samples) {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (alarms::ringing())
    return ESP_OK;
  if (!pcm || !samples)
    return ESP_ERR_INVALID_ARG;
  int32_t words[PLAYBACK];
  const int64_t deadline = esp_timer_get_time() + 500000;
  while (samples) {
    const auto count = std::min(samples, PLAYBACK);
    const unsigned level = volume.load();
    int peak = 0;
    for (size_t i = 0; i < count; ++i) {
      words[i] = speaker(pcm[i], level);
      peak = std::max(peak, std::abs(int(pcm[i])));
    }
    // Ignore silence and low-level codec noise in continuous RTP streams.
    if (peak > 256)
      reply = true;
    const int64_t left_ms = (deadline - esp_timer_get_time()) / 1000;
    if (left_ms <= 0)
      return ESP_ERR_TIMEOUT;
    size_t written = 0;
    const size_t bytes = count * sizeof(int32_t);
    const auto result = i2s_channel_write(tx, words, bytes, &written, left_ms);
    if (result != ESP_OK || written != bytes)
      return result == ESP_OK ? ESP_FAIL : result;
    pcm += count;
    samples -= count;
  }
  return ESP_OK;
}

// One 20 ms frame per poll. While idle, only the speaker is powered.
void alarm_frame(int64_t elapsed_us) {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (!opened && !alarm_only) {
    if (i2s_channel_enable(tx) != ESP_OK)
      return;
    alarm_only = true;
  }
  int32_t words[PLAYBACK]{};
  const unsigned phase = (elapsed_us / 20000) % 50;
  if (phase < 24 && phase % 8 < 5) {
    const unsigned hz = phase < 8 ? 880 : phase < 16 ? 1100 : 1320;
    const auto level = std::max(30u, volume.load());
    for (size_t i = 0; i < PLAYBACK; ++i) {
      const size_t n = (phase % 8) * PLAYBACK + i;
      const float sample = 10000.0f * std::sin(6.2831853f * hz * n / 24000.0f);
      words[i] = speaker(int16_t(sample * cue_envelope(n, false) / 240), level);
    }
  }
  size_t written = 0;
  i2s_channel_write(tx, words, sizeof(words), &written, 25);
}

void alarm_stop() {
  std::lock_guard<std::mutex> guard(speaker_lock);
  if (alarm_only) {
    i2s_channel_disable(tx);
    alarm_only = false;
  }
}

uint32_t audio_starvations(void *) {
  portENTER_CRITICAL(&counter_lock);
  const uint32_t value = starvations;
  portEXIT_CRITICAL(&counter_lock);
  return value;
}
unsigned change_volume(VolumeChange change) { return change.apply(volume); }
unsigned audio_volume() { return volume.load(); }
void audio_volume(unsigned percent) { volume = std::min(percent, 100u); }
} // namespace board
