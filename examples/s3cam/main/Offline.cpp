// Local hardware check. No NVS access, network initialization or credentials.
#include "Board.hpp"
#include "BootButton.hpp"
#include "driver/gpio.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "jpeg_decoder.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <unistd.h>

namespace {
constexpr char TAG[] = "S3Test";
constexpr size_t JPEG_LIMIT = 10 * 1024;
constexpr unsigned WIDTH = 160, HEIGHT = 120;
uint8_t *jpeg;
uint16_t *image;
bool testing;
char summary[80] = "离线硬件测试";

void photo() {
  size_t size = 0;
  auto result = board::capture_photo(nullptr, jpeg, JPEG_LIMIT, &size);
  esp_jpeg_image_output_t info{};
  if (result == ESP_OK) {
    esp_jpeg_image_cfg_t cfg{};
    cfg.indata = jpeg;
    cfg.indata_size = size;
    cfg.outbuf = reinterpret_cast<uint8_t *>(image);
    cfg.outbuf_size = WIDTH * HEIGHT * 2;
    cfg.out_format = JPEG_IMAGE_FORMAT_RGB565;
    cfg.out_scale = JPEG_IMAGE_SCALE_1_2;
    result = esp_jpeg_decode(&cfg, &info);
    if (result == ESP_OK && (info.width != WIDTH || info.height != HEIGHT))
      result = ESP_ERR_INVALID_SIZE;
  }
  if (result == ESP_OK) {
    auto range = std::minmax_element(image, image + WIDTH * HEIGHT);
    ESP_LOGI(TAG, "RGB565 range=%04x..%04x", *range.first, *range.second);
    board::display_preview(image);
  }
  ESP_LOGI(TAG, "photo=%s bytes=%u preview=%ux%u", esp_err_to_name(result),
           unsigned(size), info.width, info.height);
  board::display_test(summary, result == ESP_OK ? "相机正常" : "相机失败");
}

void run_test() {
  if (testing)
    return;
  auto result = live_esp32_audio_test();
  testing = result == ESP_OK;
  ESP_LOGI(TAG, "audio start=%s", esp_err_to_name(result));
  board::display_test("音频测试中", "请听提示音");
}
} // namespace

extern "C" void app_main() {
  gpio_config_t boot{};
  boot.pin_bit_mask = 1ULL << GPIO_NUM_0;
  boot.mode = GPIO_MODE_INPUT;
  boot.pull_up_en = GPIO_PULLUP_ENABLE;
  ESP_ERROR_CHECK(gpio_config(&boot));
  board::audio_init();
  board::audio_volume(35);
  board::display_init();
  jpeg = static_cast<uint8_t *>(heap_caps_malloc(JPEG_LIMIT, MALLOC_CAP_SPIRAM));
  image = static_cast<uint16_t *>(heap_caps_malloc(WIDTH * HEIGHT * 2, MALLOC_CAP_SPIRAM));
  ESP_ERROR_CHECK(jpeg && image ? ESP_OK : ESP_ERR_NO_MEM);
  static live_esp32_config_t cfg{};
  cfg.exchange_sdp = [](void *, bool, const char *, char *, size_t, size_t *,
                        int *) -> esp_err_t { return ESP_ERR_NOT_SUPPORTED; };
  cfg.audio_open = board::audio_open;
  cfg.audio_close = board::audio_close;
  cfg.read = board::audio_read;
  cfg.write = board::audio_write;
  cfg.output_starvations = board::audio_starvations;
  ESP_ERROR_CHECK(live_esp32_init(&cfg));
  board::display_test(summary, "等待测试");
  ESP_LOGI(TAG, "Offline ready. BOOT or test: audio + camera");
  board::BootButton button;
  char line[48]{};
  size_t used = 0;
  for (;;) {
    live_esp32_status_t state{};
    live_esp32_status(&state);
    if (testing && !state.busy) {
      testing = false;
      float quiet = 0, tone = 0;
      if (sscanf(state.status, "Opus/I2S complete: 500Hz mic RMS quiet=%f tone=%f",
                 &quiet, &tone) == 2)
        snprintf(summary, sizeof(summary), "音频 %.0f / %.0f", quiet, tone);
      else
        snprintf(summary, sizeof(summary), "音频失败");
      ESP_LOGI(TAG, "audio=%s samples=%lu", state.status,
               (unsigned long)state.played_samples);
      board::display_test(summary, "拍照中");
      photo();
    }
    if (button.update(!testing, gpio_get_level(GPIO_NUM_0) == 0,
                      uint32_t(esp_timer_get_time() / 1000)))
      run_test();
    char input[48];
    int n = read(STDIN_FILENO, input, sizeof(input));
    for (int i = 0; i < n; ++i) {
      if (input[i] == '\r' || input[i] == '\n') {
        line[used] = 0;
        if (!strcmp(line, "test"))
          run_test();
        if (!testing && !strcmp(line, "photo"))
          photo();
        if (!strcmp(line, "status"))
          ESP_LOGI(TAG, "busy=%d audio=%s heap=%lu", testing, state.status,
                   (unsigned long)esp_get_free_heap_size());
        used = 0;
      } else if (used + 1 < sizeof(line)) {
        line[used++] = input[i];
      }
    }
    board::display_poll(state);
    vTaskDelay(pdMS_TO_TICKS(15));
  }
}
