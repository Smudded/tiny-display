// Works out how the room of room_scene.h is lit, and paints its walls and what is outside.
// Run it on a computer after changing either, from the folder firmware:
//
//   c++ -std=c++17 -O3 tools/bake_room.cpp -o /tmp/bake_room -lpthread && /tmp/bake_room src/room.bin
//
// It follows light around the room for each lamp, fire and moon by themselves, so that the display
// can turn them up and down. The colours of each wall are then reduced to 256 numbered ones, each
// of which says how it looks in each light.
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <functional>
#include <thread>
#include <vector>

#include "../src/room_scene.h"
using namespace room;

struct Random {
  uint64_t s;
  float operator()() {
    s ^= s << 13, s ^= s >> 7, s ^= s << 17;
    return (s >> 40) / 16777216.0f;
  }
};

static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float smooth(float a, float b, float v) {
  v = clamp01((v - a) / (b - a));
  return v * v * (3 - 2 * v);
}
static V3 mix(V3 a, V3 b, float t) { return a + (b - a) * t; }
static V3 rgb(int hex) {  // to linear light
  auto f = [](int v) { return powf(v / 255.0f, 2.2f); };
  return {f(hex >> 16 & 255), f(hex >> 8 & 255), f(hex & 255)};
}
static float noise(int x, int y) {
  uint32_t h = x * 374761393u + y * 668265263u;
  h = (h ^ h >> 13) * 1274126177u;
  return ((h ^ h >> 16) & 0xFFFF) / 65535.0f;
}
static float smoothNoise(float x, float y) {
  const int i = floorf(x), j = floorf(y);
  const float u = smooth(0, 1, x - i), v = smooth(0, 1, y - j);
  return (noise(i, j) * (1 - u) + noise(i + 1, j) * u) * (1 - v) + (noise(i, j + 1) * (1 - u) + noise(i + 1, j + 1) * u) * v;
}

// ---- What the walls are painted with

struct Paint {
  V3 color;
  float paper = 0;  // how much of the wallpaper's own colour, which is chosen later
  V3 glow = {0, 0, 0};
};
static const V3 PAPER_GUESS = rgb(0x4F7F78);  // for the light it reflects

static bool star(float x, float y, float r) {  // five points
  const float a = atan2f(x, -y), d = sqrtf(x * x + y * y), k = 6.2832f / 5;
  const float b = fabsf(fmodf(a + 10 * k + k / 2, k) - k / 2);
  return d * cosf(b) + d * sinf(b) * 1.6f < r * 0.62f && d < r;
}

static Paint sidePaint(float along, float y) {  // wallpaper above wood panels
  Paint p;
  if (y < 104) {
    const float s = fmodf(along + 1000, 20);
    p.paper = s < 10 ? 1 : 0.84f;
    const float mx = fmodf(along + 1000, 20) - 5, my = fmodf(y + 1000 + (((int)((along + 1000) / 20)) & 1) * 12, 24) - 12;
    if (fabsf(mx) * 1.4f + fabsf(my) < 4.2f) p.paper = 1.45f;
    p.color = {0, 0, 0};
    return p;
  }
  p.color = rgb(0xE6DCC4);
  const float s = fmodf(along + 1000 + 1, 24), h = y - 104;
  if (h < 5) p.color = p.color * (h < 1 ? 1.1f : h > 4 ? 0.45f : 0.95f);
  else if (h > 48) p.color = p.color * (h < 49 ? 0.5f : 0.9f);
  else if (s > 3 && s < 21 && h > 10 && h < 43) {
    const float edge = fminf(fminf(s - 3, 21 - s), fminf(h - 10, 43 - h));
    p.color = p.color * (edge < 1.1f ? (s - 3 < 1.1f || h - 10 < 1.1f ? 0.5f : 1.12f) : 0.86f);
  }
  return p;
}

