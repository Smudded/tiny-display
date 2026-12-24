// Blot, a pet made of jelly who lives behind the glass. Plain C++, so it also runs on a computer.
//
// What he does so far:
// - He sloshes, slides, hops and squashes as gravity has it, and grips when it is not too steep.
// - A tap on the button is a hand that strokes him. He likes it, more so every time. Held down, it
//   squeezes him flat until it lets go.
// - A knock makes rings on the glass, and he jumps and comes up to it. After two or more knocks he
//   gives the same rhythm back, with rings of his own.
// - Shaking makes him dizzy.
// - Left alone he looks around, hops about, stretches, and watches his feeler.
//
// His skin is a ring of points (Verlet integration: a point's speed is the distance to where it was
// before). Three things keep it a body: points stay at a distance from their neighbours, the area
// inside stays the same, and every point is drawn gently to its place in the shape he wants to have.
// How gently is what makes him jelly. The shape is where his will comes in: he crouches, jumps
// and breathes by wanting another one.
//
// Lengths are in pixels and y points down the screen. What belongs to his face is given in his own
// directions instead: x to his side and y up.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "quick.h"

namespace pet {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int SKIN = 28;     // points of the ring
constexpr int SMOOTH = 3;    // pieces that the skin between two of them is drawn with
constexpr float RADIUS = 41;  // when nothing pulls at him
constexpr float GRAVITY = 820;  // pixels/s^2 for 1 g
constexpr float TAU = 6.2831853f;

struct Vec {
  float x, y;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s}; }
