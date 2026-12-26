// How the stick figure's screen is drawn: a scene is a list of shapes, painted in order with smooth edges.
// Plain C++, so it also runs on a computer.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace stickman {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int MAX_THINGS = 8;

struct Vec {
  float x, y;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s}; }
inline void operator+=(Vec &a, Vec b) { a = a + b; }
inline void operator-=(Vec &a, Vec b) { a = a - b; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
inline float length(Vec a) { return sqrtf(dot(a, a)); }
inline Vec mix(Vec a, Vec b, float t) { return a + (b - a) * t; }
inline float clamp(float x, float low, float high) { return x < low ? low : x > high ? high : x; }
inline float smooth(float t) { return t = clamp(t, 0, 1), t * t * (3 - 2 * t); }  // from 0 to 1, without a jerk at either end
inline void approach(float &x, float to, float by) { x += clamp(to - x, -by, by); }

enum Color : uint8_t {
  BACKGROUND, INK, DUST, SHADE, WHITE, FUR, EAR,
  INK_FAR,  // and the next two: for an arm or a leg on his far side, darker and darker
  THING = INK_FAR + 3,  // THING + n is the n-th object
  // The rest is for the house. Its walls are in the order of its rooms.
  WALL_LIVING = THING + MAX_THINGS, WALL_DINING, WALL_KITCHEN, WALL_BEDROOM,
  FLOOR, WOOD, WOOD_DARK, WOOD_LIGHT, CREAM, SKY, NIGHT, LIGHT, CLOTH, CLOTH_DARK, LEATHER, LEATHER_DARK, METAL, METAL_DARK,
  LEAF, ROOF, FLAME, COLORS
};

struct Shape {
  Vec a, b;       // ends of a thick line, or the centre of a box and its half side as a vector
  float r;        // half the line's width, or how far a box's corners are rounded
  uint8_t color;
  uint8_t alpha;  // 0 to 32
  enum Kind : uint8_t { LINE, BOX, RING, RECT } kind;  // a ring has its radius in b.x, an upright rectangle half its size in b
  uint8_t dark;   // 0 to 32, how far its colour is on the way to the night's
};

struct Scene {
  static constexpr int MAX_SHAPES = 300;
  Shape shapes[MAX_SHAPES];
  int count;
  uint8_t dark = 0;  // for the shapes to come. That is much quicker than to paint the dark over them.

  void clear() { count = dark = 0; }
  void line(Vec a, Vec b, float r, uint8_t color, int alpha = 32) { add({a, b, r, color, (uint8_t)alpha, Shape::LINE, dark}); }
  void dot(Vec a, float r, uint8_t color, int alpha = 32) { line(a, a, r, color, alpha); }
  void box(Vec center, Vec half, float r, uint8_t color) { add({center, half, r, color, 32, Shape::BOX, dark}); }
  void ring(Vec a, float radius, float r, uint8_t color, int alpha = 32) { add({a, {radius, 0}, r, color, (uint8_t)alpha, Shape::RING, dark}); }
  // Quick to paint, also when it is large
  void rect(Vec center, Vec half, float r, uint8_t color, int alpha = 32) {
    if (alpha > 0 && fabsf(center.x - SCREEN_W / 2) < SCREEN_W / 2 + half.x && fabsf(center.y - SCREEN_H / 2) < SCREEN_H / 2 + half.y)
      add({center, half, r, color, (uint8_t)alpha, Shape::RECT, dark});
  }

 private:
  void add(Shape s) {
    if (count < MAX_SHAPES) shapes[count++] = s;
  }
};

class Painter {
 public:
  // swapBytes gives big-endian pixels, which is what the display controller takes.
  void set(uint8_t r, uint8_t g, uint8_t b, bool swapBytes = false) {
    swap = swapBytes;
    static const uint8_t THINGS[MAX_THINGS][3] = {{255, 92, 88},  {255, 200, 61}, {54, 201, 180}, {150, 120, 255},
                                                  {255, 140, 50}, {120, 210, 90}, {255, 120, 190}, {80, 170, 255}};
    color[BACKGROUND] = pack(16, 18, 26);
    color[INK] = pack(r, g, b);
    for (int i = 0; i < 3; i++) {
      const int k = 91 - 8 * i;  // percent
      color[INK_FAR + i] = pack(16 + (r - 16) * k / 100, 18 + (g - 18) * k / 100, 26 + (b - 26) * k / 100);
    }
    color[DUST] = pack(205, 195, 172);
    color[SHADE] = pack(16, 18, 26);
    color[WHITE] = pack(245, 246, 250);
    color[FUR] = pack(214, 150, 88);
    color[EAR] = pack(140, 84, 46);
    static const uint8_t HOUSE[COLORS - WALL_LIVING][3] = {
        {46, 52, 74},   {66, 44, 56},   {38, 62, 66},   {50, 44, 78},    // walls
        {84, 58, 44},   {132, 88, 58},  {92, 60, 42},   {190, 138, 88},  // floor and wood
        {214, 204, 184}, {112, 178, 226}, {12, 14, 34}, {255, 214, 130}, // cream, day, night, lamplight
        {74, 116, 190}, {52, 84, 146},  {158, 70, 58},  {116, 48, 42},   // bedding and the recliner
        {168, 176, 188}, {84, 92, 106}, {84, 156, 84},  {128, 58, 54}, {255, 132, 40}};
    for (int i = 0; i < COLORS - WALL_LIVING; i++) color[WALL_LIVING + i] = pack(HOUSE[i][0], HOUSE[i][1], HOUSE[i][2]);
    for (int i = 0; i < MAX_THINGS; i++) color[THING + i] = pack(THINGS[i][0], THINGS[i][1], THINGS[i][2]);
  }

  // Draw screen rows y0 to y1 as RGB565, taking every step-th pixel in both directions.
  void render(const Scene &scene, int y0, int y1, int step, uint16_t *out) const {
    const int columns = (SCREEN_W + step - 1) / step, rows = (y1 - y0 + step - 1) / step;
    for (int i = 0; i < columns * rows; i++) out[i] = color[BACKGROUND];
    for (int i = 0; i < scene.count; i++) paint(scene.shapes[i], y0, rows, columns, step, out);
    if (!swap) return;
    int i = 0;
    for (; i + 1 < columns * rows; i += 2) {  // two pixels at a time
      uint32_t two;
      memcpy(&two, out + i, 4);
      two = (two & 0x00FF00FF) << 8 | (two >> 8 & 0x00FF00FF);
      memcpy(out + i, &two, 4);
    }
    if (i < columns * rows) out[i] = out[i] << 8 | out[i] >> 8;
  }

 private:
  uint16_t color[COLORS];
  bool swap = false;

  static uint16_t pack(int r, int g, int b) { return (r >> 3) << 11 | (g >> 2) << 5 | b >> 3; }

  static uint16_t blend(uint16_t under, uint16_t over, uint32_t alpha) {  // alpha: 0 to 32
    const uint32_t mask = 0x07E0F81F;  // spreads the channels out so all three mix at once
    const uint32_t a = (under | (uint32_t)under << 16) & mask, b = (over | (uint32_t)over << 16) & mask;
    const uint32_t c = (a + ((b - a) * alpha >> 5)) & mask;
    return c | c >> 16;
  }

  // Which part of a row a thick line covers: the row at height y, seen from the line's start.
  struct Edges {
    Vec d, n;  // to the line's other end, and from its middle to its side
    float r, perY;

    Edges(Vec d, float perLength, float r) : d(d), n(Vec{-d.y, d.x} * (perLength * r)), r(r) {
      perY = fabsf(d.y) > 0.001f ? 1 / d.y : 0;
    }

    bool row(float y, float &low, float &high) const {
      low = 1e9f;
      high = -1e9f;
      auto include = [&](float a, float b) {
        if (a < low) low = a;
        if (b > high) high = b;
      };
      const float a = r * r - y * y, b = r * r - (y - d.y) * (y - d.y);
      if (a > 0) {  // the round ends
        const float w = sqrtf(a);
        include(-w, w);
      }
      if (b > 0) {
        const float w = sqrtf(b);
        include(d.x - w, d.x + w);
      }
      if (perY)  // the straight sides
        for (int side = -1; side <= 1; side += 2) {
          const float t = (y - side * n.y) * perY;
          if (t >= 0 && t <= 1) include(side * n.x + t * d.x, side * n.x + t * d.x);
        }
      return low <= high;
    }
  };

  uint16_t tint(const Shape &s) const { return s.dark ? blend(color[s.color], color[NIGHT], s.dark) : color[s.color]; }

  static void put(uint16_t &pixel, uint16_t over, int alpha) {
    pixel = alpha >= 32 ? over : blend(pixel, over, alpha);
  }

  void paint(const Shape &s, int y0, int rows, int columns, int step, uint16_t *out) const {
    Vec low, high;
    const float reach = s.r + 0.5f;
    if (s.kind == Shape::RING) {
      const float e = s.b.x + reach;
      low = {s.a.x - e, s.a.y - e};
      high = {s.a.x + e, s.a.y + e};
    } else if (s.kind == Shape::RECT) {
      return paintRect(s, y0, rows, columns, step, out);
    } else if (s.kind == Shape::BOX) {
      const float e = fabsf(s.b.x) + fabsf(s.b.y) + 0.5f;
      low = {s.a.x - e, s.a.y - e};
      high = {s.a.x + e, s.a.y + e};
    } else {
      low = {fminf(s.a.x, s.b.x) - reach, fminf(s.a.y, s.b.y) - reach};
      high = {fmaxf(s.a.x, s.b.x) + reach, fmaxf(s.a.y, s.b.y) + reach};
    }
    if (high.x < 0 || high.y < y0 || low.x > SCREEN_W || low.y > y0 + rows * step) return;
    const int left = low.x > 0 ? (int)low.x / step : 0, top = low.y > y0 ? ((int)low.y - y0) / step : 0;
    const int right = high.x < SCREEN_W - 1 ? (int)high.x / step + 1 : columns;
    const int bottom = high.y < y0 + rows * step - 1 ? ((int)high.y - y0) / step + 1 : rows;
    if (s.kind == Shape::RING) paintRing(s, left, right, top, bottom, y0, columns, step, out);
    else if (s.kind == Shape::BOX) paintBox(s, left, right, top, bottom, y0, columns, step, out);
    else paintLine(s, left, right, top, bottom, y0, columns, step, out);
  }

  void paintRect(const Shape &s, int y0, int rows, int columns, int step, uint16_t *out) const {
    const float x0 = s.a.x - s.b.x, x1 = s.a.x + s.b.x, top = s.a.y - s.b.y, bottom = s.a.y + s.b.y;
    if (bottom <= y0 || top >= y0 + rows * step || x1 <= 0 || x0 >= SCREEN_W) return;
    const uint16_t over = tint(s);
    const float perStep = 1.0f / step;
    uint16_t under = color[BACKGROUND], mixed = blend(under, over, s.alpha);  // most pixels are alike
    for (int j = top > y0 ? ((int)top - y0) / step : 0; j < rows; j++) {
      const float y = y0 + j * step + 0.5f;
      if (y - 0.5f >= bottom) break;
      const float tall = clamp(fminf(y + 0.5f - top, bottom - y + 0.5f), 0, 1);  // how much of this row it covers
      const float in = s.r - fminf(y - top, bottom - y);
      const float inset = in > 0 ? s.r - sqrtf(fmaxf(0, s.r * s.r - in * in)) : 0;  // the round corners
      const float low = x0 + inset, high = x1 - inset;
      uint16_t *row = out + j * columns;
      const int alpha = (int)(tall * s.alpha + 0.5f);
      const int first = clamp(low * perStep, 0, columns), last = clamp(ceilf(high * perStep), 0, columns);
      int i = first, end = last;
      auto edge = [&](int k) {
        const float x = k * step + 0.5f;
        const float cover = clamp(fminf(x + 0.5f - low, high - x + 0.5f), 0, 1);
        put(row[k], over, (int)(cover * alpha + 0.5f));
      };
      while (i < end && i * step < low) edge(i++);
      while (end > i && (end - 1) * step + 1 > high) edge(--end);
      if (alpha >= 32) {
        for (; i < end; i++) row[i] = over;
      } else if (alpha == s.alpha) {
        for (; i < end; i++) {
          if (row[i] != under) under = row[i], mixed = blend(under, over, alpha);
          row[i] = mixed;
        }
      } else {
        for (; i < end; i++) row[i] = blend(row[i], over, alpha);
      }
    }
  }

  void paintRing(const Shape &s, int left, int right, int top, int bottom, int y0, int columns, int step,
                 uint16_t *out) const {
    const float outer = s.b.x + s.r + 0.5f, inner = fmaxf(0, s.b.x - s.r - 0.5f), perStep = 1.0f / step;
    const float shift = s.a.x - 0.5f;
    const uint16_t over = tint(s);
    const bool big = s.b.x > 40;  // then the root is so close to a straight line that it can do without
    const float perWidth = 0.5f / fmaxf(s.b.x, 1);
    uint16_t under = color[BACKGROUND], mixed = s.alpha >= 32 ? over : blend(under, over, s.alpha);  // most pixels are alike
    for (int j = top; j < bottom; j++) {
      uint16_t *row = out + j * columns;
      const float y = y0 + j * step + 0.5f - s.a.y, wide = outer * outer - y * y, hole = inner * inner - y * y;
      if (wide <= 0) continue;
      // Part of the row, seen from the centre. Between sure and sureEnd it is covered for certain.
      auto part = [&](float from, float to, float sure, float sureEnd) {
        const int first = clamp((from + shift) * perStep - 1, left, right), last = clamp((to + shift) * perStep + 2, first, right);
        int a = last, b = last;
        if (sure < sureEnd) {
          a = clamp((sure + shift + 0.02f) * perStep + 1, first, last);
          b = clamp((sureEnd + shift - 0.02f) * perStep + 1, a, last);
        }
        auto edge = [&](int i, int end) {
          for (; i < end; i++) {
            const float x = i * step - shift;
            const float away = x * x + y * y;
            const float cover = s.r + 0.5f - fabsf(big ? (away - s.b.x * s.b.x) * perWidth : sqrtf(away) - s.b.x);
            if (cover > 0) put(row[i], over, cover >= 1 ? s.alpha : (int)(cover * s.alpha));
          }
        };
        edge(first, a);
        for (int i = a; i < b; i++) {
          if (row[i] != under) under = row[i], mixed = s.alpha >= 32 ? over : blend(under, over, s.alpha);
          row[i] = mixed;
        }
        edge(b, last);
      };
      const float w = sqrtf(wide), h = hole > 0 ? sqrtf(hole) : 0;
      const float low = s.b.x - s.r + 0.5f, high = s.b.x + s.r - 0.5f;  // fully covered from here to there
      const float solid = low > 0 ? low * low - y * y : -1, solidEnd = high * high - y * y;
      const float n = solid > 0 ? sqrtf(solid) : 0, f = solidEnd > 0 && s.r > 1 ? sqrtf(solidEnd) : 0;
      if (h * perStep >= 3) {
        part(-w, -h, -f, -n);
        part(h, w, n, f);
      } else if (solid <= 0) {
        part(-w, w, -f, f);
      } else {
        part(-w, w, 0, 0);
      }
    }
  }

  void paintBox(const Shape &s, int left, int right, int top, int bottom, int y0, int columns, int step,
                uint16_t *out) const {
    const float side = sqrtf(dot(s.b, s.b)), perSide = side > 0 ? 1 / side : 0;
    const Vec axis = s.b * perSide;
    const uint16_t over = tint(s);
    for (int j = top; j < bottom; j++) {
      uint16_t *row = out + j * columns;
      for (int i = left; i < right; i++) {
        const Vec p = {i * step + 0.5f - s.a.x, y0 + j * step + 0.5f - s.a.y};
        const float ex = fabsf(dot(p, axis)) - side + s.r, ey = fabsf(p.y * axis.x - p.x * axis.y) - side + s.r;
        float edge = ex > ey ? ex : ey;
        if (ex > 0 && ey > 0) edge = sqrtf(ex * ex + ey * ey);
        const float cover = s.r + 0.5f - edge;
        if (cover > 0) put(row[i], over, cover >= 1 ? s.alpha : (int)(cover * s.alpha));
      }
    }
  }

  void paintLine(const Shape &s, int left, int right, int top, int bottom, int y0, int columns, int step,
                 uint16_t *out) const {
    const Vec d = s.b - s.a;
    const float squared = dot(d, d), perSquared = squared > 0.01f ? 1 / squared : 0;
    const float perLength = perSquared ? sqrtf(perSquared) : 0, reach = s.r + 0.5f;
    const float outer = reach * reach, inner = s.r > 0.5f ? (s.r - 0.5f) * (s.r - 0.5f) : 0;
    const Edges outside(d, perLength, reach), inside(d, perLength, s.r - 0.5f);
    const uint16_t over = tint(s);
    const float perStep = 1.0f / step, shift = s.a.x - 0.5f;
    uint16_t under = color[BACKGROUND], mixed = blend(under, over, s.alpha);  // most pixels are alike

    for (int j = top; j < bottom; j++) {
      uint16_t *row = out + j * columns;
      const float y = y0 + j * step + 0.5f - s.a.y;
      auto edge = [&](int from, int to) {  // the slow way, for pixels that may be partly covered
        for (int i = from; i < to; i++) {
          const Vec p = {i * step + 0.5f - s.a.x, y};
          const Vec off = p - d * clamp(dot(p, d) * perSquared, 0, 1);
          const float away = dot(off, off);
          if (away >= outer) continue;
          const float cover = away <= inner ? 1 : reach - sqrtf(away);
          put(row[i], over, cover >= 1 ? s.alpha : (int)(cover * s.alpha));
        }
      };
      // A pixel more on the outside and a little less on the inside make up for rounding.
      float low, high;
      if (!outside.row(y, low, high)) continue;
      const int from = clamp((low + shift) * perStep - 1, left, right);
      const int to = clamp((high + shift) * perStep + 2, left, right);
      int solid = to, solidEnd = to;
      if (s.r > 1 && inside.row(y, low, high)) {
        solid = clamp((low + shift + 0.02f) * perStep + 1, from, to);
        solidEnd = clamp((high + shift - 0.02f) * perStep + 1, solid, to);
      }
      edge(from, solid);
      if (s.alpha >= 32) {
        for (int i = solid; i < solidEnd; i++) row[i] = over;
      } else {
        for (int i = solid; i < solidEnd; i++) {
          if (row[i] != under) under = row[i], mixed = blend(under, over, s.alpha);
          row[i] = mixed;
        }
      }
      edge(solidEnd, to);
    }
  }
};

}  // namespace stickman
