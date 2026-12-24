// How the world of world.h looks on the display. Plain C++, so it also runs on a computer.
// Each cell of the world is 2 x 2 pixels, with coasts, trees and houses worked out for each pixel.
#pragma once
#include "world.h"

// It has only the time that nothing else needs.
#pragma GCC push_options
#pragma GCC optimize("O3")

namespace world {

constexpr int SCREEN_W = 172, SCREEN_H = 320;

struct Color {
  float r, g, b;
};
inline Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline Color rgb(int hex) { return {(float)(hex >> 16 & 255), (float)(hex >> 8 & 255), (float)(hex & 255)}; }
inline Color hueColor(uint8_t hue) {  // the colour of a nation
  const float h = hue / 256.0f * 6;
  auto part = [&](float at) {
    float d = fabsf(h - at);
    if (d > 3) d = 6 - d;
    return 70 + 185 * clamp(2 - d, 0, 1);
  };
  return {part(0), part(2), part(4)};
}

class View {
 public:
  // Draws everything. beat: a clock for what moves, 60 per second.
  void paint(const World &world, uint32_t beat, uint16_t *out) {
    for (int y = 0; y < SCREEN_H; y++) paintRow(world, y, out);
    paintPlaces(world, out);
    ships(world.s, world, beat, out);
  }

  // The parts of it that stay the same for a year; the rows from the top down. Houses have the lowest bit of green set, and nothing
  // else has, so that they can be lit at night.
  void paintRow(const World &world, int y, uint16_t *out) {
    paintGround(world, y, out + y * SCREEN_W);
  }
  void paintPlaces(const World &world, uint16_t *out) {
    const State &s = world.s;
    for (const Ruin &r : s.ruins)
      if (r.year && world.land(World::at(r.x, r.y))) {
        static const int8_t STONES[5][2] = {{0, 0}, {2, 0}, {0, 2}, {3, 2}, {1, 3}};
        for (auto &p : STONES) put(out, r.x * 2 - 1 + p[0], r.y * 2 - 1 + p[1], rgb(0xB9B4A6));
      }
    for (const Town &t : s.towns)
      if (t.nation != NONE) town(s, t, out);
  }
  static constexpr uint16_t LIT = 0x20;

 private:
  static uint16_t pack(Color c) {
    const int r = (int)clamp(c.r, 0, 255), g = (int)clamp(c.g, 0, 255), b = (int)clamp(c.b, 0, 255);
    return r >> 3 << 11 | g >> 2 << 5 | b >> 3;
  }
  static void put(uint16_t *out, int x, int y, Color c, bool lit = false) {
    if (x >= 0 && y >= 0 && x < SCREEN_W && y < SCREEN_H) out[y * SCREEN_W + x] = (pack(c) & ~LIT) | (lit ? LIT : 0);
  }
  static uint32_t grain(int x, int y) { return hash(x * 7919 + y * 104729 + 5); }

  static float ease(float a, float b, float v) {  // ramp(), but a division less if a and b are constants
    v = (v - a) * (1 / (b - a));
    v = v < 0 ? 0 : v > 1 ? 1 : v;
    return v * v * (3 - 2 * v);
  }

  // The heights along a row of pixels, and one more at either end.
  static void heightRow(const State &s, int py, float *out) {
    const float y = clamp(py * 0.5f - 0.25f, 0, H - 1.001f);
    const int iy = (int)y;
    const float v = y - iy;
    const int16_t *a = s.height + iy * W, *b = a + W;
    float left = a[0] + (b[0] - a[0]) * v - s.sea;
    out[0] = out[1] = left;
    for (int i = 0; i < W - 1; i++) {
      const float right = a[i + 1] + (b[i + 1] - a[i + 1]) * v - s.sea;
      out[2 * i + 2] = left + (right - left) * 0.25f;
      out[2 * i + 3] = left + (right - left) * 0.75f;
      left = right;
    }
    out[SCREEN_W] = out[SCREEN_W + 1] = left;
  }