static void picture(Paint &p, float u, float v) {  // a sunset at sea, u and v from 0 to 1
  p.paper = 0;
  p.color = mix(rgb(0x3B4A7A), rgb(0xF2A65A), smooth(0, 0.6f, v));
  const float d = hypotf(u - 0.62f, (v - 0.55f) * 0.9f);
  if (d < 0.11f) p.color = rgb(0xFFE9A8);
  if (v > 0.6f) p.color = mix(rgb(0x2B5470), rgb(0xE79A5A), fabsf(u - 0.62f) < 0.1f + 0.05f * sinf(v * 90) ? 0.7f : 0.1f);
  if (v > 0.66f && v < 0.72f && fabsf(u - 0.32f) < 0.13f - (v - 0.66f)) p.color = rgb(0x3A2418);
  if (v < 0.65f && v > 0.32f && u > 0.33f && u - 0.33f < (v - 0.32f) * 0.45f) p.color = rgb(0xF4EEDC);
  if (v < 0.65f && v > 0.38f && u < 0.315f && 0.315f - u < (v - 0.38f) * 0.35f) p.color = rgb(0xE4DCC4);
}

static Paint paint(int wall, V3 at) {
  Paint p;
  switch (wall) {
    case LEFT: {
      p = sidePaint(at.z, at.y);
      const float u = (at.z - 168) / 44, v = (at.y + 78) / 40;
      if (u > -0.08f && u < 1.08f && v > -0.09f && v < 1.09f) {
        p.paper = 0;
        p.color = rgb(0x6A4426);
        if (u > 0 && u < 1 && v > 0 && v < 1) picture(p, u, v);
      }
      // The little door, with a round top.
      const float middle = (DOOR_Z0 + DOOR_Z1) / 2, half = (DOOR_Z1 - DOOR_Z0) / 2;
      auto inside = [&](float more) {
        const float dz = fabsf(at.z - middle);
        const float top = DOOR_Y + half;
        return at.y > top ? dz < half + more : hypotf(dz, at.y - top) < half + more;
      };
      if (inside(2.2f)) p.color = rgb(0x5A3A22), p.paper = 0;
      if (inside(0)) {
        p.color = rgb(0xB03A2E) * (fmodf(at.z - DOOR_Z0, 5) < 0.7f ? 0.55f : 1);
        if (hypotf(at.z - middle, at.y - DOOR_Y - 10) < 2.6f) p.color = rgb(0xFFD98A), p.glow = rgb(0xFFC860) * 0.9f;
        if (hypotf(at.z - DOOR_Z1 + 4, at.y - 144) < 1.2f) p.color = rgb(0xF0C860);
      }
      break;
    }
    case RIGHT:
      p = sidePaint(at.z, at.y);
      if (at.z > PICTURE_Z0 && at.z < PICTURE_Z1 && at.y > PICTURE_Y0 && at.y < PICTURE_Y1) p.color = rgb(0xF3ECD8), p.paper = 0;
      if (at.y > 150 ? fabsf(at.z - HOLE_Z) < 7 : hypotf(at.z - HOLE_Z, at.y - 150) < 7) p.color = {0.002f, 0.002f, 0.002f};
      break;
    case BACK:
      p = sidePaint(at.x, at.y);
      if (at.y > 154 ? fabsf(at.x - HOLE_X) < 5.5f : hypotf(at.x - HOLE_X, at.y - 154) < 5.5f) p.color = {0.002f, 0.002f, 0.002f};
      break;
    case CEILING:
      p.color = rgb(0xD8D0BE) * (0.94f + 0.1f * smoothNoise(at.x / 5, at.z / 5));
      // Stars that shine in the dark. Between the first two beams they make a heart.
      for (int i = 0; i < 16; i++) {
        const float t = i * 6.2832f / 16, s = sinf(t);
        const float hx = 38 * s * s * s, hz = 98 - 2.1f * (13 * cosf(t) - 5 * cosf(2 * t) - 2 * cosf(3 * t) - cosf(4 * t));
        if (star(at.x - hx, at.z - hz, 4.6f)) p.color = rgb(0xE4EAC0), p.glow = rgb(0x9CFFB0) * 1.1f;
      }
      for (int i = 0; i < 14; i++)
        if (star(at.x - 150 * (noise(i, 3) - 0.5f), at.z - 154 - 58 * noise(i, 4), 3 + 2 * noise(i, 5)))
          p.color = rgb(0xE4EAC0), p.glow = rgb(0x9CFFB0) * 0.9f;
      break;
    case FLOOR: {
      const float w = 14.333f, x = at.x + 86;
      const int board = x / w;
      const float in = x - board * w, end = fmodf(at.z + 400 + noise(board, 9) * 90, 90);
      const int plank = board * 7 + (int)((at.z + 400 + noise(board, 9) * 90) / 90);
      p.color = mix(rgb(0x9A6238), rgb(0xC08A54), noise(plank, 1));
      p.color = p.color * (0.8f + 0.4f * smoothNoise(x * 0.9f, at.z * 0.05f + plank * 9));
      if (in < 1 || end < 1.4f) p.color = p.color * 0.3f;
      if (at.x > 22 && at.z > 184) {  // stone under the stove
        const float tx = fmodf(at.x - 22, 16), tz = fmodf(at.z - 184, 19);
        p.color = rgb(0x6E7078) * (0.8f + 0.35f * noise((int)((at.x - 22) / 16), 50 + (int)((at.z - 184) / 19)));
        if (tx < 1 || tz < 1.6f) p.color = rgb(0x34343A);
      }
      const float d = hypotf(at.x / 62, (at.z - 126) / 56), a = atan2f((at.z - 126) / 56, at.x / 62);
      if (d < 1) {  // the rug
        const V3 red = rgb(0xA03238), cream = rgb(0xEAD9B0), navy = rgb(0x2C3A5E), gold = rgb(0xCF9A48);
        p.color = d > 0.95f ? cream : d > 0.8f ? (fmodf(a + 10, 0.2618f) < 0.13f ? navy : gold) : d > 0.76f ? cream : red;
        if (d < 0.76f && d > 0.36f && cosf(a * 12) * 0.11f + 0.56f > d && d > 0.5f - 0.1f * cosf(a * 12)) p.color = gold;
        if (d < 0.36f) p.color = d > 0.32f ? cream : cosf(a * 8) * 0.08f + 0.2f > d ? cream : navy;
        p.color = p.color * (0.85f + 0.3f * noise((int)(at.x * 1.3f), (int)(at.z * 0.8f)));
      }
      break;
    }
  }
  return p;
}

