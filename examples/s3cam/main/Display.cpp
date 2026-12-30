#include "Board.hpp"
#include "CaptionFont.hpp"
#include "driver/gpio.h"
#include "driver/rmt_tx.h"
#include "driver/spi_master.h"
#include "esp_check.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include <cstring>
#include <cstdio>
#ifndef S3CAM_OFFLINE
#include "Alarm.hpp"
#include "Console.hpp"
#endif

namespace board {
namespace {
constexpr char TAG[] = "S3CamLCD";
esp_lcd_panel_handle_t panel;
SemaphoreHandle_t transferred;
lv_obj_t *status, *caption, *action;
unsigned transfers, failures;
DMA_ATTR uint16_t pixels[240 * 12];

rmt_channel_handle_t led;
rmt_encoder_handle_t encoder;

esp_err_t setup_led() {
  rmt_tx_channel_config_t channel{};
  channel.gpio_num = GPIO_NUM_48;
  channel.clk_src = RMT_CLK_SRC_DEFAULT;
  channel.resolution_hz = 10000000;
  channel.mem_block_symbols = 48;
  channel.trans_queue_depth = 1;
  ESP_RETURN_ON_ERROR(rmt_new_tx_channel(&channel, &led), TAG, "RMT");
  rmt_bytes_encoder_config_t bits{};
  bits.bit0.level0 = bits.bit1.level0 = 1;
  bits.bit0.duration0 = bits.bit1.duration1 = 4;
  bits.bit0.duration1 = bits.bit1.duration0 = 8;
  bits.flags.msb_first = true;
  ESP_RETURN_ON_ERROR(rmt_new_bytes_encoder(&bits, &encoder), TAG, "WS2812");
  return rmt_enable(led);
}

// Called at most every 200 ms. Idle low between updates latches the pixel.
void update_led(const live_esp32_status_t &state, bool online) {
  static uint32_t last = UINT32_MAX;
  const uint32_t rgb = state.active ? (state.muted ? 0x080000 : 0x000008)
                       : state.busy ? 0x040004
                       : online     ? 0x000400
                                    : 0x040200;
  if (!led || rgb == last)
    return;
  static uint8_t grb[3];
  grb[0] = rgb >> 8;
  grb[1] = rgb >> 16;
  grb[2] = rgb;
  rmt_transmit_config_t config{};
  if (rmt_transmit(led, encoder, grb, sizeof(grb), &config) != ESP_OK ||
      rmt_tx_wait_all_done(led, 20) != ESP_OK)
    led = nullptr;
  last = rgb;
}

bool on_done(esp_lcd_panel_io_handle_t, esp_lcd_panel_io_event_data_t *, void *) {
  BaseType_t wake = pdFALSE;
  xSemaphoreGiveFromISR(transferred, &wake);
  return wake == pdTRUE;
}

void flush(lv_display_t *display, const lv_area_t *area, uint8_t *data) {
  lv_draw_rgb565_swap(data, lv_area_get_size(area));
  if (esp_lcd_panel_draw_bitmap(panel, area->x1, area->y1, area->x2 + 1,
                                area->y2 + 1, data) == ESP_OK) {
    xSemaphoreTake(transferred, portMAX_DELAY);
    ++transfers;
  } else {
    ++failures;
  }
  lv_display_flush_ready(display);
}

lv_obj_t *label(int y, uint32_t color) {
  auto *obj = lv_label_create(lv_screen_active());
  lv_obj_set_width(obj, 216);
  lv_obj_set_pos(obj, 12, y);
  lv_obj_set_style_text_color(obj, lv_color_hex(color), 0);
  lv_obj_set_style_text_font(obj, &live_caption_view::transcript_font<live_font_22>(), 0);
  lv_label_set_text(obj, "");
  return obj;
}

void update(lv_obj_t *obj, const char *text) {
  if (strcmp(lv_label_get_text(obj), text))
    lv_label_set_text(obj, text);
}
} // namespace

void display_init() {
  if (setup_led() != ESP_OK)
    led = nullptr;
  transferred = xSemaphoreCreateBinary();
  ESP_ERROR_CHECK(transferred ? ESP_OK : ESP_ERR_NO_MEM);
  spi_bus_config_t bus{};
  bus.sclk_io_num = 19;
  bus.mosi_io_num = 20;
  bus.miso_io_num = bus.quadwp_io_num = bus.quadhd_io_num = -1;
  bus.max_transfer_sz = sizeof(pixels);
  ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO));
  esp_lcd_panel_io_spi_config_t spi{};
  spi.dc_gpio_num = 47;
  spi.cs_gpio_num = 45;
  spi.pclk_hz = 26000000;
  spi.lcd_cmd_bits = spi.lcd_param_bits = 8;
  spi.trans_queue_depth = 1;
  spi.on_color_trans_done = on_done;
  esp_lcd_panel_io_handle_t io;
  ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(SPI2_HOST, &spi, &io));
  esp_lcd_panel_dev_config_t dev{};
  dev.reset_gpio_num = 21;
  dev.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB;
  dev.bits_per_pixel = 16;
  ESP_ERROR_CHECK(esp_lcd_new_panel_st7789(io, &dev, &panel));
  ESP_ERROR_CHECK(esp_lcd_panel_reset(panel));
  ESP_ERROR_CHECK(esp_lcd_panel_init(panel));
  ESP_ERROR_CHECK(esp_lcd_panel_invert_color(panel, true));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(panel, true));
  ESP_ERROR_CHECK(gpio_set_direction(GPIO_NUM_38, GPIO_MODE_OUTPUT));
  ESP_ERROR_CHECK(gpio_set_level(GPIO_NUM_38, 1));

  lv_init();
  lv_tick_set_cb([]() { return uint32_t(esp_timer_get_time() / 1000); });
  auto *display = lv_display_create(240, 320);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels),
                         LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x091823), 0);
  status = label(14, 0x5be1c6);
  caption = label(60, 0xf3f6fa);
  lv_obj_set_height(caption, 202);
  lv_label_set_long_mode(caption, LV_LABEL_LONG_MODE_SCROLL);
  action = label(276, 0xb0c6e5);
}

