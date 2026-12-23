// A stick figure who would like to stand up straight, and some balls and boxes that will not
// let him. Plain C++, so it also runs on a computer.
//
// Everything is points joined by rods (Verlet integration: a point's speed is the distance to
// where it was before). The figure falls like a rag doll, but his muscles pull his joints towards
// a pose; how hard they pull decides whether he is limp, wobbly or firmly on his feet.
//
// Lengths are in pixels and y points down the screen. Poses are given in the figure's own
// directions instead: x to his side and y up, against gravity.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace stickman {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int MAX_THINGS = 8;
constexpr float GRAVITY = 900;  // pixels/s^2 for 1 g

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

// ---------------------------------------------------------------------------------------------
// Drawing: a scene is a list of shapes, painted in order with smooth edges.

enum Color : uint8_t { BACKGROUND, INK, DUST, SHADE, THING };  // THING + n is the n-th object

struct Shape {
  Vec a, b;       // ends of a thick line, or the centre of a box and its half side as a vector
  float r;        // half the line's width, or how far a box's corners are rounded
  uint8_t color;
  uint8_t alpha;  // 0 to 32
  bool box;
};

struct Scene {
  static constexpr int MAX_SHAPES = 110;
  Shape shapes[MAX_SHAPES];
  int count;

  void clear() { count = 0; }
  void line(Vec a, Vec b, float r, uint8_t color, int alpha = 32) { add({a, b, r, color, (uint8_t)alpha, false}); }
  void dot(Vec a, float r, uint8_t color, int alpha = 32) { line(a, a, r, color, alpha); }
  void box(Vec center, Vec half, float r, uint8_t color) { add({center, half, r, color, 32, true}); }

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
    color[DUST] = pack(205, 195, 172);
    color[SHADE] = pack(16, 18, 26);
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
  uint16_t color[THING + MAX_THINGS];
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

  static void put(uint16_t &pixel, uint16_t over, int alpha) {
    pixel = alpha >= 32 ? over : blend(pixel, over, alpha);
  }

  void paint(const Shape &s, int y0, int rows, int columns, int step, uint16_t *out) const {
    Vec low, high;
    const float reach = s.r + 0.5f;
    if (s.box) {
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
    if (s.box) paintBox(s, left, right, top, bottom, y0, columns, step, out);
    else paintLine(s, left, right, top, bottom, y0, columns, step, out);
  }

  void paintBox(const Shape &s, int left, int right, int top, int bottom, int y0, int columns, int step,
                uint16_t *out) const {
    const float side = sqrtf(dot(s.b, s.b)), perSide = side > 0 ? 1 / side : 0;
    const Vec axis = s.b * perSide;
    const uint16_t over = color[s.color];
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
    const uint16_t over = color[s.color];
    const float perStep = 1.0f / step, shift = s.a.x - 0.5f;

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
      for (int i = solid; i < solidEnd; i++) put(row[i], over, s.alpha);
      edge(solidEnd, to);
    }
  }
};

// ---------------------------------------------------------------------------------------------

class Simulation {
 public:
  Simulation() {
    static const Vec START[JOINTS] = {{0, 97}, {0, 78}, {0, 44}, {-10, 64}, {-9, 47}, {10, 64},
                                      {9, 47}, {-5, 23}, {-9, 0}, {5, 23}, {9, 0}};
    for (int j = 0; j < JOINTS; j++) body[j].place({86 + START[j].x, 200 - START[j].y});
  }

  void setThings(int n) { wanted = n < 0 ? 0 : n > MAX_THINGS ? MAX_THINGS : n; }

  // gx, gy: the pull in g, in screen directions.
  void step(float dt, float gx, float gy) {
    time += dt;
    if (time > 62.831853f) time -= 62.831853f;  // everything using it repeats after 20 pi seconds
    sense(dt, {gx, gy});
    addThings();
    think(dt);
    constexpr int PARTS = 2;
    for (int i = 0; i < PARTS; i++) physics(dt / PARTS, {gx * GRAVITY, gy * GRAVITY});
    for (Puff &p : puffs) {
      p.life -= dt;
      p.at += p.speed * dt;
      p.speed = p.speed * (1 - 3 * dt);
    }
    burst.age += dt;
  }

  void draw(Scene &s) const {
    s.clear();
    for (int i = 0; i < count; i++) drawThing(s, i);
    drawBurst(s);
    drawFigure(s);
    for (const Puff &p : puffs)
      if (p.life > 0) s.dot(p.at, 2 + (0.6f - p.life) * 7, DUST, (int)(p.life * 45));
  }

  const char *mood() const {
    static const char *const NAMES[] = {"tumble", "dazed", "getup", "idle", "look",  "stretch",
                                        "tap",    "dust",  "fist",  "flail", "float"};
    return NAMES[doing];
  }

