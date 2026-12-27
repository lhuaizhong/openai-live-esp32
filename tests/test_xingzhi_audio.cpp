#include "AudioFormat.hpp"
#include "Conversation.hpp"
#include <cassert>
#include <climits>

int main() {
  using namespace board;
  Conversation timer;
  // No timer while connecting. Even a completely silent first turn expires.
  assert(!timer.expired(false, 0, 0, 30, false));
  assert(!timer.expired(true, 0, 40000, 30, false));
  assert(!timer.expired(true, 0, 69999, 30, false));
  assert(timer.expired(true, 0, 70000, 30, false));
  assert(!timer.expired(true, 0, 70100, 30, false));
  assert(!timer.expired(false, 0, 70200, 30, false));
  // New session, transcript and audio at the deadline each reset the timer.
  assert(!timer.expired(true, 0, 80000, 5, false));
  assert(!timer.expired(true, 1, 85000, 5, false));
  assert(!timer.expired(true, 1, 90000, 5, true));
  assert(!timer.expired(true, 1, 94999, 5, false));
  assert(timer.expired(true, 1, 95000, 5, false));
  assert(!timer.expired(true, 1, 96000, 0, false));
  assert(!timer.expired(true, 1, 200000, 0, false));
  assert(!timer.expired(true, 1, UINT32_MAX - 99, 5, false));
  assert(!timer.expired(true, 1, 4899, 5, false));
  assert(timer.expired(true, 1, 4900, 5, false));

  static_assert(CAPTURE * 3 == PLAYBACK * 2);
  assert(microphone(INT32_MIN) == INT16_MIN);
  assert(microphone(INT32_MAX) == INT16_MAX);
  assert(microphone(-4096) == -1);
  assert(speaker(INT16_MIN, 100) == INT32_MIN);
  assert(speaker(INT16_MAX, 110) == 0x7fff0000);
  assert(speaker(-100, 20) == -4 * 65536);
  assert(speaker(100, 0) == 0);

  int32_t words[CAPTURE];
  int16_t pcm[PLAYBACK], previous = 0;
  for (int frame = 0; frame < 2; ++frame) {
    for (size_t i = 0; i < CAPTURE; ++i)
      words[i] = int32_t(frame * CAPTURE + i + 1) * 3 * 4096;
    resample(words, pcm, previous);
    for (size_t i = 0; i < PLAYBACK; ++i)
      assert(pcm[i] == int16_t(2 * (frame * PLAYBACK + i)));
  }
}
