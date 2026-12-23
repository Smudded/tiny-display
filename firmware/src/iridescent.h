// An iridescent film, like that of a soap bubble or a beetle's back. Plain C++, so it also runs on a
// computer.
//
// The colour depends on how thick the film is, going round and round through a palette, and on the
// angle it is seen at. The film sinks to wherever down is, is folded by slow currents, and catches the
// light on its folds. Tilting the display changes the angle, the light and which way is down; shaking
// it stirs the currents.
//
// step() works out the colours of a coarse grid of points, and render() only blends them into pixels:
// it has about 50 processor cycles for each.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "quick.h"

namespace iridescent {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int CELL = 4;  // pixels between two points of the grid
constexpr int NX = (SCREEN_W + CELL - 1) / CELL + 1, NY = SCREEN_H / CELL + 1;
constexpr int STOPS = 6;       // colours in a palette
constexpr int HUES = 512;      // steps around the palette
constexpr int MAX_DETAIL = 5, MAX_FLOW = 10;

constexpr float STIFFNESS = 60, DAMPING = 9;  // of how the film follows the tilt: it overshoots a little
constexpr float CALM = 0.8f;                  // part of the stirring lost per second
constexpr float FADE = 5;                     // how fast one palette turns into another, per second

// All that changes from frame to frame.
struct View {
  uint32_t color[NX * NY];  // red << 16 | green << 8 | blue, leaving room for the dither
};

class Film {
 public:
  void begin() { quick::prepare(); }

  // colors: red, green and blue of each stop. detail: 1 to MAX_DETAIL. flow: 0 to MAX_FLOW.
  void set(const uint8_t *colors, int newDetail, int newFlow) {
    for (int i = 0; i < STOPS * 3; i++) wanted[i] = square(colors[i] / 255.0f);
    detail = newDetail < 1 ? 1 : newDetail > MAX_DETAIL ? MAX_DETAIL : newDetail;
    flow = newFlow < 0 ? 0 : newFlow > MAX_FLOW ? MAX_FLOW : newFlow;
  }

  // gx, gy, gz: the pull in g, in screen directions: x right, y down, z at the viewer or away.
  void step(float dt, float gx, float gy, float gz, View &out) {
    fade(dt);
    const float pull[3] = {gx, gy, gz};
    for (int k = 0; k < 3; k++) {
      const float p = quick::least(quick::most(pull[k], -2), 2);
      speed[k] += ((p - tilt[k]) * STIFFNESS - speed[k] * DAMPING) * dt;
      tilt[k] += speed[k] * dt;
    }
    // At rest the pull is 1 g whichever way the display is held.
    const float shake = fabsf(quick::root(gx * gx + gy * gy + gz * gz) - 1);
    stir = quick::least(stir + quick::most(shake - 0.12f, 0) * 6 * dt, 1.5f);
    stir -= stir * CALM * dt;

    static constexpr float RATES[CLOCKS] = {0.31f, 0.23f, 0.41f, 0.17f, 0.37f};
    const float pace = flow * 0.3f * (1 + stir * 3) + stir;
    for (int i = 0; i < CLOCKS; i++) {
      clock[i] += RATES[i] * pace * dt;
      if (clock[i] > TURN) clock[i] -= TURN;
    }
    drift += 0.022f * pace * dt;
    if (drift > 1) drift -= 1;
    draw(out);
  }