#ifdef S3CAM_OFFLINE
void display_preview(uint16_t *image) {
  static lv_obj_t *preview = lv_canvas_create(lv_screen_active());
  lv_canvas_set_buffer(preview, image, 160, 120, LV_COLOR_FORMAT_RGB565);
  lv_obj_set_pos(preview, 40, 136);
  lv_obj_invalidate(preview);
}
void display_test(const char *audio, const char *camera) {
  static bool initialized;
  if (!initialized) {
    initialized = true;
    const uint32_t colors[] = {0xff0000, 0x00ff00, 0x0000ff, 0xffffff};
    for (int i = 0; i < 4; ++i) {
      auto *bar = lv_obj_create(lv_screen_active());
      lv_obj_remove_style_all(bar);
      lv_obj_set_pos(bar, 12 + 54 * i, 100);
      lv_obj_set_size(bar, 54, 20);
      lv_obj_set_style_bg_color(bar, lv_color_hex(colors[i]), 0);
      lv_obj_set_style_bg_opa(bar, LV_OPA_COVER, 0);
    }
    lv_obj_set_height(caption, 36);
    update(action, "BOOT   测试");
  }
  update(status, audio);
  update(caption, camera);
  lv_refr_now(nullptr);
  ESP_LOGI(TAG, "LCD transfers=%u errors=%u", transfers, failures);
}
#endif

void display_poll(const live_esp32_status_t &state) {
  static uint32_t last = uint32_t(-200);
  const auto now = lv_tick_get();
  if (now - last >= 200) {
    last = now;
#ifdef S3CAM_OFFLINE
    update_led(state, true);
#else
    bool online = wifi_ready();
    update_led(state, online);
    const bool alarm = alarms::ringing();
    const bool access = console::access_visible() && !alarm;
    char heading[64];
    const char *mode = alarm ? "闹钟" : access ? "设备管理"
                       : state.photo_busy ? "拍照中" : !online ? "等待联网"
                       : state.muted ? "已静音" : state.active ? "对话中"
                       : state.busy ? "连接中" : "就绪";
    snprintf(heading, sizeof(heading), "%s  %u%%", mode, audio_volume());
    update(status, heading);
    update(action, alarm ? "BOOT 停止响铃" : access ? "s3cam.local"
                   : state.active || state.busy ? "BOOT 结束"
                   : "长按 BOOT 管理");
    static live_transcript_t transcript;
    live_esp32_transcripts(&transcript);
    const char *text = state.status;
    char details[160];
    if (alarm)
      text = "闹钟时间到了";
    else if (access) {
      snprintf(details, sizeof(details), "%s\n密码 %s\nADMIN %s\n192.168.4.1",
               console::setting("ap"), console::setting("apKey"),
               console::setting("admin"));
      text = details;
    } else if (state.active) {
      for (unsigned i = transcript.count; i > 0; --i) {
        auto &block = transcript.blocks[i - 1];
        if (block.speaker == transcript.last_speaker) {
          text = block.text;
          break;
        }
      }
    }
    if (!alarm && !access && !state.busy && !state.active && wake_listening())
      text = "说“你好小智”\n或短按 BOOT";
    update(caption, text);
#endif
  }
  lv_timer_handler();
}
} // namespace board
