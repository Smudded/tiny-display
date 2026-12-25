// A boat for the liquid: a rowing boat, a sailing boat, a cruise ship or a yellow submarine. Plain
// C++, so it also runs on a computer.
//
// It is a stiff body that feels the liquid at a few places along its hull: what is wet is lifted
// against gravity and dragged along with the flow, and drags the liquid along a little in return. So
// it rides the waves, capsizes, rights itself again, and lies on the ground when there is nothing to
// float on. The submarine weighs nothing in the liquid, and keeps to a depth of its choice instead.
//
// Lengths are in pixels and y points down the screen. What belongs to the boat is given in its own
// directions instead: x ahead and y up, from the middle of its waterline.
#pragma once
#include "liquid.h"

namespace boat {

using liquid::SCREEN_H;
using liquid::SCREEN_W;

enum Kind : uint8_t { NONE, ROWING, SAILING, CRUISE, SUBMARINE, KINDS };  // stored in flash

constexpr float CELL = (float)SCREEN_W / liquid::VIEW_X;  // pixels
constexpr float GRAVITY = liquid::GRAVITY * CELL;         // pixels/s^2 for 1 g
constexpr float TAU = 6.2831853f;

struct Vec {
  float x, y;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s}; }
inline void operator+=(Vec &a, Vec b) { a = a + b; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y; }
inline float cross(Vec a, Vec b) { return a.x * b.y - a.y * b.x; }
inline float length(Vec a) { return sqrtf(dot(a, a)); }
inline float least(float a, float b) { return a < b ? a : b; }
inline float most(float a, float b) { return a > b ? a : b; }
inline float clamp(float x, float low, float high) { return x < low ? low : x > high ? high : x; }

// How much liquid there is at a place on the screen, as in liquid::Field.
inline float amountAt(const liquid::Field &f, Vec p) {
  constexpr float PER = 2 / CELL, START = 2 * liquid::MARGIN + 0.5f;
  const float x = clamp(START + p.x * PER, 0, liquid::FX - 1.01f), y = clamp(START + p.y * PER, 0, liquid::FY - 1.01f);
  const int cx = (int)x, cy = (int)y;
  const float tx = x - cx, ty = y - cy;
  const uint8_t *a = f.amount + cy * liquid::FX + cx, *b = a + liquid::FX;
  return (a[0] * (1 - tx) + a[1] * tx) * (1 - ty) + (b[0] * (1 - tx) + b[1] * tx) * ty;
}

struct Puff {  // of smoke, or a bubble
  Vec at;
  float r, life;  // life goes from 1 to 0
};

// All that it takes to draw it.
struct View {
  static constexpr int PUFFS = 7;
  Kind kind;
  Vec at, ahead, up;  // ahead is shorter while it turns round
  float phase;        // of whatever moves on it, in radians
  Puff puffs[PUFFS];
};

class Simulation {
 public:
  // To be called after the liquid's step. field: how that was drawn.
  void step(float dt, Kind wanted, float gx, float gy, liquid::Simulation &water, const liquid::Field &field) {
    if (wanted != kind) launch(wanted);
    if (kind == NONE) return;
    phase += dt * (kind == ROWING ? 2.6f : kind == SUBMARINE ? 9 : 2);
    if (phase > TAU) phase -= TAU;
    clock += dt;
    if (clock > 20 * TAU) clock -= 20 * TAU;
    const Vec pull = {gx, gy};
    const float g = length(pull);
    if (g > 0.25f) sky = pull * (-1 / g);
    steer(dt);
    constexpr int PARTS = 2;
    for (int i = 0; i < PARTS; i++) move(dt / PARTS, pull, water, field);
    stir(water);
    puff(dt, field);
  }

  void draw(View &v) const {
    v.kind = kind;
    v.at = at;
    v.up = up();
    v.ahead = Vec{-v.up.y, v.up.x} * facing;
    v.phase = phase;
    memcpy(v.puffs, puffs, sizeof puffs);
  }

