#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace board {
constexpr size_t CAPTURE = 320, PLAYBACK = 480;

// Each playback frame is 20 ms. Leave the last frame silent before RX starts.
inline size_t cue_envelope(size_t sample, bool double_tone) {
  constexpr size_t ramp = 240; // 10 ms
  const size_t duration = double_tone ? 2 * PLAYBACK : 5 * PLAYBACK;
  if (double_tone && sample >= 3 * PLAYBACK)
    sample -= 3 * PLAYBACK;
  return sample < duration ? std::min({sample, duration - sample, ramp}) : 0;
}

// Convert left-aligned I2S words with four gain bits and saturate before
// interpolation. Carry the last sample across 20 ms boundaries.
inline int16_t microphone(int32_t word) {
  return std::clamp<int32_t>(word >> 12, -32768, 32767);
}
inline void resample(const int32_t *input, int16_t *output, int16_t &previous) {
  for (size_t i = 0; i < CAPTURE; i += 2) {
    const int a = microphone(input[i]), b = microphone(input[i + 1]);
    *output++ = previous;
    *output++ = (previous + 2 * a) / 3;
    *output++ = (2 * a + b) / 3;
    previous = b;
  }
}
inline int32_t speaker(int16_t sample, unsigned volume) {
  const int gain = std::min(volume, 100u);
  return int64_t(sample) * 65536 * gain * gain / 10000;
}
} // namespace board
