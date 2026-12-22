// A message that scrolls across the screen forever.
//
// The computer draws the message, already turned the way the display is held, as one long image.
// It arrives cut into blocks of BLOCK pixels along the direction of travel, each compressed on
// its own. Only the blocks near the screen are kept unpacked, so long messages fit in memory.
//
// Message, little-endian:
//   rows u8 | backward u8 | count u16 | end of each block u32 (counted from the first) | blocks
// rows: 1 if it moves along the height of the screen, 0 if along the width.
// backward: 1 if its beginning is at the bottom or right.
// A block unpacks to big-endian RGB565, row by row.
#pragma once
#include <stdint.h>
#include <string.h>

namespace marquee {

constexpr int SCREEN_W = 172, SCREEN_H = 320, BLOCK = 64;
constexpr size_t MAX_BYTES = 3000000;

// Unpack zlib data that must fill out exactly. Defined by the program using this header.
bool unpack(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen);

// Which part of the message is on the screen. Counts on past the end, where it repeats.
struct View {
  int64_t start;
};

class Strip {
 public:
  static constexpr int SLOTS = 8;  // the screen shows parts of 6, plus one ahead and one behind
  static constexpr size_t SLOT_BYTES = BLOCK * SCREEN_H * 2;

  // memory: SLOTS * SLOT_BYTES bytes.
  void begin(uint8_t *memory) { slots = memory; }

  static bool valid(const uint8_t *data, size_t len) {
    if (len < 4 || len > MAX_BYTES || data[0] > 1 || data[1] > 1) return false;
    const uint32_t n = data[2] | data[3] << 8;
    if (!n || len < 4 + 4 * n) return false;
    uint32_t before = 0;
    for (uint32_t i = 0; i < n; i++) {
      const uint32_t end = word(data + 4 + 4 * i);
      if (end < before) return false;
      before = end;
    }
    return before == len - 4 - 4 * n;
  }

  // Show a valid message, which must stay in memory. Nothing may be rendering meanwhile.
  // It carries on from the same position, so that editing the text does not make it jump back.
  void open(const uint8_t *data) {
    message = data;
    rows = data[0];
    backward = data[1];
    count = data[2] | data[3] << 8;
    if (!speed) position = 0;
    position %= (int64_t)count * BLOCK << 16;
    for (int64_t &h : holds) h = NOTHING;
    load(view().start);
  }

  void setSpeed(int pixelsPerSecond) { speed = pixelsPerSecond; }

  View step(float dt) {
    position += (int64_t)(speed * dt * 65536);
    const View v = view();
    load(v.start);
    return v;
  }

  // Copy screen rows y0 to y1, taking every step-th pixel in both directions.
  void render(const View &v, int y0, int y1, int step, uint16_t *out) const {
    if (rows) {
      for (int y = y0; y < y1; y += step) {
        const int64_t at = v.start + y;
        const uint16_t *from = slot(at >> SHIFT) + (at & (BLOCK - 1)) * SCREEN_W;
        out = copy(out, from, SCREEN_W, step);
      }
    } else {
      for (int y = y0; y < y1; y += step)
        for (int x = 0; x < SCREEN_W;) {
          const int64_t at = v.start + x;
          const int in = at & (BLOCK - 1);
          const int n = BLOCK - in < SCREEN_W - x ? BLOCK - in : SCREEN_W - x;
          out = copy(out, slot(at >> SHIFT) + y * BLOCK + in, n, step);
          x += (n + step - 1) / step * step;
        }
    }
  }

 private:
  static constexpr int SHIFT = 6;
  static_assert(1 << SHIFT == BLOCK, "block size");
  static constexpr int64_t NOTHING = INT64_MIN;

  uint8_t *slots = nullptr;
  int64_t holds[SLOTS];  // which block, counting on past the end, is in each slot
  const uint8_t *message = nullptr;
  bool rows = false, backward = false;
  int count = 1;
  volatile int speed = 0;  // may be set from another task
  int64_t position = 0;    // in 1/65536 pixel; lasts for thousands of years

  static uint32_t word(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

  static uint16_t *copy(uint16_t *out, const uint16_t *from, int n, int step) {
    if (step == 1) {
      memcpy(out, from, n * 2);
      return out + n;
    }
    for (int i = 0; i < n; i += step) *out++ = from[i];
    return out;
  }

  int length() const { return rows ? SCREEN_H : SCREEN_W; }

  View view() const {
    const int64_t at = position >> 16;
    return {backward ? -at - length() : at};
  }

  uint16_t *slot(int64_t block) const { return (uint16_t *)(slots + (block & (SLOTS - 1)) * SLOT_BYTES); }

  // Unpack what is about to be seen, and the block after that. This leaves alone the blocks of
  // the previous view, which may still be on its way to the display.
  void load(int64_t start) {
    int64_t first = start >> SHIFT, last = (start + length() - 1) >> SHIFT;
    if (backward) first--;
    else last++;
    for (int64_t b = first; b <= last; b++) {
      int64_t &held = holds[b & (SLOTS - 1)];
      if (held == b) continue;
      const int i = (int)((b % count + count) % count);
      const uint8_t *ends = message + 4, *data = ends + 4 * count;
      const uint32_t from = i ? word(ends + 4 * (i - 1)) : 0, to = word(ends + 4 * i);
      const size_t bytes = BLOCK * (rows ? SCREEN_W : SCREEN_H) * 2;
      uint8_t *out = (uint8_t *)slot(b);
      if (!unpack(data + from, to - from, out, bytes)) memset(out, 0, bytes);
      held = b;
    }
  }
};

}  // namespace marquee