inline void operator+=(Vec &a, Vec b) { a = a + b; }
inline void operator-=(Vec &a, Vec b) { a = a - b; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
inline float cross(Vec a, Vec b) { return a.x * b.y - a.y * b.x; }
inline float length(Vec a) { return quick::root(dot(a, a)); }
inline Vec mix(Vec a, Vec b, float t) { return a + (b - a) * t; }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline float least(float a, float b) { return a < b ? a : b; }
inline float most(float a, float b) { return a > b ? a : b; }
inline float clamp(float x, float low, float high) { return x < low ? low : x > high ? high : x; }

// ---------------------------------------------------------------------------------------------
// Drawing: his body, and shapes that are painted in order behind or in front of it.

enum Color : uint8_t { WHITE, INK, BLUSH, LIGHT, BODY, DEEP, MOUTH, TONGUE, HEART, GLOVE, CUFF, COLORS };

struct Shape {
  enum Kind : uint8_t { OVAL, LINE, GLOW, RING };  // a ring has its radius in b.x
  Vec a, b, c;    // centre and two half axes at right angles, or both ends of a line
  float r;        // half the width of a line or ring
  Kind kind;
  uint8_t color;
  uint8_t alpha;  // 0 to 32
  int16_t left, right, top, bottom;  // the pixels it may touch, up to but not including right and bottom
};

struct Scene {
  static constexpr int MAX_SHAPES = 96;
  Shape shapes[MAX_SHAPES];
  int count, behind;                // the first so many are behind the body
  Vec outline[SKIN * SMOOTH];
  float top, bottom;                // of that
  Vec center, light;                // of the body, and where the light comes from
  float dizzy, joy;                 // 0 to 1, these change his colour

  void clear() { count = behind = 0; }
  void oval(Vec at, Vec a, Vec b, uint8_t color, int alpha = 32) { add({at, a, b, 0, Shape::OVAL, color, (uint8_t)alpha, 0, 0, 0, 0}); }
  void disc(Vec at, float r, uint8_t color, int alpha = 32) { oval(at, {r, 0}, {0, r}, color, alpha); }
  void line(Vec a, Vec b, float r, uint8_t color, int alpha = 32) { add({a, b, {0, 0}, r, Shape::LINE, color, (uint8_t)alpha, 0, 0, 0, 0}); }
  void glow(Vec at, float r, uint8_t color, int alpha) { add({at, {r, 0}, {0, r}, 0, Shape::GLOW, color, (uint8_t)alpha, 0, 0, 0, 0}); }
  void ring(Vec at, float radius, float r, uint8_t color, int alpha) { add({at, {radius, 0}, {0, radius}, r, Shape::RING, color, (uint8_t)alpha, 0, 0, 0, 0}); }
  void bodyGoesHere() { behind = count; }

 private:
  void add(Shape s) {
    if (count == MAX_SHAPES || !s.alpha) return;
    Vec low = s.a, high = s.a;
    if (s.kind == Shape::LINE) {
      low = {least(s.a.x, s.b.x) - s.r, least(s.a.y, s.b.y) - s.r};
      high = {most(s.a.x, s.b.x) + s.r, most(s.a.y, s.b.y) + s.r};
    } else {
      const Vec half = {quick::root(s.b.x * s.b.x + s.c.x * s.c.x), quick::root(s.b.y * s.b.y + s.c.y * s.c.y)};
      low -= half + Vec{s.r, s.r};
      high += half + Vec{s.r, s.r};
    }
    s.left = (int16_t)clamp(low.x - 1, 0, SCREEN_W);
    s.right = (int16_t)clamp(high.x + 2, 0, SCREEN_W);
    s.top = (int16_t)clamp(low.y - 1, 0, SCREEN_H);
    s.bottom = (int16_t)clamp(high.y + 2, 0, SCREEN_H);
    if (s.left < s.right && s.top < s.bottom) shapes[count++] = s;
  }
};

class Painter {
 public:
  // swapBytes gives big-endian pixels, which is what the display controller takes.
  void set(uint8_t r, uint8_t g, uint8_t b, bool swapBytes = false) {
    swap = swapBytes;
    own = {(float)r, (float)g, (float)b};
    mood = -1;
  }

  // Has to come before render(): his colour follows his mood.
  void prepare(const Scene &scene) {
    const int now = (int)(scene.dizzy * 15 + 0.5f) * 16 + (int)(scene.joy * 15 + 0.5f);
    if (now == mood) return;
    mood = now;
    const Rgb body = blend(blend(own, {168, 190, 70}, scene.dizzy * 0.6f), {255, 244, 190}, scene.joy * 0.3f);
    const Rgb night = {23, 15, 40};
    const Rgb deep = blend(times(body, 0.42f), {40, 10, 80}, 0.3f), light = blend(body, {255, 255, 226}, 0.62f);
    for (int i = 0; i < RAMP; i++) {
      const float t = i / (RAMP - 1.0f);
      const Rgb c = t < 0.4f ? blend(deep, body, t / 0.4f) : blend(body, light, (t - 0.4f) / 0.6f);
      // The jelly lets some of its light through, which falls on whatever is behind him.
      const float far = 1 - t, near = t * t * 0.4f;
      const Rgb wall = blend(blend({17, 11, 31}, {38, 25, 62}, far), body, near);
      for (int d = 0; d < 4; d++) {
        ramp[d][i] = pack(c, d);
        back[d][i] = pack(wall, d);
      }
    }
    const Rgb colors[COLORS] = {{255, 255, 255}, blend(night, body, 0.06f), {255, 118, 138}, light, body, deep,
                                {92, 16, 52},    {255, 122, 130},           {255, 92, 128},                      {255, 250, 240},
                                {255, 176, 66}};
    for (int i = 0; i < COLORS; i++) color[i] = pack(colors[i], 1);
  }

  // Draw screen rows y0 to y1 as RGB565, taking every step-th pixel in both directions.
  void render(const Scene &scene, int y0, int y1, int step, uint16_t *out) const {
    if (step == 1) {
      for (int y = y0; y < y1; y++, out += SCREEN_W) {
        paintRow(scene, y, out);
        if (swap) swapRow(out);
      }
      return;
    }
    uint16_t row[SCREEN_W];
    for (int y = y0; y < y1; y += step) {
      paintRow(scene, y, row);
      for (int x = 0; x < SCREEN_W; x += step) *out++ = swap ? (uint16_t)(row[x] << 8 | row[x] >> 8) : row[x];
    }
  }

 private:
  struct Rgb {
    float r, g, b;
  };
  static constexpr int RAMP = 128;
  uint16_t ramp[4][RAMP], back[4][RAMP], color[COLORS];  // the first index is for dithering
  Rgb own = {90, 220, 190};
  int mood = -1;
  bool swap = false;

  static void swapRow(uint16_t *row) {
    static_assert(SCREEN_W % 2 == 0, "two pixels at a time");
    for (int i = 0; i < SCREEN_W; i += 2) {
      uint32_t two;
      memcpy(&two, row + i, 4);
      two = (two & 0x00FF00FF) << 8 | (two >> 8 & 0x00FF00FF);
      memcpy(row + i, &two, 4);
    }
  }

  static Rgb blend(Rgb a, Rgb b, float t) { return {mix(a.r, b.r, t), mix(a.g, b.g, t), mix(a.b, b.b, t)}; }
  static Rgb times(Rgb a, float s) { return {a.r * s, a.g * s, a.b * s}; }

  static uint16_t pack(Rgb c, int dither) {
    const float d = dither * 0.25f + 0.125f;
    auto level = [&](float v, int top) { return (int)least(clamp(v, 0, 255) * top / 255 + d, top); };
    return level(c.r, 31) << 11 | level(c.g, 63) << 5 | level(c.b, 31);
  }

  static uint16_t blend(uint16_t under, uint16_t over, uint32_t alpha) {  // alpha: 0 to 32
    const uint32_t mask = 0x07E0F81F;  // spreads the channels out so all three mix at once
    const uint32_t a = (under | (uint32_t)under << 16) & mask, b = (over | (uint32_t)over << 16) & mask;
    const uint32_t c = (a + ((b - a) * alpha >> 5)) & mask;
    return c | c >> 16;
  }
  static void put(uint16_t &pixel, uint16_t over, int alpha) {
    if (alpha > 0) pixel = alpha >= 32 ? over : blend(pixel, over, alpha);
  }

  void paintRow(const Scene &scene, int y, uint16_t *row) const {
    // How far each pixel is inside the skin: adding up what every piece of it leaves to its right.
    float cover[SCREEN_W + 2];
    float left = 1e9f, right = -1e9f;
    bool hit = false;
    const int pieces = y + 1 > scene.top && y < scene.bottom ? SKIN * SMOOTH : 0;
    for (int i = 0; i < pieces; i++) {
      Vec a = scene.outline[i], b = scene.outline[i + 1 < pieces ? i + 1 : 0];
      float way = 1;
      if (a.y > b.y) {
        const Vec t = a;
        a = b;
        b = t;
        way = -1;
      }
      if (b.y <= y || a.y >= y + 1 || a.y == b.y) continue;
      if (!hit) memset(cover, 0, sizeof cover);
      hit = true;
      const float slope = (b.x - a.x) * quick::over(b.y - a.y);
      const float from = most(a.y, y), to = least(b.y, y + 1);
      float x0 = clamp(a.x + (from - a.y) * slope, 0, SCREEN_W - 0.01f), x1 = clamp(a.x + (to - a.y) * slope, 0, SCREEN_W - 0.01f);
      if (x0 > x1) {
        const float t = x0;
        x0 = x1;
        x1 = t;
      }
      left = least(left, x0);
      right = most(right, x1);
      const float tall = (to - from) * way;
      const int first = (int)x0, last = (int)x1;
      if (first == last) {
        const float part = first + 1 - (x0 + x1) * 0.5f;
        cover[first] += tall * part;
        cover[first + 1] += tall * (1 - part);
      } else {
        const float per = tall * quick::over(x1 - x0);
        float before = 0;
        for (int x = first; x <= last; x++) {  // the area to the right of the piece, pixel by pixel
          const float in = most(x0, x), out = least(x1, x + 1);
          const float gone = per * (out - in), here = gone * (x + 1 - (in + out) * 0.5f);
          cover[x] += here + before;
          before = gone - here;
        }
        cover[last + 1] += before;
      }
    }

    paintBack(scene, y, row);
    for (int i = 0; i < scene.behind; i++) paint(scene.shapes[i], y, row);
    if (hit) paintBody(scene, y, row, cover, left, right);
    for (int i = scene.behind; i < scene.count; i++) paint(scene.shapes[i], y, row);
  }

  void paintBack(const Scene &scene, int y, uint16_t *row) const {
    const uint16_t *even = back[y & 1 ? 3 : 0], *odd = back[y & 1 ? 1 : 2];
    const int cx = (int)scene.center.x, dy = y - (int)scene.center.y;
    int squared = cx * cx + dy * dy;
    int more = 1 - 2 * cx;  // to the square of the next pixel
    auto shade = [&](const uint16_t *of) {
      const int i = RAMP - 1 - (squared >> 8);
      squared += more;
      more += 2;
      return of[i < 0 ? 0 : i];
    };
    for (int x = 0; x < SCREEN_W; x += 2) {
      row[x] = shade(even);
      row[x + 1] = shade(odd);
    }
  }

  // Shaded as a dome: for a circle or an oval that is exact, and for all he makes of it it will do.
  void paintBody(const Scene &scene, int y, uint16_t *row, const float *cover, float left, float right) const {
    const uint16_t *even = ramp[y & 1 ? 3 : 0], *odd = ramp[y & 1 ? 1 : 2];
    const float v = clamp((y + 0.5f - (scene.top + scene.bottom) * 0.5f) * quick::over(most(1, (scene.bottom - scene.top) * 0.5f)), -1, 1);
    const float half = most(1, (right - left) * 0.5f), tall = 1 - v * v, wide = quick::root(tall);
    const int first = (int)left, last = least((int)right + 1, SCREEN_W - 1);
    const float du = quick::over(half);
    float u = (first + 0.5f - (left + right) * 0.5f) * du, sum = 0;
    for (int x = first; x <= last; x++, u += du) {
      sum += cover[x];
      const float covered = fabsf(sum);
      if (covered < 0.02f) continue;
      const float dome = tall * (1 - u * u), lit = scene.light.x * u * wide + scene.light.y * v;
      const float shade = 0.1f + 0.5f * dome + 0.2f * lit + 0.22f * lit * lit;
      const int i = (int)(shade * RAMP);
      const uint16_t c = (x & 1 ? odd : even)[i < 0 ? 0 : i >= RAMP ? RAMP - 1 : i];
      if (covered > 0.98f) row[x] = c;
      else put(row[x], c, (int)(covered * 32));
    }
  }

  void paint(const Shape &s, int y, uint16_t *row) const {
    if (y < s.top || y >= s.bottom) return;
    const uint16_t over = color[s.color];
    if (s.kind == Shape::LINE) {
      const float reach = s.r + 0.5f, inner = most(0, s.r - 0.5f);
      const Vec d = s.b - s.a;
      const float py = y + 0.5f - s.a.y;
      const float squared = dot(d, d), per = squared > 0.01f ? quick::over(squared) : 0;
      // Only the part of the line that is near this row can reach it.
      float from = 0, to = 1;
      if (fabsf(d.y) > 0.01f) {
        const float perY = quick::over(d.y), t = (py - reach) * perY, u = (py + reach) * perY;
        from = clamp(least(t, u), 0, 1);
        to = clamp(most(t, u), 0, 1);
      }
      const float x0 = d.x * from, x1 = d.x * to;
      const int first = (int)most(s.left, s.a.x + least(x0, x1) - reach), last = (int)least(s.right, s.a.x + most(x0, x1) + reach + 1);
      span(row, first, last, over, s.alpha, inner * inner, reach * reach, [&](int x) {
        const Vec p = {x + 0.5f - s.a.x, py}, off = p - d * clamp(dot(p, d) * per, 0, 1);
        return dot(off, off);
      }, [&](float away) { return least(1, reach - quick::root(away)); });
      return;
    }
    if (s.kind == Shape::RING) {  // only what lies between its two edges, left and right of the middle
      const float dy = y + 0.5f - s.a.y, out = s.b.x + s.r + 0.5f, in = s.b.x - s.r - 0.5f;
      const float wide = quick::root(most(0, out * out - dy * dy)), hole = in > 0 ? quick::root(most(0, in * in - dy * dy)) : 0;
      auto part = [&](float from, float to) {
        const int last = (int)clamp(to + 1, s.left, s.right);
        for (int x = (int)clamp(from, s.left, s.right); x < last; x++) {
          const float dx = x + 0.5f - s.a.x, off = fabsf(quick::root(dx * dx + dy * dy) - s.b.x);
          put(row[x], over, (int)(clamp(s.r + 0.5f - off, 0, 1) * s.alpha));
        }
      };
      if (hole < 1) return part(s.a.x - wide, s.a.x + wide);
      part(s.a.x - wide, s.a.x - hole);
      part(s.a.x + hole + 1, s.a.x + wide);
      return;
    }
    const float px = s.left + 0.5f - s.a.x, py = y + 0.5f - s.a.y;
    const float bb = most(0.01f, dot(s.b, s.b)), cc = most(0.01f, dot(s.c, s.c)), small = quick::root(least(bb, cc));
    // In units of the half axes, where the oval is a circle of size 1.
    const float perB = quick::over(bb), perC = quick::over(cc), soft = 0.5f * quick::over(small);
    const float u = (px * s.b.x + py * s.b.y) * perB, v = (px * s.c.x + py * s.c.y) * perC;
    const float du = s.b.x * perB, dv = s.c.x * perC, outer = 1 + soft, inner = most(0, 1 - soft);
    auto awayAt = [&](int x) {
      const float a = u + du * (x - s.left), b = v + dv * (x - s.left);
      return a * a + b * b;
    };
    if (s.kind == Shape::GLOW) {
      for (int x = s.left; x < s.right; x++) {
        const float away = awayAt(x);
        if (away < 1) put(row[x], over, (int)((1 - away) * (1 - away) * s.alpha));
      }
      return;
    }
    span(row, s.left, s.right, over, s.alpha, inner * inner, outer * outer, awayAt,
         [&](float away) { return (outer - quick::root(away)) * small; });
  }

  // Paint the part of a shape that is in this row. away(x) tells how far a pixel is from the middle,
  // squared: below solid it is all inside, from none on it is outside, and in between cover(away) of it is
  // covered. The shapes have no dents, so what is between two solid pixels is solid too.
  template <typename Away, typename Cover>
  static void span(uint16_t *row, int first, int last, uint16_t over, int alpha, float solid, float none, Away away, Cover cover) {
    auto edge = [&](int x) {  // returns false when it gets to the solid part
      const float a = away(x);
      if (a < solid) return false;
      if (a < none) put(row[x], over, (int)(cover(a) * alpha));
      return true;
    };
    while (first < last && edge(first)) first++;
    while (first < last && edge(last - 1)) last--;
    if (alpha >= 32)
      for (int x = first; x < last; x++) row[x] = over;
    else
      for (int x = first; x < last; x++) row[x] = blend(row[x], over, alpha);
  }
};

// ---------------------------------------------------------------------------------------------

class Simulation {
 public:
  explicit Simulation(uint32_t start = 12345) : seed(start ? start : 1) {
    for (int i = 0; i < SKIN; i++) {
      const float a = TAU * i / SKIN;
      around[i] = {cosf(a), sinf(a)};
      skin[i].place(center + around[i] * RADIUS);
    }
    for (Point &f : feeler) f.place(center + Vec{0, -RADIUS - 10});
    for (Bubble &b : bubbles) b = {{random(-0.5f, 0.5f), random(-0.6f, 0.5f)}, random(1.2f, 2.8f)};
  }

  // He is about to be shown again. What happened to the display meanwhile was not a knock, nor is the
  // press of the button that brought him here.
  void enter() {
    untouched = calm = 0;
    maybe = -1;
    moving = true;
  }

  // gx, gy, gz: the pull in g, in screen directions (z into the screen). turning: how fast the
  // display is being turned, in radians/s. button: whether it is down.
  void step(float dt, float gx, float gy, float gz, float turning, bool button) {
    time += dt;
    if (time > 100 * TAU) time -= 100 * TAU;  // everything using it repeats after that
    sense(dt, {gx, gy}, gz, turning, button);
    think(dt);
    moveHand(dt, button);
    // His world is much larger than the display, so he would hardly notice being shaken by a hand.
    // A knock does not throw him about, as it would be all that is seen of it: he jumps by himself.
    const Vec real = maybe >= 0 ? steady : Vec{gx, gy}, extra = (real - steady) * 1.4f;
    steady += (real - steady) * least(1, dt / 0.13f);
    const Vec swing = real + extra * least(1, 3 / most(0.01f, length(extra)));
    constexpr int PARTS = 2;
    for (int i = 0; i < PARTS; i++) physics(dt / PARTS, swing * GRAVITY);
    feel(dt);
    moveFace(dt);
    moveBits(dt);
  }

  void draw(Scene &s) const {
    s.clear();
    s.center = center;
    s.light = up * 0.86f + right * -0.5f;
    s.dizzy = clamp(dizzy, 0, 1);
    s.joy = joy;
    drawOutline(s);
    drawRipples(s);
    drawFeeler(s);
    s.bodyGoesHere();
    drawInside(s);
    drawFace(s);
    drawBits(s);
    drawHand(s);
  }

  const char *mood() const {
    static const char *const NAMES[] = {"falling", "idle", "looking", "hopping", "stretching", "watching",
                                        "coming",  "listening", "answering", "stroked", "squeezed", "dizzy"};
    return NAMES[doing];
  }

  // For testing.
  Vec at() const { return center; }
  float area() const { return size; }
  uint32_t knocks() const { return knockCount; }
  uint32_t answers() const { return answerCount; }

 private:
  enum Doing : uint8_t { FALL, IDLE, LOOK, HOP, STRETCH, WATCH, COME, LISTEN, ANSWER, STROKED, SQUEEZED, DIZZY };
  enum Eyes : uint8_t { OPEN, HAPPY, TIGHT, SWIRL };

  struct Point {
    Vec p, was;
    void place(Vec at) { p = was = at; }
    void push(Vec v) { was -= v; }  // changes the speed, by pixels per physics step
    Vec speed() const { return p - was; }
  };
  struct Bubble {
    Vec at;  // in his own directions, 1 being the skin
    float r;
  };
  struct Bit {  // a heart, or a drop of jelly
    Vec at, speed;
    float life, size;
    bool heart;
  };
  struct Face {
    float smile;    // -1 to 1
    float open;     // of the mouth, 0 to 1
    float wide;     // of the eyes, 1 = as usual
    float lids;     // 1 = open
    float blush;
    Vec gaze;       // -1 to 1
  };

  static constexpr float PER_STEP = 1 / 118.4f;  // s
  static constexpr float FEELER = 9;             // length of each half
  static constexpr float HAND = 15;
  static constexpr float CLOSER = 0.3f;          // how much larger he is at the glass
  static constexpr int MAX_KNOCKS = 8;

  Point skin[SKIN], feeler[2];
  Vec around[SKIN];                 // directions of the points when he is not turned
  Vec center = {86, 210}, velocity = {0, 0};  // pixels, pixels/s
  float size = 3.14159f * RADIUS * RADIUS;
  float halfWide = RADIUS, halfTall = RADIUS;  // his extent in his own directions
  Vec crown = {86, 170};            // the top of his head
  float hit = 0;                    // speed of the worst collision during this step, pixels/s
  bool grounded = false;
  float airborne = 0;               // s since he last stood on something

  float time = 0;
  uint32_t seed;
  Vec quick = {0, 1}, slow = {0, 1};  // the pull, smoothed over a short and a longer time
  Vec steady = {0, 1};                // the same for exaggerating what is on top of it
  float quickZ = 0, slowZ = 0;
  Vec down = {0, 1}, up = {0, -1}, right = {1, 0};  // up and right are his own directions
  float lean = 0, leaning = 0;      // angle of his up from the screen's, and how fast it changes
  bool lying = false;               // the display is flat, so nowhere is down
  float upset = 0;                  // how much the display is being shaken

  // Knocks
  Vec before = {0, 1};
  float beforeZ = 0, maybe = -1, untouched = 1;  // maybe: s since a jolt that could be a knock
  float strongest = 0, peak = 0, calm = 0, turned = 0;
  bool moving = false;              // the last jolt was no knock, and it has not been still since
  struct Lie {
    Vec p;
    float z;
  } lay = {{0, 1}, 0}, sum = {{0, 0}, 0};  // how it lay before the jolt, and since
  int samples = 0;
  bool wasDown = false;
  uint32_t knockCount = 0, answerCount = 0;
  float gaps[MAX_KNOCKS];
  int heard = 0, played = 0;
  float sinceKnock = 100, sincePlayed = 0, longest = 0;

  Doing doing = FALL;
  float since = 0, patience = 2;    // s spent on it, and until he does something else
  float tall = 1, wantTall = 1;     // his shape: more than 1 is stretched
  float near = 0;                   // how close he is to the glass
  float side = 1;
  bool jumped = false;
  float dizzy = 0, joy = 0, ouch = 0, flash = 0, fright = 0;
  float held = 0, stroke = 1;       // s the button has been down; progress of a stroke, 1 = none
  float squeezedFor = 0, depth = 0;  // how long the hand has been squeezing him, and how much, 0 to 1
  Vec under = {0, 0};               // where he was when that began
  int strokes = 0;
  float sinceStroke = 100;
  Vec hand = {86, -200};
  bool touching = false;            // whether the hand is on him

  Face face = {0.4f, 0, 1, 1, 0, {0, 0}};
  Eyes eyes = OPEN;
  Point faceAt = {{86, 210}, {86, 210}};
  float blink = 2;
  Bubble bubbles[5];
  Bit bits[14] = {};
  int nextBit = 0;
  struct Ripple {
    Vec at;
    float age;  // s
    Color color;
  } ripples[6] = {{{0, 0}, 9, WHITE}, {{0, 0}, 9, WHITE}, {{0, 0}, 9, WHITE}, {{0, 0}, 9, WHITE}, {{0, 0}, 9, WHITE}, {{0, 0}, 9, WHITE}};
  int nextRipple = 0;

  float random(float low, float high) {
    seed = seed * 1664525 + 1013904223;
    return low + (high - low) * (seed >> 8) * (1.0f / 16777216);
  }
  Vec own(Vec v) const { return right * v.x + up * v.y; }  // from his own directions to the screen's

  void start(Doing d) {
    doing = d;
    since = 0;
    jumped = false;
  }

  // -------------------------------------------------------------------------------------------
  // Senses

  void sense(float dt, Vec pull, float z, float turning, bool button) {
    quick += (pull - quick) * least(1, dt / 0.05f);
    slow += (pull - slow) * least(1, dt / 0.4f);
    quickZ += (z - quickZ) * least(1, dt / 0.05f);
    slowZ += (z - slowZ) * least(1, dt / 0.4f);
    upset = length(quick - slow) + fabsf(quickZ - slowZ) * 0.7f;
    const float g = length(slow);
    lying = lying ? g < 0.3f : g < 0.2f;
    if (!lying) down = slow * (1 / most(g, 0.01f));

    listen(dt, pull, z, turning, button);

    if (upset > 0.55f) dizzy = least(2.4f, dizzy + dt * upset * 1.1f);
    else dizzy = most(0, dizzy - dt * 0.55f);
  }

  // A knock is a jolt that is over at once: it can be several g and rattle the display for a tenth of a
  // second, but then that lies as it did before. While it is being shaken or turned it does not, so wait
  // a moment to see. Pressing the button jolts it as well. Measured on the board, with real knocks.
  void listen(float dt, Vec pull, float z, float turning, bool button) {
    const Vec d = pull - before;
    const float jolt = quick::root(dot(d, d) + (z - beforeZ) * (z - beforeZ));
    before = pull;
    beforeZ = z;
    if (button != wasDown) untouched = 0;
    wasDown = button;
    untouched += dt;
    sinceKnock += dt;
    strongest *= 1 - 3 * dt;

    if (maybe < 0) {
      if (jolt > QUIET || turning > 1) calm = 0;
      else calm += dt;
      if (calm > 0.08f) moving = false;
      if (jolt > most(KNOCK, strongest * 0.22f) && !moving && untouched > 0.15f) {
        maybe = 0;
        strongest = peak = jolt;
        lay = {slow, slowZ};
        sum = {{0, 0}, 0};
        turned = 0;
        samples = 0;
      }
      return;
    }
    maybe += dt;
    strongest = most(strongest, jolt);
    peak = most(peak, jolt);
    if (maybe > 0.04f) {  // it rattles about how it lies
      sum.p += pull;
      sum.z += z;
      turned += turning;
      samples++;
    }
    if (untouched < 0.15f) {
      maybe = -1;
    } else if (maybe > DECIDE) {
      const float per = 1.0f / samples;
      const Vec off = sum.p * per - lay.p;
      const float offZ = sum.z * per - lay.z;
      maybe = -1;
      calm = 0;
      if (dot(off, off) + offZ * offZ < 0.42f * 0.42f && turned * per < 2.2f && dizzy < 0.4f) {
        if (peak > (inRhythm() ? NEXT_KNOCK : FIRST_KNOCK)) knock();
      } else {
        moving = true;
      }
    }
  }
  static constexpr float KNOCK = 0.35f, QUIET = 0.15f;  // g within a frame
  // Handling the display jolts it by up to 1 g, and a knock by 2 to 7. Those after the first can be much
  // lighter, but then a knock is to be expected.
  static constexpr float FIRST_KNOCK = 1.3f, NEXT_KNOCK = 0.45f;
  bool inRhythm() const { return (doing == COME || doing == LISTEN) && sinceKnock < PAUSE; }
  static constexpr float DECIDE = 0.15f;                // s; two knocks are further apart

  void knock() {
    knockCount++;
    if (doing == DIZZY || doing == SQUEEZED) return;
    const bool first = sinceKnock > PAUSE || doing == ANSWER;
    if (first) heard = 0, longest = 0;
    if (heard < MAX_KNOCKS) gaps[heard++] = first ? 0 : sinceKnock;
    if (!first) longest = most(longest, sinceKnock);
    sinceKnock = 0;
    flash = 1;
    ripple({SCREEN_W / 2.0f, SCREEN_H / 2.0f}, WHITE);
    if (first && near < 0.3f) {
      fright = 0.35f;
      if (airborne == 0) leap(up * 130);
    }
    start(first ? COME : LISTEN);
  }
  static constexpr float PAUSE = 1.0f;  // s without a knock, which ends a rhythm at the latest
  // A quick rhythm is over sooner, so that he answers before the next one.
  float pause() const { return heard > 1 ? clamp(longest * 1.8f, 0.45f, PAUSE - 0.1f) : PAUSE; }

  // -------------------------------------------------------------------------------------------
  // Behaviour

  bool free() const { return doing >= IDLE && doing <= WATCH; }  // nothing special going on

  void think(float dt) {
    since += dt;
    patience -= dt;
    sinceStroke += dt;
    flash = most(0, flash - dt * 3);
    fright = most(0, fright - dt);
    ouch = most(0, ouch - dt);
    blink = blink < -0.11f ? random(1.2f, 4.5f) : blink - dt;

    if (dizzy > 0.75f && doing != DIZZY) start(DIZZY);
    if (free() && airborne > 0.22f && doing != HOP && !lying) start(FALL);

    Face want = {0.35f + 0.5f * joy, 0, 1, 1, 0.25f + 0.75f * joy, {0, 0}};
    Eyes wantEyes = OPEN;
    float wantNear = 0;
    wantTall = 1.02f + 0.025f * sinf(time * 2.3f);  // breathing

    switch (doing) {
      case FALL:
        want.smile = -0.2f;
        want.open = airborne > 0.1f ? 0.75f : 0.2f;
        want.wide = 1.18f;
        want.gaze = {0, -0.8f};
        if (airborne < 0.05f && since > 0.25f && length(velocity) < 60) start(IDLE);
        break;

      case IDLE:
        want.gaze = {0.25f * sinf(time * 0.7f), 0.1f};
        if (patience < 0) amuse();
        break;

      case LOOK:  // to one side, to the other, and at you
        want.gaze = {since < 0.9f ? side : since < 1.8f ? -side : 0, 0.15f};
        want.smile = since < 1.8f ? 0.1f : 0.7f;
        if (since > 2.6f) rest();
        break;

      case HOP: {
        want.gaze = {side * 0.8f, 0.3f};
        if (since < 0.2f) {
          wantTall = 0.72f;
        } else if (!jumped) {
          jumped = true;
          leap(up * random(215, 285) + right * (side * random(55, 100)));
        } else {
          wantTall = airborne > 0 ? 1.18f : 1;
          want.open = 0.35f;
          want.smile = 0.9f;
          if (since > 0.45f && airborne == 0) {
            if (random(0, 1) < 0.45f) start(HOP);
            else rest();
          }
        }
        break;
      }

      case STRETCH:
        wantTall = since < 1.3f ? 1.38f : 0.86f;
        if (since < 1.3f) {
          wantEyes = TIGHT;
          want.open = clamp(since * 1.5f, 0, 1);  // a yawn
          want.smile = 0;
        }
        if (since > 1.7f) rest();
        break;

      case WATCH:  // his feeler, which he can move
        want.gaze = {0.7f * sinf(since * 3.2f), 1};
        want.smile = 0.6f;
        want.wide = 1.08f;
        if (since > 3) rest();
        break;

      case COME:
      case LISTEN:
        wantNear = 1;
        want.wide = 1.22f;
        want.smile = 0.5f;
        want.gaze = {0, 0};
        if (heard > 1 && sinceKnock > pause()) {
          start(ANSWER);
          played = 0;
          sincePlayed = 0;
          answerCount++;
        } else if (sinceKnock > 2.6f) {
          rest();
        }
        break;

      case ANSWER:
        wantNear = 1;
        want.smile = 1;
        want.open = flash > 0.3f ? 0.7f : 0.1f;
        sincePlayed += dt;
        if (played < heard && sincePlayed >= gaps[played]) {
          played++;
          sincePlayed = 0;
          flash = 1;
          tall = 0.62f;
          // As high as he can and still be down for the next one.
          const float next = played < heard ? gaps[played] : 0.45f;
          leap(up * clamp(next * GRAVITY * 0.35f, 60, 150));
          ripple(center, CUFF);
        }
        if (played == heard) {
          wantEyes = sincePlayed > 0.3f ? HAPPY : OPEN;
          want.blush = 1;
          if (sincePlayed > 1.6f) rest();
        }
        break;

      case STROKED:
        wantEyes = HAPPY;
        want.smile = 1;
        want.blush = 1;
        wantTall = 1.06f + 0.04f * sinf(since * 14);
        joy = least(1, joy + dt * 0.7f);
        if (stroke >= 1 && sinceStroke > 0.9f) rest();
        break;

      case SQUEEZED:
        if (held > 0) {
          wantEyes = TIGHT;
          want.smile = -0.5f;
          want.open = 0.25f + 0.15f * sinf(since * 30);
          wantTall = 0.8f;
        } else if (!jumped) {  // let go
          jumped = true;
          since = 0;
          leap(up * (60 + 190 * clamp(squeezedFor, 0, 1)));
        } else {
          want.wide = 1.25f;
          want.open = 0.8f;
          want.smile = 0.8f;
          wantTall = 1.15f;
          if (since > 0.5f && airborne == 0) rest();
        }
        break;

      case DIZZY:
        wantEyes = SWIRL;
        want.smile = -0.3f + 0.4f * sinf(time * 5);
        want.open = 0.25f;
        wantTall = 0.95f;
        if (dizzy < 0.05f) rest();
        break;
    }

    if (doing != STROKED) joy = most(0, joy - dt * 0.12f);
    if (fright > 0) {
      wantEyes = OPEN;
      want.wide = 1.35f;
      want.open = 0.5f;
      want.smile = 0;
    }
    if (ouch > 0 && wantEyes != SWIRL) {
      wantEyes = TIGHT;
      want.smile = -0.6f;
      want.open = 0.3f;
    }
    // Sliding down is not what he had in mind.
    const float gliding = dot(velocity, right);
    if (free() && doing != HOP && fabsf(gliding) > 70 && airborne < 0.1f) {
      want.gaze = {gliding > 0 ? 1.0f : -1.0f, -0.3f};
      want.wide = 1.2f;
      want.smile = -0.5f;
    }
    if (blink < 0 && wantEyes == OPEN && fright <= 0) want.lids = 0;

    const float ease = least(1, dt * 13);
    eyes = wantEyes;
    face.smile += (want.smile - face.smile) * ease;
    face.open += (want.open - face.open) * least(1, dt * 20);
    face.wide += (want.wide - face.wide) * least(1, dt * 20);
    face.lids += (want.lids - face.lids) * least(1, dt * 45);
    face.blush += (want.blush - face.blush) * least(1, dt * 5);
    face.gaze += (want.gaze - face.gaze) * ease;
    near += (wantNear - near) * least(1, dt * 7);
    tall += (wantTall - tall) * least(1, dt * 16);
  }

  void rest() {
    start(IDLE);
    patience = random(1.2f, 3.5f);
  }

  void amuse() {
    side = random(0, 1) < 0.5f ? -1 : 1;
    // Rather towards where there is room.
    const float room = dot(Vec{SCREEN_W / 2.0f, SCREEN_H / 2.0f} - center, right);
    if (fabsf(room) > 18) side = room > 0 ? 1 : -1;
    const float r = random(0, 1);
    start(r < 0.3f ? LOOK : r < 0.68f ? HOP : r < 0.84f ? STRETCH : WATCH);
  }

  void leap(Vec speed) {  // pixels/s
    for (Point &s : skin) s.push(speed * PER_STEP * (lying ? 0.3f : 1));
  }

  // -------------------------------------------------------------------------------------------
  // The hand

  void moveHand(float dt, bool button) {
    if (button && held == 0) {
      stroke = 0;
      side = -side;
      strokes = sinceStroke < 2.5f ? strokes + 1 : 1;
      sinceStroke = 0;
      if (doing != DIZZY) start(STROKED);
    }
    held = button ? held + dt : 0;
    const bool pressing = held > 0.32f;
    if (pressing && doing != SQUEEZED) {
      start(SQUEEZED);
      under = center;
      depth = 0;
    }
    if (pressing) {
      stroke = 1;
      squeezedFor = held - 0.3f;
      // Down until he cannot get any flatter, which is sooner in a corner.
      const float left = size / (3.14159f * RADIUS * RADIUS);
      depth = clamp(depth + dt * (left > 0.95f ? 0.9f : left > 0.9f ? 0 : (left - 0.9f) * 45), 0, 1);
    }

    // Where it is going, in his own directions from his centre. A stroke follows his head.
    Vec to = {side * 60, 420};
    float speed = 4;
    touching = false;
    if (pressing) {
      to = {dot(under - center, right), RADIUS * mix(1, 0.4f, depth) + HAND};
      speed = 16;
      touching = true;
    } else if (stroke < 1) {
      stroke = least(1, stroke + dt / 0.62f);
      const float x = side * mix(-1.05f, 1.05f, stroke * stroke * (3 - 2 * stroke));
      to = {x * RADIUS, RADIUS * 0.98f * quick::root(most(0.05f, 1 - x * x * 0.62f)) + HAND - 7};
      speed = 26;
      touching = true;
      if (stroke >= 1) {
        sinceStroke = 0;
        for (int i = 0; i < (strokes > 2 ? 3 : 1); i++)
          throwBit(crown + own({random(-16, 16), 6}), own({random(-26, 26), random(38, 62)}), true);
      }
    }
    const Vec target = center + own(to);
    // It comes out of nowhere, so start it just outside of the picture.
    if (touching && length(hand - target) > 130) hand = center + own({-side * 60, halfTall + 80});
    hand += (target - hand) * least(1, dt * speed);
  }

  // Flat on top of him, with a little give to the sides.
  void pressDown(Point &s) {
    const Vec d = s.p - hand;
    const float x = dot(d, right), over = dot(d, up) + HAND + x * x * 0.005f;
    if (over <= 0 || fabsf(x) > 90) return;
    s.p -= up * (over * 0.5f);
    s.was -= up * (over * 0.4f);
  }

  static void pushAway(Point &s, Vec from, float r, float firm) {
    const Vec d = s.p - from;
    const float away = length(d);
    if (away >= r || away < 0.01f) return;
    const Vec fix = d * ((r - away) * quick::over(away) * firm);
    s.p += fix;
    s.was += fix * 0.8f;
  }

  // -------------------------------------------------------------------------------------------
  // Physics

  void physics(float dt, Vec pull) {
    const Vec fallBy = pull * (dt * dt);
    Vec middle = {0, 0}, going = {0, 0};
    for (const Point &s : skin) {
      middle += s.p;
      going += s.speed();
    }
    middle = middle * (1.0f / SKIN);
    going = going * (1.0f / SKIN);

    // How far the ring has turned since the start.
    float along = 0, across = 0;
    for (int i = 0; i < SKIN; i++) {
      const Vec d = skin[i].p - middle;
      along += dot(around[i], d);
      across += cross(around[i], d);
    }
    const float per = 1 / most(0.01f, quick::root(along * along + across * across));
    along *= per;
    across *= per;

    const float big = RADIUS * (1 + CLOSER * near), wide = big / tall, high = big * tall;
    for (int i = 0; i < SKIN; i++) {
      Point &s = skin[i];
      const Vec a = around[i], d = {a.x * along - a.y * across, a.x * across + a.y * along};
      const float x = dot(d, right), y = dot(d, up);
      const Vec goal = middle + own({x * wide * (1 - 0.14f * y), y * high});  // a little like a pear
      Vec v = s.speed();
      v += (going - v) * 0.045f;  // the wobble dies down, his way through the air does not
      s.was = s.p;
      s.p += v * 0.9992f + fallBy + (goal - s.p) * 0.016f;
    }

    if (lying || touching) {
      // Seen from above he glides to a stop, near the middle. Under the hand he stays put.
      const Vec to = lying ? Vec{SCREEN_W / 2.0f, SCREEN_H / 2.0f} - middle : right * (doing == SQUEEZED ? dot(under - middle, right) * 60 : 0);
      const Vec change = to * (1.2f * dt * dt) - (lying ? going * 0.02f : right * (dot(going, right) * 0.05f));
      for (Point &s : skin) s.push(change);
    }

    const float want = 3.14159f * big * big, link = TAU * big / SKIN * 0.97f;
    for (int pass = 0; pass < 4; pass++) {
      for (int i = 0; i < SKIN; i++) {
        Point &a = skin[i], &b = skin[(i + 1) % SKIN];
        const Vec d = b.p - a.p;
        const float l = most(0.01f, length(d));
        const Vec fix = d * ((l - link) * quick::over(l) * (l > link ? 0.16f : 0.3f));
        a.p += fix;
        b.p -= fix;
      }
      // Blow him up, or let some out, until he is as large as he should be.
      float twice = 0, rim = 0;
      for (int i = 0; i < SKIN; i++) {
        const Vec a = skin[i].p, b = skin[(i + 1) % SKIN].p;
        twice += cross(a, b);
        rim += length(b - a);
      }
      const float out = clamp((want - twice * 0.5f) / most(1, rim), -3, 3) * 0.8f;
      Vec last = skin[SKIN - 1].p, here = skin[0].p;
      const Vec start = here;
      for (int i = 0; i < SKIN; i++) {
        const Vec next = i + 1 < SKIN ? skin[i + 1].p : start, d = next - last;
        skin[i].p += Vec{d.y, -d.x} * (out * quick::over(most(0.01f, length(d))));
        last = here;
        here = next;
      }
      if (doing == SQUEEZED && held > 0)
        for (Point &s : skin) pressDown(s);
      else if (touching)
        for (Point &s : skin) pushAway(s, hand, HAND, 0.7f);
      for (Point &s : skin) wall(s, 1);
    }
    bump(pull);
    if (touching)
      for (Point &f : feeler) pushAway(f, hand, HAND + 3, 0.5f);

    // The feeler is a springy stalk on top of his head.
    crown = edge(middle, up);
    const float swing = doing == WATCH ? 0.9f * sinf(since * 3.2f) : 0;
    const Vec stalk = own({sinf(swing), cosf(swing)});
    for (int i = 0; i < 2; i++) {
      Point &f = feeler[i];
      const Vec v = f.speed() * 0.975f;
      f.was = f.p;
      f.p += v + fallBy * 0.5f + (crown + stalk * (FEELER * (i + 1)) - f.p) * 0.035f;
    }
    for (int pass = 0; pass < 3; pass++) {
      Vec root = crown;
      for (Point &f : feeler) {
        const Vec d = f.p - root;
        f.p = root + d * (FEELER * quick::over(most(0.01f, length(d))));
        root = f.p;
      }
    }
    for (Point &f : feeler) wall(f, 4);
  }

  static void wall(Point &s, float r) {
    s.p = {clamp(s.p.x, r, SCREEN_W - r), clamp(s.p.y, r, SCREEN_H - r)};
  }

  // What the walls do to the speed of the skin that touches them.
  void bump(Vec pull) {
    int standing = 0;
    for (Point &s : skin) {
      Vec v = s.speed();
      auto side = [&](float p, float low, float high, float &into, float &past, Vec inward) {
        if (p > low + 0.01f && p < high - 0.01f) return;
        const float sign = p <= low + 0.01f ? 1 : -1;
        if (into * sign < 0) {
          hit = most(hit, -into * sign / PER_STEP);
          into *= -0.12f;
        }
        const float press = -dot(pull, inward) * sign, slide = fabsf(cross(pull, inward));
        if (-dot(down, inward) * sign > 0.5f) standing++;
        // He holds on to the ground, unless it is too steep or he is too fast.
        const bool holds = press > 0 && slide < press * 0.5f && fabsf(past) < 1.1f;
        past *= holds ? 0.25f : 0.955f;
      };
      side(s.p.x, 1, SCREEN_W - 1, v.x, v.y, {1, 0});
      side(s.p.y, 1, SCREEN_H - 1, v.y, v.x, {0, 1});
      s.was = s.p - v;
    }
    grounded = standing > 1;
  }

  // Where a line from the middle in some direction comes out of him.
  Vec edge(Vec middle, Vec way) const {
    for (int i = 0; i < SKIN; i++) {
      const Vec a = skin[i].p - middle, b = skin[(i + 1) % SKIN].p - middle;
      const float ax = cross(way, a), bx = cross(way, b);
      if ((ax > 0) == (bx > 0) || dot(a, way) + dot(b, way) < 0) continue;
      return middle + mix(a, b, ax / (ax - bx));
    }
    return middle + way * RADIUS;
  }

  // Find out what became of him.
  void feel(float dt) {
    Vec middle = {0, 0}, going = {0, 0};
    for (const Point &s : skin) {
      middle += s.p;
      going += s.speed();
    }
    center = middle * (1.0f / SKIN);
    velocity = going * (1.0f / SKIN / PER_STEP);
    float twice = 0, wide = 0, high = 0;
    for (int i = 0; i < SKIN; i++) {
      const Vec d = skin[i].p - center;
      twice += cross(skin[i].p, skin[(i + 1) % SKIN].p);
      wide = most(wide, fabsf(dot(d, right)));
      high = most(high, fabsf(dot(d, up)));
    }
    size = twice * 0.5f;
    halfWide = wide;
    halfTall = high;
    airborne = grounded || lying ? 0 : airborne + dt;

    if (hit > 330 && doing != SQUEEZED) {
      if (ouch <= 0)
        for (int i = 0; i < 4; i++)
          throwBit(center - up * (halfTall * 0.8f) + right * random(-halfWide, halfWide), own({random(-90, 90), random(60, 190)}), false);
      ouch = clamp(hit / 1300, 0.2f, 0.6f);
    }
    hit = 0;
  }

  void moveFace(float dt) {
    // He turns to have his head up, but takes a moment and goes too far.
    const float want = atan2f(-down.x, down.y);
    float off = want + (doing == DIZZY ? 0.22f * sinf(time * 5) : 0) - lean;
    while (off > TAU / 2) off -= TAU;
    while (off < -TAU / 2) off += TAU;
    leaning += (off * 85 - leaning * 10) * dt;
    lean += leaning * dt;
    if (lean > TAU / 2) lean -= TAU;
    if (lean < -TAU / 2) lean += TAU;
    up = {sinf(lean), -cosf(lean)};
    right = {-up.y, up.x};

    // The face hangs in the jelly, and follows it a little later.
    const Vec v = faceAt.speed(), home = center + own({face.gaze.x * 5, halfTall * 0.12f + face.gaze.y * 3});
    faceAt.was = faceAt.p;
    faceAt.p += v * 0.78f + (home - faceAt.p) * 0.16f + velocity * (dt * 0.2f);
    const Vec d = faceAt.p - home;
    const float l = length(d), most = 9;
    if (l > most) faceAt.p = home + d * (most / l);
  }

  void throwBit(Vec at, Vec speed, bool heart) {
    bits[nextBit] = {at, speed, heart ? 1.3f : 0.7f, heart ? random(3.2f, 4.8f) : random(1.6f, 3.4f), heart};
    nextBit = (nextBit + 1) % (sizeof bits / sizeof *bits);
  }

  // A ring on the glass that spreads from there.
  void ripple(Vec at, Color color) {
    ripples[nextRipple] = {at, 0, color};
    nextRipple = (nextRipple + 1) % (sizeof ripples / sizeof *ripples);
  }

  void moveBits(float dt) {
    for (Ripple &r : ripples) r.age += dt;
    for (Bit &b : bits) {
      if (b.life <= 0) continue;
      b.life -= dt;
      if (b.heart) b.speed = b.speed * (1 - 0.9f * dt) + right * (cosf(time * 6 + b.size * 9) * 90 * dt);
      else b.speed += quick * (GRAVITY * 0.7f * dt);
      b.at += b.speed * dt;
    }
    for (Bubble &b : bubbles) {  // they rise, and begin again
      b.at.y += dt * (0.05f + 0.05f * b.r) * (lying ? 0.2f : 1);
      b.at.x += dt * 0.05f * sinf(time * 2 + b.r * 7);
      if (dot(b.at, b.at) > 0.6f && b.at.y > 0) b = {{random(-0.5f, 0.5f), random(-0.6f, -0.5f)}, random(1.2f, 2.8f)};
    }
  }

  // -------------------------------------------------------------------------------------------
  // Drawing

  void drawOutline(Scene &s) const {
    s.top = 1e9f;
    s.bottom = -1e9f;
    for (int i = 0; i < SKIN; i++) {
      const Vec a = skin[(i + SKIN - 1) % SKIN].p, b = skin[i].p, c = skin[(i + 1) % SKIN].p, d = skin[(i + 2) % SKIN].p;
      for (int k = 0; k < SMOOTH; k++) {
        const float t = (float)k / SMOOTH, t2 = t * t, t3 = t2 * t;  // Catmull-Rom
        Vec &o = s.outline[i * SMOOTH + k];
        o = (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * t2 + (b * 3 - a - c * 3 + d) * t3) * 0.5f;
        s.top = least(s.top, o.y);
        s.bottom = most(s.bottom, o.y);
      }
    }
  }

  void drawFeeler(Scene &s) const {
    const Vec tip = feeler[1].p;
    const float r = 4.6f + 2 * flash;
    s.glow(tip, 17 + 16 * flash, CUFF, 9 + (int)(16 * flash));
    const Vec root = crown - up * 3;
    s.line(root, mix(root, feeler[0].p, 0.6f), 2.6f, DEEP);
    s.line(mix(root, feeler[0].p, 0.6f), mix(feeler[0].p, tip, 0.4f), 2.2f, DEEP);
    s.line(mix(feeler[0].p, tip, 0.4f), tip, 1.9f, DEEP);
    s.disc(tip, r, CUFF);
    s.disc(tip + s.light * (r * 0.35f), r * 0.32f, WHITE, 24);
  }

  void drawInside(Scene &s) const {
    for (const Bubble &b : bubbles) {
      const Vec at = center + own({b.at.x * halfWide, b.at.y * halfTall});
      s.disc(at, b.r, LIGHT, 12);
      s.disc(at + s.light * (b.r * 0.4f), b.r * 0.4f, WHITE, 16);
    }
    // Two lights that the skin mirrors.
    const Vec x = right, y = up;
    const Vec shine = mix(center, edge(center, own({-0.63f, 0.777f})), 0.8f);
    const Vec tilt = x * 0.88f + y * 0.47f, over = {tilt.y, -tilt.x};
    s.oval(shine, tilt * (halfWide * 0.2f), over * (halfTall * 0.085f), WHITE, 21);
    s.disc(mix(center, edge(center, own({-0.92f, 0.39f})), 0.82f), 2.2f, WHITE, 17);
  }

  void drawFace(Scene &s) const {
    // Squeezed jelly has a squeezed face, but less so.
    const float usual = RADIUS * (1 + CLOSER * near);
    const float sx = mix(1, halfWide / usual, 0.65f), sy = mix(1, halfTall / usual, 0.65f), close = 1 + (CLOSER + 0.04f) * near;
    auto at = [&](float x, float y) { return faceAt.p + own({x * sx * close, y * sy * close}); };
    const Vec x = right * (sx * close), y = up * (sy * close);
    const Vec shift = {face.gaze.x * 1.5f, face.gaze.y};

    const int blush = (int)(face.blush * 20);
    for (int e = -1; e <= 1; e += 2) s.oval(at(e * 21 + shift.x, -5), x * 5.5f, y * 3.4f, BLUSH, blush);

    for (int e = -1; e <= 1; e += 2) {
      const float ex = e * 10.5f + shift.x, ey = 3 + shift.y;
      if (eyes == HAPPY) {
        bow(s, at(ex, ey + 3.5f), x * 6, y * -5.5f, 1.7f);
      } else if (eyes == TIGHT) {
        s.line(at(ex + e * 5, ey + 5), at(ex - e * 4, ey), 1.7f, INK);
        s.line(at(ex - e * 4, ey), at(ex + e * 5, ey - 5), 1.7f, INK);
      } else {
        const float r = 9.2f * mix(1, face.wide, 0.9f), lids = most(0.12f, face.lids);
        if (face.lids < 0.2f) {
          s.line(at(ex - 7, ey), at(ex + 7, ey), 1.6f, INK);
          continue;
        }
        s.oval(at(ex, ey), x * (r + 1), y * ((r * 1.1f + 1) * lids), DEEP, 20);
        s.oval(at(ex, ey), x * r, y * (r * 1.1f * lids), WHITE);
        if (eyes == SWIRL) {
          for (int k = 0; k < 9; k++) {  // a spiral, one turning each way
            const float a = e * (time * 9 + k * 0.75f), b = e * (time * 9 + (k + 1) * 0.75f), far = 0.75f + k * 0.72f;
            s.line(at(ex + cosf(a) * far, ey + sinf(a) * far), at(ex + cosf(b) * (far + 0.72f), ey + sinf(b) * (far + 0.72f)), 0.8f, INK);
          }
          continue;
        }
        const float p = 5.9f + 0.7f * joy;
        const Vec look = {ex + clamp(face.gaze.x, -1, 1) * 3 - e * 0.9f, ey + clamp(face.gaze.y, -1, 1) * 3.4f};
        s.oval(at(look.x, look.y), x * p, y * (p * 1.08f * lids), INK);
        s.oval(at(look.x - 1.9f, look.y + 2.4f), x * 2.1f, y * (2.1f * lids), WHITE);
        s.oval(at(look.x + 2.1f, look.y - 2.3f), x * 1, y * lids, WHITE, 22);
      }
    }

    // The mouth is a bow, or what is open below it.
    const float my = -9.5f + shift.y, w = 5.2f + 1.6f * most(0, face.smile);
    if (face.open > 0.12f) {
      const float o = face.open;
      const Vec m = at(shift.x, my - 1.5f);
      s.oval(m, x * (2.6f + 3.2f * o), y * (0.8f + 5 * o), MOUTH);
      if (o > 0.3f) s.oval(at(shift.x, my - 1.5f - 3 * o), x * (1.8f + 1.9f * o), y * (1.8f * o), TONGUE);
    } else {
      bow(s, at(shift.x, my - face.smile * 2.2f), x * w, y * (face.smile * 4.4f), 1.35f);
    }
  }

  // A line through at, which has gone up by rise when it is wide away to either side.
  static void bow(Scene &s, Vec at, Vec wide, Vec rise, float r) {
    Vec last = at - wide + rise;
    for (int k = 1; k <= 6; k++) {
      const float t = k / 3.0f - 1;
      const Vec next = at + wide * t + rise * (t * t);
      s.line(last, next, r, INK);
      last = next;
    }
  }

  void drawRipples(Scene &s) const {
    constexpr float LASTS = 0.7f;
    for (const Ripple &r : ripples) {
      const float t = r.age / LASTS;
      if (t < 1) s.ring(r.at, 12 + 140 * t * (2 - t), 3.2f - 2 * t, r.color, (int)(28 * (1 - t)));
    }
  }

  void drawBits(Scene &s) const {
    for (const Bit &b : bits) {
      if (b.life <= 0) continue;
      const int alpha = (int)(32 * least(1, b.life * 3));
      if (b.heart) {
        const float r = b.size * least(1, (1.3f - b.life) * 8);
        const Vec tip = b.at + own({0, -r * 1.15f});
        s.line(tip, b.at + own({-r * 0.62f, r * 0.35f}), r * 0.66f, HEART, alpha);
        s.line(tip, b.at + own({r * 0.62f, r * 0.35f}), r * 0.66f, HEART, alpha);
      } else {
        s.disc(b.at, b.size, BODY, alpha);
        s.disc(b.at + s.light * (b.size * 0.4f), b.size * 0.3f, WHITE, alpha / 2);
      }
    }
  }

  // A glove, fingers towards him.
  void drawHand(Scene &s) const {
    const Vec h = hand;
    if (h.x < -50 || h.x > SCREEN_W + 50 || h.y < -50 || h.y > SCREEN_H + 50) return;
    auto at = [&](float x, float y) { return h + own({x * side, y}); };
    s.line(at(0, 24), at(0, 400), 10.5f, INK);
    s.line(at(0, 24), at(0, 400), 9, CUFF);
    for (int pass = 0; pass < 2; pass++) {  // an outline first
      const float more = pass ? 0 : 1.5f;
      const uint8_t c = pass ? GLOVE : INK;
      s.line(at(-3, 15), at(3, 15), 9.5f + more, c);
      for (int k = 0; k < 3; k++) s.line(at(-8 + k * 8, 8), at(-9 + k * 9, -7 + fabsf(k - 1.0f) * 2), 4.6f + more, c);
      s.line(at(-10, 14), at(-17, 6), 4 + more, c);  // the thumb
    }
    for (int k = 0; k < 2; k++) s.line(at(-4 + k * 8, 8), at(-4.5f + k * 9, 1), 0.7f, INK, 14);
  }
};

}  // namespace pet