  // What all four pixels of a cell have in common.
  struct Cell {
    Color base, tree, own;
    float snow, cold, seaCold;
    uint8_t trees, owner, mark, since, road, river;
    bool farm, lake;
  };
  void cellRow(const World &w, int cy) {
    const State &s = w.s;
    const float seaCold = -1 + 29.0f * cy / H + s.warmth;
    for (int x = 0; x < W; x++) {
      Cell &c = cells[x];
      const int i = World::at(x, cy);
      c.seaCold = seaCold;
      c.owner = s.owner[i], c.mark = s.mark[i], c.since = s.since[i], c.road = s.road[i], c.river = s.river[i];
      c.lake = s.lake[i];
      c.farm = s.farm[i] != NONE;
      c.trees = s.forest[i];
      if (c.owner != NONE) c.own = nations[c.owner];
      const float cold = c.cold = w.temperature(i), wet = s.rain[i] * (1 / 255.0f) + s.river[i] * (1 / 900.0f);
      Color b = mix(rgb(0xD9BE83), rgb(0xA9A55A), ease(0.05f, 0.2f, wet));
      b = mix(b, rgb(0x6E9A48), ease(0.16f, 0.36f, wet));
      c.base = mix(rgb(0x8C8F78), b, ease(-2, 8, cold));  // tundra
      if (c.farm) {
        const uint32_t f = hash(i * 31 + 7);
        c.tree = f % 3 == 0 ? rgb(0xE0C35A) : f % 3 == 1 ? rgb(0xB7B94A) : rgb(0x93A948);
        c.trees = f >> 4 & 1;  // which way it is ploughed
      } else {
        c.tree = mix(mix(rgb(0x2F5D49), rgb(0x2E6B2C), ease(3, 12, cold)), rgb(0x1F7A3A), ease(20, 28, cold));
      }
      c.snow = cold < -1 ? 0.6f + 0.3f * ease(1, 7, -cold) : 0;
    }
  }

  // Rows have to be painted from the top down.
  void paintGround(const World &w, int py, uint16_t *out) {
    const State &s = w.s;
    if (!py) {
      for (int n = 0; n < NATIONS; n++) nations[n] = hueColor(s.nations[n].hue);
      heightRow(s, -1, heights[0]);
      heightRow(s, 0, heights[1]);
    }
    heightRow(s, py + 1, heights[(py + 2) % 3]);
    if (!(py & 1)) cellRow(w, py / 2);
    const float *const above = heights[py % 3], *const here = heights[(py + 1) % 3], *const below = heights[(py + 2) % 3];
    const float dust = s.dust > 1.5f ? ease(1, 8, s.dust) * 0.5f : 0;
    for (int x = 0; x < SCREEN_W; x++) {
      Color c = ground(s, x, py, here[x + 1], above[x] - below[x + 2]);
      if (dust > 0 && here[x + 1] >= 0) c = mix(c, rgb(0x57504C), dust);
      out[x] = pack(c) & ~LIT;
    }
  }
  Color ground(const State &s, int px, int py, float h, float light) const {
    const Cell &cell = cells[px / 2];
    const uint32_t g = grain(px, py);
    if (h < 0) {
      if (cell.seaCold < -4 && cell.seaCold < -5 + (int)(g % 8) * 0.12f) return mix(rgb(0xDCE9F2), rgb(0xBFD6E6), (g >> 8 & 7) / 7.0f);
      Color c = mix(rgb(0x2F8FA8), rgb(0x0E3563), ease(0, 420, -h));
      if (h > -26) return mix(c, rgb(0x9AD8D4), 0.45f);  // the shore
      return h < -300 ? mix(c, rgb(0x061B3C), ease(300, 1500, -h) * 0.7f) : c;
    }
    Color c = cell.base;
    if (h > 700) c = mix(c, rgb(0x857B70), ease(700, 1700, h));  // rock
    if (cell.farm) {
      c = mix(c, cell.tree, ((cell.trees ? px : py) & 1) ? 0.85f : 0.62f);
    } else if ((g & 255) < cell.trees * 0.95f) {
      c = cell.tree;
      if (g >> 9 & 1) c = mix(c, rgb(0x0F2F1E), 0.35f);
    }
    if (cell.snow > 0 && cell.cold < -1 - (int)(g >> 12 & 7) * 0.5f) c = mix(c, rgb(0xEEF3F8), cell.snow);
    if (cell.lake && !corner(s, px, py)) c = rgb(0x3C93B8);
    else if (cell.river > 34) c = mix(c, rgb(0x3F8FC0), cell.river > 90 ? 0.95f : 0.65f);
    if (cell.road > 20 && cell.river <= 90) c = mix(c, rgb(0x6B4A2E), 0.35f + cell.road * (0.35f / 255));
    const float dim = light * (1 / 420.0f), shade = 1 - (dim < -0.32f ? -0.32f : dim > 0.36f ? 0.36f : dim);
    c = {c.r * shade, c.g * shade, c.b * shade};
    if (cell.owner != NONE) c = mix(c, cell.own, border(s, px, py, cell.owner) ? 0.8f : 0.13f);
    if (!cell.mark) return c;
    const float left = cell.since / 255.0f;
    switch (cell.mark) {
      case FIRE: return mix(rgb(0xFF7A1A), rgb(0xFFD25A), (g >> 16 & 255) / 255.0f);
      case LAVA: return mix(rgb(0x3A2620), rgb(0xFF4A14), cell.since > 12 ? 0.8f : cell.since / 24.0f);
      case ASH: return mix(c, rgb(0x5B5856), 0.55f);
      case BATTLE: return mix(c, rgb(0xE83A2E), 0.7f);
      case SCORCHED: return mix(c, rgb(0x2A2224), 0.35f + 0.6f * left);
      case CRATER: return mix(c, rgb(0x4A3A34), 0.8f * left);
      default: return c;
    }
  }
  // Whether the pixel beside this one, or above or below it, belongs to someone else.
  static bool border(const State &s, int px, int py, uint8_t owner) {
    const int i = World::at(px / 2, py / 2);
    const int x = px & 1 ? (px < SCREEN_W - 1 ? i + 1 : i) : (px ? i - 1 : i);
    const int y = py & 1 ? (py < SCREEN_H - 1 ? i + W : i) : (py ? i - W : i);
    return s.owner[x] != owner || s.owner[y] != owner;
  }
  static bool corner(const State &s, int px, int py) {  // round off lakes
    const int x = px / 2, y = py / 2, u = x + (px & 1 ? 1 : -1), v = y + (py & 1 ? 1 : -1);
    return u >= 0 && v >= 0 && u < W && v < H && !s.lake[World::at(u, y)] && !s.lake[World::at(x, v)];
  }