  // For testing.
  Vec place() const { return at; }
  float wetness() const { return wet; }
  float list() const { return acosf(clamp(dot(up(), sky), -1, 1)); }  // away from upright, in radians

 private:
  struct Hull {
    float half, draft, deck;  // half its length, and how far it reaches down and up
    float top, mast;          // the highest point, and where along the boat that is
    float thrust;             // pixels/s^2
  };
  static const Hull &hull(Kind k) {
    static const Hull HULLS[KINDS] = {{1, 1, 1, 1, 0, 0},       {27, 8, 8, 31, 0, 60}, {29, 9, 6, 60, 1, 65},
                                      {44, 10, 10, 33, -4, 45}, {32, 12, 10, 24, 1, 60}};
    return HULLS[k];
  }

  Kind kind = NONE;
  Vec at = {86, 60}, speed = {0, 0};
  float angle = 0, spin = 0;         // clockwise from upright on the screen
  Vec sky = {0, -1};                 // away from gravity
  float heading = 1, facing = 1;     // which way it goes, and how far it has turned to that
  float sinceTurn = 0;
  float wet = 0, depth = 40, column = 80;
  float phase = 0, clock = 0, untilPuff = 0;
  Puff puffs[View::PUFFS] = {};
  int nextPuff = 0;

  Vec up() const { return {sinf(angle), -cosf(angle)}; }
  Vec own(Vec v) const {
    const Vec u = up();
    return Vec{-u.y, u.x} * v.x + u * v.y;
  }

  void launch(Kind k) {
    kind = k;
    at = Vec{SCREEN_W / 2.0f, SCREEN_H / 2.0f} + sky * 40;
    speed = {0, 0};
    angle = atan2f(sky.x, -sky.y);
    spin = 0;
    wet = 0;
    for (Puff &p : puffs) p.life = 0;
  }

  // How far it is to the edge of the screen.
  static float room(Vec from, Vec way) {
    float t = 1000;
    if (way.x > 0.01f) t = least(t, (SCREEN_W - from.x) / way.x);
    if (way.x < -0.01f) t = least(t, -from.x / way.x);
    if (way.y > 0.01f) t = least(t, (SCREEN_H - from.y) / way.y);
    if (way.y < -0.01f) t = least(t, -from.y / way.y);
    return most(0, t);
  }

  void steer(float dt) {
    sinceTurn += dt;
    const Vec side = Vec{-sky.y, sky.x} * heading;
    const float ahead = room(at, side), behind = room(at, side * -1);
    if (sinceTurn > 5 && ahead < hull(kind).half + 12 && behind > ahead + 8) {
      heading = -heading;
      sinceTurn = 0;
    }
    facing += clamp(heading - facing, -2.2f * dt, 2.2f * dt);
  }