// ---- Following the light

struct Solid {
  V3 a, b, color;
};
struct Piece {
  V3 p, u, v, n;
  int columns, rows;
};
struct Collect {
  std::vector<Solid> solids;
  std::vector<Piece> pieces;
  void solid(V3 a, V3 b, Color c) { solids.push_back({a, b, rgb(c.r << 16 | c.g << 8 | c.b)}); }
  void piece(V3 p, V3 u, V3 v, V3 n, Color, int columns, int rows) { pieces.push_back({p, u, v, n, columns, rows}); }
};
static Collect scene;

static bool inWindow(V3 p) { return p.x > WINDOW_X0 && p.x < WINDOW_X1 && p.y > WINDOW_Y0 && p.y < WINDOW_Y1; }

// Distance to the first solid thing along a direction, or `most`.
static float hitSolid(V3 o, V3 d, float most, int *which = nullptr, V3 *n = nullptr) {
  const V3 k = {1 / (fabsf(d.x) < 1e-9f ? 1e-9f : d.x), 1 / (fabsf(d.y) < 1e-9f ? 1e-9f : d.y), 1 / (fabsf(d.z) < 1e-9f ? 1e-9f : d.z)};
  for (size_t i = 0; i < scene.solids.size(); i++) {
    const Solid &s = scene.solids[i];
    const float x0 = (s.a.x - o.x) * k.x, x1 = (s.b.x - o.x) * k.x, y0 = (s.a.y - o.y) * k.y, y1 = (s.b.y - o.y) * k.y;
    const float z0 = (s.a.z - o.z) * k.z, z1 = (s.b.z - o.z) * k.z;
    const float nx = std::min(x0, x1), ny = std::min(y0, y1), nz = std::min(z0, z1);
    const float in = std::max(nx, std::max(ny, nz)), out = std::min(std::max(x0, x1), std::min(std::max(y0, y1), std::max(z0, z1)));
    if (in > out || in < 1e-3f || in >= most) continue;
    most = in;
    if (which) {
      *which = i;
      *n = in == nx ? V3{d.x > 0 ? -1.f : 1.f, 0, 0} : in == ny ? V3{0, d.y > 0 ? -1.f : 1.f, 0} : V3{0, 0, d.z > 0 ? -1.f : 1.f};
    }
  }
  return most;
}
static bool blocked(V3 a, V3 b) {
  const V3 d = b - a;
  const float length = sqrtf(dot(d, d));
  return hitSolid(a, d * (1 / length), length - 0.05f) < length - 0.05f;
}

