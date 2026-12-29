#include "AudioFormat.hpp"
#include "Photo.hpp"
#include <cassert>
#include <climits>

int main() {
  using namespace board;
  static_assert(CAPTURE == 320 && PLAYBACK == 480);
  int32_t input[CAPTURE];
  std::fill_n(input, CAPTURE, INT32_MAX);
  int16_t output[PLAYBACK]{}, previous = 0;
  resample(input, output, previous);
  assert(output[0] == 0 && output[PLAYBACK - 1] == INT16_MAX);
  std::fill_n(input, CAPTURE, INT32_MIN);
  resample(input, output, previous);
  assert(output[0] == INT16_MAX && output[PLAYBACK - 1] == INT16_MIN);
  MicFilter mic;
  assert(mic.process(INT32_MIN) == 0);
  assert(mic.process(INT32_MAX) > 0);
  for (unsigned i = 0; i < 1000; ++i)
    mic.process(INT32_MAX);
  assert(microphone(mic.process(INT32_MAX)) == 0);
  assert(mic.process(INT32_MIN) < 0);
  mic = {};
  assert(mic.process(1000000000) == 0);
  assert(microphone(mic.process(1000000000 + 16384)) == 1);
  unsigned volume = 0;
  assert(!parse_volume("-1", volume) && !parse_volume("101", volume));
  assert(parse_volume("100", volume) && speaker(INT16_MIN, volume) == INT32_MIN);
  assert(speaker(INT16_MAX, 0) == 0);

  uint8_t image[] = {0xff, 0xd8, 1, 2, 0xff, 0xd9};
  assert(valid_jpeg(image, sizeof(image), sizeof(image)));
  assert(!valid_jpeg(nullptr, 6, 6));
  assert(!valid_jpeg(image, 1, 6));
  assert(!valid_jpeg(image, 5, 6));
  assert(!valid_jpeg(image, 6, 5));
  image[0] = 0;
  assert(!valid_jpeg(image, 6, 6));
}