 private:
  enum Joint { HEAD, NECK, HIP, ELBOW_L, HAND_L, ELBOW_R, HAND_R, KNEE_L, FOOT_L, KNEE_R, FOOT_R, JOINTS };
  enum Doing { TUMBLE, DAZED, GET_UP, IDLE, LOOK, STRETCH, TAP, DUST_OFF, SHAKE_FIST, FLAIL, FLOAT };

  static constexpr float HEAD_R = 16, NECK_LEN = 19, TORSO = 34, ARM = 17, LEG = 22, LIMB_R = 2.6f, STANCE = 9;

  struct Point {
    Vec p, was;
    void place(Vec at) { p = was = at; }
    void push(Vec v) { was -= v; }  // changes the speed, by pixels per physics step
  };

  struct Thing {
    bool box;
    float size;       // radius, or half the side
    Point corner[4];  // a ball only uses the first
    float angle, spin;
    int points() const { return box ? 4 : 1; }
    float reach() const { return box ? size * 1.2f : size; }
    Vec center() const {
      return box ? (corner[0].p + corner[1].p + corner[2].p + corner[3].p) * 0.25f : corner[0].p;
    }
    Vec speed() const {
      return center() - (box ? (corner[0].was + corner[1].was + corner[2].was + corner[3].was) * 0.25f : corner[0].was);
    }
    void move(Vec d) {  // without changing its speed
      for (int i = 0; i < points(); i++) {
        corner[i].p += d;
        corner[i].was += d;
      }
    }
    void push(Vec v) {
      for (int i = 0; i < points(); i++) corner[i].push(v);
    }
    void setSpeed(Vec v) {
      for (int i = 0; i < points(); i++) corner[i].was = corner[i].p - v;
    }
  };

  struct Pose {
    float hip;           // how far the legs are stretched, 1 = standing straight
    float lean;          // sideways tilt of the back
    Vec handL, handR;    // from the shoulders
    float nod;           // sideways tilt of the head
  };

  struct Puff {
    Vec at, speed;
    float life;
  };

  struct Burst {
    static constexpr float LASTS = 0.4f;
    Vec at, away;  // where he was hit, and the direction it came from
    float age;
  };

  struct Foot {
    Vec at, from;
    float step;  // progress of a step, 1 = on the ground
  };

  Point body[JOINTS];
  Vec target[JOINTS];
  Thing things[MAX_THINGS];
  int count = 0;
  volatile int wanted = 5;  // may be set from another task
  Puff puffs[14] = {};
  int nextPuff = 0;
  Burst burst = {{0, 0}, {1, 0}, Burst::LASTS};

  float time = 0;
  Vec quick = {0, 1}, slow = {0, 1};  // the pull, smoothed over a short and a longer time
  Vec down = {0, 1}, up = {0, -1}, right = {1, 0};
  float upset = 0, weightless = 0;

  Doing doing = TUMBLE;
  float since = 0;      // seconds spent on it
  float calm = 0, quiet = 0;
  float strength = 0;   // of the muscles, 0 to 1
  Pose pose = {1, 0, {-9, -31}, {9, -31}, 0};
  Vec center = {86, 160};  // where the hip should be
  Foot foot[2] = {};
  float offended = 0;   // 0: at peace, 1: was bumped, 2: was knocked down
  float bumped = 0;     // time left before another bump counts
  float untilThrow = 6;
  int thrown = -1;      // object about to jump at him
  float windUp = 0;
  int flying = -1;      // object on its way to his head; it misses the rest of him
  float flight = 0;
  float blink = 2;
  Vec gaze = {0, 0};
  uint32_t seed = 12345;

  float random(float low, float high) {
    seed = seed * 1664525 + 1013904223;
    return low + (high - low) * (seed >> 8) * (1.0f / 16777216);
  }

  Vec toScreen(Vec v) const { return right * v.x + up * v.y; }

  void puff(Vec at, Vec speed) {
    puffs[nextPuff] = {at, speed, random(0.35f, 0.6f)};
    nextPuff = (nextPuff + 1) % (sizeof puffs / sizeof *puffs);
  }

  void start(Doing d) {
    doing = d;
    since = 0;
    quiet = 0;
  }

  // -------------------------------------------------------------------------------------------
  // Senses and behaviour

  void sense(float dt, Vec pull) {
    quick += (pull - quick) * fminf(1, dt / 0.06f);
    slow += (pull - slow) * fminf(1, dt / 0.35f);
    upset = length(quick - slow);
    const float g = length(slow);
    weightless = g < 0.22f ? weightless + dt : 0;
    if (g > 0.15f) {
      down = slow * (1 / g);
      up = down * -1;
      right = {down.y, -down.x};
    }
  }

  bool onFeet() const { return doing >= GET_UP && doing <= FLAIL; }