using Lit = std::array<float, LIGHTS>;
static const V3 BULB = LAMP_HOOK + V3{0, LAMP_CORD, 0}, MOON_WAY = normal({-0.3f, 0.78f, -0.6f});

static Lit direct(V3 at, V3 n, Random &r) {
  Lit lit = {0, 0, 0};
  {  // The bulb: freely downwards and through the hole on top, dimly through the shade.
    const V3 from = BULB + V3{(r() - 0.5f) * 14, (r() - 0.5f) * 8, (r() - 0.5f) * 14}, d = from - at;
    const float far = dot(d, d), length = sqrtf(far), facing = dot(d, n) / length;
    if (facing > 0) {
      const float down = -d.y / length;  // 1 straight below the lamp
      const float shade = down > 0 ? 0.3f + 0.7f * smooth(0.3f, 0.5f, down) : 0.3f + 0.5f * smooth(0.8f, 0.92f, -down);
      if (!blocked(at, from)) lit[LAMP] = 1.7f * facing * shade * 15000 / (15000 + far);
    }
  }
  {
    const V3 from = {FIRE_X0 + r() * (FIRE_X1 - FIRE_X0), FIRE_Y0 + r() * (FIRE_Y1 - FIRE_Y0), FIRE_Z - 6}, d = from - at;
    const float far = dot(d, d), length = sqrtf(far), facing = dot(d, n) / length, out = d.z / length;
    if (facing > 0 && out > 0 && !blocked(at, from)) lit[FIRE] = 3.4f * facing * sqrtf(out) * 3200 / (3200 + far);
  }
  {  // The moon itself, and the light of the sky and the snow through the whole window.
    const V3 way = normal(MOON_WAY + V3{r() - 0.5f, r() - 0.5f, r() - 0.5f} * 0.05f);
    const float facing = -dot(way, n);
    if (facing > 0 && at.z < DEPTH) {
      const V3 pane = at - way * ((PANE_Z - at.z) / -way.z);
      if (inWindow(pane) && !blocked(at, pane)) lit[MOON] += 0.8f * facing;
    }
    const V3 from = {WINDOW_X0 + r() * (WINDOW_X1 - WINDOW_X0), WINDOW_Y0 + r() * (WINDOW_Y1 - WINDOW_Y0), DEPTH + 1}, d = from - at;
    const float far = dot(d, d), length = sqrtf(far), in = dot(d, n) / length, out = d.z / length;
    if (in > 0 && out > 0 && !blocked(at, from)) lit[MOON] += 0.55f * in * out * 9600 / (3000 + far);
  }
  return lit;
}

static V3 around(V3 n, Random &r) {  // a direction into the half towards n, more often close to n
  const float a = 6.2832f * r(), s = r(), q = sqrtf(s);
  const V3 side = normal(cross(n, fabsf(n.x) > 0.5f ? V3{0, 1, 0} : V3{1, 0, 0})), other = cross(n, side);
  return normal(side * (cosf(a) * q) + other * (sinf(a) * q) + n * sqrtf(1 - s));
}

