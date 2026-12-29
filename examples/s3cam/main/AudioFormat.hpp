#pragma once
#include "../../xingzhi/main/AudioFormat.hpp"

namespace board {
// Remove microphone startup bias before the gain and clipping in resample().
// The one-pole high-pass corner is about 80 Hz at 16 kHz.
class MicFilter {
  int64_t bias = 0;
  bool initialized = false;

public:
  int32_t process(int32_t word) {
    if (!initialized) {
      bias = word;
      initialized = true;
    }
    const int64_t delta = int64_t(word) - bias;
    bias += delta / 32;
    return int32_t(delta / 4);
  }
};
inline bool parse_volume(const char *text, unsigned &percent) {
  if (!text || !*text)
    return false;
  unsigned value = 0;
  for (; *text; ++text) {
    if (*text < '0' || *text > '9')
      return false;
    value = value * 10 + unsigned(*text - '0');
    if (value > 100)
      return false;
  }
  percent = value;
  return true;
}
} // namespace board