  void move(float dt, Vec pull, const liquid::Simulation &water, const liquid::Field &field) {
    const Hull &h = hull(kind);
    const float inertia = h.half * h.half * 0.4f;  // per mass
    const Vec weight = pull * GRAVITY;
    const float g = least(1.5f, length(pull));
    const bool dives = kind == SUBMARINE;
    Vec force = weight;
    float torque = 0, sum = 0;
    for (int i = 0; i < SAMPLES; i++) {
      const Vec r = own(sample(i));
      const Vec p = at + r;
      const float s = clamp((amountAt(field, p) - 28) / 74, 0, 1);
      if (s == 0) continue;
      sum += s;
      Vec push = weight * (-s * (dives ? 1 : 2));
      float fx, fy;
      water.flow(p.x / CELL + 1 + liquid::MARGIN, p.y / CELL + 1 + liquid::MARGIN, fx, fy);
      const Vec past = Vec{fx, fy} * CELL - (speed + Vec{-r.y, r.x} * spin);
      push += past * (s * 3.5f);
      force += push * (1.0f / SAMPLES);
      torque += cross(r, push) * (1.0f / SAMPLES);
    }
    wet = sum / SAMPLES;

    const Vec u = up();
    const float off = atan2f(cross(u, sky), dot(u, sky));
    if (wet > 0.05f) {
      // Its keel, or whatever is heavy down there.
      torque += inertia * (off * 26 * g - spin * 2.5f) * least(1, wet * 2.5f);
      if (dot(u, sky) > 0.5f) force += Vec{-u.y, u.x} * (facing * h.thrust * least(1, wet * 2));
    } else {
      torque += inertia * off * 9 * g;
    }
    if (dives && wet > 0.6f) {
      // Up and down for a change, as far as there is liquid.
      const float above = reach(field, sky), below = reach(field, sky * -1);
      const float ease = least(1, dt * 4);
      depth += (above - depth) * ease;
      column += (above + below - column) * ease;
      const float want = clamp(column * (0.5f + 0.26f * sinf(clock * 0.4f)), least(26, column * 0.5f), most(26, column - 16));
      force += sky * ((depth - want) * 5 - dot(speed, sky) * 2);
    }

    speed += force * dt;
    speed = speed * (1 - 0.25f * dt);
    spin = clamp((spin + torque / inertia * dt) * (1 - 0.5f * dt), -9, 9);
    const float fast = length(speed);
    if (fast > 600) speed = speed * (600 / fast);
    at += speed * dt;
    angle += spin * dt;
    if (angle > TAU / 2) angle -= TAU;
    if (angle < -TAU / 2) angle += TAU;

    const Vec corners[] = {{-h.half, h.deck}, {h.half, h.deck}, {-h.half * 0.7f, -h.draft}, {h.half * 0.7f, -h.draft}, {h.mast * facing, h.top}};
    for (const Vec &c : corners) {
      const Vec r = own(c), p = at + r;
      hit(r, {1, 0}, -p.x, inertia);
      hit(r, {-1, 0}, p.x - SCREEN_W, inertia);
      hit(r, {0, 1}, -p.y, inertia);
      hit(r, {0, -1}, p.y - SCREEN_H, inertia);
    }
    at = {clamp(at.x, 2, SCREEN_W - 2), clamp(at.y, 2, SCREEN_H - 2)};
  }

  static constexpr int SAMPLES = 10;
  Vec sample(int i) const {  // five along the hull, below and above the waterline
    const Hull &h = hull(kind);
    return {h.half * (i % 5 - 2) * 0.42f, i < 5 ? -h.draft * 0.7f : h.deck * 0.6f};
  }

  // The corner at r from the middle is deep inside a wall that faces inward.
  void hit(Vec r, Vec inward, float deep, float inertia) {
    if (deep <= 0) return;
    at += inward * (deep * 0.5f);
    const Vec past = speed + Vec{-r.y, r.x} * spin, along = {-inward.y, inward.x};
    const float into = -dot(past, inward);
    if (into <= 0) return;
    const float arm = cross(r, inward), armAlong = cross(r, along);
    const float push = into * (into > 40 ? 1.25f : 1) / (1 + arm * arm / inertia);
    const float rub = clamp(-dot(past, along) / (1 + armAlong * armAlong / inertia), -0.25f * push, 0.25f * push);
    const Vec change = inward * push + along * rub;
    speed += change;
    spin += cross(r, change) / inertia;
  }

  // How far the liquid goes on from the boat.
  float reach(const liquid::Field &field, Vec way) const {
    const float edge = room(at, way);
    float t = 0;
    while (t < edge && amountAt(field, at + way * t) > 55) t += 8;
    return least(t, edge);
  }

  void stir(liquid::Simulation &water) const {
    for (int i = 0; i < 5; i++) {
      const Vec r = own(sample(i)), p = at + r, v = (speed + Vec{-r.y, r.x} * spin) * (1 / CELL);
      water.nudge(p.x / CELL + 1 + liquid::MARGIN, p.y / CELL + 1 + liquid::MARGIN, v.x, v.y, 0.12f);
    }
  }

