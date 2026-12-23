// Draws the room of room_scene.h from any point in front of the glass, plus whatever moves in it.
//
// The glass stays parallel to the back wall wherever the eye is, so on screen all of the back wall
// has one size, as does each row of the floor and each column of a side wall. That is why the walls
// need no division per pixel. All else is triangles and balls, sorted out with a depth buffer. The
// picture is made a strip at a time, as that buffer has to be in fast memory.
#pragma once
#include <stddef.h>
#include <string.h>

#include "quick.h"
#include "room_scene.h"

// Code is usually fetched from flash as needed, which is slow. This is for what runs most.
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define IN_RAM IRAM_ATTR
#else
#define IN_RAM
#endif

namespace room {

using namespace quick;

// Colours are linear light, with 1 for white in good light.
constexpr float channel(int v) { return v / 255.0f * (v / 255.0f) * (0.8f + 0.2f * (v / 255.0f)); }
constexpr V3 hue(int hex) { return {channel(hex >> 16 & 255), channel(hex >> 8 & 255), channel(hex & 255)}; }
inline V3 times(V3 a, V3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline V3 blend(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline float limit(float v, float a, float b) { return v < a ? a : v > b ? b : v; }

class Canvas {
 public:
  static constexpr int STRIP = 32;  // rows
  static constexpr int MAX_FACES = 800, MAX_BALLS = 130, MAX_DOTS = 110, MAX_PIECES = 300, MAX_POINTS = 1800;

  enum Kind : uint8_t {
    LIT,     // a ball or egg with a light and a dark side
    STRIPED,  // the same with a band around it, to see it roll
    FLAT,    // one colour
    // These are drawn last, over the rest.
    GLOW,   // light in the air, strongest in the middle
    PUFF,   // steam
    GHOST,
    BOWL,   // glass with water in it
    SHADOW  // on the floor, drawn before anything else
  };

  // Something flat with four corners, in order around it. With three, the last is the first again.
  struct Face {
    int16_t x[4], y[4];  // 1/16 pixel
    uint16_t z[4];
    uint32_t color[4];
    uint16_t flat;  // its colour if that is the same all over, or else 0
  };
  static constexpr int SHADES = 10;
  struct Ball {
    float x, y, rx, ry, c, s;       // on screen; c and s are how it is turned
    float along, across, front;     // where the light comes from
    float extra[4];
    uint16_t z, zr;                 // depth of the middle, and how much nearer its front is
    uint16_t ramp[SHADES + 1];  // from dark to light; the last is for the band
    Kind kind;
    uint8_t alpha;  // to 32
  };
  struct Dot {
    int16_t x, y;
    uint8_t w, h;
    uint16_t color;
    uint8_t alpha;  // to 32
  };
  struct Range {
    uint8_t first, last;  // strips
  };

  // What has to be in the fastest memory there is, as well as Lists if at all possible.
  struct Fast {
    uint16_t depth[2][SCREEN_W * STRIP];  // larger is nearer; one for each processor
    uint16_t colors[WALLS][COLORS];
    Face faces[MAX_FACES];
    Range ranges[MAX_FACES];
    struct {
      uint32_t at, step;  // in the wall's picture, times 65536, for y = 0 and per row
    } side[SCREEN_W];
    uint8_t backAt[SCREEN_W];
    uint8_t tone[2048];
  };
  struct Point {
    float x, y, k;  // screen place is x + eye.x * k, y + eye.y * k
    uint32_t color;
    uint16_t z;
    uint16_t light[LIGHTS];
  };
  struct Piece {
    V3 n, color;
    float d;
    uint16_t first;
    uint8_t columns, rows;
    bool seen;
  };
  struct Lists {
    Ball balls[MAX_BALLS];
    Dot dots[MAX_DOTS];
    Point points[MAX_POINTS];
    Piece pieces[MAX_PIECES];
  };
  struct Slow {
    uint16_t looks[WALLS][COLORS][LIGHTS * 3];  // with the wallpaper's colour worked in
  };

  // Light on things that move, from the sources themselves.
  V3 sun[LIGHTS];  // colour and strength of each light right now
  V3 bulb;

  // baked: what tools/bake_room.cpp made.
  bool begin(const uint8_t *baked, size_t bytes, Fast *fast, Lists *lists, Slow *slow) {
    prepare();
    f = fast;
    m = lists;
    mixed = slow;
    papered = false;
    const uint8_t *p = baked;
    for (int w = 0; w < WALLS; w++) {
      walls[w] = p;
      p += wallBytes(w);
      looks[w] = p;
      p += COLORS * COLOR_PARTS * 2;
    }
    sky = p;
    p += SKY_W * SKY_H * 2;
    yard = p;
    p += YARD_W * YARD_H * 2;
    lights = p;
    for (int i = 0; i < 2048; i++) {
      const float v = i * (2.5f / 2047), soft = v < 0.6f ? v : 0.6f + 0.4f * (1 - expf((0.6f - v) / 0.4f));
      f->tone[i] = (uint8_t)(255 * powf(soft, 1 / 2.2f) + 0.5f);
    }
    pieceCount = pointCount = 0;
    furniture(*this);
    uint32_t want;
    if (bytes != (size_t)(p - baked) + pointCount * LIGHTS + 4) return false;
    memcpy(&want, baked + bytes - 4, 4);
    return want == (uint32_t)pointCount;
  }

  // For furniture().
  void solid(V3, V3, Color) {}
  void piece(V3 p, V3 u, V3 v, V3 n, Color c, int columns, int rows) {
    if (pieceCount == MAX_PIECES || pointCount + (columns + 1) * (rows + 1) > MAX_POINTS) return;
    m->pieces[pieceCount++] = {n, {channel(c.r), channel(c.g), channel(c.b)}, dot(n, p), (uint16_t)pointCount,
                               (uint8_t)columns, (uint8_t)rows, false};
    for (int j = 0; j <= rows; j++)
      for (int i = 0; i <= columns; i++) {
        const V3 at = p + u * ((float)i / columns) + v * ((float)j / rows);
        const float s = EYE * over(EYE + at.z);
        Point &q = m->points[pointCount];
        q = {HALF_W + at.x * s, HALF_H + at.y * s, 1 - s, 0, (uint16_t)(s * 65000), {}};
        for (int k = 0; k < LIGHTS; k++) {
          const float l = lights[pointCount * LIGHTS + k] / 255.0f;
          q.light[k] = (uint16_t)(l * l * LIGHT_MOST * 16384);
        }
        pointCount++;
      }
  }

  // ---- A new picture

  void start(V3 from, V3 wallpaper) {
    eye = from;
    faceCount = ballCount = dotCount = 0;
    prepareColors(wallpaper);
    prepareWalls();
    for (int i = 0; i < pieceCount; i++) drawPiece(m->pieces[i], (i & 1) == half);
  }

  IN_RAM V3 project(V3 p) const {
    const float s = EYE * over(EYE + p.z);
    return {HALF_W + eye.x + (p.x - eye.x) * s, HALF_H + eye.y + (p.y - eye.y) * s, s};
  }

  // The light that comes from all sides.
  V3 around() const { return sun[LAMP] * 0.3f + sun[FIRE] * 0.07f + sun[MOON] * 0.22f; }

  // How bright something at p is that faces n, for things that are not part of the baked light.
  IN_RAM V3 lightOn(V3 p, V3 n) const {
    V3 sum = around();
    for (int k = LAMP; k <= FIRE; k++) {
      V3 way;
      const float part = reaching(k, p, way), facing = dot(way, n);
      if (facing > 0) sum = sum + sun[k] * (part * facing);
    }
    return sum;
  }

  IN_RAM void triangle(V3 a, V3 b, V3 c, V3 ca, V3 cb, V3 cc) {
    const V3 p[] = {project(a), project(b), project(c)};
    const uint32_t q[] = {pack(ca), pack(cb), pack(cc)};
    add(p[0], p[1], p[2], p[0], q[0], q[1], q[2], q[0]);
  }
  IN_RAM void triangle(V3 a, V3 b, V3 c, V3 color) { triangle(a, b, c, color, color, color); }
  IN_RAM void quad(V3 a, V3 b, V3 c, V3 d, V3 color) {  // corners in order around it
    const V3 p[] = {project(a), project(b), project(c), project(d)};
    const uint32_t q = pack(color);
    add(p[0], p[1], p[2], p[3], q, q, q, q);
  }

  // A line as thick as a stick of radius r.
  IN_RAM void stroke(V3 a, V3 b, float r, V3 color) { stroke(a, b, r, r, color, color); }
  IN_RAM void stroke(V3 a, V3 b, float ra, float rb, V3 ca, V3 cb) {
    const V3 p = project(a), q = project(b);
    const float dx = q.x - p.x, dy = q.y - p.y, square = dx * dx + dy * dy;
    if (square < 0.0001f) return;
    const float part = overRoot(square), wa = most(ra * p.z, 0.5f) * part, wb = most(rb * q.z, 0.5f) * part;
    const V3 p0 = {p.x - dy * wa, p.y + dx * wa, p.z}, p1 = {p.x + dy * wa, p.y - dx * wa, p.z};
    const V3 q0 = {q.x - dy * wb, q.y + dx * wb, q.z}, q1 = {q.x + dy * wb, q.y - dx * wb, q.z};
    const uint32_t c = pack(ca), d = pack(cb);
    add(p0, p1, q1, q0, c, c, d, d);
  }

  // An egg with radii rx and ry, turned by an angle.
  IN_RAM Ball *egg(V3 at, float rx, float ry, V3 color, float angle = 0, Kind kind = LIT) {
    Ball *b = place(at, rx, ry, angle, kind);
    if (!b) return nullptr;
    if (kind == FLAT) {
      b->ramp[0] = pack565(color);
      return b;
    }
    // One light that does the work of all.
    V3 way = {0, 0, 0}, strong = {0, 0, 0};
    for (int k = LAMP; k <= FIRE; k++) {
      V3 d;
      const float part = reaching(k, at, d);
      way = way + d * (part * (sun[k].x + sun[k].y + sun[k].z));
      strong = strong + sun[k] * part;
    }
    way = normal(way + V3{0, -0.02f, -0.02f});
    const V3 dim = around();
    b->along = way.x * b->c + way.y * b->s;
    b->across = way.y * b->c - way.x * b->s;
    b->front = -way.z;
    const V3 dark = times(color, dim * 0.7f), more = times(color, dim * 0.3f + strong) * (1.0f / (SHADES - 1));
    for (int i = 0; i < SHADES; i++) b->ramp[i] = pack565(dark + more * i);
    return b;
  }
  Ball *ball(V3 at, float r, V3 color) { return egg(at, r, r, color); }
  void spot(V3 at, float rx, float ry, V3 color, float angle = 0) { egg(at, rx, ry, color, angle, FLAT); }

  // Turns with its axis, which is around the band.
  void striped(V3 at, float r, V3 color, V3 band, V3 axis) {
    Ball *b = egg(at, r, r, color, 0, STRIPED);
    if (!b) return;
    b->extra[0] = axis.x, b->extra[1] = axis.y, b->extra[2] = -axis.z;
    const V3 on = lightOn(at + V3{0, 0, -r}, normal({0, -0.5f, -0.8f}));
    b->ramp[SHADES] = pack565(times(band, on));
  }

  // Strength is from 0 to 1. extra is for GHOST: the time; and for BOWL: which way is down, and the level.
  void haze(Kind kind, V3 at, float rx, float ry, V3 color, float strength, float e0 = 0, float e1 = 0, float e2 = 0) {
    if (strength < 1 / 32.0f) return;
    Ball *b = place(at, rx, ry, 0, kind);
    if (!b) return;
    b->ramp[0] = pack565(color);
    b->alpha = (uint8_t)(limit(strength, 0, 1) * 32);
    b->extra[0] = e0, b->extra[1] = e1, b->extra[2] = e2;
  }

  void shadow(V3 at, float rx, float rz, float strength) {  // on the floor
    const V3 near = project({at.x, HALF_H, at.z - rz}), far = project({at.x, HALF_H, at.z + rz});
    if (ballCount == MAX_BALLS || strength <= 0.05f) return;
    Ball &b = m->balls[ballCount++];
    b = {};
    b.x = (near.x + far.x) / 2, b.y = (near.y + far.y) / 2;
    b.rx = rx * (near.z + far.z) / 2, b.ry = most(0.5f, (near.y - far.y) / 2);
    b.c = 1;
    b.kind = SHADOW;
    b.alpha = (uint8_t)(limit(strength, 0, 1) * 32);
  }

  // Something outside, far away; x and y are as in bake_room.cpp's sky().
  void dot(float x, float y, int w, int h, V3 color, float strength = 1) {
    put(HALF_W + eye.x + x, HALF_H + eye.y + y, w, h, color, (uint8_t)(32 * strength));
  }
  // Something outside, at a place in space.
  void flake(V3 at, int w, V3 color) {
    const V3 p = project(at);
    put(p.x, p.y, w, w, color, 32);
  }

  // The fire: w by h numbers of heat from 0 to 31, seen through a window in the plane z.
  void setFire(const uint8_t *heat, int w, int h) {
    fire = heat;
    fireW = w;
    fireH = h;
  }

  int faces() const { return faceCount; }
  int balls() const { return ballCount; }
  int dots() const { return dotCount; }
  int points() const { return pointCount; }

  // ---- Making the pixels

  // Rows y0 to y0 + STRIP, as big-endian RGB565. Two may do this at the same time, as painter 0 and 1.
  // pixels should be in fast memory.
  IN_RAM void paint(int y0, uint16_t *pixels, int painter) const {
    const Target out = {pixels, f->depth[painter], y0};
    paintWalls(y0, out.pixels);
    memset(out.depth, 0, sizeof f->depth[0]);
    for (int i = 0; i < dotCount; i++) paintDot(m->dots[i], out);
    for (int i = 0; i < ballCount; i++)
      if (m->balls[i].kind == SHADOW) paintBall(m->balls[i], out);
    paintFire(out);
    const int strip = y0 / STRIP;
    for (int i = 0; i < faceCount; i++)
      if (f->ranges[i].first <= strip && f->ranges[i].last >= strip) paintFace(f->faces[i], out);
    for (int i = 0; i < ballCount; i++)
      if (m->balls[i].kind < GLOW) paintBall(m->balls[i], out);
    for (int i = 0; i < ballCount; i++)
      if (m->balls[i].kind >= GLOW && m->balls[i].kind != SHADOW) paintBall(m->balls[i], out);
  }

 private:
  struct Target {
    uint16_t *pixels, *depth;
    int y0;
  };
  Fast *f = nullptr;
  Lists *m = nullptr;
  Slow *mixed = nullptr;
  bool papered = false;
  V3 paper = {0, 0, 0};
  const uint8_t *walls[WALLS], *looks[WALLS], *sky, *yard, *lights;
  const uint8_t *fire = nullptr;
  int fireW = 0, fireH = 0;
  int pieceCount = 0, pointCount = 0, faceCount = 0, ballCount = 0, dotCount = 0;
  V3 eye = {0, 0, -EYE};
  float window[4];  // on screen: left, right, top, bottom
  uint8_t half = 0;

  static float dot(V3 a, V3 b) { return room::dot(a, b); }

  // Colours pass from linear light to the screen's 0 to 255 here, with the brightest parts softened.
  int tone(float v) const { return f->tone[v <= 0 ? 0 : v >= 2.5f ? 2047 : (int)(v * (2047 / 2.5f))]; }
  // Pixels are RGB565 with the two bytes swapped, as the display takes them.
  static uint16_t swap(uint32_t c) { return c << 8 | (c >> 8 & 0xFF); }
  uint16_t pack565(V3 c) const {
    return swap((tone(c.x) >> 3) << 11 | (tone(c.y) >> 2) << 5 | tone(c.z) >> 3);
  }
  // All three channels in one number with a fraction for each, so that adding and multiplying go for
  // all at once. It does not matter if that overflows, only the outcome has to fit. The channels stay
  // clear of 0 and the top to leave room for rounding.
  static uint32_t join(float r, float g, float b) {  // each 0 to 255
    return (uint32_t)(r * (1984 / 256.0f)) << 21 | (uint32_t)(g * (2016 / 256.0f)) << 10 | (uint32_t)(b * (992 / 256.0f));
  }
  uint32_t pack(V3 c) const {
    auto in = [&](float v) { return limit(tone(v), 14, 246); };
    return join(in(c.x), in(c.y), in(c.z));
  }
  static uint16_t unpack(uint32_t c) { return swap((c >> 16 & 0xF800) | (c >> 10 & 0x07E0) | (c >> 5 & 0x001F)); }

  static uint16_t mix(uint32_t under, uint32_t over, uint32_t alpha) {  // alpha: 0 to 32
    under = swap(under), over = swap(over);
    const uint32_t mask = 0x07E0F81F;  // spreads the channels out so all three mix at once
    const uint32_t a = (under | under << 16) & mask, b = (over | over << 16) & mask;
    const uint32_t c = (a + ((b - a) * alpha >> 5)) & mask;
    return swap(c | c >> 16);
  }

  // The part of a light that gets to p, and the way there. As in bake_room.cpp, but without shadows.
  IN_RAM float reaching(int light, V3 p, V3 &way) const {
    const V3 to = light == LAMP ? bulb : V3{(FIRE_X0 + FIRE_X1) / 2, (FIRE_Y0 + FIRE_Y1) / 2, FIRE_Z - 6};
    const V3 d = to - p;
    const float far = dot(d, d) + 1;
    way = d * overRoot(far);
    if (light == LAMP) return 1.7f * (way.y < -0.4f ? 1 : 0.32f) * 15000 * over(15000 + far);
    return way.z > 0 ? 3.0f * way.z * 3200 * over(3200 + far) : 0;
  }

  // ---- The walls

  IN_RAM void prepareColors(V3 wanted) {
    if (!papered || wanted.x != paper.x || wanted.y != paper.y || wanted.z != paper.z) {
      paper = wanted;
      papered = true;
      for (int w = 0; w < WALLS; w++) {
        const uint16_t *in = reinterpret_cast<const uint16_t *>(looks[w]);
        for (int i = 0; i < COLORS; i++)
          for (int l = 0; l < LIGHTS; l++, in += 4) {
            uint16_t *out = mixed->looks[w][i] + l * 3;
            const float parts[] = {paper.x, paper.y, paper.z};
            for (int k = 0; k < 3; k++) out[k] = (uint16_t)least(65535, in[k] + in[3] * parts[k]);
          }
      }
    }
    // Half of them each time: nobody sees the fire flicker at 30 instead of 60 times a second.
    half ^= 1;
    uint32_t k[LIGHTS][3];
    for (int l = 0; l < LIGHTS; l++) {
      constexpr float ONE = 65536 * (2047 / 2.5f) / COLOR_ONE;
      k[l][0] = (uint32_t)(sun[l].x * ONE), k[l][1] = (uint32_t)(sun[l].y * ONE), k[l][2] = (uint32_t)(sun[l].z * ONE);
    }
    for (int w = 0; w < WALLS; w++)
      for (int i = half; i < COLORS; i += 2) {
        const uint16_t *in = mixed->looks[w][i];
        auto look = [&](int j) {
          const uint32_t v = (in[j] * k[0][j] + in[j + 3] * k[1][j] + in[j + 6] * k[2][j]) >> 16;
          return (int)f->tone[v > 2047 ? 2047 : v];
        };
        f->colors[w][i] = swap((look(0) >> 3) << 11 | (look(1) >> 2) << 5 | look(2) >> 3);
      }
  }

  // Which of a wall's pictures to use when that wall is this many pixels across on screen, and where it is.
  static int copyFor(int wall, float pixels, int &rows) {
    int at = 0;
    rows = ACROSS[wall];
    for (int c = 1; c < COPIES[wall] && rows > pixels * 1.5f; c++) {
      at += rows * ALONG[wall];
      rows /= 2;
    }
    return at;
  }

  void prepareWalls() {
    constexpr float FAR_TIMES = 1 / FAR_SCALE;
    int rows[2], offset[2];
    for (int side = 0; side < 2; side++) offset[side] = copyFor(side, (HALF_W + (side ? -eye.x : eye.x)) * (1 - FAR_SCALE), rows[side]);
    const float scale = (ALONG[LEFT] - 0.04f) / SCREEN_H;
    for (int i = 0; i < SCREEN_W; i++) {
      const float cx = i + 0.5f - HALF_W, d = cx - eye.x;
      const int side = d > 0;
      float times = fabsf(d) < 0.01f ? FAR_TIMES : ((side ? HALF_W : -HALF_W) - eye.x) * over(d);
      if (times < 1) times = 1;
      if (times > FAR_TIMES) times = FAR_TIMES;
      int row = (int)((1 - over(times)) * (rows[side] * (1 / (1 - FAR_SCALE))));
      if (row >= rows[side]) row = rows[side] - 1;
      f->side[i].at = (uint32_t)(offset[side] + row * ALONG[LEFT]) << 16;
      f->side[i].at += (uint32_t)(int32_t)(((eye.y + HALF_H + (0.5f - HALF_H - eye.y) * times) * scale + 0.02f) * 65536);
      f->side[i].step = (uint32_t)(times * scale * 65536);
      const int back = (int)((eye.x + d * FAR_TIMES + HALF_W) * ((float)ALONG[BACK] / SCREEN_W));
      f->backAt[i] = back < 0 ? 0 : back >= ALONG[BACK] ? ALONG[BACK] - 1 : back;
    }
    const V3 a = project({WINDOW_X0, WINDOW_Y0, DEPTH}), b = project({WINDOW_X1, WINDOW_Y1, DEPTH});
    window[0] = a.x, window[1] = b.x, window[2] = a.y, window[3] = b.y;
  }

  static int pixelFrom(float edge) {  // the first pixel whose middle is past it
    return edge <= 0.5f ? 0 : edge >= SCREEN_W ? SCREEN_W : roundUp(edge - 0.5f);
  }

  IN_RAM void paintWalls(int y0, uint16_t *out) const {
    constexpr float FAR_TIMES = 1 / FAR_SCALE;
    int flatRows[2], flatOffset[2];
    for (int k = 0; k < 2; k++)
      flatOffset[k] = copyFor(FLOOR + k, (HALF_H + (k ? eye.y : -eye.y)) * (1 - FAR_SCALE), flatRows[k]);
    const int windowX0 = pixelFrom(window[0]), windowX1 = pixelFrom(window[1]);

    for (int y = y0; y < y0 + STRIP; y++, out += SCREEN_W) {
      const float cy = y + 0.5f - HALF_H, d = cy - eye.y;
      const bool ceiling = d < 0;
      float times = fabsf(d) < 0.01f ? 1000 : ((ceiling ? -HALF_H : HALF_H) - eye.y) * over(d);
      if (times < 1) times = 1;
      const bool back = times >= FAR_TIMES;
      if (back) times = FAR_TIMES;
      const float part = over(times);
      const int left = pixelFrom(HALF_W + eye.x + (-HALF_W - eye.x) * part);
      const int right = pixelFrom(HALF_W + eye.x + (HALF_W - eye.x) * part);

      paintSide(LEFT, 0, left, y, out);
      paintSide(RIGHT, right, SCREEN_W, y, out);

      if (!back) {
        const int wall = ceiling ? CEILING : FLOOR, k = ceiling;
        int row = (int)((1 - over(times)) * (flatRows[k] * (1 / (1 - FAR_SCALE))));
        if (row >= flatRows[k]) row = flatRows[k] - 1;
        const uint8_t *in = walls[wall] + flatOffset[k] + row * ALONG[wall];
        const uint16_t *colors = f->colors[wall];
        const float scale = (ALONG[FLOOR] - 0.04f) / SCREEN_W;
        const int32_t step = (int32_t)(times * scale * 65536);
        int32_t x = (int32_t)(((eye.x + (left + 0.5f - HALF_W - eye.x) * times + HALF_W) * scale + 0.02f) * 65536);
        if (x < 0) x = 0;
        for (int i = left; i < right; i++, x += step) out[i] = colors[in[x >> 16]];
        continue;
      }
      int row = (int)((eye.y + d * FAR_TIMES + HALF_H) * ((float)ACROSS[BACK] / SCREEN_H));
      row = row < 0 ? 0 : row >= ACROSS[BACK] ? ACROSS[BACK] - 1 : row;
      const uint8_t *in = walls[BACK] + row * ALONG[BACK];
      const uint16_t *colors = f->colors[BACK];
      const bool open = y + 0.5f > window[2] && y + 0.5f < window[3];
      const int stop = open ? (windowX0 < left ? left : windowX0 > right ? right : windowX0) : right;
      const int go = open ? (windowX1 < stop ? stop : windowX1 > right ? right : windowX1) : right;
      for (int i = left; i < stop; i++) out[i] = colors[in[f->backAt[i]]];
      if (go > stop) paintOutside(y, stop, go, out);
      for (int i = go; i < right; i++) out[i] = colors[in[f->backAt[i]]];
    }
  }

  IN_RAM void paintSide(int wall, int from, int to, uint32_t y, uint16_t *out) const {
    const uint8_t *in = walls[wall];
    const uint16_t *colors = f->colors[wall];
    const auto *side = f->side + from;
    for (uint16_t *p = out + from, *const stop = out + to; p < stop; p++, side++) *p = colors[in[(side->at + y * side->step) >> 16]];
  }

  static int inside(int v, int most) { return v < 0 ? 0 : v > most ? most : v; }

  IN_RAM void paintOutside(int y, int from, int to, uint16_t *out) const {
    const float u = from + 0.5f - HALF_W - eye.x, v = y + 0.5f - HALF_H - eye.y;
    const uint16_t *far = reinterpret_cast<const uint16_t *>(sky) +
                          inside((int)(v + SKY_Y), SKY_H - 1) * SKY_W + inside((int)(u + SKY_X), SKY_W - (to - from));
    memcpy(out + from, far, (to - from) * 2);
    const float part = 1 / YARD_AWAY;
    const int row = roundDown(v + eye.y * part + YARD_Y), first = roundDown(u + eye.x * part + YARD_X);
    if (row < 0) return;
    const uint16_t *near = reinterpret_cast<const uint16_t *>(yard) + inside(row, YARD_H - 1) * YARD_W;
    for (int i = from; i < to; i++) {
      const uint16_t c = near[inside(first + i - from, YARD_W - 1)];
      if (c) out[i] = c;
    }
  }

  void put(float x, float y, int w, int h, V3 color, uint8_t alpha) {
    int x0 = roundDown(x + 0.5f), y0 = roundDown(y + 0.5f), x1 = x0 + w, y1 = y0 + h;
    const int wx0 = pixelFrom(window[0]), wx1 = pixelFrom(window[1]);
    const int wy0 = roundUp(most(window[2], 0) - 0.5f), wy1 = roundUp(least(window[3], SCREEN_H) - 0.5f);
    if (x0 < wx0) x0 = wx0;
    if (x1 > wx1) x1 = wx1;
    if (y0 < wy0) y0 = wy0;
    if (y1 > wy1) y1 = wy1;
    if (x0 >= x1 || y0 >= y1 || dotCount == MAX_DOTS) return;
    m->dots[dotCount++] = {(int16_t)x0, (int16_t)y0, (uint8_t)(x1 - x0), (uint8_t)(y1 - y0), pack565(color), alpha};
  }

  IN_RAM void paintDot(const Dot &d, const Target &out) const {
    const int y0 = out.y0;
    for (int y = d.y < y0 ? y0 : d.y; y < d.y + d.h && y < y0 + STRIP; y++)
      for (int x = d.x; x < d.x + d.w; x++) {
        uint16_t &p = out.pixels[(y - y0) * SCREEN_W + x];
        p = mix(p, d.color, d.alpha);
      }
  }

  IN_RAM void paintFire(const Target &out) const {
    if (!fire) return;
    const int y0 = out.y0;
    const V3 a = project({FIRE_X0, FIRE_Y0, FIRE_Z}), b = project({FIRE_X1, FIRE_Y1, FIRE_Z});
    const int x0 = pixelFrom(a.x), x1 = pixelFrom(b.x);
    const float perX = fireW / (b.x - a.x), perY = fireH / (b.y - a.y);
    const uint16_t z = (uint16_t)(a.z * 65000);
    int from = roundUp(a.y - 0.5f), to = roundUp(b.y - 0.5f);
    if (from < y0) from = y0;
    if (to > y0 + STRIP) to = y0 + STRIP;
    for (int y = from; y < to; y++) {
      const uint8_t *in = fire + inside((int)((y + 0.5f - a.y) * perY), fireH - 1) * fireW;
      for (int x = x0; x < x1; x++) {
        const int h = in[inside((int)((x + 0.5f - a.x) * perX), fireW - 1)];  // dark red to yellow to white
        const int r = 3 + h * 2, g = h < 7 ? 1 : (h - 7) * 5 / 2, b2 = h < 20 ? 1 : (h - 20) * 2;
        const int i = (y - y0) * SCREEN_W + x;
        out.pixels[i] = swap((r > 31 ? 31 : r) << 11 | (g > 63 ? 63 : g) << 5 | (b2 > 31 ? 31 : b2));
        out.depth[i] = z;
      }
    }
  }

  // ---- Faces

  // Like the walls, its colours are worked out every other time, unless it was not there just before.
  IN_RAM void drawPiece(Piece &p, bool turn) {
    if (dot(p.n, eye) <= p.d) {  // seen from behind
      p.seen = false;
      return;
    }
    V3 at[64];
    const int across = p.columns + 1, count = across * (p.rows + 1);
    Point *const points = m->points + p.first;
    for (int i = 0; i < count; i++) at[i] = {points[i].x + eye.x * points[i].k, points[i].y + eye.y * points[i].k, 1 - points[i].k};
    if (turn || !p.seen) {
      V3 k[LIGHTS];
      for (int l = 0; l < LIGHTS; l++) k[l] = times(p.color, sun[l]) * (1 / 16384.0f);
      for (int i = 0; i < count; i++) points[i].color = pack(k[0] * points[i].light[0] + k[1] * points[i].light[1] + k[2] * points[i].light[2]);
    }
    p.seen = true;
    for (int j = 0; j < p.rows; j++)
      for (int i = 0; i < p.columns; i++) {
        const int a = j * across + i, b = a + 1, c = a + across, d = c + 1;
        add(at[a], at[b], at[d], at[c], points[a].color, points[b].color, points[d].color, points[c].color);
      }
  }

  static int firstPixel(int v) { return (v + 7) >> 4; }  // whose middle is not before v, which is in 1/16 pixel

  static constexpr uint32_t HALVES = 0x7FEFFDFF;  // without what would shift into the next channel
  static uint16_t average(uint32_t a, uint32_t b) { return unpack((a >> 1 & HALVES) + (b >> 1 & HALVES)); }
  static bool near(uint32_t a, uint32_t b) {
    const int red = (int)(a >> 21) - (int)(b >> 21), green = (int)(a >> 10 & 2047) - (int)(b >> 10 & 2047), blue = (int)(a & 1023) - (int)(b & 1023);
    return red < 50 && red > -50 && green < 50 && green > -50 && blue < 25 && blue > -25;
  }

  // Whether the colours of four corners are too far from fitting one slope for paintFace().
  static bool bent(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    auto off = [&](int shift, int mask) {
      return (int)(a >> shift & mask) - (int)(b >> shift & mask) + (int)(c >> shift & mask) - (int)(d >> shift & mask);
    };
    const int red = off(21, 2047), green = off(10, 2047), blue = off(0, 1023);
    return red > 160 || red < -160 || green > 160 || green < -160 || blue > 80 || blue < -80;
  }

  IN_RAM void add(const V3 &a, const V3 &b, const V3 &c, const V3 &d, uint32_t ca, uint32_t cb, uint32_t cc, uint32_t cd) {
    if (faceCount == MAX_FACES) return;
    Face &face = f->faces[faceCount];
    const V3 *const corners[] = {&a, &b, &c, &d};
    int left = 32767, right = -32767, top = 32767, bottom = -32767;
    for (int i = 0; i < 4; i++) {
      const int x = (int)(limit(corners[i]->x, -1000, 1000) * 16), y = (int)(limit(corners[i]->y, -1000, 1000) * 16);
      if (x < left) left = x;
      if (x > right) right = x;
      if (y < top) top = y;
      if (y > bottom) bottom = y;
      face.x[i] = x, face.y[i] = y;
      face.z[i] = (uint16_t)(corners[i]->z * 65000);
    }
    left = firstPixel(left), right = firstPixel(right), top = firstPixel(top), bottom = firstPixel(bottom);
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > SCREEN_W) right = SCREEN_W;
    if (bottom > SCREEN_H) bottom = SCREEN_H;
    if (left >= right || top >= bottom) return;
    if (&a != &d && bent(ca, cb, cc, cd)) {  // three corners always fit
      add(a, b, c, a, ca, cb, cc, ca);
      add(a, c, d, a, ca, cc, cd, ca);
      return;
    }
    face.color[0] = ca, face.color[1] = cb, face.color[2] = cc, face.color[3] = cd;
    face.flat = 0;
    // Do not bother with differences that the screen can hardly show.
    if (near(ca, cc) && near(cb, cd) && near(ca, cb)) face.flat = average(ca, cc);
    f->ranges[faceCount++] = {(uint8_t)(top / STRIP), (uint8_t)((bottom - 1) / STRIP)};
  }

  IN_RAM void paintFace(const Face &t, const Target &out) const {
    // How a value that is known at the corners changes per pixel to the right and down, from the
    // differences along the diagonals.
    const int ax = t.x[2] - t.x[0], ay = t.y[2] - t.y[0], bx = t.x[3] - t.x[1], by = t.y[3] - t.y[1];
    const int area = ax * by - ay * bx;
    if (!area) return;
    const float part = 16 * over(area), rightA = by * part, rightB = -ay * part, downA = -bx * part, downB = ax * part;
    // Values are followed as integers from the pixel at (px, py).
    const int px = t.x[0] >> 4, py = t.y[0] >> 4;
    const float dx = (px * 16 + 8 - t.x[0]) * (1 / 16.0f), dy = (py * 16 + 8 - t.y[0]) * (1 / 16.0f);
    uint32_t zRight, zDown, zStart, right = 0, down = 0, start = 0;
    {
      const float a = (int)t.z[2] - (int)t.z[0], b = (int)t.z[3] - (int)t.z[1];
      const float r = limit(a * rightA + b * rightB, -65000, 65000), d = limit(a * downA + b * downB, -65000, 65000);
      zRight = (uint32_t)(int32_t)(r * 4096), zDown = (uint32_t)(int32_t)(d * 4096);
      zStart = (uint32_t)(int32_t)((t.z[0] + r * dx + d * dy) * 4096);
    }
    uint32_t flat = t.flat;
    if (!flat)
      for (int shift : {21, 10, 0}) {
        const int mask = shift ? 2047 : 1023;
        const int c0 = t.color[0] >> shift & mask, c1 = t.color[1] >> shift & mask, c2 = t.color[2] >> shift & mask, c3 = t.color[3] >> shift & mask;
        const float a = c2 - c0, b = c3 - c1;
        const int low = lower(lower(c0, c1), lower(c2, c3)), range = -lower(lower(-c0, -c1), lower(-c2, -c3)) - low;
        const float r = a * rightA + b * rightB, d = a * downA + b * downB;
        if (r > range || r < -range || d > range || d < -range) {  // a sliver
          flat = average(t.color[0], t.color[2]);
          break;
        }
        // Four corners need not fit one slope, so begin where it fits all of them equally well.
        const float c = (c0 + c1 + c2 + c3) * 0.25f - r * toMiddle(t.x) - d * toMiddle(t.y);
        right += (uint32_t)roundDown(r + 0.5f) << shift;
        down += (uint32_t)roundDown(d + 0.5f) << shift;
        start += (uint32_t)roundDown(c + r * dx + d * dy) << shift;
      }

    int y = SCREEN_H, bottom = 0;
    for (int i = 0; i < 4; i++) {
      const int row = firstPixel(t.y[i]);
      if (row < y) y = row;
      if (row > bottom) bottom = row;
    }
    if (y < out.y0) y = out.y0;
    if (bottom > out.y0 + STRIP) bottom = out.y0 + STRIP;
    while (y < bottom) {
      // The edges on either side of this row, in 1/16384 pixel, and the row where the first of them ends.
      uint32_t x[2] = {0, 0}, step[2] = {0, 0};
      int stop = bottom;
      for (int i = 0; i < 4; i++) {
        const int j = (i + 1) & 3, tall = t.y[j] - t.y[i];
        const int p = tall > 0 ? i : j, q = tall > 0 ? j : i;  // from top to bottom
        const int last = firstPixel(t.y[q]);
        if (firstPixel(t.y[p]) > y || last <= y) continue;
        if (last < stop) stop = last;
        const int slant = (t.x[q] - t.x[p]) * 16384 / (t.y[q] - t.y[p]), side = (tall > 0) == (area > 0);
        x[side] = (uint32_t)(t.x[p] * 1024 + (int)((int64_t)slant * (y * 16 + 8 - t.y[p]) >> 4));
        step[side] = (uint32_t)slant;
      }
      paintRows(flat, y, stop, x, step, zStart + (y - py) * zDown - px * zRight, zRight, zDown,
                start + (y - py) * down - px * right, right, down, out);
      y = stop;
    }
  }
  static int lower(int a, int b) { return a < b ? a : b; }
  static float toMiddle(const int16_t *v) { return (v[1] + v[2] + v[3] - 3 * v[0]) * (1 / 64.0f); }  // from corner 0, in pixels

  // z and color are those at x = 0 in the first row.
  static __attribute__((noinline)) IN_RAM void paintRows(uint32_t flat, int y, int stop, uint32_t *x, uint32_t *step, uint32_t z, uint32_t zRight,
                                                  uint32_t zDown, uint32_t color, uint32_t right, uint32_t down, const Target &out) {
    uint32_t x0 = x[0], x1 = x[1];
    const uint32_t step0 = step[0], step1 = step[1];
    uint16_t *row = out.pixels + (y - out.y0) * SCREEN_W;
    const ptrdiff_t toDepth = out.depth - out.pixels;
    for (int rows = stop - y; rows > 0; rows--, row += SCREEN_W, x0 += step0, x1 += step1, z += zDown, color += down) {
      int i = (int32_t)(x0 + 8191) >> 14, end = (int32_t)(x1 + 8191) >> 14;
      if (i < 0) i = 0;
      if (end > SCREEN_W) end = SCREEN_W;
      int count = end - i;
      if (count <= 0) continue;
      uint16_t *pixel = row + i, *depth = pixel + toDepth;
      uint32_t here = z + i * zRight;
      if (flat || count < 4) {
        const uint16_t c = flat ? flat : unpack(color + (i + (count >> 1)) * right);
        do {
          if (here >> 12 >= *depth) *depth = here >> 12, *pixel = c;
          pixel++, depth++, here += zRight;
        } while (--count);
      } else {
        uint32_t c = color + i * right;
        do {
          if (here >> 12 >= *depth) *depth = here >> 12, *pixel = unpack(c);
          pixel++, depth++, here += zRight, c += right;
        } while (--count);
      }
    }
  }

  // ---- Balls

  IN_RAM Ball *place(V3 at, float rx, float ry, float angle, Kind kind) {
    const V3 p = project(at);
    rx = most(rx * p.z, 0.55f);
    ry = most(ry * p.z, 0.55f);
    const float reach = rx > ry ? rx : ry;
    if (ballCount == MAX_BALLS || at.z < -EYE / 2 || p.x + reach < 0 || p.x - reach > SCREEN_W || p.y + reach < 0 ||
        p.y - reach > SCREEN_H)
      return nullptr;
    Ball &b = m->balls[ballCount++];
    b.x = p.x, b.y = p.y, b.rx = rx, b.ry = ry;
    b.c = angle ? cosine(angle) : 1;
    b.s = angle ? sine(angle) : 0;
    b.z = (uint16_t)(p.z * 65000);
    b.zr = (uint16_t)((rx < ry ? rx : ry) * p.z * (65000 / EYE));  // as deep as it is thick
    b.kind = kind;
    b.alpha = 32;
    return &b;
  }

  IN_RAM void paintBall(const Ball &b, const Target &out) const {
    const int y0 = out.y0;
    static const uint8_t *const ROUND = roundness();
    const float reach = b.c == 1 ? b.ry : root(b.rx * b.rx * b.s * b.s + b.ry * b.ry * b.c * b.c);
    const float wide = b.c == 1 ? b.rx : root(b.rx * b.rx * b.c * b.c + b.ry * b.ry * b.s * b.s);
    const float below = b.kind == GHOST ? 1.25f * reach : reach;
    int from = roundUp(b.y - reach - 0.5f), to = roundUp(b.y + below - 0.5f);
    if (from < y0) from = y0;
    if (to > y0 + STRIP) to = y0 + STRIP;
    if (from >= to) return;
    const int x0 = pixelFrom(b.x - wide), x1 = pixelFrom(b.x + wide);
    const float overX = over(b.rx), overY = over(b.ry);
    const float ux = b.c * overX, vx = -b.s * overY;  // per pixel to the right
    const uint32_t color = b.ramp[0];
    const float seen = b.kind == GLOW || b.kind == PUFF ? 1 - root(over(b.alpha)) : 1;
    for (int y = from; y < to; y++) {
      const float dx = x0 + 0.5f - b.x, dy = y + 0.5f - b.y;
      float u = (dx * b.c + dy * b.s) * overX, v = (dy * b.c - dx * b.s) * overY;  // within the ball, -1 to 1
      uint16_t *pixel = out.pixels + (y - y0) * SCREEN_W + x0, *depth = out.depth + (y - y0) * SCREEN_W + x0;
      switch (b.kind) {
        case LIT:
        case STRIPED:
          for (int x = x0; x < x1; x++, pixel++, depth++, u += ux, v += vx) {
            const float far = u * u + v * v;
            if (far >= 1) continue;
            const float up = ROUND[(int)(far * 64)] * (1 / 255.0f);
            const uint32_t z = b.z + (uint32_t)(b.zr * up);
            if (z < *depth) continue;
            *depth = z;
            const float lit = u * b.along + v * b.across + up * b.front;
            int step = lit <= -0.3f ? 0 : (int)((lit + 0.3f) * (SHADES / 1.3f));  // softer than a real ball
            if (b.kind == STRIPED) {
              const float off = u * b.extra[0] + v * b.extra[1] + up * b.extra[2];
              if (off > -0.22f && off < 0.22f) {
                *pixel = mix(b.ramp[0], b.ramp[SHADES], 8 + step * 2);
                continue;
              }
            }
            *pixel = b.ramp[step < SHADES ? step : SHADES - 1];
          }
          break;
        case FLAT:
          for (int x = x0; x < x1; x++, pixel++, depth++, u += ux, v += vx)
            if (u * u + v * v < 1 && b.z >= *depth) *depth = b.z, *pixel = b.ramp[0];
          break;
        case SHADOW:
          for (int x = x0; x < x1; x++, pixel++, u += ux) {
            const float far = u * u + v * v;
            if (far < 1) *pixel = mix(*pixel, 0, (uint32_t)(b.alpha * (far < 0.4f ? 1 : (1 - far) * 1.667f)));
          }
          break;
        case GLOW:
        case PUFF: {
          const float half = root(most(0, seen - v * v)) * b.rx;  // beyond that it is too thin to change anything
          const int first = pixelFrom(b.x - half), last = pixelFrom(b.x + half);
          pixel += first - x0, depth += first - x0, u += (first - x0) * ux;
          const float most = 1 - v * v;
          for (int x = first; x < last; x++, pixel++, depth++, u += ux) {
            const float in = most - u * u;
            if (b.z >= *depth) *pixel = mix(*pixel, color, (uint32_t)(b.alpha * in * in));
          }
          break;
        }
        case GHOST: {
          for (int x = x0; x < x1; x++, pixel++, depth++, u += ux) {
            if (v < 0 ? u * u + v * v >= 1 : v > 0.95f + 0.17f * sine(u * 9 + b.extra[0] * 5)) continue;
            if (b.z < *depth) continue;
            const float edge = u * u;
            *pixel = mix(*pixel, color, (uint32_t)(b.alpha * (0.7f + 0.3f * edge) * (v > 0.2f ? 1.15f - v * 0.75f : 1)));
          }
          break;
        }
        case BOWL:
          for (int x = x0; x < x1; x++, pixel++, depth++, u += ux) {
            const float far = u * u + v * v;
            if (far >= 1 || b.z < *depth) continue;
            const float under = u * b.extra[0] + v * b.extra[1] - b.extra[2];
            uint16_t c = *pixel;
            if (under > 0) c = mix(c, color, under < 0.12f ? 20 : 9);
            if (far > 0.8f) c = mix(c, swap(0xEFBF), (uint32_t)((far - 0.8f) * 70) * b.alpha >> 5);
            const float hx = u + 0.42f, hy = v + 0.5f;
            if (hx * hx * 1.5f + hy * hy < 0.035f) c = mix(c, 0xFFFF, 22 * b.alpha >> 5);
            *pixel = c;
          }
          break;
      }
    }
  }

  static const uint8_t *roundness() {  // how far a ball sticks out, by the square of the distance to its middle
    static uint8_t table[65];
    for (int i = 0; i < 65; i++) table[i] = (uint8_t)(255 * sqrtf(1 - i / 64.0f));
    return table;
  }
};

}  // namespace room
