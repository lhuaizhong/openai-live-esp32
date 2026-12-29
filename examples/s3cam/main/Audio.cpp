#include "Board.hpp"
#include "AudioFormat.hpp"
#include "driver/i2s_std.h"
#include "driver/gpio.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include <atomic>

namespace board {
namespace {
constexpr size_t DESCRIPTORS = 6;
i2s_chan_handle_t tx = nullptr, rx = nullptr;
bool opened = false;
int16_t previous = 0;
MicFilter filter;
std::atomic<unsigned> volume{40};
uint32_t starvations = 0;
portMUX_TYPE counter_lock = portMUX_INITIALIZER_UNLOCKED;
bool IRAM_ATTR tx_empty(i2s_chan_handle_t, i2s_event_data_t *, void *) {
  portENTER_CRITICAL_ISR(&counter_lock);
  ++starvations;
  portEXIT_CRITICAL_ISR(&counter_lock);
  return false;
}

} // namespace

void audio_init() {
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
  i2s_event_callbacks_t callbacks{};
  callbacks.on_send_q_ovf = tx_empty;
  ESP_ERROR_CHECK(i2s_channel_register_event_callback(tx, &callbacks, nullptr));
}

esp_err_t audio_open(void *) {
  if (opened)
    return ESP_ERR_INVALID_STATE;
  previous = 0;
  filter = {};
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
  for (auto &word : words)
    word = filter.process(word);
  resample(words, pcm, previous);
#ifdef S3CAM_OFFLINE
  static unsigned frames;
  if (++frames % 50 == 0) {
    auto range = std::minmax_element(pcm, pcm + samples);
    ESP_LOGI("S3Mic", "range=%d..%d", *range.first, *range.second);
  }
#endif
  return ESP_OK;
}

esp_err_t audio_write(void *, const int16_t *pcm, size_t samples) {
  if (!pcm || !samples)
    return ESP_ERR_INVALID_ARG;
  int32_t words[PLAYBACK];
  const int64_t deadline = esp_timer_get_time() + 500000;
  while (samples) {
    const auto count = std::min(samples, PLAYBACK);
    const unsigned level = volume.load();
    for (size_t i = 0; i < count; ++i)
      words[i] = speaker(pcm[i], level);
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

uint32_t audio_starvations(void *) {
  portENTER_CRITICAL(&counter_lock);
  const uint32_t value = starvations;
  portEXIT_CRITICAL(&counter_lock);
  return value;
}
void audio_volume(unsigned percent) { volume = std::min(percent, 100u); }
} // namespace board
