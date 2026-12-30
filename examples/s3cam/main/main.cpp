#include "Board.hpp"
#include "BootButton.hpp"
#include "Console.hpp"
#include "driver/gpio.h"

namespace board {
void init_boot() {
  gpio_config_t boot{};
  boot.pin_bit_mask = 1ULL << GPIO_NUM_0;
  boot.mode = GPIO_MODE_INPUT;
  boot.pull_up_en = GPIO_PULLUP_ENABLE;
  ESP_ERROR_CHECK(gpio_config(&boot));
}

bool poll_boot(uint32_t now) {
  static BootButton button;
  static uint32_t started;
  static bool held, shown;
  bool down = !gpio_get_level(GPIO_NUM_0);
  if (down && !held) {
    started = now;
    shown = false;
  }
  held = down;
  if (down && !shown && now - started >= 2000) {
    console::show_access();
    shown = true;
  }
  return button.update(true, down, now) && !shown;
}
} // namespace board
