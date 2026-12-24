// What moves over the map of world_view.h: ships, clouds, fires, night, and captions for the news.
// Plain C++, so it also runs on a computer.
//
// The map takes long to paint, but only changes once a year. So it is painted apart from this, and
// taken over a few pixels at a time, which looks as if one year dissolves into the next.
#pragma once
#include "quick.h"
#include "world_view.h"

// Every frame has to be ready in time.
#pragma GCC push_options
#pragma GCC optimize("O3")

namespace world {

constexpr int ROUTES = 72, GLOWS = 96, CLOUDS = 7;
constexpr int CAPTION_H = 78;

// What there is to move in one year.
struct Life {
  struct Route {
    uint8_t ax, ay, bx, by, start;
  } routes[ROUTES];
  struct Glow {
    uint8_t x, y;
  } glows[GLOWS];
  int routeCount, glowCount;
  float windX, windY;

  void take(const World &w) {
    const State &s = w.s;
    routeCount = glowCount = 0;
    windX = s.windX, windY = s.windY;
    for (int a = 0; a < TOWNS; a++) {
      const Town &t = s.towns[a];
      if (t.nation == NONE || !t.port) continue;
      for (uint8_t l : t.link)
        if (l != NONE && s.towns[l].port && routeCount < ROUTES)
          routes[routeCount++] = {t.x, t.y, s.towns[l].x, s.towns[l].y, (uint8_t)(a * 37)};
    }
    // If much is burning, spread them over all of it.
    int all = 0;
    for (int i = 0; i < N; i++) all += glows_at(s, i);
    int n = 0;
    for (int i = 0; i < N && glowCount < GLOWS; i++)
      if (glows_at(s, i) && n++ * GLOWS / (all > GLOWS ? all : GLOWS) >= glowCount) glows[glowCount++] = {(uint8_t)(i % W), (uint8_t)(i / W)};
  }
  static bool glows_at(const State &s, int i) { return s.mark[i] == FIRE || s.mark[i] == BATTLE || (s.mark[i] == LAVA && s.since[i] > 12); }
};

class Scene {
 public:
  // cloudRoom: CLOUD_BYTES.
  static constexpr int CLOUD_W = 72, CLOUD_H = 44, CLOUD_KINDS = 3, CLOUD_BYTES = CLOUD_W * CLOUD_H * CLOUD_KINDS;
  void begin(uint8_t *cloudRoom, uint32_t seed) {
    clouds = cloudRoom;
    random.s = seed | 1;
    for (int k = 0; k < CLOUD_KINDS; k++)
      for (int y = 0; y < CLOUD_H; y++)
        for (int x = 0; x < CLOUD_W; x++) {
          const float u = (x + 0.5f) / CLOUD_W * 2 - 1, v = (y + 0.5f) / CLOUD_H * 2 - 1;
          float n = 0, size = 0.5f, scale = 11;
          for (int o = 0; o < 4; o++, size *= 0.5f, scale *= 0.5f) n += size * lump(k * 1000 + o * 97, x / scale, y / scale);
          clouds[(k * CLOUD_H + y) * CLOUD_W + x] = (uint8_t)(15 * ramp(0.12f, 0.75f, n * 1.5f - (u * u + v * v) * 0.62f));
        }
    for (Cloud &c : sky) c = {random(-CLOUD_W, SCREEN_W), random(-CLOUD_H, SCREEN_H), random(0.7f, 1.3f), (uint8_t)random.below(CLOUD_KINDS)};
  }

  // The next map to take over; it must stay as it is until taken() says so.
  void show(const uint16_t *nextMap, const Life &nextLife) {
    from = nextMap;
    life = nextLife;
    phase = 0;
  }
  bool taken() const { return !from; }

  void shake() { shaking = 1; }
  void blow(float x, float y) { life.windX = x, life.windY = y; }

