#include "Board.hpp"
#include "Photo.hpp"
#include "esp_camera.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include <cstring>
#include <mutex>

namespace board {
namespace {
// esp_camera_fb_get can block longer than the SDK's three-second deadline.
// Only touch the caller's buffer while holding the lock. A timeout revokes it.
std::mutex lock;
SemaphoreHandle_t done;
bool running;
uint8_t *destination;
size_t limit, written;
esp_err_t result;

esp_err_t snapshot() {
  camera_config_t c{};
  c.pin_pwdn = c.pin_reset = -1;
  c.pin_xclk = 15;
  c.pin_sccb_sda = 4;
  c.pin_sccb_scl = 5;
  c.pin_d0 = 11;
  c.pin_d1 = 9;
  c.pin_d2 = 8;
  c.pin_d3 = 10;
  c.pin_d4 = 12;
  c.pin_d5 = 18;
  c.pin_d6 = 17;
  c.pin_d7 = 16;
  c.pin_vsync = 6;
  c.pin_href = 7;
  c.pin_pclk = 13;
  c.xclk_freq_hz = 20000000;
  c.ledc_timer = LEDC_TIMER_0;
  c.ledc_channel = LEDC_CHANNEL_0;
  c.pixel_format = PIXFORMAT_JPEG;
  c.frame_size = FRAMESIZE_QVGA;
  c.jpeg_quality = 18;
  c.fb_count = 1;
  c.fb_location = CAMERA_FB_IN_PSRAM;
  c.grab_mode = CAMERA_GRAB_WHEN_EMPTY;
  auto error = esp_camera_init(&c);
  if (error != ESP_OK)
    return error;

  // Skip startup exposure, then retry busy scenes at higher compression.
  error = ESP_ERR_TIMEOUT;
  constexpr int warmup = 8;
  for (int i = -warmup; i < 4; ++i) {
    {
      std::lock_guard<std::mutex> guard(lock);
      if (!destination)
        break;
    }
    auto *frame = esp_camera_fb_get();
    if (!frame)
      break;
    if (i >= 0) {
      std::lock_guard<std::mutex> guard(lock);
      if (destination && frame->format == PIXFORMAT_JPEG &&
          valid_jpeg(frame->buf, frame->len, limit)) {
        memcpy(destination, frame->buf, frame->len);
        written = frame->len;
        error = ESP_OK;
      } else {
        error = ESP_ERR_INVALID_SIZE;
      }
    }
    esp_camera_fb_return(frame);
    if (error == ESP_OK)
      break;
    if (i == 0 || i == 2) {
      auto *sensor = esp_camera_sensor_get();
      if (sensor)
        sensor->set_quality(sensor, i == 0 ? 30 : 42);
    }
  }
  const auto cleanup = esp_camera_deinit();
  return error == ESP_OK ? cleanup : error;
}

void worker(void *) {
  const auto error = snapshot();
  {
    std::lock_guard<std::mutex> guard(lock);
    result = error;
    running = false;
    if (destination)
      xSemaphoreGive(done);
  }
  vTaskDelete(nullptr);
}
} // namespace

esp_err_t capture_photo(void *, uint8_t *jpeg, size_t capacity, size_t *length) {
  if (!length || !jpeg || !capacity)
    return ESP_ERR_INVALID_ARG;
  *length = 0;
  std::unique_lock<std::mutex> guard(lock);
  if (running || destination)
    return ESP_ERR_INVALID_STATE;
  if (!done)
    done = xSemaphoreCreateBinary();
  if (!done)
    return ESP_ERR_NO_MEM;
  xSemaphoreTake(done, 0); // Drain a completion racing a previous timeout.
  destination = jpeg;
  limit = capacity;
  running = true;
  if (xTaskCreate(worker, "s3_camera", 6144, nullptr, 3, nullptr) != pdPASS) {
    running = false;
    destination = nullptr;
    return ESP_ERR_NO_MEM;
  }
  guard.unlock();
  bool completed = xSemaphoreTake(done, pdMS_TO_TICKS(2700)) == pdTRUE;
  guard.lock();
  destination = nullptr;
  if (!completed)
    return ESP_ERR_TIMEOUT;
  if (result == ESP_OK)
    *length = written;
  return result;
}
} // namespace board