// All light arriving at a point, straight from its source and by way of other things.
static Lit light(V3 at, V3 n, int samples, uint64_t seed) {
  Random r{seed * 0x9E3779B97F4A7C15ull + 88172645463325252ull};
  for (int i = 0; i < 4; i++) r();
  Lit sum = {0, 0, 0};
  for (int k = 0; k < samples; k++) {
    V3 p = at, m = n;
    float left = 1;
    for (int bounce = 0;; bounce++) {
      const Lit d = direct(p + m * 0.02f, m, r);
      for (int i = 0; i < LIGHTS; i++) sum[i] += d[i] * left;
      if (bounce == 3) break;
      const V3 way = around(m, r), o = p + m * 0.02f;
      // The room's inside: which wall is first?
      const float tx = ((way.x > 0 ? HALF_W : -HALF_W) - o.x) / way.x, ty = ((way.y > 0 ? HALF_H : -HALF_H) - o.y) / way.y;
      const float tz = ((way.z > 0 ? DEPTH : 0) - o.z) / way.z, t = std::min(tx, std::min(ty, tz));
      if (!(t > 0)) break;
      int which = -1;
      V3 hit;
      const float near = hitSolid(o, way, t, &which, &hit);
      V3 color;
      p = o + way * near;
      if (which >= 0) {
        color = scene.solids[which].color;
        m = hit;
      } else {
        const int wall = t == tx ? (way.x > 0 ? RIGHT : LEFT) : t == ty ? (way.y > 0 ? FLOOR : CEILING) : BACK;
        if (t == tz && way.z < 0) break;  // out through the glass
        if (wall == BACK && inWindow(p)) break;
        const Paint c = paint(wall, p);
        color = c.color + PAPER_GUESS * c.paper;
        m = t == tx ? V3{way.x > 0 ? -1.f : 1.f, 0, 0} : t == ty ? V3{0, way.y > 0 ? -1.f : 1.f, 0} : V3{0, 0, -1};
      }
      left *= 0.3f * color.x + 0.55f * color.y + 0.15f * color.z;
      if (left < 0.01f) break;
    }
  }
  for (float &v : sum) v /= samples;
  sum[MOON] += 0.035f;  // so that nothing is black
  return sum;
}

static void parallel(int count, const std::function<void(int)> &f) {
  std::atomic<int> next{0};
  std::vector<std::thread> threads;
  for (unsigned i = 0; i < std::max(2u, std::thread::hardware_concurrency() - 2); i++)
    threads.emplace_back([&] {
      for (int k; (k = next++) < count;) f(k);
    });
  for (auto &t : threads) t.join();
}

// ---- Reducing colours

using Look = std::array<float, COLOR_PARTS>;
static const float WEIGHT[LIGHTS] = {1, 0.8f, 0.9f};

static Look seen(const Look &l) {  // about as different as they look to the eye
  Look o;
  for (int i = 0; i < COLOR_PARTS; i++) o[i] = powf(l[i], 0.45f) * WEIGHT[i / 4];
  return o;
}
static float apart(const Look &a, const Look &b) {
  float d = 0;
  for (int i = 0; i < COLOR_PARTS; i++) d += (a[i] - b[i]) * (a[i] - b[i]);
  return d;
}
static int closest(const std::vector<Look> &colors, const Look &l) {
  int best = 0;
  float least = 1e9f;
  for (size_t i = 0; i < colors.size(); i++) {
    const float d = apart(colors[i], l);
    if (d < least) least = d, best = i;
  }
  return best;
}

static std::vector<Look> choose(const std::vector<Look> &all, int count) {
  Random r{12345};
  std::vector<Look> colors = {all[all.size() / 2]};
  std::vector<float> d(all.size(), 1e9f);
  while ((int)colors.size() < count) {  // start with some that are far from each other
    float sum = 0;
    for (size_t i = 0; i < all.size(); i++) sum += d[i] = std::min(d[i], apart(all[i], colors.back()));
    float at = r() * sum;
    size_t i = 0;
    while (i + 1 < all.size() && (at -= d[i]) > 0) i++;
    colors.push_back(all[i]);
  }
  std::vector<int> which(all.size());
  for (int pass = 0; pass < 14; pass++) {
    parallel(all.size() / 1000 + 1, [&](int k) {
      for (size_t i = k * 1000; i < std::min(all.size(), (size_t)(k + 1) * 1000); i++) which[i] = closest(colors, all[i]);
    });
    std::vector<Look> sum(count, Look{});
    std::vector<int> n(count, 0);
    for (size_t i = 0; i < all.size(); i++) {
      n[which[i]]++;
      for (int j = 0; j < COLOR_PARTS; j++) sum[which[i]][j] += all[i][j];
    }
    for (int c = 0; c < count; c++)
      if (n[c])
        for (int j = 0; j < COLOR_PARTS; j++) colors[c][j] = sum[c][j] / n[c];
  }
  return colors;
}

