// An iridescent film, like that of a soap bubble or a beetle's back. Plain C++, so it also runs on a
// computer.
//
// The colour depends on how thick the film is, going round and round through a palette, and on the
// angle it is seen at. The film sinks to wherever down is, is folded by slow currents, and catches the
// light on its folds. Tilting the display changes the angle, the light and which way is down; shaking
// it stirs the currents.
//
// step() works out the folds for a coarse grid of points, and from those, along a smooth curve, the
// colours for a finer one: along the edge of a fold these change faster than its shape does. render()
// only blends them into pixels, as it has about 50 processor cycles for each.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <initializer_list>

#include "quick.h"

// Every frame has to be ready in time, and this takes the most time of all.
#pragma GCC push_options
#pragma GCC optimize("O3")

namespace iridescent {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int CELL = 2, COARSE = 2 * CELL;  // pixels between two points of the fine and the coarse grid
constexpr int NX = SCREEN_W / CELL + 1, NY = SCREEN_H / CELL + 1;
constexpr int FOLDS_X = SCREEN_W / COARSE + 3;  // with one more on either side
static_assert(SCREEN_W % COARSE == 0 && SCREEN_H % COARSE == 0, "the grids should end where the screen does");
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
    static_assert(CELL == 2, "the steps below");
    for (int y = y0; y < y1; y += step) {
      const uint32_t *const above = v.color + y / CELL * NX, *const below = y % CELL ? above + NX : above;
      const uint8_t *const dither = DITHER[y / step & 3];
      if (step != 1) {
        for (int x = 0; x < SCREEN_W; x += step) {
          const int i = x / CELL, next = i + x % CELL;
          uint32_t rb = 0, g = 0;
          for (uint32_t c : {above[i], below[i], above[next], below[next]}) add(c, rb, g);
          *out++ = pixel(rb, g, dither[x / step & 3]);
        }
        continue;
      }
      uint32_t rb = 0, g = 0;  // red and blue at once, in halves of a word
      add(above[0], rb, g);
      add(below[0], rb, g);
      for (int i = 0; i < NX - 1; i++, out += CELL) {
        uint32_t nextRb = 0, nextG = 0;
        add(above[i + 1], nextRb, nextG);
        add(below[i + 1], nextRb, nextG);
        const uint8_t *const d = dither + (i & 1) * 2;
        out[0] = pixel(rb * 2, g * 2, d[0]);
        out[1] = pixel(rb + nextRb, g + nextG, d[1]);
        rb = nextRb, g = nextG;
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
  int unmixed = 2;  // halves of color that do not have the latest stops yet
  int half = 0;
  uint32_t color[HUES] = {};  // as in View

  static float square(float v) { return v * v; }

  static inline void add(uint32_t c, uint32_t &rb, uint32_t &g) {
    rb += c & 0xFF00FF;
    g += c >> 8 & 0xFF;
  }

  // The colours are 4 times what they are in View. d: 0 to 15.
  static inline uint16_t pixel(uint32_t rb, uint32_t g, uint32_t d) {
    rb += d * 0x20002;
    g += d;
    const uint32_t p = (rb >> 10 & 0xF800) | (g << 1 & 0x07E0) | (rb >> 5 & 0x1F);
    return p << 8 | p >> 8;
  }

  // light: 0 = black, 128 = the palette's colour, 256 = white.
  static inline uint32_t shade(uint32_t c, uint32_t light) {
    uint32_t rb = c & 0xFF00FF, g = c & 0xFF00;
    if (light <= 128) {
      rb = rb * light >> 7;
      g = g * light >> 7;
    } else {
      const uint32_t white = light - 128, keep = 256 - light;
      rb = (rb * keep + 0xF700F7 * white) >> 7;
      g = (g * keep + 0xFB00 * white) >> 7;
    }
    return (rb & 0xFF00FF) | (g & 0xFF00);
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
    if (!same) unmixed = 2;
    if (!unmixed) return;
    unmixed--;
    half ^= 1;  // only one of them per frame, to spread the work
    for (int i = half * HUES / 2, end = i + HUES / 2; i < end; i++) {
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

  // Halfway between b and c, on a smooth curve through all four.
  static inline float between(float a, float b, float c, float d) { return (b + c) * 0.5625f - (a + d) * 0.0625f; }

  // What is the same all the way down each column of the coarse grid.
  struct Columns {
    float x[FOLDS_X], bend[FOLDS_X], sin1[FOLDS_X], cos1[FOLDS_X], sin2[FOLDS_X], cos2[FOLDS_X];
  };

  // Lengths in the folds are in screen widths, from the middle.
  static constexpr float FOLD_UNIT = (float)COARSE / SCREEN_W;
  float zoom() const { return 0.65f + 0.23f * detail; }
  float warp() const { return 0.55f + 0.35f * stir; }

  void prepareColumns(Columns &c) const {
    for (int i = 0; i < FOLDS_X; i++) {
      const float x = c.x[i] = ((i - 1) * FOLD_UNIT - 0.5f) * zoom() - tilt[0] * 0.25f;
      c.bend[i] = warp() * quick::sine(1.9f * x - clock[2]);
      c.sin1[i] = 0.2f * quick::sine(1.7f * x);
      c.cos1[i] = 0.2f * quick::cosine(1.7f * x);
      c.sin2[i] = 0.2f * quick::sine(3.7f * x);
      c.cos2[i] = 0.2f * quick::cosine(3.7f * x);
    }
  }

  // One row of the coarse grid, with the points in between: heights at NX places. j: -1 is above the screen.
  void fold(const Columns &c, int j, float *height) const {
    using quick::cosine;
    using quick::sine;
    const float folds = 1.5f + 0.35f * detail;
    const float y = (j * FOLD_UNIT - 0.93f) * zoom() - tilt[1] * 0.25f;
    const float alongY = warp() * sine(2.3f * y + clock[0]);
    const float s1 = sine(4.1f * y + clock[1]), c1 = cosine(4.1f * y + clock[1]);
    const float s2 = sine(1.3f * y - clock[3]), c2 = cosine(1.3f * y - clock[3]);
    // The last three waves are of sums of bx and by.
    const float k1 = folds, k2 = folds * 1.3f, k3 = folds * 2.1f;
    float at[FOLDS_X];
    for (int i = 0; i < FOLDS_X; i++) {
      // Bend the plane twice, each time by where the last bend left it. That is what makes swirls.
      // 0.2 sin(4.1 y - 1.7 x + ...) and 0.2 cos(3.7 x + 1.3 y - ...), put together from each side's own waves.
      const float ax = c.x[i] + alongY + s1 * c.cos1[i] - c1 * c.sin1[i];
      const float ay = y + c.bend[i] + c2 * c.cos2[i] - s2 * c.sin2[i];
      const float bx = ax + 0.35f * sine(2.9f * ay + clock[4]);
      const float by = ay + 0.35f * cosine(2.6f * ax - clock[0]);
      at[i] = 0.5f * sine(k1 * bx + 0.8f * by + clock[1]) + 0.35f * sine(k2 * by - 0.9f * bx + clock[2]) +
              0.15f * sine(k3 * (bx + by) - clock[4]);
    }
    for (int i = 1; i < FOLDS_X - 2; i++) {
      *height++ = at[i];
      *height++ = between(at[i - 1], at[i], at[i + 1], at[i + 2]);
    }
    *height = at[FOLDS_X - 2];
  }

  void draw(View &out) const {
    constexpr float UNIT = (float)CELL / SCREEN_W;
    constexpr float SLOPE = SCREEN_W / (float)CELL * 0.1f;  // per difference between two points, two apart
    const float lx = -0.35f - tilt[0] * 0.9f, ly = -0.45f - (tilt[1] - 0.7f) * 0.9f;  // where the light is
    const float dim = quick::overRoot(1 + lx * lx + ly * ly);
    const float lightX = lx * dim, lightY = ly * dim;
    const float slant = 0.35f * tilt[0] + 0.35f * tilt[1] + 0.25f * tilt[2];
    const float hueX = 0.28f * UNIT * tilt[0] * HUES;

    Columns columns;
    prepareColumns(columns);
    float coarse[4][NX], fine[3][NX + 2];  // the rows in use, each in turn; the fine ones go on past the edges
    for (int j = -1; j < 3; j++) fold(columns, j, coarse[j & 3]);
    const auto refine = [&](int f, float *to) {  // needs the coarse rows around it
      const int j = f >> 1;
      const float *a = coarse[(j - 1) & 3], *b = coarse[j & 3], *c = coarse[(j + 1) & 3], *d = coarse[(j + 2) & 3];
      if (f & 1)
        for (int i = 0; i < NX; i++) to[i] = between(a[i], b[i], c[i], d[i]);
      else memcpy(to, b, sizeof coarse[0]);
      to[-1] = 2 * to[0] - to[1];
      to[NX] = 2 * to[NX - 1] - to[NX - 2];
    };
    refine(0, fine[0] + 1);
    refine(1, fine[1] + 1);
    for (int i = 0; i < NX + 2; i++) fine[2][i] = 2 * fine[0][i] - fine[1][i];  // above the screen it just goes on
    uint32_t *to = out.color;
    for (int f = 0; f < NY; f++) {
      const float *const above = fine[(f + 2) % 3] + 1, *const here = fine[f % 3] + 1;
      float *const below = fine[(f + 1) % 3] + 1;
      if (f) {
        if (f % 2 == 0) fold(columns, f / 2 + 2, coarse[(f / 2 + 2) & 3]);
        refine(f + 1, below);
      }
      float hue = (slant + drift + 0.45f + 0.28f * ((f * UNIT - 0.93f) * tilt[1] - 0.5f * tilt[0])) * HUES;
      for (int i = 0; i < NX; i++, hue += hueX) {
        const float sx = (here[i + 1] - here[i - 1]) * SLOPE;
        const float sy = (below[i] - above[i]) * SLOPE;
        // A steep part of a fold is seen at more of an angle, through more of the film.
        const float steep = quick::roughOverRoot(1 + sx * sx + sy * sy);
        const float thick = hue + (0.55f * HUES) * here[i] - (0.45f * HUES) * steep;
        const float facing = quick::most((dim - sx * lightX - sy * lightY) * steep, 0);
        float glint = facing * facing;
        glint *= glint;
        glint *= glint;
        glint *= glint;
        const float light = 38 + 88 * facing + 95 * glint;
        *to++ = shade(color[quick::roundDown(thick) & (HUES - 1)], (int)light);
      }
    }
  }
};

}  // namespace iridescent

#pragma GCC pop_options