  // One byte for each pixel, not 0 where there are letters. It is shown for some seconds.
  void caption(const uint8_t *letters, int height) {
    text = letters;
    textHeight = height;
    textAge = 0;
  }
  bool talking() const { return text; }

  // out: big-endian pixels. strip: STRIP_PIXELS of fast memory, as putting it together goes over the same
  // pixels several times.
  static constexpr int STRIP = 32, STRIP_PIXELS = SCREEN_W * STRIP;
  void draw(float dt, uint16_t *map, uint16_t *out, uint16_t *strip) {
    time += dt;
    dissolve(map);
    nightfall();
    int ox = 0, oy = 0;
    if (shaking > 0) {
      ox = (int)roundf(random(-3.4f, 3.4f) * shaking), oy = (int)roundf(random(-3.4f, 3.4f) * shaking);
      shaking = shaking > dt * 0.7f ? shaking - dt * 0.7f : 0;
    }
    drift(dt);
    const int shipCount = sail(map);
    const uint32_t seen = speak(dt);
    for (top = 0; top < SCREEN_H; top += STRIP) {
      for (int y = top; y < top + STRIP; y++) {
        const int from = y + oy < 0 ? 0 : y + oy >= SCREEN_H ? SCREEN_H - 1 : y + oy;
        row(map + from * SCREEN_W, dark + lean(y), ox, strip + (y - top) * SCREEN_W);
      }
      for (int i = 0; i < shipCount; i++) ship(strip, ships[i].x, ships[i].y);
      burn(strip);
      for (const Cloud &c : sky) cloud(c, strip);
      if (seen) caption(strip, seen);
      // Turn them round two at a time.
      const uint32_t *in = reinterpret_cast<const uint32_t *>(strip);
      uint32_t *to = reinterpret_cast<uint32_t *>(out + top * SCREEN_W);
      for (int i = 0; i < STRIP_PIXELS / 2; i++) to[i] = (in[i] & 0x00FF00FF) << 8 | (in[i] >> 8 & 0x00FF00FF);
    }
  }

 private:
  struct Cloud {
    float x, y, speed;
    uint8_t kind;
  };
  static constexpr uint32_t PARTS = 0x07E0F81F;  // green apart from red and blue, with room to multiply by 32
  static constexpr float DAY = 150;              // seconds
  static constexpr int DARKEST = 24;             // of 32
  static uint32_t spread(uint32_t c) { return (c | c << 16) & PARTS; }
  static uint32_t join(uint32_t s) { return (s | s >> 16) & 0xFFFF; }
  static uint32_t blend(uint32_t a, uint32_t b, uint32_t t) {  // t: 0 to 32
    return join((spread(a) * (32 - t) + spread(b) * t) >> 5 & PARTS);
  }
  static int lean(int y) { return y * 77 >> 8; }  // night does not fall straight down
  static constexpr uint16_t NIGHT = 0x0886, LAMP = 0xFE8C;

  static float lump(uint32_t seed, float x, float y) {
    const int ix = (int)x, iy = (int)y;
    const float u = ramp(0, 1, x - ix), v = ramp(0, 1, y - iy);
    auto at = [&](int a, int b) { return (hash(seed + a * 7919 + b * 104729) & 0xFFFF) / 65535.0f; };
    return (at(ix, iy) * (1 - u) + at(ix + 1, iy) * u) * (1 - v) + (at(ix, iy + 1) * (1 - u) + at(ix + 1, iy + 1) * u) * v;
  }

  void dissolve(uint16_t *map) {
    if (!from) return;
    // Every 64th pixel, beginning anywhere in each row and somewhere else in each frame.
    const int k = (phase * 37) & 63;
    for (int y = 0; y < SCREEN_H; y++)
      for (int x = (k + hash(y)) & 63; x < SCREEN_W; x += 64) map[y * SCREEN_W + x] = from[y * SCREEN_W + x];
    if (++phase == 64) from = nullptr;
  }