static FILE *file;
template <typename T>
static void put(const std::vector<T> &v) {
  fwrite(v.data(), sizeof(T), v.size(), file);
}

static void bakeWall(int wall) {
  const int w = ALONG[wall], h = ACROSS[wall];
  auto place = [&](float i, float j) -> V3 {
    const float a = i / w, b = j / h;
    if (wall == BACK) return {-HALF_W + a * SCREEN_W, -HALF_H + b * SCREEN_H, DEPTH};
    const float z = EYE / (1 - b * (1 - FAR_SCALE)) - EYE;
    if (wall == LEFT || wall == RIGHT) return {wall == LEFT ? -HALF_W : HALF_W, -HALF_H + a * SCREEN_H, z};
    return {-HALF_W + a * SCREEN_W, wall == FLOOR ? HALF_H : -HALF_H, z};
  };
  static const V3 FACING[WALLS] = {{1, 0, 0}, {-1, 0, 0}, {0, -1, 0}, {0, 1, 0}, {0, 0, -1}};
  std::vector<Lit> lit(w * h);
  parallel(w * h, [&](int k) { lit[k] = light(place(k % w + 0.5f, k / w + 0.5f), FACING[wall], 320, k + wall * 1000003ull); });
  std::vector<Look> looks(w * h);
  for (int j = 0; j < h; j++)
    for (int i = 0; i < w; i++) {
      // Take the grain out of the light, but not out of the paint.
      Lit l = {0, 0, 0};
      float n = 0;
      for (int y = std::max(0, j - 1); y <= std::min(h - 1, j + 1); y++)
        for (int x = std::max(0, i - 1); x <= std::min(w - 1, i + 1); x++) {
          const float part = (x == i ? 2 : 1) * (y == j ? 2 : 1);
          n += part;
          for (int k = 0; k < LIGHTS; k++) l[k] += lit[y * w + x][k] * part;
        }
      Look &o = looks[j * w + i];
      o.fill(0);
      for (int s = 0; s < 36; s++) {
        const Paint p = paint(wall, place(i + (s % 6 + 0.5f) / 6, j + (s / 6 + 0.5f) / 6));
        for (int k = 0; k < LIGHTS; k++) {
          const float v = l[k] / n / 36;
          o[k * 4] += p.color.x * v, o[k * 4 + 1] += p.color.y * v, o[k * 4 + 2] += p.color.z * v, o[k * 4 + 3] += p.paper * v;
        }
        o[MOON * 4] += p.glow.x / 36, o[MOON * 4 + 1] += p.glow.y / 36, o[MOON * 4 + 2] += p.glow.z / 36;
      }
    }
  std::vector<Look> all;
  for (auto &l : looks) all.push_back(seen(l));
  const std::vector<Look> colors = choose(all, COLORS);

  double wrong = 0;
  std::vector<Look> level = looks;
  for (int copy = 0, rows = h; copy < COPIES[wall]; copy++, rows /= 2) {
    if (copy) {
      std::vector<Look> half(w * rows);
      for (int k = 0; k < w * rows; k++)
        for (int c = 0; c < COLOR_PARTS; c++) half[k][c] = (level[(k / w * 2) * w + k % w][c] + level[(k / w * 2 + 1) * w + k % w][c]) / 2;
      level = half;
    }
    // Hand part of what is wrong with each point on to its neighbours, which hides the steps.
    std::vector<uint8_t> out(w * rows);
    std::vector<Look> carry(w * (rows + 1) + 1, Look{});
    for (int j = 0; j < rows; j++)
      for (int i = 0; i < w; i++) {
        Look want = seen(level[j * w + i]);
        for (int c = 0; c < COLOR_PARTS; c++) want[c] += 0.8f * carry[j * w + i][c];
        const int k = closest(colors, want);
        out[j * w + i] = k;
        wrong += sqrt(apart(colors[k], want));
        for (int c = 0; c < COLOR_PARTS; c++) {
          const float e = want[c] - colors[k][c];
          if (i + 1 < w) carry[j * w + i + 1][c] += e * 0.44f;
          if (i) carry[(j + 1) * w + i - 1][c] += e * 0.19f;
          carry[(j + 1) * w + i][c] += e * 0.31f;
        }
      }
    put(out);
  }
  std::vector<uint16_t> table;
  for (auto &c : colors)
    for (int i = 0; i < COLOR_PARTS; i++) table.push_back(std::min(65535.0f, powf(std::max(0.0f, c[i]) / WEIGHT[i / 4], 1 / 0.45f) * COLOR_ONE));
  put(table);
  printf("wall %d: %d x %d, off by %.4f on average\n", wall, w, h, wrong / (w * h));
}