  Color nations[NATIONS];
  Cell cells[W];
  float heights[3][SCREEN_W + 2];

  static void town(const State &s, const Town &t, uint16_t *out) {
    const int cx = t.x * 2, cy = t.y * 2;
    const Color own = hueColor(s.nations[t.nation].hue);
    const float r = 1.2f + sqrtf(t.pop) * 0.62f;
    const int n = (int)r + 1;
    for (int v = -n; v <= n; v++)
      for (int u = -n; u <= n; u++) {
        const float d = sqrtf(u * u + v * v);
        const uint32_t g = grain(cx + u, cy + v);
        if (d > r || (d > 1.1f && (g & 255) > 255 * (1.05f - 0.75f * d / r))) continue;
        Color c = g >> 8 & 1 ? mix(own, rgb(0xFFFFFF), 0.45f) : g >> 9 & 1 ? rgb(0xF3E6CB) : mix(own, rgb(0x20140E), 0.45f);
        if (t.sick) c = mix(c, rgb(0x5B2A6E), 0.6f);
        put(out, cx + u, cy + v, c, (g >> 10 & 3) || d < 1.5f);  // not everyone is at home
      }
    if (s.nations[t.nation].capital == (uint8_t)(&t - s.towns)) put(out, cx, cy, rgb(0xFFFFFF), true), put(out, cx, cy - 1, rgb(0xFFE27A), true);
    if (t.wonder) {
      static const int8_t STAR[5][2] = {{0, -2}, {-1, -1}, {1, -1}, {0, 0}, {0, -3}};
      for (auto &p : STAR) put(out, cx + p[0], cy + p[1], rgb(0xFFF3B0), true);
    }
  }

  static void ships(const State &s, const World &w, uint32_t beat, uint16_t *out) {
    for (int a = 0; a < TOWNS; a++) {
      const Town &t = s.towns[a];
      if (t.nation == NONE || !t.port) continue;
      for (uint8_t l : t.link) {
        if (l == NONE || !s.towns[l].port) continue;
        const Town &o = s.towns[l];
        const float length = sqrtf((t.x - o.x) * (t.x - o.x) + (t.y - o.y) * (t.y - o.y)) + 1;
        const float at = fmodf(beat * 0.05f / length + (a * 37 % 100) / 100.0f, 1);
        const int x = (int)((t.x + (o.x - t.x) * at) * 2), y = (int)((t.y + (o.y - t.y) * at) * 2);
        if (w.land(World::at(x / 2, y / 2)) || w.land(World::at(x / 2, (y - 1 > 0 ? y - 1 : 0) / 2))) continue;
        put(out, x, y, rgb(0x5A3A22)), put(out, x, y - 1, rgb(0xFFFFFF));
      }
    }
  }
};

}  // namespace world

#pragma GCC pop_options
