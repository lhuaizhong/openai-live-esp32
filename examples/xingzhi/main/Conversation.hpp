#pragma once
#include <cstdint>

namespace board {
// The transport also sends packets during silence. Track speech,
// audible replies and transcript updates independently of packet counts.
class Conversation {
  bool tracking = false, stopping = false;
  uint32_t last = 0, revision = 0;

public:
  bool expired(bool active, uint32_t current, uint32_t now, unsigned seconds,
               bool audio_activity) {
    if (!active || !seconds) {
      tracking = stopping = false;
      return false;
    }
    if (!tracking || audio_activity || revision != current) {
      tracking = true;
      last = now;
      revision = current;
    }
    if (stopping || now - last < seconds * 1000u)
      return false;
    stopping = true;
    return true;
  }
};
} // namespace board