// ---- Outside

static V3 sky(float x, float y) {  // seen from the middle, y up is negative; the horizon is at 0
  V3 c = mix(rgb(0x3A4E86), rgb(0x080C22), clamp01(-y / 90));
  for (int i = 0; i < 260; i++) {
    const float sx = noise(i, 11) * SKY_W - SKY_X, sy = -noise(i, 12) * 150 - 6, big = noise(i, 13);
    const float d = hypotf(x - sx, y - sy);
    if (d < 0.75f + 0.5f * (big > 0.9f)) c = c + V3{0.9f, 0.9f, 1} * (0.15f + 0.85f * big * big);
  }
  const float d = hypotf(x + 9, y + 34);
  if (d < 6.5f) {
    c = rgb(0xFFF6D8);
    for (auto &m : {V3{-11, -36, 1.7f}, V3{-6.5f, -32, 1.3f}, V3{-10, -31, 1}, V3{-7, -37, 0.8f}})
      if (hypotf(x - m.x, y - m.y) < m.z) c = rgb(0xDDD0A8);
  } else {
    c = c + rgb(0xFFF0C0) * (0.55f * expf(-(d - 6.5f) / 3.5f));
  }
  const float ridge = -9 - 9 * smoothNoise(x / 17 + 9, 1) - 5 * smoothNoise(x / 6 + 3, 2) - 1.5f * smoothNoise(x / 2, 3);
  if (y > ridge) c = mix(rgb(0xC8D4EE), rgb(0x44527E), smooth(0, 5 + 3 * noise((int)(x / 2), 5), y - ridge));
  const float hill = -2 - 4 * smoothNoise(x / 22 + 40, 7);
  if (y > hill) c = mix(rgb(0x2A3A5C), rgb(0x1C2846), noise((int)(x * 1.5f), (int)(y * 1.5f)));
  if (y > hill + 3 + smoothNoise(x / 3, 8)) c = mix(rgb(0x9FB0D8), rgb(0x6E80B0), clamp01((y - hill) / 60));
  return c;
}

static bool yard(float x, float y, V3 &c) {  // false where there is nothing
  bool any = false;
  auto set = [&](V3 v) { c = v, any = true; };
  const float ground = 11 + 2.5f * sinf(x * 0.07f + 1) + smoothNoise(x / 4, 20);
  if (y > ground) set(mix(rgb(0xD4DEF6), rgb(0x8496C8), clamp01((y - ground) / 26)));
  // A cabin with light in its window, to be found on the left.
  if (x > -57 && x < -39 && y > 0 && y < ground + 2) set(rgb(0x3A2820));
  if (y < 1 && y > -9 && fabsf(x + 48) < 12 + y * 1.1f) set(rgb(0xDCE4F8));
  if (x > -52 && x < -45 && y > 4 && y < 9) set(fabsf(x + 48.5f) < 0.5f || fabsf(y - 6.5f) < 0.4f ? rgb(0x3A2820) : rgb(0xFFC860));
  for (int i = 0; i < 9; i++) {  // firs
    static const float X[] = {-68, -31, -22, -3, 3, 13, 50, -76, 43}, TALL[] = {30, 20, 26, 17, 25, 19, 28, 24, 18};
    const float base = 12 + 2.5f * sinf(X[i] * 0.07f + 1), up = base - y, dx = fabsf(x - X[i]);
    if (up > 0 && up < 3 && dx < 1) set(rgb(0x2A1C18));
    if (up < 2.5f || up > TALL[i]) continue;
    const float tier = fmodf(up - 2.5f, TALL[i] / 4) / (TALL[i] / 4), wide = (TALL[i] - up) * 0.3f + (1 - tier) * 1.8f;
    if (dx < wide) set(tier < 0.3f + 0.2f * noise((int)x, i) && dx > wide * 0.35f ? rgb(0xBCCAEC) : rgb(0x16302E));
  }
  // A snowman, to be found on the right.
  const float sx = x - 28;
  if (hypotf(sx, y - 9.5f) < 4.6f || hypotf(sx, y - 3) < 3.4f || hypotf(sx, y + 2) < 2.5f) set(rgb(0xF4F8FF));
  if (fabsf(sx) < 2.6f && y > 0 && y < 1.2f) set(rgb(0xC83238));
  if (sx > 1.4f && sx < 3 && y > 0 && y < 4.5f) set(rgb(0xC83238));
  if ((fabsf(sx) < 2 && y > -7.6f && y < -4) || (fabsf(sx) < 3.2f && y >= -4.4f && y < -3.6f)) set(rgb(0x18181E));
  if (hypotf(sx + 0.9f, y + 2.4f) < 0.45f || hypotf(sx - 0.9f, y + 2.4f) < 0.45f || hypotf(sx, y - 3) < 0.5f) set(rgb(0x18181E));
  if (y > -1.9f && y < -1.1f && sx > -2.6f && sx < 0) set(rgb(0xF08030));
  return any;
}

