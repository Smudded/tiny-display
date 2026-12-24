// Simple packing for data with long stretches of the same byte, a piece at a time and without needing
// memory. Plain C++, so it also runs on a computer.
//
// A byte n below 128 is followed by n + 1 bytes as they are, any other by one that repeats n - 125 times.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace pack {

class Packer {
 public:
  void begin(const void *what, size_t bytes) {
    from = static_cast<const uint8_t *>(what);
    size = bytes;
    at = held = given = 0;
  }
  // Returns how much of room it filled, which is all of it until the end.
  size_t next(uint8_t *out, size_t room) {
    size_t n = 0;
    while (n < room) {
      if (given == held && !refill()) break;
      size_t some = held - given;
      if (some > room - n) some = room - n;
      memcpy(out + n, hold + given, some);
      n += some, given += some;
    }
    return n;
  }

 private:
  size_t run(size_t i) const {  // how often the byte there repeats, up to 130 times
    size_t n = 1;
    while (n < 130 && i + n < size && from[i + n] == from[i]) n++;
    return n;
  }
  bool refill() {
    if (at == size) return false;
    given = 0;
    const size_t same = run(at);
    if (same >= 3) {
      hold[0] = (uint8_t)(same + 125), hold[1] = from[at];
      at += same;
      held = 2;
      return true;
    }
    size_t n = 0;
    while (n < 128 && at + n < size && run(at + n) < 3) n++;
    hold[0] = (uint8_t)(n - 1);
    memcpy(hold + 1, from + at, n);
    at += n;
    held = n + 1;
    return true;
  }
  const uint8_t *from = nullptr;
  size_t size = 0, at = 0, held = 0, given = 0;
  uint8_t hold[129];
};

class Unpacker {
 public:
  void begin(void *where, size_t bytes) {
    to = static_cast<uint8_t *>(where);
    size = bytes;
    at = left = 0;
    repeat = false;
  }
  bool take(const uint8_t *in, size_t bytes) {  // returns false if this cannot be right
    for (size_t i = 0; i < bytes;) {
      if (!left) {
        repeat = in[i] >= 128;
        left = repeat ? in[i] - 125 : in[i] + 1;
        i++;
        if (at + left > size) return false;
      } else if (repeat) {
        memset(to + at, in[i++], left);
        at += left, left = 0;
      } else {
        size_t some = bytes - i < left ? bytes - i : left;
        memcpy(to + at, in + i, some);
        at += some, i += some, left -= some;
      }
    }
    return true;
  }
  bool done() const { return at == size && !left; }

 private:
  uint8_t *to = nullptr;
  size_t size = 0, at = 0, left = 0;
  bool repeat = false;
};

}  // namespace pack