  void nightfall() {
    for (int i = 0; i < SCREEN_W + 100; i++) {
      const float a = 6.2832f * (time / DAY - i / 620.0f);
      dark[i] = (uint8_t)(0.5f + DARKEST * ramp(0.1f, 0.62f, -quick::cosine(a)));
    }
  }

  static void row(const uint16_t *map, const uint8_t *dark, int ox, uint16_t *out) {
    if (ox)
      for (int x = 0; x < SCREEN_W; x++) out[x] = map[x + ox < 0 ? 0 : x + ox >= SCREEN_W ? SCREEN_W - 1 : x + ox];
    else memcpy(out, map, SCREEN_W * 2);
    if (!dark[0] && !dark[SCREEN_W / 2] && !dark[SCREEN_W - 1]) return;  // it is wider than that
    const uint32_t night = spread(NIGHT), lamp = spread(LAMP);
    constexpr uint32_t QUARTER = 0x39E739E7, REST = 0x08650865, LITS = View::LIT * 0x10001u;
    static_assert(DARKEST == 24 && NIGHT == 0x0886, "a quarter of the light is left, and three of the night's");
    for (int x = 0; x < SCREEN_W; x += 2) {
      if (!dark[x] && !dark[x + 1]) continue;
      uint32_t &two = *reinterpret_cast<uint32_t *>(out + x);
      if (dark[x] == DARKEST && dark[x + 1] == DARKEST && !(two & LITS)) {
        two = (two >> 2 & QUARTER) + REST;  // both at once, as this is most of the night
        continue;
      }
      for (int k = x; k < x + 2; k++) {
        const uint32_t c = out[k], d = dark[k];
        out[k] = join((spread(c) * (32 - d) + (c & View::LIT ? lamp : night) * d) >> 5 & PARTS);
      }
    }
  }

  void mixIn(uint16_t *strip, int x, int y, uint32_t color, uint32_t much) const {
    if (x < 0 || y < top || x >= SCREEN_W || y >= top + STRIP) return;
    uint16_t &p = strip[(y - top) * SCREEN_W + x];
    p = blend(p, color, much);
  }
  uint32_t darkAt(int x, int y) const { return dark[x + lean(y)]; }

  int sail(const uint16_t *map) {  // finds where the ships are, and returns how many
    int count = 0;
    for (int i = 0; i < life.routeCount; i++) {
      const Life::Route &r = life.routes[i];
      const float dx = (r.bx - r.ax) * 2, dy = (r.by - r.ay) * 2, length = sqrtf(dx * dx + dy * dy) + 1;
      float at = time * 3.2f / length + r.start / 128.0f;  // there and back again
      at -= 2 * floorf(at / 2);
      if (at > 1) at = 2 - at;
      const int x = (int)(r.ax * 2 + dx * at), y = (int)(r.ay * 2 + dy * at);
      if (x < 1 || y < 2 || x >= SCREEN_W - 1 || y >= SCREEN_H || !wet(map, x, y) || !wet(map, x, y - 1)) continue;
      ships[count++] = {(uint8_t)x, (int16_t)y};
    }
    return count;
  }
  void ship(uint16_t *strip, int x, int y) const {
    const uint32_t d = darkAt(x, y);
    mixIn(strip, x, y, 0x4144, 32);
    mixIn(strip, x - 1, y, 0x4144, 18);
    mixIn(strip, x, y - 1, d > 10 ? LAMP : 0xFFFF, 32);
    mixIn(strip, x, y - 2, 0xFFFF, d > 10 ? 6 : 26);
  }
  static bool wet(const uint16_t *map, int x, int y) {  // only the sea is much more blue than red
    const uint32_t c = map[y * SCREEN_W + x];
    return (c & 31) > (c >> 11) + 5 && !(c & View::LIT);
  }

  void burn(uint16_t *strip) const {
    for (int i = 0; i < life.glowCount; i++) {
      const uint32_t h = hash(i * 77 + (uint32_t)(time * 11 + i * 0.37f));
      mixIn(strip, life.glows[i].x * 2 + (h & 1), life.glows[i].y * 2 + (h >> 1 & 1), h >> 2 & 1 ? 0xFE8A : 0xFB23, 12 + (h >> 4 & 15));
    }
  }