  // Draw screen rows y0 to y1 as big-endian RGB565, taking every step-th pixel in both directions.
  void render(const View &v, int y0, int y1, int step, uint16_t *out) const {
    // Added before rounding down to the screen's few shades, so that these do not show as bands.
    static constexpr uint8_t DITHER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    static_assert(CELL == 4 && SCREEN_W % CELL == 0, "the steps below");
    uint32_t redBlue[NX], green[NX];  // red and blue at once, in halves of a word
    for (int y = y0; y < y1; y += step) {
      const uint32_t *above = v.color + y / CELL * NX, *below = above + NX;
      const uint32_t t = y % CELL, s = CELL - t;
      for (int x = 0; x < NX; x++) {
        const uint32_t a = above[x], b = below[x];
        redBlue[x] = (a & 0xFF00FF) * s + (b & 0xFF00FF) * t;
        green[x] = (a >> 8 & 0xFF) * s + (b >> 8 & 0xFF) * t;
      }
      const uint8_t *const dither = DITHER[y / step & 3];
      const uint32_t d0 = dither[0], d1 = dither[1], d2 = dither[2], d3 = dither[3];
      if (step != 1) {
        for (int x = 0; x < SCREEN_W; x += step) {
          const int i = x / CELL, u = x % CELL;
          const uint32_t d = dither[x / step & 3];
          *out++ = pixel(redBlue[i] * (CELL - u) + redBlue[i + 1] * u, green[i] * (CELL - u) + green[i + 1] * u, d);
        }
        continue;
      }
      uint32_t rb = redBlue[0] * CELL, g = green[0] * CELL;
      for (int i = 0; i < NX - 1; i++, out += CELL) {
        // A difference may be negative, but what it is added to comes out right all the same.
        const uint32_t drb = redBlue[i + 1] - redBlue[i], dg = green[i + 1] - green[i];
        out[0] = pixel(rb, g, d0);
        rb += drb, g += dg;
        out[1] = pixel(rb, g, d1);
        rb += drb, g += dg;
        out[2] = pixel(rb, g, d2);
        rb += drb, g += dg;
        out[3] = pixel(rb, g, d3);
        rb += drb, g += dg;
      }
    }
  }

 private:
  static constexpr float TURN = 6.2831853f;
  static constexpr int CLOCKS = 5;

  int detail = 3, flow = 4;
  float tilt[3] = {0, 1, 0}, speed[3] = {};
  float stir = 0, drift = 0;
  float clock[CLOCKS] = {0.5f, 2, 4, 1, 3};
  float wanted[STOPS * 3] = {}, stops[STOPS * 3] = {};  // as amounts of light, which mix as light does
  bool faded = false;
  uint32_t color[HUES] = {};  // as in View

  static float square(float v) { return v * v; }

  // The colours are 16 times what they are in View. d: 0 to 15.
  static inline uint16_t pixel(uint32_t rb, uint32_t g, uint32_t d) {
    rb += d * 0x80008;
    g += d * 4;
    const uint32_t p = (rb >> 12 & 0xF800) | (g >> 1 & 0x07E0) | (rb >> 7 & 0x1F);
    return p << 8 | p >> 8;
  }

  // light: 0 = black, 128 = the palette's colour, 256 = white.
  static inline uint32_t shade(uint32_t c, int light) {
    const uint32_t white = light > 128 ? (light - 128) * 2 : 0, keep = light > 128 ? 256 - white : light * 2;
    const uint32_t rb = (c & 0xFF00FF) * keep + 0xF700F7 * white, g = (c >> 8 & 0xFF) * keep + 0xFB * white;
    return (rb >> 8 & 0xFF00FF) | (g & 0xFF00);
  }

  // Let the palette become the one that is wanted.
  void fade(float dt) {
    bool same = true;
    for (int i = 0; i < STOPS * 3; i++) {
      const float left = wanted[i] - stops[i];
      if (fabsf(left) < 0.002f && stops[i] == wanted[i]) continue;
      same = false;
      stops[i] = fabsf(left) < 0.002f ? wanted[i] : stops[i] + left * FADE * dt;
    }
    if (same && faded) return;
    faded = true;
    for (int i = 0; i < HUES; i++) {
      const float at = i * ((float)STOPS / HUES);
      const int a = (int)at, b = (a + 1) % STOPS;
      float t = at - a;
      t = t * t * (3 - 2 * t);
      int c[3];
      for (int k = 0; k < 3; k++)
        c[k] = (int)(quick::root(stops[a * 3 + k] * (1 - t) + stops[b * 3 + k] * t) * (k == 1 ? 251 : 247) + 0.5f);
      color[i] = c[0] << 16 | c[1] << 8 | c[2];
    }
  }