static uint16_t to565(V3 c) {
  auto f = [](float v, int most) { return (int)(powf(clamp01(v), 1 / 2.2f) * most + 0.5f); };
  const uint16_t v = f(c.x, 31) << 11 | f(c.y, 63) << 5 | f(c.z, 31);
  return v << 8 | v >> 8;  // as the display takes it
}

static void bakeOutside() {
  std::vector<uint16_t> far, near;
  for (int j = 0; j < SKY_H; j++)
    for (int i = 0; i < SKY_W; i++) {
      V3 c = {0, 0, 0};
      for (int s = 0; s < 16; s++) c = c + sky(i - SKY_X + (s % 4 + 0.5f) / 4, j - SKY_Y + (s / 4 + 0.5f) / 4) * (1 / 16.0f);
      far.push_back(to565(c));
    }
  for (int j = 0; j < YARD_H; j++)
    for (int i = 0; i < YARD_W; i++) {
      V3 c = {0, 0, 0};
      int n = 0;
      for (int s = 0; s < 16; s++) {
        V3 one;
        if (yard(i - YARD_X + (s % 4 + 0.5f) / 4, j - YARD_Y + (s / 4 + 0.5f) / 4, one)) c = c + one, n++;
      }
      const uint16_t v = n ? to565(c * (1.0f / n)) : 0;
      near.push_back(n < 8 ? 0 : v ? v : 1);  // 0: see through
    }
  put(far);
  put(near);
}

int main(int, char **argv) {
  if (!argv[1] || !(file = fopen(argv[1], "wb"))) return puts("usage: bake_room file"), 1;
  furniture(scene);
  std::vector<uint8_t> points;
  std::vector<std::array<V3, 2>> at;
  for (const Piece &p : scene.pieces)
    for (int j = 0; j <= p.rows; j++)
      for (int i = 0; i <= p.columns; i++) {
        // A little inwards, or the points in the corners would be inside something else.
        const float u = 0.04f + 0.92f * i / p.columns, v = 0.04f + 0.92f * j / p.rows;
        at.push_back({p.p + p.u * u + p.v * v + p.n * 0.1f, p.n});
      }
  std::vector<Lit> lit(at.size());
  parallel(at.size(), [&](int k) { lit[k] = light(at[k][0], at[k][1], 1500, k + 77777777ull); });
  for (const Lit &l : lit)
    for (float v : l) points.push_back(std::min(255.0f, 255 * sqrtf(v / LIGHT_MOST)));
  for (int wall = 0; wall < WALLS; wall++) bakeWall(wall);
  bakeOutside();
  put(points);
  const uint32_t count = at.size();
  fwrite(&count, 4, 1, file);
  printf("%zu solids, %zu pieces, %u lit points, %ld bytes\n", scene.solids.size(), scene.pieces.size(), count, ftell(file));
  fclose(file);
}