  // Where something falling from here would land, for a foot.
  static Vec ground(Vec from, Vec dir) {
    constexpr float EDGE = LIMB_R;
    from = {clamp(from.x, EDGE, SCREEN_W - EDGE), clamp(from.y, EDGE, SCREEN_H - EDGE)};
    float t = 1000;
    if (dir.x > 0.001f) t = fminf(t, (SCREEN_W - EDGE - from.x) / dir.x);
    if (dir.x < -0.001f) t = fminf(t, (EDGE - from.x) / dir.x);
    if (dir.y > 0.001f) t = fminf(t, (SCREEN_H - EDGE - from.y) / dir.y);
    if (dir.y < -0.001f) t = fminf(t, (EDGE - from.y) / dir.y);
    return from + dir * t;
  }

  void think(float dt) {
    since += dt;
    bumped -= dt;
    blink = blink < -0.12f ? random(1.5f, 4) : blink - dt;
    const float speed = length(body[HIP].p - body[HIP].was) * 118;
    calm = upset < 0.16f && speed < 45 ? calm + dt : 0;

    if (weightless > 0.6f && doing != FLOAT) start(FLOAT);
    if (onFeet() && upset > 0.62f) fall();

    Pose want = {0.97f, 0, {-9, -31}, {9, -31}, 0};
    float muscle = 1;
    Vec look = {0, 0};

    switch (doing) {
      case TUMBLE:
        muscle = 0;
        quiet = upset < 0.16f ? quiet + dt : 0;
        if (calm > 0.45f || quiet > 3) start(DAZED);  // enough, even if things still roll over him
        break;

      case DAZED:
        muscle = 0;
        if (upset > 0.3f) start(TUMBLE);
        else if (since > (offended > 1 ? 1.3f : 0.5f)) {
          start(GET_UP);
          center = body[HIP].p;
          foot[0] = {body[FOOT_L].p, body[FOOT_L].p, 1};
          foot[1] = {body[FOOT_R].p, body[FOOT_R].p, 1};
        }
        break;

      case GET_UP:  // on his hands first, then a wobbly rise
        if (since < 0.9f) {
          want = {0.4f, 0.75f, {2, -33}, {18, -31}, 0.2f};
          muscle = 0.12f + since * 0.5f;
        } else {
          const float t = (since - 0.9f) / 1.1f;
          want.hip = 0.45f + 0.5f * t;
          want.lean = 0.5f * (1 - t) + 0.12f * sinf(since * 13);
          want.handL = {-20, -14 + 9 * sinf(since * 13)};
          want.handR = {20, -14 - 9 * sinf(since * 13)};
          muscle = 0.55f + 0.45f * t;
          if (t >= 1) start(offended > 1 ? DUST_OFF : IDLE);
        }
        look = {0, -1};
        break;

      case DUST_OFF: {  // chest first, then the trousers
        const float s = sinf(since * 15);
        if (since < 1.1f) {
          want.handL = {5 + 3 * s, -13 + 7 * s};
          want.handR = {-5 + 3 * s, -17 - 7 * s};
          want.nod = 0.12f;
        } else {
          want.hip = 0.86f;
          want.lean = 0.42f;
          want.handL = {-7, -33 + 5 * s};
          want.handR = {7, -33 - 5 * s};
          want.nod = 0.25f;
        }
        look = {0.3f, -1};
        if (fabsf(s) > 0.93f)
          puff(body[s > 0 ? HAND_L : HAND_R].p, toScreen({random(-35, 35), random(0, 30)}));
        if (since > 2.3f) start(SHAKE_FIST);
        break;
      }

      case SHAKE_FIST:  // at whoever is watching
        want.handR = {25 + 2 * sinf(since * 21), 11 + 8 * sinf(since * 21)};
        want.handL = {-12, -23};
        want.lean = 0.05f * sinf(since * 10);
        want.hip = 0.97f - 0.03f * fabsf(sinf(since * 10));
        if (since > 2.6f) {
          offended = 0;
          start(IDLE);
        }
        break;

      case IDLE:
        want.hip = 0.965f + 0.012f * sinf(time * 2.4f);
        want.handL.y += sinf(time * 2.4f);
        want.handR.y += sinf(time * 2.4f);
        if (since > 1.6f) {
          const float r = random(0, 1);
          start(offended > 0 ? SHAKE_FIST : r < 0.4f ? LOOK : r < 0.7f ? TAP : STRETCH);
        }
        break;

      case LOOK:  // is something about to hit me?
        look = {since < 0.9f ? -1.0f : since < 1.9f ? 1.0f : 0.0f, 0};
        want.nod = 0.1f * look.x;
        want.lean = 0.06f * look.x;
        if (since > 2.4f) start(IDLE);
        break;

      case STRETCH:
        want.handL = {-25, 20};
        want.handR = {25, 20};
        want.hip = 1;
        want.lean = 0.16f * sinf(since * 3);
        look = {0, 0.8f};
        if (since > 2.1f) start(IDLE);
        break;

      case TAP:  // hands on his hips, waiting
        want.handL = {-12, -23};
        want.handR = {12, -23};
        if (since > 2.5f) start(IDLE);
        break;

      case FLAIL:
        want.hip = 0.9f;
        want.lean = 0.22f * sinf(since * 11);
        want.handL = {-22 + 9 * cosf(since * 19), 6 + 17 * sinf(since * 19)};
        want.handR = {22 + 9 * cosf(since * 19 + 2), 6 + 17 * sinf(since * 19 + 2)};
        muscle = 0.6f;
        if (since > 0.7f && upset < 0.2f) start(IDLE);
        break;

      case FLOAT:
        muscle = 0.16f;
        if (weightless == 0 && length(slow) > 0.3f) start(TUMBLE);
        break;
    }

    if (onFeet() && doing != GET_UP && doing != FLAIL && upset > 0.24f) start(FLAIL);
    if (thrown >= 0) look = watch(things[thrown].center());
    else if (flying >= 0) look = watch(things[flying].center());

    const float ease = fminf(1, dt * 14);
    pose.hip += (want.hip - pose.hip) * ease;
    pose.lean += (want.lean - pose.lean) * ease;
    pose.nod += (want.nod - pose.nod) * ease;
    pose.handL += (want.handL - pose.handL) * (ease * 1.6f);
    pose.handR += (want.handR - pose.handR) * (ease * 1.6f);
    gaze += (look - gaze) * ease;
    strength += (muscle - strength) * fminf(1, dt * (muscle < strength ? 40 : 8));

    if (doing == FLOAT) aimFloating();
    else if (onFeet()) aimStanding(dt);
    pester(dt);
  }