  void puff(float dt, const liquid::Field &field) {
    for (Puff &p : puffs) {
      if (p.life <= 0) continue;
      p.life -= dt * (kind == CRUISE ? 0.42f : 0.5f);
      p.at += sky * ((kind == CRUISE ? 13 : 30) * dt);
      if (kind == CRUISE) {
        p.r += dt * 2;
        p.at += Vec{-sky.y, sky.x} * (-heading * 7 * dt);
      } else if (amountAt(field, p.at) < 60) {
        p.life = 0;  // it has come to the surface
      }
    }
    untilPuff -= dt;
    if (untilPuff > 0 || (kind != CRUISE && kind != SUBMARINE)) return;
    if (kind == SUBMARINE && wet < 0.8f) return;
    const bool ship = kind == CRUISE;
    untilPuff = ship ? 0.42f : 0.36f + 0.2f * sinf(clock * 7);
    const Vec from = ship ? Vec{(nextPuff & 1 ? -14.0f : 0.0f) * facing, 35} : Vec{-37 * facing, 2.0f * sinf(clock * 5)};
    puffs[nextPuff] = {at + own(from), ship ? 2.2f : 1.6f + 0.9f * sinf(clock * 11), 1};
    nextPuff = (nextPuff + 1) % View::PUFFS;
  }
};

// Paints a boat over rows of the liquid, which are big-endian RGB565.
class Painter {
 public:
  Painter(const View &v, int y0, int y1, int step, uint16_t *out)
      : v(v), y0(y0), step(step), columns((SCREEN_W + step - 1) / step), rows((y1 - y0 + step - 1) / step), out(out) {}

  void paint(const liquid::Field &field, const liquid::Palette &palette) {
    if (v.kind == NONE) return;
    const float size = 66;  // nothing is further away than that, apart from puffs
    if (v.at.y + size >= y0 && v.at.y - size <= y0 + rows * step) {
      switch (v.kind) {
        case ROWING: rowing(); break;
        case SAILING: sailing(); break;
        case CRUISE: cruise(); break;
        default: submarine();
      }
      immerse(field, palette);
    }
    const bool smoke = v.kind == CRUISE;
    for (const Puff &p : v.puffs) {
      if (p.life <= 0) continue;
      line(p.at, p.at, p.r, smoke ? rgb(190, 192, 200) : rgb(235, 250, 255), (int)(p.life * (smoke ? 15 : 24)));
    }
  }

 private:
  const View &v;
  const int y0, step, columns, rows;
  uint16_t *const out;
  int left = 1000, right = -1, top = 1000, bottom = -1;  // columns and rows that were painted, right and bottom not included