  void drift(float dt) {
    windX += (life.windX - windX) * dt * 0.4f, windY += (life.windY - windY) * dt * 0.4f;
    for (Cloud &c : sky) {
      c.x += windX * dt * 5 * c.speed, c.y += windY * dt * 5 * c.speed;
      const int spanX = SCREEN_W + CLOUD_W, spanY = SCREEN_H + CLOUD_H;
      if (c.x < -CLOUD_W) c.x += spanX, c.y = random(-CLOUD_H, SCREEN_H);
      if (c.x > SCREEN_W) c.x -= spanX, c.y = random(-CLOUD_H, SCREEN_H);
      if (c.y < -CLOUD_H) c.y += spanY, c.x = random(-CLOUD_W, SCREEN_W);
      if (c.y > SCREEN_H) c.y -= spanY, c.x = random(-CLOUD_W, SCREEN_W);
    }
  }
  void cloud(const Cloud &c, uint16_t *strip) const {
    const int cx = (int)floorf(c.x), cy = (int)floorf(c.y);
    const uint8_t *mask = clouds + c.kind * CLOUD_W * CLOUD_H;
    const int y1 = cy + CLOUD_H < top + STRIP ? cy + CLOUD_H : top + STRIP;
    for (int y = cy > top ? cy : top; y < y1; y++) {
      const uint8_t *m = mask + (y - cy) * CLOUD_W;
      uint16_t *o = strip + (y - top) * SCREEN_W + cx;
      const uint8_t *d = dark + lean(y) + cx;
      const int x0 = cx < 0 ? -cx : 0, x1 = SCREEN_W - cx < CLOUD_W ? SCREEN_W - cx : CLOUD_W;
      const uint32_t color = x0 < x1 ? spread(blend(0xFFFF, NIGHT, d[(x0 + x1) / 2])) : 0;
      for (int x = x0; x < x1; x++)
        if (const uint32_t t = m[x]) o[x] = join((spread(o[x]) * (32 - t) + color * t) >> 5 & PARTS);
    }
  }

  uint32_t speak(float dt) {  // returns how much of the caption can be seen, up to 32
    if (!text) return 0;
    textAge += dt;
    constexpr float STAYS = 7;
    if (textAge > STAYS) return text = nullptr, 0;
    return (uint32_t)(32 * ramp(0, 0.5f, textAge) * ramp(0, 0.7f, STAYS - textAge));
  }
  void caption(uint16_t *strip, uint32_t seen) const {
    const int first = SCREEN_H - textHeight;
    for (int y = first - 8 > top ? first - 8 : top; y < top + STRIP; y++) {
      const uint32_t back = y < first ? (y - first + 9) * seen * 22 / (32 * 9) : seen * 22 / 32;
      uint16_t *o = strip + (y - top) * SCREEN_W;
      const uint8_t *t = y < first ? nullptr : text + (y - first) * SCREEN_W;
      for (int x = 0; x < SCREEN_W; x++) {
        o[x] = blend(o[x], 0x0862, back);
        if (t && t[x]) o[x] = blend(o[x], 0xFFDC, seen);
      }
    }
  }

  Cloud sky[CLOUDS];
  struct {
    uint8_t x;
    int16_t y;
  } ships[ROUTES];
  int top = 0;  // the first row of the strip that is being drawn
  Random random = {1};
  uint8_t *clouds = nullptr;
  const uint16_t *from = nullptr;
  const uint8_t *text = nullptr;
  Life life = {};
  uint8_t dark[SCREEN_W + 100];
  int phase = 0, textHeight = 0;
  float time = 20, shaking = 0, textAge = 0, windX = 1, windY = 0;
};

}  // namespace world

#pragma GCC pop_options