  void fall() {
    start(TUMBLE);
    strength = 0;
    calm = 0;
    if (offended < 1) offended = 2;
  }

  Vec watch(Vec at) const {
    const Vec d = at - body[HEAD].p;
    const float l = length(d) + 0.01f;
    return {dot(d, right) / l, dot(d, up) / l};
  }

  // Every so often, when all is quiet, something jumps at him.
  void pester(float dt) {
    flight -= dt;
    if (flight < -0.1f) flying = -1;
    if (thrown >= 0) {
      Thing &t = things[thrown];
      windUp -= dt;
      if (windUp > 0) return;
      flight = random(0.24f, 0.42f);  // the quicker, the harder it hits
      const Vec to = body[HEAD].p - t.center();
      t.setSpeed((to * (1 / flight) - quick * (GRAVITY * flight / 2)) * (1 / 118.4f));
      t.spin = random(-0.2f, 0.2f);
      flying = thrown;
      thrown = -1;
      untilThrow = random(5, 11);
      return;
    }
    const bool relaxed = doing >= IDLE && doing <= TAP && offended == 0;
    if (!relaxed || count == 0) return;
    untilThrow -= dt;
    if (untilThrow > 0) return;
    // Take the farther of two, so that he can usually see it coming.
    thrown = (int)random(0, count - 0.01f);
    const int other = (int)random(0, count - 0.01f);
    const Vec me = body[HEAD].p;
    if (length(things[other].center() - me) > length(things[thrown].center() - me)) thrown = other;
    windUp = 0.5f;
    things[thrown].setSpeed(up * 1.1f);  // a little hop first
  }

  // -------------------------------------------------------------------------------------------
  // Turning a pose into a place for every joint

  // The joint between a and b when both bones have length bone; side picks which way it bends.
  static Vec bend(Vec a, Vec &b, float bone, float side) {
    Vec d = b - a;
    float l = length(d);
    if (l < 0.01f) return a;
    if (l > bone * 1.99f) {
      b = a + d * (bone * 1.99f / l);
      d = b - a;
      l = bone * 1.99f;
    }
    const float h = sqrtf(bone * bone - l * l / 4) * side / l;
    return a + d * 0.5f + Vec{d.y, -d.x} * h;
  }

  void aimUpperBody(Vec hip, Vec x, Vec y) {
    auto at = [&](Vec v) { return x * v.x + y * v.y; };
    target[HIP] = hip;
    target[NECK] = hip + at({sinf(pose.lean) * TORSO, cosf(pose.lean) * TORSO});
    target[HEAD] = target[NECK] + at({sinf(pose.lean + pose.nod) * NECK_LEN, cosf(pose.lean + pose.nod) * NECK_LEN});
    target[HAND_L] = target[NECK] + at(pose.handL);
    target[HAND_R] = target[NECK] + at(pose.handR);
    target[ELBOW_L] = bend(target[NECK], target[HAND_L], ARM, dot({x.y, -x.x}, y) > 0 ? 1 : -1);
    target[ELBOW_R] = bend(target[NECK], target[HAND_R], ARM, dot({x.y, -x.x}, y) > 0 ? -1 : 1);
  }

