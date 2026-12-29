#pragma once
#include <cstddef>
#include <cstdint>

namespace board {
inline bool valid_jpeg(const uint8_t *data, size_t size, size_t capacity) {
  return data && size >= 4 && size <= capacity && data[0] == 0xff &&
         data[1] == 0xd8 && data[size - 2] == 0xff && data[size - 1] == 0xd9;
}
} // namespace board