  void draw(View &out) {
    using quick::cosine;
    using quick::sine;
    // Lengths here are in screen widths, from the middle.
    constexpr float UNIT = (float)CELL / SCREEN_W;
    const float zoom = 0.65f + 0.23f * detail, folds = 1.5f + 0.35f * detail;
    const float warp = 0.55f + 0.35f * stir;
    const auto fold = [&](int j, float *height) {
      const float y = (j * UNIT - 0.93f) * zoom - tilt[1] * 0.25f;
      const float alongY = warp * sine(2.3f * y + clock[0]);
      for (int i = 0; i < NX; i++) {
        // Bend the plane twice, each time by where the last bend left it. That is what makes swirls.
        const float x = (i * UNIT - 0.5f) * zoom - tilt[0] * 0.25f;
        const float ax = x + alongY + 0.2f * sine(4.1f * y - 1.7f * x + clock[1]);
        const float ay = y + warp * sine(1.9f * x - clock[2]) + 0.2f * cosine(3.7f * x + 1.3f * y - clock[3]);
        const float bx = ax + 0.35f * sine(2.9f * ay + clock[4]);
        const float by = ay + 0.35f * cosine(2.6f * ax - clock[0]);
        height[i] = 0.5f * sine(folds * bx + 0.8f * by + clock[1]) +
                    0.35f * sine(folds * 1.3f * by - 0.9f * bx + clock[2]) +
                    0.15f * sine(folds * 2.1f * (bx + by) - clock[4]);
      }
    };

    const float lx = -0.35f - tilt[0] * 0.9f, ly = -0.45f - (tilt[1] - 0.7f) * 0.9f;  // where the light is
    const float slant = 0.35f * tilt[0] + 0.35f * tilt[1] + 0.25f * tilt[2];
    constexpr float SLOPE = SCREEN_W / (float)CELL * 0.1f;  // per difference between two points, two apart
    float rows[3][NX];  // of heights: the one before, this one and the next
    fold(-1, rows[0]);
    fold(0, rows[1]);
    for (int j = 0, n = 0; j < NY; j++) {
      const float *const above = rows[j % 3], *const here = rows[(j + 1) % 3];
      float *const below = rows[(j + 2) % 3];
      fold(j + 1, below);
      for (int i = 0; i < NX; i++, n++) {
        const float sx = i == 0        ? (here[1] - here[0]) * 2 * SLOPE
                         : i == NX - 1 ? (here[i] - here[i - 1]) * 2 * SLOPE
                                       : (here[i + 1] - here[i - 1]) * SLOPE;
        const float sy = (below[i] - above[i]) * SLOPE;
        // A steep part of a fold is seen at more of an angle, through more of the film.
        const float steep = quick::overRoot(1 + sx * sx + sy * sy);
        const float x = i * UNIT - 0.5f, y = j * UNIT - 0.93f;
        const float thick = 0.55f * here[i] + 0.28f * (x * tilt[0] + y * tilt[1]) + 0.45f * (1 - steep) + slant + drift;

        const float facing = (1 - sx * lx - sy * ly) * steep * quick::overRoot(1 + lx * lx + ly * ly);
        float glint = quick::most(facing, 0);
        glint *= glint;
        glint *= glint;
        glint *= glint;
        glint *= glint;
        const float light = 38 + 88 * quick::most(facing, 0) + 95 * glint;
        out.color[n] = shade(color[quick::roundDown(thick * HUES) & (HUES - 1)], (int)quick::least(light, 250));
      }
    }
  }
};

}  // namespace iridescent