  void aimStanding(float dt) {
    // Keep some distance from the walls, unless he is in a corner, where that is impossible.
    const bool level = fmaxf(fabsf(down.x), fabsf(down.y)) > 0.93f;
    const float roomL = length(ground(center, right * -1) - center), roomR = length(ground(center, right) - center);
    if (level && roomL < 32 && roomR > roomL + 4) center += right * (38 * dt);
    if (level && roomR < 32 && roomL > roomR + 4) center -= right * (38 * dt);

    const Vec landL = ground(center - right * STANCE, down), landR = ground(center + right * STANCE, down);
    // Slide down slopes that are too steep to stand on.
    const float rise = dot(landR - landL, up);
    Vec slide = {0, 0};
    if (fabsf(rise) > 2 * STANCE * 0.62f) {
      slide = right * ((rise > 0 ? -110 : 110) * dt);
      if (doing != FLAIL && doing != GET_UP) start(FLAIL);
    }

    // Feet stay where they are until they are too far off, then take a step.
    const Vec land[2] = {landL, landR};
    for (int i = 0; i < 2; i++) {
      Foot &f = foot[i];
      if (f.step >= 1) {
        const float off = length(land[i] - f.at);
        if (off > 7 && foot[1 - i].step >= 1) {
          f.from = f.at;
          f.step = 0;
        } else if (off < 1.5f) {
          f.at = land[i];
        }
      }
      if (f.step < 1) {
        f.step += dt / 0.15f;
        if (f.step > 1) f.step = 1;
        f.at = mix(f.from, land[i], f.step) + up * (sinf(f.step * 3.14159f) * 7);
      }
      target[i ? FOOT_R : FOOT_L] = f.at;
    }
    if (doing == TAP) target[FOOT_R] += up * (fmaxf(0, sinf(since * 16)) * 5);

    const float reach = fminf(2 * LEG * 0.97f * pose.hip, 2 * LEG - fabsf(rise) / 2);
    center = (landL + landR) * 0.5f + up * reach + slide;
    aimUpperBody(center, right, up);
    target[KNEE_L] = bend(target[HIP], target[FOOT_L], LEG, 1);
    target[KNEE_R] = bend(target[HIP], target[FOOT_R], LEG, -1);
  }

  // With no down to stand on, he swims.
  void aimFloating() {
    Vec y = body[NECK].p - body[HIP].p;
    y = y * (1 / (length(y) + 0.01f));
    const Vec x = {-y.y, y.x};
    const float s = sinf(time * 5), c = cosf(time * 5);
    pose.lean = pose.nod = 0;
    pose.handL = {-22 - 6 * c, 6 + 18 * s};
    pose.handR = {22 + 6 * c, 6 - 18 * s};
    aimUpperBody(body[HIP].p, x, y);
    target[FOOT_L] = body[HIP].p + x * (-9 + 7 * c) - y * 37.0f;
    target[FOOT_R] = body[HIP].p + x * (9 + 7 * c) - y * 37.0f;
    target[KNEE_L] = bend(target[HIP], target[FOOT_L], LEG, 1);
    target[KNEE_R] = bend(target[HIP], target[FOOT_R], LEG, -1);
  }

  // -------------------------------------------------------------------------------------------
  // Physics

