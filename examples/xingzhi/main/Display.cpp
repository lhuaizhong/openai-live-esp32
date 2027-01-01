#include "Board.hpp"
#include "Alarm.hpp"
#include "Console.hpp"
#include "Memory.hpp"
#include "driver/i2c_master.h"
#include "driver/rmt_tx.h"
#include "esp_check.h"
#include "esp_lcd_io_i2c.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_ssd1306.h"
#include <cstdio>
#include <cstring>

namespace board {
namespace {
constexpr char TAG[] = "CubeOLED";
esp_lcd_panel_handle_t panel;
uint8_t pixels[128 * 8];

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

// Five columns per glyph, top pixel in bit zero.
constexpr uint8_t letters[][5] = {
    {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54},  {62, 65, 65, 65, 34},
    {127, 65, 65, 34, 28}, {127, 73, 73, 73, 65},  {127, 9, 9, 9, 1},
    {62, 65, 73, 73, 122}, {127, 8, 8, 8, 127},    {65, 65, 127, 65, 65},
    {32, 64, 64, 64, 63},  {127, 8, 20, 34, 65},   {127, 64, 64, 64, 64},
    {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},   {62, 65, 65, 65, 62},
    {127, 9, 9, 9, 6},     {62, 65, 81, 33, 94},   {127, 9, 25, 41, 70},
    {38, 73, 73, 73, 50},  {1, 1, 127, 1, 1},      {63, 64, 64, 64, 63},
    {31, 32, 64, 32, 31},  {127, 32, 24, 32, 127}, {99, 20, 8, 20, 99},
    {3, 4, 120, 4, 3},     {97, 81, 73, 69, 67},
};
constexpr uint8_t digits[][5] = {
    {62, 65, 65, 65, 62}, {0, 66, 127, 64, 0},   {98, 81, 73, 73, 70},
    {34, 65, 73, 73, 54}, {24, 20, 18, 127, 16}, {39, 69, 69, 69, 57},
    {62, 73, 73, 73, 50}, {1, 113, 9, 5, 3},     {54, 73, 73, 73, 54},
    {38, 73, 73, 73, 62},
};
void label(int x, int page, const char *text, int scale = 1) {
  for (; *text && x + 5 * scale <= 128; ++text, x += 6 * scale) {
    const uint8_t *glyph;
    if (*text >= 'A' && *text <= 'Z')
      glyph = letters[*text - 'A'];
    else if (*text == '.') {
      static const uint8_t dot[] = {0, 96, 96, 0, 0};
      glyph = dot;
    } else if (*text >= '0' && *text <= '9')
      glyph = digits[*text - '0'];
    else
      continue;
    for (int i = 0; i < 5 * scale; ++i) {
      uint8_t bits = glyph[i / scale];
      for (int j = 0; j < 7 * scale; ++j)
        if (bits & (1 << (j / scale)))
          pixels[(page + j / 8) * 128 + x + i] |= 1 << (j % 8);
    }
  }
}

esp_err_t setup() {
  i2c_master_bus_config_t bus_config{};
  bus_config.i2c_port = I2C_NUM_0;
  bus_config.sda_io_num = GPIO_NUM_41;
  bus_config.scl_io_num = GPIO_NUM_42;
  bus_config.clk_source = I2C_CLK_SRC_DEFAULT;
  bus_config.glitch_ignore_cnt = 7;
  bus_config.flags.enable_internal_pullup = true;
  i2c_master_bus_handle_t bus;
  ESP_RETURN_ON_ERROR(i2c_new_master_bus(&bus_config, &bus), TAG, "I2C");
  esp_lcd_panel_io_i2c_config_t io_config{};
  io_config.dev_addr = 0x3c;
  io_config.scl_speed_hz = 400000;
  io_config.control_phase_bytes = 1;
  io_config.dc_bit_offset = 6;
  io_config.lcd_cmd_bits = io_config.lcd_param_bits = 8;
  esp_lcd_panel_io_handle_t io;
  ESP_RETURN_ON_ERROR(esp_lcd_new_panel_io_i2c(bus, &io_config, &io), TAG,
                      "IO");
  esp_lcd_panel_dev_config_t device{};
  device.reset_gpio_num = -1;
  device.bits_per_pixel = 1;
  esp_lcd_panel_ssd1306_config_t oled{.height = 64};
  device.vendor_config = &oled;
  ESP_RETURN_ON_ERROR(esp_lcd_new_panel_ssd1306(io, &device, &panel), TAG,
                      "OLED");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_reset(panel), TAG, "reset");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_init(panel), TAG, "init");
  ESP_RETURN_ON_ERROR(esp_lcd_panel_mirror(panel, true, true), TAG, "mirror");
  return esp_lcd_panel_disp_on_off(panel, true);
}
} // namespace

void display_init() {
  if (setup_led() != ESP_OK)
    led = nullptr;
  if (setup() != ESP_OK) {
    ESP_LOGW(TAG, "Continuing without OLED");
    panel = nullptr;
  }
}

void display_update(const live_esp32_status_t &state, bool charging) {
  const bool online = wifi_ready();
  update_led(state, online);
  if (!panel)
    return;
  char http_error[12];
  const char *title = memory::updating() ? "SAVING"
                      : state.active ? (state.muted ? "MUTED" : "LIVE")
                      : state.busy
                          ? (state.network_required ? "CONNECT" : "BUSY")
                      : online ? "READY"
                               : "WIFI";
  if (online && !state.busy && state.session_failed) {
    title = "ERROR";
    if (state.signaling_http_status >= 300 &&
        state.signaling_http_status <= 599) {
      snprintf(http_error, sizeof(http_error), "HTTP %d",
               state.signaling_http_status);
      title = http_error;
    }
  }
  if (alarms::ringing())
    title = "ALARM";
  static uint8_t last[sizeof(pixels)];
  memset(pixels, 0, sizeof(pixels));
  if (console::access_visible()) {
    label(2, 0, "WIFI");
    label(2, 1, console::setting("ap"));
    label(2, 2, "PASSWORD");
    label(2, 3, console::setting("apKey"));
    label(2, 4, "ADMIN");
    label(2, 5, console::setting("admin"));
    label(2, 7, "192.168.4.1");
  } else {
    label(2, 0, online ? "WIFI ON" : "WIFI WAIT");
    if (charging)
      label(78, 0, "CHARGING");
    label(65 - 6 * strlen(title), 2, title, 2);
    label(2, 5, "VOL");
    const unsigned volume = audio_volume();
    for (unsigned i = 0; i < 100; ++i)
      pixels[5 * 128 + 25 + i] = i < volume ? 0x7f : 0x41;
    if (memory::updating() && !alarms::ringing())
      label(35, 7, "PLEASE WAIT");
    else if (alarms::ringing() || state.network_required || state.active)
      label(35, 7, "BOOT STOP");
    else if (online && !state.busy && wake_listening())
      label(2, 7, "NIHAO XIAOZHI OR BOOT");
    else if (online && !state.busy)
      label(35, 7, state.session_failed ? "BOOT RETRY" : "BOOT START");
  }
  if (memcmp(last, pixels, sizeof(pixels)) == 0)
    return;
  if (esp_lcd_panel_draw_bitmap(panel, 0, 0, 128, 64, pixels) == ESP_OK)
    memcpy(last, pixels, sizeof(pixels));
  else
    panel = nullptr;
}
} // namespace board