  static constexpr uint16_t rgb(int r, int g, int b) { return (uint16_t)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3); }
  static uint16_t swapped(uint16_t c) { return (uint16_t)(c << 8 | c >> 8); }
  static uint16_t blend(uint16_t under, uint16_t over, uint32_t alpha) {  // alpha: 0 to 32
    const uint32_t mask = 0x07E0F81F;  // spreads the channels out so all three mix at once
    const uint32_t a = (under | (uint32_t)under << 16) & mask, b = (over | (uint32_t)over << 16) & mask;
    const uint32_t c = (a + ((b - a) * alpha >> 5)) & mask;
    return (uint16_t)(c | c >> 16);
  }
  static void put(uint16_t &pixel, uint16_t over, int alpha) {
    if (alpha <= 0) return;
    pixel = swapped(alpha >= 32 ? over : blend(swapped(pixel), over, alpha));
  }

  Vec place(Vec p) const { return v.at + v.ahead * p.x + v.up * p.y; }

  struct Area {
    int left, right, top, bottom;
  };
  bool clip(Vec low, Vec high, Area &a) {
    a.left = (int)most(0, (low.x - 1) / step);
    a.right = (int)least(columns, high.x / step + 2);
    a.top = (int)most(0, (low.y - y0 - 1) / step);
    a.bottom = (int)least(rows, (high.y - y0) / step + 2);
    if (high.y + 1 < y0 || high.x + 1 < 0 || a.left >= a.right || a.top >= a.bottom) return false;
    left = a.left < left ? a.left : left;
    right = a.right > right ? a.right : right;
    top = a.top < top ? a.top : top;
    bottom = a.bottom > bottom ? a.bottom : bottom;
    return true;
  }

  // A thick line with round ends, on the screen.
  void line(Vec a, Vec b, float r, uint16_t color, int alpha = 32) {
    Area in;
    if (!clip({least(a.x, b.x) - r, least(a.y, b.y) - r}, {most(a.x, b.x) + r, most(a.y, b.y) + r}, in)) return;
    const Vec d = b - a;
    const float squared = dot(d, d), per = squared > 0.01f ? 1 / squared : 0;
    const float outer = r + 0.5f, inner = most(0, r - 0.5f);
    for (int j = in.top; j < in.bottom; j++) {
      // Only the part of the line that is near this row can reach it.
      const float y = y0 + j * step + 0.5f - a.y;
      float from = 0, to = 1;
      if (fabsf(d.y) > 0.01f) {
        const float t = (y - outer) / d.y, u = (y + outer) / d.y;
        from = clamp(least(t, u), 0, 1);
        to = clamp(most(t, u), 0, 1);
      }
      const int first = (int)most(in.left, (a.x + least(d.x * from, d.x * to) - outer) / step - 1);
      const int last = (int)least(in.right, (a.x + most(d.x * from, d.x * to) + outer) / step + 1);
      for (int i = first; i < last; i++) {
        const Vec p = {i * step + 0.5f - a.x, y}, off = p - d * clamp(dot(p, d) * per, 0, 1);
        const float away = dot(off, off);
        if (away >= outer * outer) continue;
        put(out[j * columns + i], color, away <= inner * inner ? alpha : (int)(least(1, outer - sqrtf(away)) * alpha));
      }
    }
  }

  // The others are in the boat's own directions.
  void stroke(Vec a, Vec b, float r, uint16_t color, int alpha = 32) { line(place(a), place(b), r, color, alpha); }
  void spot(Vec a, float r, uint16_t color, int alpha = 32) { stroke(a, a, r, color, alpha); }

  // A shape without dents.
  template <int N>
  void shape(const Vec (&corners)[N], uint16_t color, int alpha = 32) {
    Vec p[N], low = {1e6f, 1e6f}, high = {-1e6f, -1e6f};
    float area = 0;
    for (int i = 0; i < N; i++) {
      p[i] = place(corners[i]);
      low = {least(low.x, p[i].x), least(low.y, p[i].y)};
      high = {most(high.x, p[i].x), most(high.y, p[i].y)};
    }
    for (int i = 0; i < N; i++) area += cross(p[i], p[(i + 1) % N]);
    Area in;
    if (fabsf(area) < 1 || !clip(low, high, in)) return;
    Vec n[N];  // into the shape
    float c[N];
    for (int i = 0; i < N; i++) {
      const Vec d = p[(i + 1) % N] - p[i];
      const float per = (area > 0 ? 1 : -1) / most(0.01f, length(d));
      n[i] = {-d.y * per, d.x * per};
      c[i] = 0.5f - dot(n[i], p[i]);
    }
    for (int j = in.top; j < in.bottom; j++) {
      const float y = y0 + j * step + 0.5f;
      // Where the row enters and leaves the shape, and between which places it is covered entirely.
      float from = 0, to = SCREEN_W, full = 0, fullTo = SCREEN_W;
      for (int k = 0; k < N; k++) {
        const float here = n[k].y * y + c[k];
        if (fabsf(n[k].x) < 0.001f) {
          if (here <= 0) to = -1;
          if (here < 1) fullTo = -1;
          continue;
        }
        const float x0 = -here / n[k].x, x1 = (1 - here) / n[k].x;
        if (n[k].x > 0) {
          from = most(from, x0);
          full = most(full, x1);
        } else {
          to = least(to, x0);
          fullTo = least(fullTo, x1);
        }
      }
      const int first = (int)most(in.left, from / step - 1), last = (int)least(in.right, to / step + 1);
      for (int i = first; i < last; i++) {
        const float x = i * step + 0.5f;
        float cover = 1;
        if (x < full || x > fullTo)
          for (int k = 0; k < N; k++) cover = least(cover, n[k].x * x + n[k].y * y + c[k]);
        if (cover > 0) put(out[j * columns + i], color, (int)(cover * alpha));
      }
    }
  }

  // Tint what is below the surface.
  void immerse(const liquid::Field &field, const liquid::Palette &palette) {
    const int deep = v.kind == SUBMARINE ? 3 : 15;
    const int stride = step > 1 ? 1 : 4;  // the amount changes little from pixel to pixel
    for (int j = top; j < bottom; j++) {
      const float y = y0 + j * step + 0.5f;
      float next = amountAt(field, {left * step + 0.5f, y});
      for (int i = left; i < right; i += stride) {
        const float now = next;
        next = amountAt(field, {(i + stride) * step + 0.5f, y});
        if (now < 40 && next < 40) continue;
        for (int k = 0; k < stride && i + k < right; k++) {
          const int a = (int)(now + (next - now) * k / stride);
          if (a < 40) continue;
          uint16_t &pixel = out[j * columns + i + k];
          pixel = swapped(blend(swapped(pixel), palette.at(a), a > 70 ? deep : deep * (a - 40) / 30));
        }
      }
    }
  }

  void rowing() {
    const uint16_t wood = rgb(176, 104, 52), light = rgb(226, 158, 92), dark = rgb(112, 62, 32), skin = rgb(255, 205, 165);
    // He sits with his back to where he is going, and leans into every stroke.
    const float swing = cosf(v.phase), dip = sinf(v.phase);
    const Vec neck = {2.5f + 3.5f * swing, 20}, hands = {-7 + 5 * swing, 13 - 2 * dip};
    stroke({2, 7}, neck, 4.2f, rgb(228, 62, 62));
    spot(neck + Vec{0, 6}, 4.8f, skin);
    spot(neck + Vec{-3, 6.5f}, 0.8f, dark);
    stroke(neck + Vec{-6, 9.5f}, neck + Vec{6, 9.5f}, 1.1f, rgb(255, 214, 92));  // a straw hat
    stroke(neck + Vec{-2, 11}, neck + Vec{2, 11}, 2, rgb(255, 214, 92));
    const Vec hull[] = {{-27, 8}, {28, 8}, {20, -8}, {-20, -8}};
    shape(hull, wood);
    stroke({-24, 1}, {25, 1}, 0.7f, dark, 22);
    stroke({-27, 8}, {28, 8}, 1.7f, light);
    const Vec lock = {-1, 9.5f}, away = lock - hands;
    const float far = 23 / most(1, length(away));
    const Vec blade = lock + away * far + Vec{0, -4 - 3 * dip};
    stroke(neck + Vec{-1, -3}, hands, 1.7f, skin);
    stroke(hands, blade, 1.2f, light);
    stroke(blade + (blade - lock) * -0.25f, blade, 2.5f, light);
  }

  void sailing() {
    const uint16_t white = rgb(250, 248, 240);
    const float belly = 3 + 1.2f * sinf(v.phase), wave = 1.8f * sinf(v.phase * 3);
    const Vec keel[] = {{-6, -6}, {8, -6}, {5, -14}, {-3, -14}};
    shape(keel, rgb(60, 70, 96));
    stroke({1, 6}, {1, 58}, 1.2f, rgb(186, 130, 80));
    const Vec sail[] = {{-1, 56}, {-12 - belly, 33}, {-25, 12}, {-1, 12}};
    shape(sail, white);
    stroke({-1, 34}, {-12 - belly, 33}, 0.6f, rgb(190, 194, 206), 24);
    const Vec jib[] = {{3, 50}, {15 + belly, 28}, {25, 12}, {3, 12}};
    shape(jib, rgb(255, 104, 84));
    stroke({-26, 11}, {1, 11}, 1, rgb(186, 130, 80));
    const Vec flag[] = {{1, 60}, {-10, 58 + wave}, {1, 55}};
    shape(flag, rgb(255, 208, 70));
    const Vec hull[] = {{-28, 6}, {32, 6}, {20, -7}, {-22, -7}};
    shape(hull, white);
    stroke({-26, 2}, {27, 2}, 1.4f, rgb(40, 84, 170));
    stroke({-28, 6}, {31, 6}, 1.1f, rgb(186, 130, 80));
  }

  void cruise() {
    const uint16_t white = rgb(248, 249, 252), glass = rgb(255, 214, 110), navy = rgb(28, 52, 104), red = rgb(222, 56, 56);
    for (int k = 0; k < 2; k++) {
      const float x = -14 + 14.0f * k;
      const Vec funnel[] = {{x - 4, 33}, {x + 3, 33}, {x + 5, 22}, {x - 3, 22}};
      shape(funnel, red);
      stroke({x - 3, 32.5f}, {x + 2.4f, 32.5f}, 1.3f, rgb(40, 40, 48));
    }
    stroke({17, 22}, {17, 34}, 0.7f, white);
    const Vec upper[] = {{-24, 25}, {17, 25}, {22, 18}, {-26, 18}}, middle[] = {{-33, 19}, {26, 19}, {29, 12}, {-34, 12}},
              lower[] = {{-39, 13}, {33, 13}, {36, 5}, {-40, 5}};
    shape(upper, white);
    shape(middle, rgb(230, 234, 243));
    shape(lower, white);
    stroke({-20, 21.7f}, {17, 21.7f}, 1.2f, rgb(70, 110, 160));
    for (int k = 0; k < 9; k++) spot({-29 + 6.6f * k, 15.5f}, 1.2f, glass);
    for (int k = 0; k < 10; k++) spot({-35 + 7.2f * k, 9.3f}, 1.2f, glass);
    const Vec hull[] = {{-44, 6}, {48, 6}, {38, -5}, {-42, -5}}, below[] = {{-42, -4}, {39, -4}, {34, -10}, {-39, -10}};
    shape(below, red);
    shape(hull, navy);
    stroke({-43, 5.4f}, {46, 5.4f}, 1, white);
  }

  void submarine() {
    const uint16_t yellow = rgb(255, 212, 36), shade = rgb(226, 160, 16), rim = rgb(120, 84, 20), glass = rgb(150, 226, 255);
    const float blade = 9 * cosf(v.phase);
    stroke({-36, blade}, {-36, -blade}, 1.6f, rgb(206, 210, 220));
    stroke({-36, 0}, {-28, 0}, 1.6f, rim);
    const Vec fin[] = {{-34, 12}, {-28, 12}, {-20, 0}, {-34, 0}}, under[] = {{-34, -12}, {-28, -12}, {-20, 0}, {-34, 0}};
    shape(fin, shade);
    shape(under, shade);
    stroke({3, 16}, {3, 26}, 1.4f, rim);
    stroke({3, 26}, {8, 26}, 1.6f, rim);
    const Vec tower[] = {{-8, 20}, {7, 20}, {10, 9}, {-10, 9}};
    shape(tower, yellow);
    stroke({-7, 20}, {6, 20}, 1.3f, shade);
    stroke({-19, 0}, {19, 0}, 12, shade);
    stroke({-19, 1.5f}, {19, 1.5f}, 10.3f, yellow);
    stroke({-18, 8}, {14, 8}, 1.2f, rgb(255, 240, 160));
    for (int k = 0; k < 3; k++) {
      const Vec c = {-13 + 13.0f * k, 1};
      spot(c, 4.8f, rim);
      spot(c, 3.5f, glass);
      spot(c + Vec{-1.1f, 1.2f}, 1, rgb(255, 255, 255));
    }
  }
};

}  // namespace boat