  void addThings() {
    if (count > wanted) {
      count = wanted;
      if (thrown >= count) thrown = -1;
      if (flying >= count) flying = -1;
    }
    for (; count < wanted; count++) {
      Thing &t = things[count];
      t.box = count & 1;
      t.size = t.box ? random(9, 11.5f) : random(8, 12);
      t.angle = 0;
      t.spin = random(-0.1f, 0.1f);
      const Vec at = {random(20, SCREEN_W - 20), random(20, SCREEN_H - 20)};
      static const Vec CORNER[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
      for (int i = 0; i < t.points(); i++) t.corner[i].place(t.box ? at + CORNER[i] * t.size : at);
      t.setSpeed({random(-2, 2), random(-2, 2)});
    }
  }

  static void rod(Point &a, Point &b, float want, float stiff = 1) {
    const Vec d = b.p - a.p;
    const float l = length(d);
    if (l < 0.001f) return;
    const Vec fix = d * ((l - want) / l * 0.5f * stiff);
    a.p += fix;
    b.p -= fix;
  }

  // Keep a point on the screen. Returns how hard it hit, and how fast it slides along the wall.
  static float wall(Point &c, float r, float bounce, float grip, float *slide = nullptr) {
    Vec v = c.p - c.was;
    float hit = 0;
    auto side = [&](float &p, float &vn, float &vt, float low, float high, float sign) {
      if (p >= low && p <= high) return;
      const bool atLow = p < low;
      p = atLow ? low : high;
      if (atLow ? vn < 0 : vn > 0) {
        hit = fmaxf(hit, fabsf(vn));
        vn *= fabsf(vn) > 0.6f ? -bounce : 0;
      }
      vt *= 1 - grip;
      if (slide) *slide = vt * (atLow ? sign : -sign);
    };
    side(c.p.x, v.x, v.y, r, SCREEN_W - r, 1);
    side(c.p.y, v.y, v.x, r, SCREEN_H - r, -1);
    if (hit > 0 || c.p.x == r || c.p.y == r || c.p.x == SCREEN_W - r || c.p.y == SCREEN_H - r) c.was = c.p - v;
    return hit;
  }

  void physics(float dt, Vec pull) {
    const Vec fallBy = pull * (dt * dt);
    const float drag = doing == FLOAT ? 0.99f : 0.998f;
    for (Point &b : body) {
      const Vec v = (b.p - b.was) * drag;
      b.was = b.p;
      b.p += v + fallBy * (onFeet() ? 1 - strength : 1);
    }
    if (strength > 0.01f) {
      // A damped spring from every joint to its place in the pose.
      const float spring = 0.07f * strength, damping = 0.34f * strength;
      for (int j = 0; j < JOINTS; j++) {
        Point &b = body[j];
        b.was += (b.p - b.was) * damping;
        b.p += (target[j] - b.p) * spring;
      }
    }
    for (int i = 0; i < count; i++) {
      Thing &t = things[i];
      for (int k = 0; k < t.points(); k++) {
        Point &c = t.corner[k];
        const Vec v = (c.p - c.was) * 0.999f;
        c.was = c.p;
        c.p += v + fallBy;
      }
      t.angle += t.spin;
    }

    for (int pass = 0; pass < 6; pass++) {
      rod(body[HEAD], body[NECK], NECK_LEN);
      rod(body[NECK], body[HIP], TORSO);
      rod(body[HEAD], body[HIP], NECK_LEN + TORSO, 0.25f);  // a neck is not a hinge
      rod(body[NECK], body[ELBOW_L], ARM);
      rod(body[ELBOW_L], body[HAND_L], ARM);
      rod(body[NECK], body[ELBOW_R], ARM);
      rod(body[ELBOW_R], body[HAND_R], ARM);
      rod(body[HIP], body[KNEE_L], LEG);
      rod(body[KNEE_L], body[FOOT_L], LEG);
      rod(body[HIP], body[KNEE_R], LEG);
      rod(body[KNEE_R], body[FOOT_R], LEG);
      for (int i = 0; i < count; i++) {
        Thing &t = things[i];
        if (!t.box) continue;
        const float s = t.size * 2;
        for (int k = 0; k < 4; k++) rod(t.corner[k], t.corner[(k + 1) & 3], s);
        rod(t.corner[0], t.corner[2], s * 1.41421f);
        rod(t.corner[1], t.corner[3], s * 1.41421f);
      }
    }

    for (int i = 0; i < count; i++) {
      for (int j = i + 1; j < count; j++) bump(things[i], things[j]);
      hitFigure(things[i], dt, i == flying);
    }

    for (int j = 0; j < JOINTS; j++) {
      const float hit = wall(body[j], j == HEAD ? HEAD_R : LIMB_R, 0.25f, onFeet() ? 0.02f : 0.07f);
      if (hit > 3.2f && random(0, 1) < 0.5f) puff(body[j].p, {random(-40, 40), random(-40, 40)});
    }
    for (int i = 0; i < count; i++) {
      Thing &t = things[i];
      for (int k = 0; k < t.points(); k++) {
        float slide = 1000;
        wall(t.corner[k], t.box ? 1 : t.size, t.box ? 0.4f : 0.68f, t.box ? 0.08f : 0.004f, &slide);
        if (!t.box && slide < 1000) t.spin = slide / t.size;
      }
    }
  }

  static void bump(Thing &a, Thing &b) {
    const Vec d = b.center() - a.center();
    const float l = length(d), overlap = a.reach() + b.reach() - l;
    if (overlap <= 0 || l < 0.01f) return;
    const Vec n = d * (1 / l);
    a.move(n * (overlap * -0.3f));
    b.move(n * (overlap * 0.3f));
    const float closing = dot(a.speed() - b.speed(), n);
    if (closing <= 0) return;
    const float bounce = closing > 0.6f ? 0.7f : 0.5f;  // a lazy bounce, or none when resting
    a.push(n * (-closing * bounce));
    b.push(n * (closing * bounce));
  }

  void hitFigure(Thing &t, float dt, bool headOnly) {
    static const struct { Joint a, b; float r; bool light; } PARTS[] = {
        {HEAD, HEAD, HEAD_R, false},      {NECK, HIP, 4, false},          {HIP, KNEE_L, LIMB_R, true},
        {KNEE_L, FOOT_L, LIMB_R, true},   {HIP, KNEE_R, LIMB_R, true},    {KNEE_R, FOOT_R, LIMB_R, true},
        {ELBOW_L, HAND_L, LIMB_R, true},  {ELBOW_R, HAND_R, LIMB_R, true}};
    for (const auto &part : PARTS) {
      if (headOnly && part.a != HEAD) break;
      Point &a = body[part.a], &b = body[part.b];
      const Vec c = t.center(), d = b.p - a.p;
      const float squared = dot(d, d);
      const float k = squared > 0.01f ? clamp(dot(c - a.p, d) / squared, 0, 1) : 0;
      const Vec away = c - (a.p + d * k);
      const float l = length(away), overlap = t.reach() + part.r - l;
      if (overlap <= 0 || l < 0.01f) continue;
      const Vec n = away * (1 / l);
      const float closing = -dot(t.speed() - mix(a.p - a.was, b.p - b.was, k), n), speed = closing / dt;
      // On his feet he steps over whatever lies about.
      if (part.light && onFeet() && speed < 170) continue;

      t.move(n * (overlap * 0.6f));
      if (closing <= 0) continue;
      const Vec v = t.speed();
      t.setSpeed(v + n * (closing * 1.35f));
      const Vec shove = n * (closing * -0.55f);
      a.push(shove * (1 - k));
      if (part.b != part.a) b.push(shove * k);

      if (headOnly) flying = -1;
      // Batting something away with his own arms is not being hit.
      if (bumped > 0 || !onFeet() || part.a == ELBOW_L || part.a == ELBOW_R) continue;
      if (speed > 300 && !part.light) {
        offended = 2;
        fall();
        bumped = 1;
        burst = {a.p + d * k + n * part.r, n, 0};
        for (int i = 0; i < 4; i++) puff(a.p + d * k + n * part.r, {random(-70, 70), random(-70, 70)});
      } else if (speed > 110) {
        offended = fmaxf(offended, 1);
        if (doing != GET_UP) start(FLAIL);
        bumped = 0.6f;
      }
    }
  }

  // -------------------------------------------------------------------------------------------
  // Drawing

  void drawThing(Scene &s, int i) const {
    const Thing &t = things[i];
    const Vec c = t.center();
    if (t.box) {
      const Vec half = (t.corner[1].p - t.corner[0].p) * 0.5f, across = {-half.y, half.x};
      s.box(c, half * ((t.size + 1) / t.size), 2, THING + i);
      s.line(c - across * 0.9f, c + across * 0.9f, 1.3f, SHADE, 13);  // packing tape
    } else {
      const Vec d = Vec{cosf(t.angle), sinf(t.angle)} * t.size;
      s.dot(c, t.size, THING + i);
      s.line(c - d * 0.8f, c + d * 0.8f, 1.3f, SHADE, 13);
      s.dot(c + Vec{-t.size, -t.size} * 0.38f, t.size * 0.2f, INK, 20);
    }
  }

  // The jagged star of a comic book, where something knocked him down. It jumps out, and fades
  // while sparks fly on.
  void drawBurst(Scene &s) const {
    const float t = burst.age / Burst::LASTS;
    if (t >= 1) return;
    constexpr int SPIKES = 9;
    const float grown = 1 - (1 - t) * (1 - t) * (1 - t), size = 14 + 20 * grown;
    const int alpha = (int)(32 * fminf(1, 2 * (1 - t)));
    const Vec x = burst.away, y = {-x.y, x.x};
    // Every other corner is a tip, and every other tip a shorter one. The first points away from him.
    auto corner = [&](int i, float r) {
      const float a = i * (3.14159f / SPIKES);
      return burst.at + (x * cosf(a) + y * sinf(a)) * r;
    };
    auto edge = [&](int i) { return corner(i, size * (i & 1 ? 0.55f : i & 2 ? 0.8f : 1)); };
    if (t < 0.25f) s.dot(burst.at, size * 0.5f, INK, (int)(32 * (1 - 4 * t)));  // a flash
    for (int i = 0; i < 2 * SPIKES; i++) s.line(edge(i), edge((i + 1) % (2 * SPIKES)), 1.5f, THING + 1, alpha);
    for (int i = 1; i < 2 * SPIKES; i += 2)
      s.line(corner(i, size * (0.8f + 0.4f * t)), corner(i, size * (1 + 0.4f * t)), 1, INK, alpha);
  }

  void drawFigure(Scene &s) const {
    auto limb = [&](Joint a, Joint b) { s.line(body[a].p, body[b].p, LIMB_R, INK); };
    limb(HIP, KNEE_L);
    limb(KNEE_L, FOOT_L);
    limb(HIP, KNEE_R);
    limb(KNEE_R, FOOT_R);
    limb(NECK, HIP);
    limb(NECK, ELBOW_L);
    limb(ELBOW_L, HAND_L);

    const Vec head = body[HEAD].p;
    s.dot(head, HEAD_R, INK);
    s.dot(head, HEAD_R - 2.8f, BACKGROUND);
    Vec y = head - body[NECK].p;
    y = y * (1 / (length(y) + 0.01f));
    drawFace(s, head, {-y.y, y.x}, y);

    limb(NECK, ELBOW_R);
    limb(ELBOW_R, HAND_R);
    s.dot(body[HAND_L].p, 3.6f, INK);
    if (doing == SHAKE_FIST) {
      // The fist grows as he shakes it out of the screen.
      const float r = 8.5f + 2.5f * sinf(since * 21);
      const Vec f = body[HAND_R].p;
      s.dot(f, r + 1.6f, BACKGROUND);
      s.dot(f, r, INK);
      for (int k = -1; k <= 1; k++)
        s.line(f + toScreen({k * r * 0.45f, r * 0.75f}), f + toScreen({k * r * 0.45f, r * 0.1f}), 0.7f, BACKGROUND);
      drawCurse(s, head);
    } else {
      s.dot(body[HAND_R].p, 3.6f, INK);
    }
  }

  void drawFace(Scene &s, Vec c, Vec x, Vec y) const {
    auto at = [&](float a, float b) { return c + x * a + y * b; };
    const float gx = gaze.x * 3.5f, gy = gaze.y * 2.5f;

    if (doing == DAZED && offended > 1) {
      for (int e = -1; e <= 1; e += 2) {  // crossed-out eyes
        s.line(at(e * 5 - 2, 0), at(e * 5 + 2, 4), 0.9f, INK);
        s.line(at(e * 5 - 2, 4), at(e * 5 + 2, 0), 0.9f, INK);
      }
      s.line(at(-4, -6), at(0, -5), 0.9f, INK);
      s.line(at(0, -5), at(4, -7), 0.9f, INK);
      for (int k = 0; k < 3; k++) {  // stars
        const float a = time * 5 + k * 2.094f;
        s.dot(c + toScreen({cosf(a) * 19, 15 + sinf(a) * 5}), 2, THING + 1);
      }
      return;
    }

    const bool scared = doing == TUMBLE || doing == FLAIL || doing == FLOAT || thrown >= 0 || flying >= 0;
    const bool angry = doing == SHAKE_FIST;
    for (int e = -1; e <= 1; e += 2) {
      if (blink < 0 && !scared) s.line(at(e * 5 + gx - 1.5f, 2 + gy), at(e * 5 + gx + 1.5f, 2 + gy), 0.8f, INK);
      else s.dot(at(e * 5 + gx, 2 + gy), scared ? 2.6f : 1.8f, INK);
      if (angry) s.line(at(e * 2, 4.5f), at(e * 8, 8), 1.2f, INK);
    }
    if (angry) {
      s.line(at(-3, -6), at(3, -6), 1.6f + 1.4f * fabsf(sinf(since * 15)), INK);  // shouting
    } else if (scared) {
      s.dot(at(gx, -6), 3, INK);
      s.dot(at(gx, -6), 1.5f, BACKGROUND);
    } else if (offended > 0 || doing == GET_UP || doing == DUST_OFF) {
      s.line(at(gx - 3, -7), at(gx, -5.5f), 0.9f, INK);
      s.line(at(gx, -5.5f), at(gx + 3, -7), 0.9f, INK);
    } else {
      s.line(at(gx - 3.5f, -5), at(gx, -6.5f), 0.9f, INK);
      s.line(at(gx, -6.5f), at(gx + 3.5f, -5), 0.9f, INK);
    }
  }

  // What he says cannot be printed.
  void drawCurse(Scene &s, Vec head) const {
    const float hop = 2 * sinf(since * 12);
    auto at = [&](float a, float b) { return head + toScreen({a, b + 27 + hop}); };
    const uint8_t c = THING;
    s.line(at(-17, 4), at(-17, 11), 1.4f, c);  // !
    s.dot(at(-17, -1), 1.6f, c);
    s.line(at(-10, 2), at(-1, 2), 1, c);  // #
    s.line(at(-9, 7), at(0, 7), 1, c);
    s.line(at(-8, -2), at(-6, 11), 1, c);
    s.line(at(-4, -2), at(-2, 11), 1, c);
    s.line(at(7, 0), at(7, 9), 1, c);  // *
    s.line(at(3, 2), at(11, 7), 1, c);
    s.line(at(3, 7), at(11, 2), 1, c);
  }
};

}  // namespace stickman
