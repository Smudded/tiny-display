// Everything that moves around the tree of tree.h: the sky and its light, weather, and animals. Plain
// C++, so it also runs on a computer.
//
// step() works out one frame, and render() then paints any rows of it, so two processors can share
// that. The tree itself comes out of the layer that tree_view.h has painted.
#pragma once
#include "tree_view.h"

// Every frame has to be ready in time.
#pragma GCC push_options
#pragma GCC optimize("O3")

// In one piece, step() is too much for the board's compiler.
#define APART __attribute__((noinline))

namespace tree {

struct Color {
  float r, g, b;
};
inline Color rgb(int hex) { return {(hex >> 16 & 255) / 255.0f, (hex >> 8 & 255) / 255.0f, (hex & 255) / 255.0f}; }
inline Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
inline Color operator*(Color a, float s) { return {a.r * s, a.g * s, a.b * s}; }
inline Color operator*(Color a, Color b) { return {a.r * b.r, a.g * b.g, a.b * b.b}; }
inline Color operator+(Color a, Color b) { return {a.r + b.r, a.g + b.g, a.b + b.b}; }
inline uint32_t pack(Color c) {
  return (uint32_t)(clamp(c.r, 0, 1) * 31 + 0.5f) << 11 | (uint32_t)(clamp(c.g, 0, 1) * 63 + 0.5f) << 5 | (uint32_t)(clamp(c.b, 0, 1) * 31 + 0.5f);
}

constexpr uint32_t PARTS = 0x07E0F81F;  // green apart from red and blue, with room to multiply by 32
inline uint32_t spread(uint32_t c) { return (c | c << 16) & PARTS; }
inline uint32_t join(uint32_t s) { return (s | s >> 16) & 0xFFFF; }
inline uint32_t blend(uint32_t a, uint32_t b, uint32_t t) { return join((spread(a) * (32 - t) + spread(b) * t) >> 5 & PARTS); }  // t: 0 to 32

class Scene {
 public:
  static constexpr int CLOUD_W = 104, CLOUD_H = 46, CLOUD_KINDS = 4, CLOUD_BYTES = CLOUD_W * CLOUD_H * CLOUD_KINDS;

  // cloudRoom: CLOUD_BYTES.
  void begin(uint8_t *cloudRoom, uint32_t seed) {
    quick::prepare();
    random.s = seed | 1;
    masks = cloudRoom;
    for (int k = 0; k < CLOUD_KINDS; k++) makeCloud(k);
    for (int i = 0; i < CLOUDS; i++) clouds[i] = {random(-CLOUD_W, SCREEN_W), random(8, 120), random(0.6f, 1.3f), (uint8_t)(i % CLOUD_KINDS), 0};
    for (int x = 0; x < SCREEN_W; x++) {
      far[x] = (int16_t)(226 - 13 * sinf(x * 0.021f + 0.6f) - 7 * sinf(x * 0.052f + 2) - 2.2f * sinf(x * 0.13f));
      // Woods on the nearer one.
      const float bumps = 2.6f * hashed(x / 3 + 40) + 1.6f * hashed(x / 2 + 90);
      close[x] = (int16_t)(249 - 8 * sinf(x * 0.027f + 3.6f) - 3 * sinf(x * 0.07f + 1) - bumps * ramp(0.35f, 0.6f, 0.5f + 0.5f * sinf(x * 0.045f + 1)));
    }
    for (Bird &b : birds) b.mode = GONE;
    for (Flake &f : flakes) f = {random(0, SCREEN_W), random(0, SCREEN_H), random(0, TAU), random(0.5f, 1)};
  }

  // Has to be called when tree_view.h has painted a new layer.
  void show(const uint16_t *painted, const Look &l) {
    layer = painted;
    if (fabsf(l.foot.x - look.foot.x) > 1) squirrelUp = 0;
    look = l;
  }

  // Has to be called when much time has passed at once, so that not all that happened is shown now.
  void skipped(const Hill &hill) {
    boltsSeen = hill.bolt.count, fallsSeen = fallsHeard = hill.fallCount, knocksSeen = hill.knocked;
    heldBefore = hill.s.held, owedLeaves = 0;
    flash = 0, boltAge = limbAge = 9;
    stale = true;
  }

  // part: how far it is from this tick of the hill to the next, 0 to 1. calendar: days for each second.
  void step(float dt, const Hill &hill, float part, float calendar) {
    const State &s = hill.s;
    now = &s;
    time += dt;
    count = 0;
    const float t = Hill::season(s.tick + part), hour = (s.tick % TICKS + part) / TICKS;
    season = t;
    elevation = Hill::sun(t, hour);
    const float day = Hill::dayLength(t), from = 0.5f - day / 2;
    way = clamp((hour - from) / day, 0, 1);
    nightWay = (hour > 0.5f ? hour - from - day : hour + 1 - from - day) / (1 - day);
    moonPhase = (s.tick + part) / (TICKS * 8.0f);
    moonPhase -= floorf(moonPhase);
    // The hill moves on in steps, and this smooths them.
    const float ease = fresh ? 1 : least(1, dt * (2 + 6 * calendar * 100 / 8));
    fresh = false;
    auto follow = [&](float &v, float to) { v += (to - v) * ease; };
    follow(cloud, s.cloud), follow(rain, s.rain), follow(snow, s.snow), follow(hail, s.hail), follow(glaze, s.glaze);
    follow(fog, s.fog), follow(thunder, s.thunder), follow(rainbow, s.rainbow * ramp(0.02f, 0.12f, elevation)), follow(aurora, clamp(s.aurora, 0, 1));
    follow(cover, s.cover), follow(sap, s.sap), follow(burnt, s.burnt), follow(fire, s.fire > 0 ? 1 : 0);
    const float blowing = hill.air();
    wind += (blowing - wind) * least(1, dt * 3);
    swell += dt * (0.9f + 2.2f * fabsf(wind));
    const float gusts = 0.75f + 0.35f * quick::sine(swell) + 0.18f * quick::sine(swell * 2.3f + 1);
    felt = wind * gusts;
    night = ramp(0.1f, -0.16f, elevation);

    lightUp();
    moveClouds(dt);
    placeSky();
    strikeBolt(dt, hill);
    colorTable();

    // From here on, things are drawn from the back to the front.
    drawGround(hill);
    if (fire > 0.02f) drawFire(dt);
    moveBirds(dt, hill);
    moveSquirrels(dt, hill);
    moveDeer(dt, hill);
    moveFox(dt, hill);
    drawInsects(dt, hill);
    moveFalling(dt, hill);
    moveLimb(dt, hill);
    drawFog();
    moveWeather(dt);
    wasScared = s.scare;
  }

  // Rows y0 to y1 as RGB565. out has room for these rows only.
  void render(int y0, int y1, uint16_t *out) const {
    for (int y = y0; y < y1; y++) skyRow(y, out + (y - y0) * SCREEN_W);
    if (night > 0.02f) drawStars(y0, y1, out);
    if (aurora > 0.02f && night > 0.1f) drawAurora(y0, y1, out);
    drawMoon(y0, y1, out);
    drawSun(y0, y1, out);
    if (rainbow > 0.02f) drawRainbow(y0, y1, out);
    for (const Cloud &c : clouds) drawCloud(c, y0, y1, out);
    for (int y = y0; y < y1; y++) {
      uint16_t *row = out + (y - y0) * SCREEN_W;
      if (y > 195) ridgeRow(y, row);
      if (layer) layerRow(y, row);
    }
    for (int i = 0; i < count; i++) drawShape(shapes[i], y0, y1, out);
    if (falls > 0.02f || snow > 0.02f || hail > 0.02f) drawWeather(y0, y1, out);
    if (flash > 0.02f) {
      const uint32_t t = (uint32_t)(flash * 15), white = spread(0xDEFF) * t;
      for (int i = 0; i < (y1 - y0) * SCREEN_W; i++) out[i] = (uint16_t)join((spread(out[i]) * (32 - t) + white) >> 5 & PARTS);
    }
  }

  float light() const { return brightness; }
  float air() const { return wind; }  // for View::move()

 private:
  static constexpr int CLOUDS = 13, SHAPES = 640, STARS = 90;
  Random random = {1};
  const State *now = nullptr;
  const uint16_t *layer = nullptr;
  Look look = {};
  float time = 0, season = 0, elevation = 0, way = 0, nightWay = 0, moonPhase = 0;
  float cloud = 0, rain = 0, snow = 0, hail = 0, glaze = 0, fog = 0, thunder = 0, rainbow = 0, aurora = 0, cover = 0, sap = 1, burnt = 0, fire = 0;
  float wind = 0, felt = 0, swell = 0, night = 0, wasScared = 0;
  float brightness = 1;
  bool fresh = true;  // nothing has been shown yet
  bool stale = true;  // all of table is out of date
  int nextColor = 0;

  // -------------------------------------------------------------------------------------------
  // Light

  Color ambient, sunlight, haze, skyAt[4];  // from the top down to the horizon
  float sunX = 0, sunUp = 0;                // where the light comes from: right, and up
  float hazy = 0;
  uint16_t skyRows[SCREEN_H][4];            // four columns that repeat, so that the gradient has no steps
  uint16_t table[4096];                     // the colour of what is in the layer
  uint16_t cloudColors[8];
  uint16_t farColor, closeColor, closeDark;
  Spot sunSpot = {0, 0}, moonSpot = {0, 0};

  APART void lightUp() {
    const float e = elevation, grey = ramp(0.45f, 0.95f, cloud), storm = clamp(0.55f * rain + 0.6f * thunder + 0.25f * snow, 0, 1) * grey;
    const float day = ramp(-0.17f, 0.2f, e);
    const bool morning = way < 0.5f && e > 0 || e <= 0 && nightWay > 0.5f;
    struct Key {
      float e;
      int top, upper, lower, horizon;
    };
    static constexpr Key KEYS[] = {{-0.34f, 0x080e28, 0x0f1a42, 0x1a2a5a, 0x2a3f72},
                                   {-0.13f, 0x111a45, 0x2b2c66, 0x6b4a80, 0xb0647c},
                                   {-0.01f, 0x27408a, 0x6a69a8, 0xd58a92, 0xffa85e},
                                   {0.12f, 0x3f7fd0, 0x7fb0e2, 0xc7d6dc, 0xffe0a8},
                                   {0.38f, 0x2f7fe0, 0x5ba4ec, 0x97cdf4, 0xd6eefa}};
    int k = 0;
    while (k < 3 && e > KEYS[k + 1].e) k++;
    const float at = clamp((e - KEYS[k].e) / (KEYS[k + 1].e - KEYS[k].e), 0, 1);
    const float twilight = ramp(-0.2f, -0.02f, e) * ramp(0.24f, 0.05f, e);
    const Color shine = mix(Color{0.17f, 0.2f, 0.31f}, Color{1, 1, 1}, day);
    const Color greys[4] = {rgb(0x77828f) * shine, rgb(0x8b96a2) * shine, rgb(0x9fa9b2) * shine, rgb(0xb4bcc2) * shine};
    const int *a = &KEYS[k].top, *b = &KEYS[k + 1].top;
    for (int i = 0; i < 4; i++) {
      Color c = mix(rgb(a[i]), rgb(b[i]), at);
      if (morning && i > 1) c = mix(c, i == 3 ? rgb(0xffb7a0) : rgb(0xe59ab4), twilight * 0.55f);  // the morning is pinker
      c = mix(c, greys[i] + Color{0.05f, 0.03f, 0.06f} * twilight, grey * 0.93f);
      c = mix(c, c * Color{0.42f, 0.47f, 0.56f}, storm * 0.85f);
      c = mix(c, rgb(0xc3cace) * shine, fog * 0.8f);
      skyAt[i] = c;
    }
    ambient = mix(Color{0.25f, 0.3f, 0.5f}, Color{0.56f, 0.6f, 0.7f}, day) + Color{0.11f, 0.02f, 0.07f} * (twilight * (1 - grey));
    const float moon = night * (0.5f - 0.5f * quick::cosine(TAU * moonPhase)) * (1 - cloud * 0.8f);
    ambient = ambient + Color{0.13f, 0.16f, 0.2f} * moon;
    ambient = mix(ambient, ambient * Color{0.7f, 0.74f, 0.8f}, storm);
    const float strong = ramp(-0.05f, 0.2f, e) * (1 - 0.88f * grey) * (1 - 0.7f * fog);
    sunlight = mix(rgb(0xff7a30), rgb(0xfff0d2), ramp(0.02f, 0.42f, e)) * (0.82f * strong);
    if (fire > 0.02f) sunlight = sunlight + Color{0.35f, 0.14f, 0.02f} * (fire * (0.8f + 0.2f * quick::sine(time * 17)));
    sunX = way * 2 - 1;
    sunX = sunX < 0 ? -quick::root(-sunX) : quick::root(sunX);
    sunUp = clamp(0.25f + e, 0.25f, 1);
    haze = mix(skyAt[2], skyAt[3], 0.5f);
    hazy = clamp(0.62f * fog + 0.16f * rain + 0.3f * snow, 0, 0.75f);
    brightness = 0.12f + 0.88f * day;

    static constexpr uint8_t BAYER[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
    for (int y = 0; y < SCREEN_H; y++) {
      const float v = least(2.999f, y * (3.0f / 252));
      const int i = (int)v;
      const Color c = mix(skyAt[i], skyAt[i + 1], v - i);
      const float r = clamp(c.r, 0, 1) * 31, g = clamp(c.g, 0, 1) * 63, bl = clamp(c.b, 0, 1) * 31;
      for (int x = 0; x < 4; x++) {
        const float d = (BAYER[y & 3][x] + 0.5f) / 16;
        skyRows[y][x] = (uint16_t)((int)least(31, r + d) << 11 | (int)least(63, g + d) << 5 | (int)least(31, bl + d));
      }
    }

    // Clouds are lit from above, and from below when the sun is low.
    const Color lit = mix(ambient * 1.35f + sunlight * 0.55f, skyAt[3], 0.12f), dull = ambient * 0.98f + skyAt[2] * 0.12f;
    const Color glow = mix(skyAt[3], rgb(0xff9a70), 0.4f);
    for (int i = 0; i < 8; i++) {
      Color c = mix(dull, lit, i / 7.0f);
      c = mix(c, glow, twilight * (1 - grey * 0.8f) * (0.75f - 0.55f * i / 7));
      cloudColors[i] = (uint16_t)pack(mix(c, c * 0.62f, storm));
    }
    const Color shone = ambient + sunlight * 0.7f;
    const float white = clamp(cover * 1.4f, 0, 0.85f);
    farColor = (uint16_t)pack(mix(mix(rgb(0x6f8fae), rgb(0xe8eef6), white) * shone, haze, 0.52f + 0.4f * hazy));
    const Color woods = mix(mix(rgb(0x4d7d4a), rgb(0xa8743c), ramp(0.5f, 0.62f, season) * ramp(0.86f, 0.74f, season)), rgb(0x6d6a5c), ramp(0.72f, 0.82f, season) * 0.8f + ramp(0.1f, 0.02f, season) * 0.8f);
    closeColor = (uint16_t)pack(mix(mix(woods, rgb(0xe8eef6), white * 0.8f) * shone, haze, 0.28f + 0.6f * hazy));
    closeDark = (uint16_t)pack(mix(mix(woods, rgb(0xe8eef6), white * 0.55f) * shone * 0.82f, haze, 0.26f + 0.6f * hazy));
  }

  Color lit(Color c, float up = 0.7f, float side = 0) const {
    const Color l = ambient * (0.5f + 0.55f * up) + sunlight * clamp(up * sunUp + side * sunX * 0.8f, 0, 1.2f);
    return mix(c * l, haze, hazy * 0.35f);
  }
  uint32_t tint(int hex, float up = 0.75f) const { return pack(lit(rgb(hex), up)); }

  // A colour for everything that can be in the layer, for the light of this moment.
  APART void colorTable() {
    const State &s = *now;
    const float red = s.genes[RED], pink = s.genes[PINK];
    const float dullness = ramp(0.62f, 0.8f, season) + ramp(0.09f, 0.0f, season);
    Color grass = mix(rgb(0xc2ad5c), mix(rgb(0x5f9f3a), rgb(0x86a050), 0.7f * dullness), clamp(s.grass * 1.25f, 0, 1));
    grass = mix(grass, rgb(0x2a2523), burnt * 0.9f);
    const float white = cover;
    const Color snowy = rgb(0xf3f7ff);
    static constexpr int FLOWERS[] = {0xffffff, 0xffd640, 0xb68cff, 0xff8fc0, 0xff5a48, 0xfff3a0};
    const float litter = s.litter;
    // They change slowly, so it is enough to work out a few for each frame.
    const int from = stale ? 0 : nextColor, to = stale ? (int)MATERIALS : nextColor + 2;
    stale = false, nextColor = to % MATERIALS;
    for (int m = from; m < to; m++)
      for (int shade = 0; shade < 16; shade++) {
        Color c;
        float up = shade / 15.0f;
        bool varies = false;  // with its side, other than by light
        switch (m) {
          case BARK: c = mix(mix(rgb(0x7a5f4c), rgb(0xa8c4dc), least(0.7f, s.ice)), snowy, 0); break;
          case DEADWOOD: c = mix(rgb(0xa79c8e), rgb(0xb8d0e4), least(0.6f, s.ice)); break;
          case BLOSSOM: c = mix(rgb(0xfffaf0), rgb(0xffa3c8), 0.15f + 0.75f * pink * (1 - up * 0.5f)); break;
          case NUT: c = mix(rgb(0xb7cf4e), rgb(0x8f5226), ramp(0.44f, 0.54f, season)); break;
          case WHITE: c = snowy; break;
          case GRASS: {
            const float lies = ramp(shade / 15.0f * 0.75f, shade / 15.0f * 0.75f + 0.16f, white);
            c = mix(grass * (0.72f + 0.05f * shade), snowy * (0.86f + 0.012f * shade), white > 0.01f ? lies : 0);
            break;
          }
          case FLOWER:
          case LITTER: varies = true, c = grass; break;
          case DARK: c = rgb(0x1a1210); break;
          case STRAW: c = rgb(0xa9885a); break;
          default: c = leaf(m - LEAF, s, red); break;
        }
        for (int side = 0; side < 16; side++) {
          Color k = c;
          float over = up;
          if (varies) {
            const float covered = ramp(0.35f, 0.7f, white);
            over = 0.6f;
            if (m == FLOWER ? s.meadow * 15 > shade + 0.5f : litter * 13 > shade) k = m == FLOWER ? rgb(FLOWERS[side % 6]) : mix(rgb(0xc07a2c), rgb(0x8a4a20), side / 15.0f), over = 0.85f;
            else k = c;
            k = mix(k, snowy, covered);
          }
          const float round = m == FLOWER || m == LITTER ? 0 : (side - 7.5f) / 7.5f;
          const Color l = ambient * (0.42f + 0.62f * over) + sunlight * clamp((over - 0.12f) * sunUp * 1.05f + round * sunX * 0.62f, 0, 1.25f);
          Color out = mix(k * l, haze, hazy * (m == GRASS || varies ? 0.55f : 0.72f));
          table[m << 8 | shade << 4 | side] = (uint16_t)pack(out);
        }
      }
  }

  Color leaf(int group, const State &s, float red) const {
    const Color young = rgb(0xa9d64e), green = rgb(group & 1 ? 0x4c9a38 : 0x5ba53c);
    const float grownUp = ramp(0.5f, 1, s.leaf) * ramp(0.12f, 0.3f, season + 0.05f);
    Color c = mix(young, green, grownUp);
    c = mix(c, rgb(0xb9a94c), ramp(0.5f, 0.15f, sap) * 0.6f);  // thirsty
    const float t = clamp(s.turn * 2.1f - (5 - group) * 0.19f, 0, 1);  // those with the most light go first
    const Color gold = mix(rgb(0xf2c230), rgb(0xf0a02c), red), deep = mix(rgb(0xe08c28), rgb(0xd23c1c), red);
    c = mix(c, gold, ramp(0, 0.5f, t));
    c = mix(c, deep, ramp(0.45f, 1, t) * (0.35f + 0.13f * group));
    return mix(c, rgb(0x8a5a30), ramp(0.93f, 1, s.turn) * 0.3f);
  }

  // -------------------------------------------------------------------------------------------
  // The sky

  struct Cloud {
    float x, y, speed;
    uint8_t kind;
    float seen;
  } clouds[CLOUDS] = {};
  uint8_t *masks = nullptr;  // how thick << 3 | how much light

  void makeCloud(int kind) {
    uint8_t *const out = masks + kind * CLOUD_W * CLOUD_H;
    Random r = {hash(kind + 7) | 1};
    struct {
      float x, y, r;
    } puffs[15];
    for (int i = 0; i < 15; i++) {
      const float a = i / 14.0f * 2 - 1, wide = 1 - a * a;
      puffs[i] = {CLOUD_W / 2 + a * (CLOUD_W / 2 - 13) + r(-3, 3), CLOUD_H - 13 - wide * r(0, 15), 6 + wide * r(4, 9)};
    }
    for (int y = 0; y < CLOUD_H; y++)
      for (int x = 0; x < CLOUD_W; x++) {
        float thick = 0, top = 0;
        for (const auto &p : puffs) {
          const float dx = x - p.x, dy = (y - p.y) * 1.15f, d = 1 - (dx * dx + dy * dy) / (p.r * p.r);
          if (d <= 0) continue;
          thick += d * 1.5f;
          top = most(top, d * 0.35f + 0.62f * (p.y + p.r * 0.35f - y) / p.r);
        }
        thick = least(1, thick) * ramp(CLOUD_H, CLOUD_H - 9, y);
        out[y * CLOUD_W + x] = (uint8_t)((int)(31 * ramp(0.05f, 0.75f, thick)) << 3 | (int)clamp(7 * (0.28f + top), 0, 7));
      }
  }

  void moveClouds(float dt) {
    for (int i = 0; i < CLOUDS; i++) {
      Cloud &c = clouds[i];
      c.x += dt * c.speed * (1.2f + 11 * felt);
      const bool out = c.x > SCREEN_W + 8 || c.x < -CLOUD_W - 8;
      if (out) {
        c.x = c.x > 0 ? -CLOUD_W - 4 : SCREEN_W + 4;
        c.y = random(-6, 60) + 65 * random() * random();
      }
      // One after the other comes and goes as the sky gets covered.
      const float want = clamp((cloud * 1.15f - 0.08f) * CLOUDS - i, 0, 1) * (1 - 0.6f * fog);
      c.seen += (want - c.seen) * least(1, dt * 0.8f);
    }
  }

  void placeSky() {
    auto arc = [](float t, float high) { return Spot{t * (SCREEN_W + 30) - 15, 246 - high * sinf(3.14159f * t)}; };
    sunSpot = arc(way, 130 + 90 * (0.5f + 0.5f * sinf(TAU * (season - 0.03f))));
    if (elevation < 0) sunSpot.y = 246 - elevation * 260;
    moonSpot = arc(clamp(nightWay, 0, 1), 190);
  }

  void skyRow(int y, uint16_t *row) const {
    uint32_t two[2];
    memcpy(two, skyRows[y], 8);
    uint32_t *const to = reinterpret_cast<uint32_t *>(row);
    for (int i = 0; i < SCREEN_W / 2; i += 2) to[i] = two[0], to[i + 1] = two[1];
  }

  static void dot(uint16_t *out, int y0, int y1, int x, int y, uint32_t color, uint32_t t) {
    if (x < 0 || x >= SCREEN_W || y < y0 || y >= y1) return;
    uint16_t &p = out[(y - y0) * SCREEN_W + x];
    p = (uint16_t)blend(p, color, t);
  }

  void drawStars(int y0, int y1, uint16_t *out) const {
    for (int i = 0; i < STARS; i++) {
      const uint32_t r = hash(i + 4000);
      const int x = r % SCREEN_W, y = (int)((r >> 8 & 0xFFF) * (215.0f / 4096));
      if (y < y0 || y >= y1) continue;
      const float clear = 1 - 0.95f * ramp(0.45f, 0.95f, cloud), twinkle = 0.65f + 0.35f * quick::sine(time * (1 + (r >> 20 & 7) * 0.4f) + i);
      const uint32_t t = (uint32_t)(night * night * clear * twinkle * (10 + (r >> 24 & 15) * 1.4f) * (1 - 0.8f * fog));
      dot(out, y0, y1, x, y, i % 7 ? 0xE73F : 0xFF36, t);
      if (i % 11 == 0) {
        dot(out, y0, y1, x + 1, y, 0xE73F, t / 3), dot(out, y0, y1, x - 1, y, 0xE73F, t / 3);
        dot(out, y0, y1, x, y + 1, 0xE73F, t / 3), dot(out, y0, y1, x, y - 1, 0xE73F, t / 3);
      }
    }
    // A shooting star now and then.
    const uint32_t slot = (uint32_t)(time / 6);
    const uint32_t r = hash(slot + 900);
    const float since = time - slot * 6.0f;
    if (r % 5 == 0 && since < 0.7f) {
      const float x = 20 + r % 120 + since * 90, y = 14 + (r >> 9) % 70 + since * 42;
      for (int k = 0; k < 16; k++) dot(out, y0, y1, (int)(x - k * 1.6f), (int)(y - k * 0.75f), 0xFFFF, (uint32_t)(night * (1 - cloud) * (1 - since / 0.7f) * (26 - k * 1.6f)));
    }
  }

  // Around a spot, a colour that fades out.
  static void glowAt(int y0, int y1, uint16_t *out, Spot at, float r, uint32_t color, float strong) {
    if (strong < 0.02f) return;
    const uint32_t c = spread(color);
    const float over = 1 / (r * r);
    const int from = (int)most(y0, at.y - r), to = (int)least(y1, at.y + r + 1);
    for (int y = from; y < to; y++) {
      const float dy = y + 0.5f - at.y, half = quick::root(most(0, r * r - dy * dy));
      const int x0 = (int)most(0, at.x - half), x1 = (int)least(SCREEN_W, at.x + half + 1);
      uint16_t *row = out + (y - y0) * SCREEN_W;
      for (int x = x0; x < x1; x++) {
        const float dx = x + 0.5f - at.x, d = 1 - (dx * dx + dy * dy) * over;
        if (d <= 0) continue;
        const uint32_t t = (uint32_t)(strong * d * d * 32 + ((x ^ y) & 1) * 0.5f);
        if (t) row[x] = (uint16_t)join((spread(row[x]) * (32 - t) + c * t) >> 5 & PARTS);
      }
    }
  }

  void drawSun(int y0, int y1, uint16_t *out) const {
    if (elevation < -0.16f) return;
    const float clear = (1 - 0.92f * ramp(0.55f, 0.95f, cloud)) * (1 - 0.6f * fog), low = ramp(0.35f, 0.0f, elevation);
    const uint32_t color = pack(mix(rgb(0xfff4c8), rgb(0xff8c3a), low));
    glowAt(y0, y1, out, sunSpot, 46 + 62 * low, pack(mix(rgb(0xfff2c4), rgb(0xff9a4a), low)), (0.42f + 0.28f * low) * clear * ramp(-0.16f, 0.02f, elevation));
    if (elevation > -0.06f) disc(y0, y1, out, sunSpot.x, sunSpot.y, 9 + 2.5f * low, color, (uint32_t)(32 * clear));
  }

  static void disc(int y0, int y1, uint16_t *out, float cx, float cy, float r, uint32_t color, uint32_t alpha) {
    const int from = (int)most(y0, cy - r - 1), to = (int)least(y1, cy + r + 2);
    for (int y = from; y < to; y++)
      for (int x = (int)most(0, cx - r - 1); x < (int)least(SCREEN_W, cx + r + 2); x++) {
        const float dx = x + 0.5f - cx, dy = y + 0.5f - cy, c = r + 0.5f - quick::root(dx * dx + dy * dy);
        if (c > 0) out[(y - y0) * SCREEN_W + x] = (uint16_t)blend(out[(y - y0) * SCREEN_W + x], color, (uint32_t)(least(1, c) * alpha));
      }
  }

  void drawMoon(int y0, int y1, uint16_t *out) const {
    if (night < 0.05f || moonPhase < 0.05f || moonPhase > 0.95f) return;
    const float clear = night * (1 - 0.9f * ramp(0.5f, 0.95f, cloud)), full = 0.5f - 0.5f * quick::cosine(TAU * moonPhase);
    constexpr float R = 8.5f;
    glowAt(y0, y1, out, moonSpot, 34, 0xAE1F, 0.3f * clear * full);
    const float edge = quick::cosine(TAU * moonPhase);  // of the shadow, from one side to the other
    const bool grows = moonPhase < 0.5f;
    for (int y = (int)most(y0, moonSpot.y - R - 1); y < (int)least(y1, moonSpot.y + R + 2); y++)
      for (int x = (int)most(0, moonSpot.x - R - 1); x < (int)least(SCREEN_W, moonSpot.x + R + 2); x++) {
        const float dx = x + 0.5f - moonSpot.x, dy = y + 0.5f - moonSpot.y, c = R + 0.5f - quick::root(dx * dx + dy * dy);
        if (c <= 0) continue;
        const float half = quick::root(most(0, R * R - dy * dy)), line = half * edge;
        const float shone = clamp((grows ? dx - line : -line - dx) + 0.5f, 0, 1);
        const bool sea = (dx + 3) * (dx + 3) + (dy + 2) * (dy + 2) < 8 || (dx - 2) * (dx - 2) + (dy - 3) * (dy - 3) < 5;
        dot(out, y0, y1, x, y, sea ? 0xCE79 : 0xF7BE, (uint32_t)(least(1, c) * clear * 32 * shone));
      }
  }

  void drawAurora(int y0, int y1, uint16_t *out) const {
    const uint32_t green = spread(0x47F0), violet = spread(0x923F);
    for (int x = 0; x < SCREEN_W; x++) {
      const float a = quick::sine(x * 0.035f + time * 0.21f + 9) + 0.6f * quick::sine(x * 0.083f - time * 0.33f + 20);
      const float foot = 128 + 20 * a, ray = 0.55f + 0.45f * quick::sine(x * 0.45f + 5 * a + time * 0.8f + 90);
      const float tall = 46 + 34 * ray, strong = aurora * night * (1 - cloud) * (0.5f + 0.5f * ray) * 17;
      const int from = (int)most(y0, foot - tall), to = (int)least(y1, foot + 6);
      for (int y = from; y < to; y++) {
        const float up = (foot - y) / tall, f = up < 0 ? 1 + up * tall / 6 : 1 - up;
        const uint32_t t = (uint32_t)(strong * f * f);
        if (!t) continue;
        uint16_t &p = out[(y - y0) * SCREEN_W + x];
        p = (uint16_t)join((spread(p) * (32 - t) + (up > 0.5f ? violet : green) * t) >> 5 & PARTS);
      }
    }
  }

  void drawRainbow(int y0, int y1, uint16_t *out) const {
    static constexpr uint16_t BANDS[] = {0x921F, 0x529F, 0x4E7F, 0x5F8C, 0xFF6A, 0xFCC8, 0xFA69};
    constexpr float R = 124, WIDE = 14;
    const float cx = 86 - sunX * 92, cy = 262;  // away from the sun
    for (int y = y0; y < y1; y++) {
      const float dy = y + 0.5f - cy;
      if (dy > 0 || -dy > R) continue;
      for (int side = -1; side <= 1; side += 2) {
        const float a = quick::root(most(0, (R - WIDE) * (R - WIDE) - dy * dy)), b = quick::root(R * R - dy * dy);
        const int x0 = (int)(side < 0 ? cx - b : cx + a), x1 = (int)(side < 0 ? cx - a : cx + b);
        for (int x = x0 < 0 ? 0 : x0; x <= x1 && x < SCREEN_W; x++) {
          const float dx = x + 0.5f - cx, d = (quick::root(dx * dx + dy * dy) - R + WIDE) / WIDE;
          if (d < 0 || d >= 1) continue;
          dot(out, y0, y1, x, y, BANDS[(int)(d * 7)], (uint32_t)(rainbow * 13 * ramp(0, 0.2f, d) * ramp(1, 0.8f, d) + 0.5f));
        }
      }
    }
  }

  void drawCloud(const Cloud &c, int y0, int y1, uint16_t *out) const {
    const uint32_t seen = (uint32_t)(c.seen * 32);
    if (!seen) return;
    const int cx = (int)floorf(c.x), cy = (int)floorf(c.y);
    const int from = cy > y0 ? cy : y0, to = cy + CLOUD_H < y1 ? cy + CLOUD_H : y1;
    const int x0 = cx < 0 ? -cx : 0, x1 = SCREEN_W - cx < CLOUD_W ? SCREEN_W - cx : CLOUD_W;
    if (from >= to || x0 >= x1) return;
    uint32_t colors[8];
    for (int i = 0; i < 8; i++) colors[i] = spread(cloudColors[i]);
    for (int y = from; y < to; y++) {
      const uint8_t *m = masks + (c.kind * CLOUD_H + y - cy) * CLOUD_W;
      uint16_t *o = out + (y - y0) * SCREEN_W + cx;
      for (int x = x0; x < x1; x++) {
        const uint32_t t = (m[x] >> 3) * seen >> 5;
        if (t) o[x] = (uint16_t)join((spread(o[x]) * (32 - t) + colors[m[x] & 7] * t) >> 5 & PARTS);
      }
    }
  }

  int16_t far[SCREEN_W], close[SCREEN_W];  // the tops of the hills behind
  void ridgeRow(int y, uint16_t *row) const {
    for (int x = 0; x < SCREEN_W; x++) {
      if (y >= close[x]) row[x] = y - close[x] < 2 ? closeColor : closeDark;
      else if (y >= far[x]) row[x] = farColor;
    }
  }

  void layerRow(int y, uint16_t *row) const {
    const uint16_t *from = layer + y * SCREEN_W;
    for (int x = 0; x < SCREEN_W; x++) {
      const uint32_t p = from[x];
      if (p >= 0xF000) row[x] = table[p & 0xFFF];
      else if (p) row[x] = (uint16_t)blend(row[x], table[p & 0xFFF], (p >> 12) * 2 + 1);
    }
  }

  // -------------------------------------------------------------------------------------------
  // Shapes, for everything small

  struct Shape {
    float ax, ay, bx, by, r;  // a line from a to b, r = half its width
    uint16_t color;
    uint8_t alpha;            // to 32
    bool glows;               // softly, r wide
  } shapes[SHAPES];
  int count = 0;

  void line(float ax, float ay, float bx, float by, float r, uint32_t color, float alpha = 1) {
    if (count < SHAPES && alpha > 0.02f) shapes[count++] = {ax, ay, bx, by, r, (uint16_t)color, (uint8_t)(clamp(alpha, 0, 1) * 32), false};
  }
  void ball(float x, float y, float r, uint32_t color, float alpha = 1) { line(x, y, x, y, r, color, alpha); }
  void glow(float x, float y, float r, uint32_t color, float alpha) {
    if (count < SHAPES && alpha > 0.02f) shapes[count++] = {x, y, x, y, r, (uint16_t)color, (uint8_t)(clamp(alpha, 0, 1) * 32), true};
  }

  static void drawShape(const Shape &s, int y0, int y1, uint16_t *out) {
    const float r = s.r + 1;
    const float top = least(s.ay, s.by) - r, bottom = most(s.ay, s.by) + r;
    if (bottom < y0 || top > y1) return;
    if (s.glows) return glowAt(y0, y1, out, {s.ax, s.ay}, s.r, s.color, s.alpha / 32.0f);
    const int from = (int)most(y0, top), to = (int)least(y1 - 1, bottom);
    const int x0 = (int)most(0, least(s.ax, s.bx) - r), x1 = (int)least(SCREEN_W - 1, most(s.ax, s.bx) + r);
    const float dx = s.bx - s.ax, dy = s.by - s.ay, l2 = dx * dx + dy * dy, over = l2 > 1e-4f ? quick::over(l2) : 0;
    const float thin = s.r < 0.5f ? s.r * 2 : 1;
    for (int y = from; y <= to; y++)
      for (int x = x0; x <= x1; x++) {
        const float px = x + 0.5f - s.ax, py = y + 0.5f - s.ay, t = clamp((px * dx + py * dy) * over, 0, 1);
        const float qx = px - dx * t, qy = py - dy * t, c = most(s.r, 0.5f) + 0.5f - quick::root(qx * qx + qy * qy);
        if (c <= 0) continue;
        uint16_t &p = out[(y - y0) * SCREEN_W + x];
        p = (uint16_t)blend(p, s.color, (uint32_t)(least(1, c) * thin * s.alpha));
      }
  }

  // -------------------------------------------------------------------------------------------
  // On the ground

  APART void drawGround(const Hill &hill) {
    const State &s = hill.s;
    for (int i = 0; i < (int)least(14, s.groundNuts * 0.4f); i++) {
      const float x = look.foot.x + (hashed(i + 60) - 0.5f) * (60 + look.right - look.left), y = groundAt(x) + 3 + 14 * hashed(i + 90);
      ball(x, y, 1, tint(0x8a4a22)), ball(x - 0.4f, y - 0.5f, 0.4f, tint(0xe0b080));
    }
    if (s.mushrooms > 0.05f)
      for (int i = 0; i < 9; i++) {
        const float big = clamp(s.mushrooms * 1.6f - 0.09f * i, 0, 1);
        if (big <= 0.05f) continue;
        const float foot = s.stump.width > 0 && i & 1 ? 86 + s.stump.x + s.stump.side * (8 + 5 * i) : look.foot.x + (hashed(i + 130) - 0.5f) * 90;
        const float y = groundAt(foot) + 4 + 9 * hashed(i + 140), tall = (2.4f + 1.8f * hashed(i + 150)) * big;
        line(foot, y, foot, y - tall, 0.6f, tint(0xf0e6d2));
        line(foot - 1.6f * big, y - tall, foot + 1.6f * big, y - tall, 0.9f * big, tint(i % 3 ? 0xb06a3a : 0xd8402c));
        if (i % 3 == 0) ball(foot - 0.6f, y - tall - 0.5f, 0.4f, tint(0xffffff)), ball(foot + 0.9f, y - tall - 0.2f, 0.4f, tint(0xffffff));
      }
  }

  APART void drawFire(float) {
    for (int i = 0; i < 26; i++) {
      const float x = hashed(i + 500) * SCREEN_W, y = groundAt(x) + 2 + 16 * hashed(i + 530), lick = 0.5f + 0.5f * quick::sine(time * (7 + i % 5) + i * 2);
      const float up = (4 + 8 * lick) * fire * (0.45f + 0.55f * hashed(i + 580)), wag = felt * 4 + 1.5f * quick::sine(time * 9 + i);
      glow(x, y - 2, 15, 0xFC60, 0.34f * fire);
      ball(x, y - 1, 2.6f, 0xE9E0, 0.8f * fire), ball(x + wag * 0.4f, y - up * 0.5f, 1.8f, 0xFB20, 0.8f * fire), line(x + wag * 0.4f, y - up * 0.5f, x + wag, y - up, 0.8f, 0xFC80, 0.7f * fire);
      ball(x, y - 0.8f, 1.5f, 0xFF28, 0.95f * fire), ball(x + wag * 0.3f, y - up * 0.4f, 0.9f, 0xFF2C, 0.9f * fire);
    }
    for (int i = 0; i < 12; i++) {
      const float t = time * 0.16f + i / 12.0f, up = t - floorf(t), x = hashed(i + 560) * SCREEN_W;
      glow(x + felt * 60 * up, groundAt(x) - 10 - 110 * up, 10 + 24 * up, tint(0x6b6661), 0.75f * fire * (1 - up));
    }
  }

  // -------------------------------------------------------------------------------------------
  // Birds

  enum Mode : uint8_t { GONE, FLYING, SITTING, PECKING };
  enum Kinds : uint8_t { SONGBIRD, OWL, WOODPECKER_BIRD };
  struct Bird {
    Mode mode;
    uint8_t kind, look;
    bool leaves, ground, passes;  // passes: it is not going to land
    int seat;                     // which perch, or -1
    uint32_t version;             // of the tree when that was so
    float x, y, vx, vy, tx, ty, wait, flap;
    float face;
  };
  static constexpr int BIRDS = 8, OWL_AT = 6, PECKER_AT = 7;
  Bird birds[BIRDS];

  void sendOff(Bird &b) {
    b.leaves = true, b.ground = false;
    b.mode = FLYING;
    b.tx = b.x > look.foot.x ? SCREEN_W + 25 : -25, b.ty = random(20, 130);
  }
  void appear(Bird &b, int kind) {
    b = {};
    b.kind = (uint8_t)kind, b.look = (uint8_t)(random.next() % 3);
    b.mode = FLYING;
    b.x = random.chance(0.5f) ? -12 : SCREEN_W + 12, b.y = random(40, 170);
    b.face = 1;
    choose(b);
  }
  // A bird goes along with the branch that it sits on or flies to.
  void follow(Bird &b) {
    if (b.ground || b.leaves || b.passes) return;
    if (b.kind == OWL) {
      if (look.hasHollow) b.tx = look.hollow.x, b.ty = look.hollow.y + 2;
    } else if (b.kind == WOODPECKER_BIRD) {
      if (b.mode != PECKING || look.trunkCount < 2) return;
      float width;
      b.tx = onTrunk(look.foot.y - b.y, width).x - b.face * (width * 0.5f + 1.4f), b.ty = b.y;
    } else {
      if (b.version != look.version) {  // the tree has changed, so that perch may have another number now
        const Spot at = b.mode == FLYING ? Spot{b.tx, b.ty} : Spot{b.x, b.y};
        float best = 9 * 9;
        b.seat = -1, b.version = look.version;
        for (int i = 0; i < look.perchCount; i++) {
          const float dx = look.perches[i].x - at.x, dy = look.perches[i].y - at.y, d = dx * dx + dy * dy;
          if (d < best) best = d, b.seat = i;
        }
      }
      if (b.seat >= 0 && b.seat < look.perchCount) b.tx = look.perches[b.seat].x, b.ty = look.perches[b.seat].y;
      else if (b.mode != FLYING) b.wait = -1;  // it is gone
    }
    if (b.mode != FLYING) b.x = b.tx, b.y = b.ty;
  }

  void choose(Bird &b) {  // where to go next
    b.ground = b.passes = false;
    b.seat = -1, b.version = look.version;
    if (b.kind == OWL) {
      const Spot home = look.hasHollow ? look.hollow : Spot{look.foot.x, look.middle};
      b.tx = home.x, b.ty = home.y + 2;
      if (night > 0.6f && random.chance(0.45f)) b.ground = true, b.tx = random(16, SCREEN_W - 16), b.ty = groundAt(b.tx) - 1;
      return;
    }
    if (b.kind == WOODPECKER_BIRD && look.trunkCount > 4) {
      const int i = (int)(look.trunkCount * random(0.15f, 0.6f));
      const float side = b.x < look.trunk[i].x ? -1 : 1;
      b.tx = look.trunk[i].x + side * (look.trunkWidth[i] * 0.5f + 1.4f), b.ty = look.trunk[i].y;
      return;
    }
    if (look.perchCount < 3 || random.chance(0.22f) && cover < 0.6f && night < 0.3f) {
      b.ground = true, b.tx = random(12, SCREEN_W - 12), b.ty = groundAt(b.tx) + random(1, 12);
    } else {
      b.seat = (int)(random.next() % look.perchCount);
      b.tx = look.perches[b.seat].x, b.ty = look.perches[b.seat].y;
    }
  }

  APART void moveBirds(float dt, const Hill &hill) {
    const State &s = hill.s;
    const bool scared = s.scare > 0.6f && wasScared <= 0.6f || hill.fallCount != fallsHeard && hill.fallenCount > 6;
    fallsHeard = hill.fallCount;
    int here = 0;
    for (int i = 0; i < OWL_AT; i++) here += birds[i].mode != GONE && !birds[i].leaves;
    if (here < s.birds && here < OWL_AT && random.chance(dt * 1.5f)) {
      for (int i = 0; i < OWL_AT; i++)
        if (birds[i].mode == GONE) {
          appear(birds[i], SONGBIRD);
          break;
        }
    } else if (here > s.birds) {
      for (int i = 0; i < OWL_AT; i++)
        if (birds[i].mode != GONE && !birds[i].leaves) {
          sendOff(birds[i]);
          break;
        }
    }
    auto keep = [&](Bird &b, bool wanted, int kind) {
      if (wanted && b.mode == GONE && random.chance(dt)) appear(b, kind);
      if (!wanted && b.mode != GONE && !b.leaves) sendOff(b);
    };
    keep(birds[OWL_AT], s.owl > 0 && look.hasHollow, OWL);
    keep(birds[PECKER_AT], s.woodpecker > 0 && look.trunkCount > 6 && night < 0.3f, WOODPECKER_BIRD);

    drawNest(hill);
    for (Bird &b : birds) {
      if (b.mode == GONE) continue;
      follow(b);
      if (b.mode == FLYING) fly(b, dt);
      else {
        b.wait -= dt;
        if (scared && b.kind != OWL) {
          b.mode = FLYING, b.vy = -50, b.vx = random(-60, 60);
          b.ground = false, b.passes = true, b.tx = random(-10, SCREEN_W + 10), b.ty = random(25, 90);
          b.wait = 0;
        } else if (b.wait < 0) {
          const bool sleeps = b.kind == OWL ? night < 0.5f : night > 0.6f || rain > 0.5f;
          if (sleeps && !b.ground) b.wait = random(2, 6);
          else if (b.mode == SITTING && b.kind == SONGBIRD && random.chance(0.55f)) b.wait = random(0.5f, 3), b.face = random.chance(0.4f) ? -b.face : b.face;
          else choose(b), b.mode = FLYING;
        }
      }
      if (b.mode == GONE) continue;
      if (b.kind == OWL) drawOwl(b);
      else if (b.kind == WOODPECKER_BIRD) drawPecker(b);
      else drawBird(b, hill);
    }
  }
  uint32_t fallsHeard = 0;

  void fly(Bird &b, float dt) {
    const float fast = b.kind == OWL ? 44 : 62;
    const float dx = b.tx - b.x, dy = b.ty - b.y, d = quick::root(dx * dx + dy * dy) + 0.01f;
    const float speed = least(fast, 14 + d * 2.2f);
    b.vx += (dx / d * speed - b.vx) * least(1, dt * 3.5f);
    b.vy += (dy / d * speed + (d > 30 ? 9 * quick::sine(time * 3 + b.look * 2) : 0) - b.vy) * least(1, dt * 3.5f);
    b.x += b.vx * dt, b.y += b.vy * dt;
    if (fabsf(b.vx) > 6) b.face = b.vx > 0 ? 1 : -1;
    b.flap += dt * (b.kind == OWL ? 13 : 26);
    if (d > 2.6f) return;
    if (b.leaves) {
      b.mode = GONE;
      return;
    }
    if (b.passes) return choose(b);
    b.x = b.tx, b.y = b.ty, b.vx = b.vy = 0;
    b.mode = b.ground || b.kind == WOODPECKER_BIRD ? PECKING : SITTING;
    b.wait = b.kind == OWL ? (b.ground ? random(0.8f, 1.6f) : random(5, 14)) : random(1.5f, 6);
    if (b.kind == WOODPECKER_BIRD) b.face = b.x < look.foot.x ? 1 : -1;
  }

  void wings(const Bird &b, float x, float y, float size, uint32_t color) {
    const float up = quick::sine(b.flap);
    line(x, y, x - b.face * size * 0.5f, y - up * size, 1, color);
    line(x, y, x - b.face * size * 0.9f, y - up * size * 0.7f, 0.7f, color);
  }

  APART void drawBird(const Bird &b, const Hill &) {
    static constexpr int BACK[] = {0x6d7f96, 0x8a6a4e, 0x4f74a8}, FRONT[] = {0xe8743a, 0xd9c7a4, 0xf0d04c};
    const uint32_t back = tint(BACK[b.look]), front = tint(FRONT[b.look]), dark = tint(0x2a2622);
    const float f = b.face;
    float x = b.x, y = b.y;
    if (b.mode == FLYING) {
      line(x - f * 2.6f, y + 0.2f, x + f * 1.6f, y, 1.5f, back);
      ball(x + f * 0.6f, y + 0.7f, 1.2f, front);
      ball(x + f * 2.9f, y - 0.8f, 1.4f, back);
      line(x + f * 4, y - 0.7f, x + f * 5, y - 0.5f, 0.4f, dark);
      line(x - f * 3, y + 0.2f, x - f * 5.6f, y + 0.4f, 0.8f, back);
      wings(b, x - f * 0.5f, y - 0.4f, 5.2f, back);
      return;
    }
    const bool asleep = night > 0.6f;
    const float peck = b.ground && quick::sine(time * 5 + b.look * 2) > 0.55f ? 1 : 0, breath = 0.12f * quick::sine(time * 4 + b.look);
    y -= 2.6f;
    line(x - f * 2.2f, y + 0.9f, x - f * 5.2f, y + 2.1f, 0.7f, back);
    line(x - f * 1.4f, y + 0.4f, x + f * 0.9f, y - 0.1f, 2 + breath, back);
    ball(x + f * 1.1f, y + 0.5f, 1.6f, front);
    const float hx = x + f * (1.7f + 1.4f * peck), hy = y - 2.2f + 3.4f * peck;
    if (asleep) {
      ball(x + f * 0.8f, y - 1.6f, 1.5f, back);
    } else {
      ball(hx, hy, 1.55f, back);
      ball(hx + f * 0.6f, hy + 0.7f, 0.8f, front);
      ball(hx + f * 0.6f, hy - 0.3f, 0.45f, dark);
      const bool sings = !b.ground && b.wait > 0.6f && b.look != 1 && quick::sine(time * 0.7f + b.look * 2.1f) > 0.35f && rain < 0.1f;
      line(hx + f * 1.3f, hy + 0.1f, hx + f * 2.5f, hy + (sings ? -0.6f : 0.3f), 0.4f, dark);
      if (sings) {  // notes
        const float t = time * 0.8f + b.look * 0.4f, up = t - floorf(t);
        const float nx = hx + f * (4 + 4 * up) + quick::sine(up * 7), ny = hy - 2 - 9 * up;
        const uint32_t ink = tint(0xfff4d8, 1);
        ball(nx, ny, 0.9f, ink, 1 - up), line(nx + 0.8f, ny, nx + 0.8f, ny - 3, 0.35f, ink, 1 - up);
      }
    }
    line(x, y + 2, x, y + 3, 0.3f, dark);
  }

  void drawNest(const Hill &hill) {
    const State &s = hill.s;
    if (!look.hasNest || s.nestAt < 0) return;
    const float x = look.nest.x, y = look.nest.y - 4;
    if (s.nestAge > 0.35f && s.nestAge < 1.3f) {  // one of them sits on the eggs
      const uint32_t back = tint(0x8a6a4e);
      line(x - 2, y, x + 1.4f, y - 0.4f, 1.8f, back), ball(x + 2.4f, y - 1.9f, 1.4f, back);
      line(x + 3.4f, y - 1.8f, x + 4.6f, y - 1.6f, 0.4f, tint(0x2a2622)), ball(x + 2.9f, y - 2.2f, 0.4f, tint(0x1a1614));
    } else if (s.nestAge >= 1.3f && s.nestAge < 3.2f) {
      for (int i = 0; i < 3; i++) {
        const float cx = x - 2.4f + 2.4f * i, begs = night > 0.5f ? 0 : most(0, quick::sine(time * 6 + i * 2)) * 1.6f, cy = y - 0.2f - begs;
        ball(cx, cy, 1.2f, tint(0x9a8468));
        if (begs > 0.4f) line(cx, cy - 0.7f, cx, cy - 1.7f, 0.8f, tint(0xffa030));
      }
    }
  }

  APART void drawOwl(const Bird &b) {
    const uint32_t brown = tint(0x9a7550), pale = tint(0xe6d3b0), dark = tint(0x3a2c22);
    const bool awake = night > 0.4f;
    if (b.mode == FLYING) {
      const float f = b.face, up = quick::sine(b.flap * 0.6f), x = b.x, y = b.y;
      line(x - f * 3, y + 0.6f, x + f * 2, y, 2.4f, brown);
      ball(x + f * 3.6f, y - 0.8f, 2.4f, brown), ball(x + f * 4.4f, y - 0.6f, 1.5f, pale);
      line(x, y - 0.6f, x - f * 2.5f, y - 7.5f * up, 1.6f, brown), line(x - f * 2.5f, y - 7.5f * up, x - f * 4.5f, y - 8.5f * up, 1, pale);
      ball(x + f * 4.6f, y - 1, 0.5f, 0xFEA0);
      return;
    }
    const float x = b.x, y = b.y - (b.ground ? 3 : 0);
    if (!b.ground && !awake) {  // only its face looks out
      ball(x, y, 2.6f, brown), ball(x - 1, y - 0.2f, 1.1f, pale), ball(x + 1, y - 0.2f, 1.1f, pale);
      line(x - 1.6f, y, x - 0.5f, y, 0.35f, dark), line(x + 0.5f, y, x + 1.6f, y, 0.35f, dark);
      return;
    }
    line(x, y + 1.4f, x, y - 1.4f, 3.1f, brown);
    line(x, y + 2, x, y, 1.9f, pale);
    ball(x, y - 3.8f, 3, brown);
    line(x - 2.2f, y - 5.6f, x - 2.7f, y - 7.2f, 0.7f, brown), line(x + 2.2f, y - 5.6f, x + 2.7f, y - 7.2f, 0.7f, brown);
    const float turn = quick::sine(time * 0.5f) * 0.9f;
    const bool blinks = quick::sine(time * 1.1f) > 0.97f;
    for (int side = -1; side <= 1; side += 2) {
      const float ex = x + side * 1.35f + turn * 0.5f;
      ball(ex, y - 4, 1.4f, pale);
      if (blinks) line(ex - 0.8f, y - 4, ex + 0.8f, y - 4, 0.35f, dark);
      else ball(ex, y - 4, 1, 0xFEA0), ball(ex + turn * 0.3f, y - 4, 0.5f, 0x0841);
    }
    ball(x + turn * 0.5f, y - 2.9f, 0.5f, tint(0xe0a040));
  }

  APART void drawPecker(const Bird &b) {
    const uint32_t black = tint(0x26242a), white = tint(0xf2efe8), red = tint(0xe03028);
    const float f = b.face;
    if (b.mode == FLYING) {
      line(b.x - f * 3, b.y, b.x + f * 2, b.y, 1.7f, black), ball(b.x + f * 3.4f, b.y - 0.6f, 1.6f, black);
      ball(b.x + f * 3, b.y - 1.6f, 0.9f, red), line(b.x + f * 4.6f, b.y - 0.4f, b.x + f * 6.6f, b.y, 0.4f, black);
      wings(b, b.x - f * 0.4f, b.y - 0.4f, 6, white);
      return;
    }
    const float rhythm = time * 0.45f - floorf(time * 0.45f), hits = rhythm < 0.45f ? most(0, quick::sine(time * 62)) * 1.3f : 0;
    const float x = b.x, y = b.y;
    line(x - f * 0.8f, y + 2.4f, x - f * 0.6f, y - 1.6f, 1.7f, black);
    line(x - f * 1.4f, y + 1.6f, x - f * 1.3f, y - 1, 0.7f, white);
    line(x - f * 0.6f, y + 3.6f, x + f * 0.8f, y + 6, 0.8f, black);
    const float hx = x - f * (1.2f - hits), hy = y - 3.6f;
    ball(hx, hy, 1.7f, black), ball(hx + f * 0.4f, hy + 0.5f, 0.8f, white), ball(hx - f * 0.4f, hy - 1.2f, 1, red);
    line(hx + f * 1.4f, hy + 0.1f, hx + f * 3.2f, hy + 0.3f, 0.45f, tint(0x4a4640));
    if (hits > 1.1f && random.chance(0.3f)) drop(x + f * 1.5f, y - 3, random(-16, 16), random(-24, -8), CHIP, 0xd8b88a);
  }

  // -------------------------------------------------------------------------------------------
  // Squirrels

  float squirrelUp = 0;             // how far up the trunk, in pixels, or on the ground if 0
  float squirrelX = 100, squirrelGoal = 120, squirrelClimb = 0, squirrelWait = 1, squirrelFace = 1, squirrelRun = 0, squirrelSeen = 0;

  Spot onTrunk(float up, float &width) const {
    const float y = look.foot.y - up;
    Spot before = look.foot;
    width = look.trunkCount ? look.trunkWidth[0] : 4;
    for (int i = 0; i < look.trunkCount; i++) {
      if (look.trunk[i].y <= y) {
        const float d = before.y - look.trunk[i].y, t = d > 0.1f ? (before.y - y) / d : 1;
        width = look.trunkWidth[i];
        return {mix(before.x, look.trunk[i].x, clamp(t, 0, 1)), y};
      }
      before = look.trunk[i];
    }
    return before;
  }

  APART void moveSquirrels(float dt, const Hill &hill) {
    const State &s = hill.s;
    const bool out = s.squirrels > 0 && night < 0.5f && s.count > 60 && snow < 0.5f && rain < 0.7f;
    squirrelSeen = clamp(squirrelSeen + (out ? dt : squirrelUp > 40 || !s.count ? -dt : 0), 0, 1);
    if (squirrelSeen <= 0) return;
    const float most_ = look.height * 0.62f;
    const bool scared = s.scare > 0.5f;
    if (!out || scared) squirrelX = squirrelUp > 0 ? squirrelX : squirrelX, squirrelGoal = look.foot.x, squirrelClimb = most_, squirrelWait = 0;
    bool moves = false;
    if (squirrelWait > 0) squirrelWait -= dt;
    else if (squirrelUp <= 0) {
      const float d = squirrelGoal - squirrelX;
      const float width = look.trunkCount ? look.trunkWidth[0] * 0.5f : 2;
      if (squirrelClimb > 0 && fabsf(squirrelX - look.foot.x) < width + 2) squirrelUp = 1;
      else if (fabsf(d) < 1.5f) {
        squirrelWait = random(0.8f, 3.5f);
        if (random.chance(0.35f)) squirrelGoal = look.foot.x, squirrelClimb = random(0.3f, 1) * most_;
        else squirrelGoal = clamp(look.foot.x + random(-62, 62), 8, SCREEN_W - 8), squirrelClimb = 0;
      } else {
        moves = true;
        squirrelFace = d > 0 ? 1 : -1;
        squirrelX += squirrelFace * dt * (scared ? 62 : 38) * (0.4f + 0.6f * fabsf(quick::sine(squirrelRun)));
      }
    } else {
      const float d = squirrelClimb - squirrelUp;
      if (fabsf(d) < 2) {
        if (!scared) squirrelWait = random(0.6f, 4), squirrelClimb = random.chance(0.45f) ? 0 : random(0.25f, 1) * most_;
        if (squirrelClimb < 3) squirrelClimb = 0;
      } else moves = true, squirrelUp += (d > 0 ? 1 : -1) * dt * 40;
      if (squirrelClimb <= 0 && squirrelUp < 2.5f) squirrelUp = 0, squirrelX = look.foot.x, squirrelGoal = look.foot.x + (random.chance(0.5f) ? 1 : -1) * random(20, 60);
    }
    if (moves) squirrelRun += dt * 13;
    const uint32_t fur = tint(0xb4552a), pale = tint(0xf0d8b8), dark = tint(0x2a1c14);
    // Its own directions: along its body, and away from what it stands on.
    float ax, ay, ox, oy, px, py;
    if (squirrelUp > 0) {
      float width;
      const Spot p = onTrunk(squirrelUp, width);
      const float side = (int)(time / 9) & 1 ? 1 : -1, down = squirrelClimb < squirrelUp && moves ? -1 : 1;
      px = p.x + side * (width * 0.5f + 0.8f), py = p.y;
      ax = 0, ay = -down, ox = side, oy = 0;
    } else {
      px = squirrelX, py = groundAt(squirrelX) + 3 - (moves ? fabsf(quick::sine(squirrelRun)) * 3 : 0);
      ax = squirrelFace, ay = 0, ox = 0, oy = -1;
    }
    auto at = [&](float along, float out_) { return Spot{px + ax * along + ox * out_, py + ay * along + oy * out_}; };
    auto part = [&](float a, float b, float c, float d, float r, uint32_t color) {
      const Spot p = at(a, b), q = at(c, d);
      line(p.x, p.y, q.x, q.y, r, color, squirrelSeen);
    };
    const bool sits = !moves && squirrelUp <= 0;
    if (sits) {  // eating a nut
      const float nibble = 0.3f * quick::sine(time * 22);
      part(-2.6f, 1, -3.6f, 4.5f, 1.4f, fur), part(-3.6f, 4.5f, -2.2f, 7, 1.7f, fur);
      part(-0.6f, 1.6f, 0.2f, 3.6f, 1.9f, fur), part(0.7f, 2, 0.8f, 3.2f, 0.9f, pale);
      part(1, 5.8f, 1.2f, 5.8f, 1.6f, fur), part(0.4f, 7.2f, 0.2f, 8.2f, 0.5f, fur);
      part(1.6f, 6.1f, 1.6f, 6.1f, 0.45f, dark), part(2.3f, 4.2f + nibble, 2.3f, 4.2f + nibble, 0.9f, tint(0x7a4020));
    } else {
      const float wave = quick::sine(squirrelRun * 0.5f + time);
      part(-2.4f, 1.6f, -5, 2.6f + wave, 1.3f, fur), part(-5, 2.6f + wave, -7.6f, 3.6f + wave, 1.6f, fur);
      part(-2, 1.6f, 1.6f, 1.7f, 1.6f, fur), part(3.2f, 2.5f, 3.6f, 2.5f, 1.4f, fur);
      part(2.6f, 3.8f, 2.4f, 4.7f, 0.5f, fur), part(4, 2.9f, 4, 2.9f, 0.45f, dark);
      const float run = moves ? quick::sine(squirrelRun * 2) * 1.2f : 0;
      part(-1.6f, 0.8f, -2 - run, -0.4f, 0.6f, fur), part(1.4f, 0.8f, 2 + run, -0.4f, 0.6f, fur);
    }
  }

  // -------------------------------------------------------------------------------------------
  // Deer and fox

  struct Walker {
    float x = -40, goal = 40, wait = 0, stride = 0, face = 1, down = 0;
    bool here = false;
  } deer[2], fox;

  // Returns whether it is to be seen, and how fast it goes.
  bool walk(Walker &w, bool wanted, bool scared, float dt, float speed, float far, float &pace) {
    pace = 0;
    if (!wanted && !w.here) return false;
    if (wanted && !w.here) {
      w = Walker();
      w.here = true;
      w.x = random.chance(0.5f) ? -far : SCREEN_W + far;
      w.goal = w.x < 0 ? random(22, 78) : random(94, 150);
    }
    if (!wanted) w.goal = w.x < SCREEN_W / 2 ? -far - 4 : SCREEN_W + far + 4, w.wait = 0;
    const float d = w.goal - w.x;
    if (w.wait > 0) {
      w.wait -= dt;
      if (w.wait <= 0) w.goal = clamp(w.x + random(-46, 46), 20, SCREEN_W - 20);
    } else if (fabsf(d) < 1.5f) {
      if (!wanted) return w.here = false;
      w.wait = random(2, 6);
    } else {
      pace = speed * (scared || (!wanted && now->scare > 0.05f) ? 3.4f : 1);
      w.face = d > 0 ? 1 : -1;
      w.x += w.face * pace * dt;
      w.stride += pace * dt;
    }
    return true;
  }

  APART void moveDeer(float dt, const Hill &hill) {
    const State &s = hill.s;
    for (int i = 0; i < 2; i++) {
      Walker &w = deer[i];
      float pace;
      if (!walk(w, s.deer > i && s.scare < 0.3f, s.scare > 0.2f, dt, 15, 26, pace)) continue;
      const bool eats = w.wait > 0.7f && w.wait < 5 && s.scare < 0.1f;
      w.down += ((eats ? 1 : 0) - w.down) * least(1, dt * 4);
      const float size = i ? 0.78f : 1, f = w.face, x = w.x, bound = pace > 30 ? fabsf(quick::sine(w.stride * 0.09f)) * 7 : 0;
      const float y = groundAt(x) + 9 - i * 4 - bound;
      const uint32_t coat = tint(cover > 0.3f ? 0x8d7560 : 0xb67d4a), dark = tint(0x5d4230), pale = tint(0xf0e2cc);
      auto p = [&](float a, float b) { return Spot{x + f * a * size, y - b * size}; };
      auto part = [&](Spot a, Spot b, float r, uint32_t c) { line(a.x, a.y, b.x, b.y, r * size, c); };
      for (int l = 0; l < 4; l++) {
        const float swing = pace > 0 ? quick::sine(w.stride * (pace > 30 ? 0.18f : 0.42f) + (l & 1 ? 3.14f : 0) + (l > 1 ? 1.2f : 0)) * (pace > 30 ? 5.5f : 2.6f) : 0;
        const float hip = l < 2 ? -6.2f + l * 1.4f : 5 + (l - 2) * 1.4f;
        part(p(hip, 10), p(hip + swing * 0.5f, 5), 0.8f, l & 1 ? coat : dark), part(p(hip + swing * 0.5f, 5), p(hip + swing, 0), 0.55f, l & 1 ? coat : dark);
      }
      part(p(-5.4f, 12.6f), p(5.2f, 12.4f), 2.9f, coat), part(p(4, 12), p(5.8f, 12.8f), 3.1f, coat);
      part(p(-8.6f, 13.6f), p(-9.4f, 12.2f), 1.1f, pale);
      const float neck = mix(20.5f, 6, w.down), out = mix(9.6f, 12.4f, w.down);
      part(p(6.2f, 13.4f), p(out, neck), 1.5f, coat);
      part(p(out, neck), p(out + 3.8f, neck - 1 - w.down), 1.5f, coat);
      part(p(out + 4.3f, neck - 1.1f - w.down), p(out + 4.6f, neck - 1.2f - w.down), 0.9f, dark);
      part(p(out - 0.6f, neck + 1), p(out - 2.6f, neck + 2.4f), 0.8f, coat);
      const Spot eye = p(out + 1.4f, neck + 0.5f);
      ball(eye.x, eye.y, 0.55f, tint(0x1a1210));
      if (!i && season > 0.3f && season < 0.95f) {
        const float big = ramp(0.3f, 0.5f, season);
        const uint32_t horn = tint(0xd8c4a0);
        const Spot root = p(out + 0.3f, neck + 1.4f), a = p(out - 1.8f, neck + 1.4f + 5 * big), b = p(out - 0.2f, neck + 1.4f + 8 * big), c = p(out + 1.8f, neck + 1.4f + 5.5f * big);
        part(root, a, 0.5f, horn), part(a, b, 0.5f, horn), part(p(out - 0.9f, neck + 1.4f + 2.6f * big), c, 0.45f, horn);
      }
    }
  }

  APART void moveFox(float dt, const Hill &hill) {
    const State &s = hill.s;
    float pace;
    if (!walk(fox, s.foxStays > 0 && s.scare < 0.3f, s.scare > 0.2f, dt, 27, 18, pace)) return;
    const float f = fox.face, x = fox.x;
    // It listens for mice, and jumps on them.
    const float leap = fox.wait > 0.2f && fox.wait < 0.9f ? sinf(3.14159f * (fox.wait - 0.2f) / 0.7f) : 0;
    const float y = groundAt(x) + 12 - 8 * leap, tilt = leap > 0 ? (fox.wait < 0.55f ? 0.5f : -0.5f) * leap : 0;
    const uint32_t coat = tint(0xe0702c), white = tint(0xf6eee2), dark = tint(0x35241c);
    const float c = quick::cosine(tilt), n = quick::sine(tilt);
    auto part = [&](float a, float b, float d, float e, float r, uint32_t color) {
      line(x + f * (a * c + b * n), y - (b * c - a * n), x + f * (d * c + e * n), y - (e * c - d * n), r, color);
    };
    const float run = fox.stride * 0.5f, low = fox.wait > 0.9f ? 1 : 0;
    for (int l = 0; l < 4; l++) {
      const float hip = l < 2 ? -3.6f + l : 3 + (l - 2), swing = pace > 0 ? quick::sine(run + (l & 1) * 3.14f + (l > 1) * 1.4f) * 2.2f : leap * (l < 2 ? -2 : 2);
      part(hip, 4.5f, hip + swing, 0, 0.7f, dark);
    }
    const float wag = quick::sine(time * 2.2f);
    part(-4, 6 - low, -8.5f, 5 + wag - low, 1.5f, coat), part(-8.5f, 5 + wag - low, -11.5f, 4.4f + wag * 1.4f - low, 1.4f, white);
    part(-3.4f, 6 - low, 3.4f, 6.2f - low, 2, coat), part(3, 5 - low, 4, 5.4f - low, 1.1f, white);
    part(5.4f, 8 - 2 * low, 6, 8 - 2 * low, 1.9f, coat), part(7.2f, 7.3f - 2 * low, 9, 6.8f - 2 * low, 0.8f, white);
    part(4.6f, 9.6f - 2 * low, 4.2f, 11.4f - 2 * low, 0.7f, coat), part(6, 9.8f - 2 * low, 6, 11.4f - 2 * low, 0.7f, coat);
    part(9.2f, 6.9f - 2 * low, 9.4f, 6.9f - 2 * low, 0.6f, dark), part(6.8f, 8.4f - 2 * low, 6.8f, 8.4f - 2 * low, 0.45f, dark);
  }

  // -------------------------------------------------------------------------------------------
  // Insects

  APART void drawInsects(float, const Hill &hill) {
    const State &s = hill.s;
    const bool blossoms = s.flowers > 0.05f && s.bloom > 0.2f && s.bloom < 1.9f && look.tipCount > 8;
    const uint32_t amber = tint(0xffc428, 1), wing = tint(0xffffff, 1), black = tint(0x2a2016);
    for (int i = 0; i < (int)(s.beesOut * 13 + 0.5f); i++) {
      // Each goes round one flower for a while, then the next.
      const float t = time * 0.35f + i * 0.61f;
      const uint32_t leg = (uint32_t)t;
      auto flower = [&](uint32_t k) {
        const uint32_t r = hash(k * 31 + i * 977);
        if (blossoms && i % 3) return look.tips[r % look.tipCount];
        const float x = 6 + r % 160;
        return Spot{x, groundAt(x) + (r >> 9) % 26};
      };
      const Spot a = flower(leg), b = flower(leg + 1);
      const float go = ramp(0.6f, 1, t - leg);
      const float x = mix(a.x, b.x, go) + 3 * quick::sine(time * 5 + i * 2), y = mix(a.y, b.y, go) - 3 + 2.4f * quick::sine(time * 7.3f + i) - 14 * go * (1 - go) * 4;
      ball(x, y, 0.95f, amber), ball(x + 0.9f, y, 0.55f, black);
      if ((int)(time * 30 + i) & 1) ball(x, y - 1.2f, 0.6f, wing, 0.7f);
    }
    if (night < 0.4f && rain < 0.1f && snow < 0.05f && s.temp > 10 && fabsf(wind) < 0.8f)
      for (int i = 0; i < (int)(s.butterflies * 6.5f); i++) {
        static constexpr int WINGS[] = {0xffd23c, 0xff7a3c, 0x7cb8ff, 0xffffff, 0xd070ff, 0xff9ac0};
        const float t = time * 0.13f + i * 9;
        const float x = 86 + 82 * quick::sine(t + 0.5f * quick::sine(t * 2.3f)) + 3 * quick::sine(time * 3 + i), y = 236 - 34 * quick::sine(t * 1.7f + i) + 4 * quick::sine(time * 4.4f + i);
        const float open = 0.35f + 0.65f * fabsf(quick::sine(time * 9 + i));
        const uint32_t c = tint(WINGS[i % 6], 0.95f);
        line(x, y, x - 2.4f * open, y - 1.6f, 1.1f, c), line(x, y, x + 2.4f * open, y - 1.6f, 1.1f, c);
        line(x, y, x - 1.6f * open, y + 1.3f, 0.8f, c), line(x, y, x + 1.6f * open, y + 1.3f, 0.8f, c);
        line(x, y - 1, x, y + 1, 0.4f, black);
      }
    for (int i = 0; i < (int)(s.fireflies * 17); i++) {
      const float t = time * 0.16f + i * 5.7f;
      const float x = 86 + 84 * quick::sine(t + quick::sine(t * 0.7f + i)), y = 240 - 40 * hashed(i + 700) + 16 * quick::sine(t * 1.9f + i) + 22 * hashed(i + 720);
      const float on = most(0, quick::sine(time * (1 + hashed(i + 740)) + i * 1.7f));
      glow(x, y, 7, 0xD7E8, 0.6f * on * night), ball(x, y, 0.8f, 0xFFF0, on * night);
    }
    if (s.caterpillars > 0.1f && s.leaf > 0.4f && look.tipCount > 12)
      for (int i = 0; i < (int)(s.caterpillars * 9); i++) {  // they let themselves down on threads
        const Spot from = look.tips[(i * 17 + 5) % look.tipCount];
        const float down = 7 + 9 * (0.5f + 0.5f * quick::sine(time * 0.3f + i * 2)), x = from.x + (1.2f + 4 * fabsf(felt)) * quick::sine(time * 1.3f + i);
        line(from.x, from.y, x, from.y + down, 0.22f, wing, 0.6f);
        const float curl = quick::sine(time * 4 + i);
        line(x, from.y + down, x + curl, from.y + down + 1.5f, 1, tint(0xb4e04a, 1)), line(x + curl, from.y + down + 1.5f, x, from.y + down + 3.2f, 1, tint(0x8cc83a, 1));
      }
  }

  // -------------------------------------------------------------------------------------------
  // Leaves, petals, nuts and what else comes down

  enum Drop : uint8_t { NOTHING, A_LEAF, A_PETAL, A_NUT, CHIP, CLUMP };
  struct Piece {
    float x, y, vx, vy, turn, age;
    uint16_t color;
    uint8_t what;
  } pieces[64] = {};
  int nextPiece = 0;
  float heldBefore = 1, nutsBefore = 0, loadBefore = 0, owedLeaves = 0;
  uint32_t knocksSeen = 0;

  void drop(float x, float y, float vx, float vy, Drop what, int hex) {
    pieces[nextPiece++ % 64] = {x, y, vx, vy, random(0, TAU), 0, (uint16_t)tint(hex, 0.85f), what};
    nextPiece %= 64;
  }
  Spot anyTip() { return look.tipCount ? look.tips[random.next() % look.tipCount] : look.foot; }

  APART void moveFalling(float dt, const Hill &hill) {
    const State &s = hill.s;
    if (look.tipCount > 3) {
      const bool knock = hill.knocked != knocksSeen;
      if (s.held < heldBefore && s.leaf > 0.1f) owedLeaves = least(9, owedLeaves + (heldBefore - s.held) * 90);
      if (knock && s.leaf > 0.4f) owedLeaves += s.turn > 0.4f ? 14 : 3;
      if (s.leaf > 0.4f && s.held > 0.05f && random.chance(dt * (s.turn > 0.4f ? 1.5f : 0.03f) * (1 + 3 * fabsf(felt)))) owedLeaves += 1;
      const Color tone = leaf((int)(random() * 6), s, s.genes[RED]);
      const int hex = (int)(clamp(tone.r, 0, 1) * 255) << 16 | (int)(clamp(tone.g, 0, 1) * 255) << 8 | (int)(clamp(tone.b, 0, 1) * 255);
      if (owedLeaves >= 1 && (knock || random.chance(dt * 22))) {
        for (int k = 0; k < (knock ? 12 : 1) && owedLeaves >= 1; k++, owedLeaves -= 1) {
          const Spot p = anyTip();
          drop(p.x, p.y, felt * 25, random(2, 9), A_LEAF, hex);
        }
      }
      if (s.flowers > 0.05f && s.bloom > 1.25f && s.bloom < 2 && random.chance(dt * 14 * (s.bloom - 1.1f))) {
        const Spot p = anyTip();
        drop(p.x, p.y, felt * 25, 5, A_PETAL, s.genes[PINK] > 0.5f ? 0xffc4dc : 0xfff2f0);
      }
      const bool ripe = s.nuts > 0.03f && season > 0.5f;
      if (ripe && random.chance(dt * 0.8f * (1 + 2 * fabsf(felt))) || knock && s.nuts > 0.03f) {
        for (int k = 0; k < (knock ? 5 : 1); k++) {
          const Spot p = anyTip();
          drop(p.x, p.y, random(-4, 4), 0, A_NUT, season > 0.47f ? 0x8a4a22 : 0xa8c048);
        }
      }
      if (knock && loadBefore > 0.1f || loadBefore > 0.15f && random.chance(dt * 1.2f * (1 + 3 * fabsf(felt)))) {
        for (int k = 0; k < (knock ? 16 : 2); k++) {
          const Spot p = anyTip();
          drop(p.x + random(-3, 3), p.y, random(-3, 3), random(0, 8), CLUMP, 0xf4f8ff);
        }
      }
      knocksSeen = hill.knocked;
    }
    heldBefore = s.held, nutsBefore = s.nuts, loadBefore = s.load;
    for (Piece &p : pieces) {
      if (!p.what) continue;
      p.age += dt, p.turn += dt * (p.what == A_LEAF ? 3.2f : 6);
      const float floor = groundAt(clamp(p.x, 0, 171)) + 2 + (p.color % 11);
      const bool light = p.what == A_LEAF || p.what == A_PETAL;
      if (p.y < floor) {
        if (light) {
          p.vy += ((p.what == A_LEAF ? 21 : 15) + 9 * quick::sine(p.turn) - p.vy) * dt * 3;
          p.vx += (felt * 62 + 17 * quick::cosine(p.turn) - p.vx) * dt * 3;
        } else p.vy += 260 * dt;
        p.x += p.vx * dt, p.y += p.vy * dt;
      } else if (p.what == A_NUT && p.vy > 40) p.vy *= -0.32f, p.vx = random(-14, 14), p.y = floor - 0.1f;
      else p.vx = p.vy = 0, p.y = floor, p.age += dt * (p.what == CLUMP || p.what == CHIP ? 6 : 1);
      if (p.age > 11 || p.x < -5 || p.x > SCREEN_W + 5) p.what = NOTHING;
      const float seen = clamp(11 - p.age, 0, 1);
      if (p.what == A_LEAF) {
        const float a = p.turn * 0.8f, w = 1.7f;
        line(p.x - quick::cosine(a) * w, p.y - quick::sine(a) * w * 0.6f, p.x + quick::cosine(a) * w, p.y + quick::sine(a) * w * 0.6f, 0.95f, p.color, seen);
      } else if (p.what) ball(p.x, p.y, p.what == A_NUT ? 1.2f : p.what == CLUMP ? 1.3f : 0.7f, p.color, seen);
    }
  }

  // A limb that has broken off and drops, or all of a dead tree, which topples over.
  struct Stick {
    float ax, ay, bx, by, r;
    bool leafy;
  } sticks[FALLEN];
  int stickCount = 0;
  float limbAge = 9, limbDown = 0, limbSpeed = 0, limbTurn = 0, limbX = 0, limbY = 0, limbLow = 0, limbSide = 1;
  bool topples = false, limbDead = false;
  uint32_t fallsSeen = 0;
  float falls = 0;

  APART void moveLimb(float dt, const Hill &hill) {
    if (hill.fallCount != fallsSeen) {
      fallsSeen = hill.fallCount;
      if (hill.fallenCount > 1) {
        stickCount = hill.fallenCount, topples = hill.wholeTree, limbDead = !hill.s.alive;
        limbX = limbY = limbLow = 0;
        for (int i = 0; i < stickCount; i++) {
          const Hill::Limb &l = hill.fallen[i];
          sticks[i] = {look.foot.x + l.a.x, look.foot.y - l.a.y, look.foot.x + l.b.x, look.foot.y - l.b.y, most(0.4f, l.width * 0.5f), l.leafy};
          limbX += sticks[i].bx / stickCount, limbY += sticks[i].by / stickCount;
        }
        for (int i = 0; i < stickCount; i++) limbLow = most(limbLow, sticks[i].by - limbY);
        limbSide = topples ? hill.s.stump.side : limbX < look.foot.x ? -1 : 1;
        if (topples) limbX = look.foot.x, limbY = look.foot.y;
        limbAge = limbDown = limbSpeed = limbTurn = 0;
      }
    }
    const float lasts = topples ? 5.5f : 7;
    if (limbAge > lasts) return;
    limbAge += dt;
    float flat = 1;
    if (topples) {
      limbSpeed += (0.12f + 2.2f * quick::sine(fabsf(limbTurn))) * dt;
      limbTurn = clamp(limbTurn + limbSide * limbSpeed * dt, -1.5f, 1.5f);
    } else {
      const float room = groundAt(clamp(limbX, 0, 171)) + 4 - limbY - least(6, limbLow * 0.3f);
      if (limbDown < room) {
        limbSpeed += 230 * dt;
        limbDown = least(room, limbDown + limbSpeed * dt);
        limbTurn += dt * limbSide * 0.75f;
      } else flat = 0.55f;  // it lies down
    }
    const float c = quick::cosine(limbTurn), n = quick::sine(limbTurn), seen = clamp((lasts - limbAge) * 0.8f, 0, 1);
    const int wood = limbDead ? 0xa79c8e : 0x7a5f4c;
    const uint32_t bark = tint(wood, 0.35f), shine = tint(wood, 0.62f), green = pack(lit(leaf(2, *now, 0.5f)));
    auto place = [&](float x, float y) {
      const Spot p = {limbX + (x - limbX) * c - (y - limbY) * n, limbY + limbDown + ((x - limbX) * n + (y - limbY) * c) * flat};
      return Spot{p.x, least(p.y, groundAt(clamp(p.x, 0, 171)) + 7)};
    };
    for (int pass = 0; pass < 2; pass++)
      for (int i = 0; i < stickCount; i++) {
        const Stick &s = sticks[i];
        if (pass && s.r < 1.2f) continue;
        const Spot a = place(s.ax, s.ay), b = place(s.bx, s.by);
        if (pass) line(a.x - s.r * 0.25f, a.y - s.r * 0.35f, b.x - s.r * 0.25f, b.y - s.r * 0.35f, s.r * 0.62f, shine, seen);
        else line(a.x, a.y, b.x, b.y, s.r, bark, seen);
        if (!pass && s.leafy && i & 1) ball(b.x, b.y, 2.4f, green, seen);
      }
  }

  // -------------------------------------------------------------------------------------------
  // Rain, snow and lightning

  struct Flake {
    float x, y, turn, near;
  } flakes[150];
  float slant = 0;

  void drawFog() {
    if (fog < 0.05f) return;
    const uint32_t color = pack(haze);
    for (int i = 0; i < 6; i++) {  // banks of it, one behind the other
      const float drift = time * (2 + i * 0.7f) + 61 * i, x = drift - floorf(drift / 260) * 260 - 44;
      glow(x, 262 - 17 * i + 5 * quick::sine(time * 0.2f + i * 2), 44 + 3 * (i % 3), color, 0.8f * fog);
    }
  }

  APART void moveWeather(float dt) {
    falls = most(rain, glaze);
    slant += (felt * 0.55f - slant) * least(1, dt * 3);
    const float hard = most(falls, hail), white = snow;
    for (Flake &f : flakes) {
      f.turn += dt * 2;
      const bool snows = white > hard;
      const float fast = snows ? 34 * f.near * (1 + 0.6f * fabsf(felt)) : 330 * (0.7f + 0.5f * f.near);
      f.y += fast * dt;
      f.x += dt * (snows ? felt * 120 * f.near + 9 * quick::sine(f.turn) : slant * fast);
      if (f.y > SCREEN_H) f.y -= SCREEN_H + 14, f.x = random(0, SCREEN_W);
      if (f.x < -4) f.x += SCREEN_W + 8;
      if (f.x > SCREEN_W + 4) f.x -= SCREEN_W + 8;
    }
    // Splashes
    if (falls > 0.1f)
      for (int i = 0; i < (int)(falls * 12); i++) {
        const uint32_t r = hash((uint32_t)(time * 9) * 57 + i);
        const float x = r % SCREEN_W, y = groundAt(x) + (r >> 8) % 48;
        line(x - 1.4f, y - 0.8f, x + 1.4f, y - 0.8f, 0.35f, pack(haze), 0.6f), ball(x, y - 2, 0.4f, pack(haze), 0.6f);
      }
  }

  void drawWeather(int y0, int y1, uint16_t *out) const {
    const int most_ = 150;
    const uint32_t water = pack(mix(haze, Color{0.8f, 0.88f, 1}, 0.55f) * (0.55f + 0.45f * brightness)), ice = pack(Color{1, 1, 1} * (0.35f + 0.65f * brightness));
    const bool snows = snow > most(falls, hail);
    const int many = (int)(most_ * clamp(snows ? snow * 1.25f + 0.1f : most(falls * 1.15f, hail * 0.7f), 0, 1));
    for (int i = 0; i < many; i++) {
      const Flake &f = flakes[i];
      if (snows) {
        const int twin = (int)(snow * 1.6f);  // in a blizzard each of them counts twice
        for (int k = 0; k <= twin; k++) {
        const int x = (int)(f.x + 71 * k) % SCREEN_W, y = (int)(f.y + 143 * k) % SCREEN_H;
        if (y < y0 - 1 || y > y1) continue;
        const uint32_t t = (uint32_t)(14 + 18 * f.near);
        dot(out, y0, y1, x, y, ice, t);
        if (f.near > 0.72f) dot(out, y0, y1, x + 1, y, ice, t - 6), dot(out, y0, y1, x, y + 1, ice, t - 6);
        if (f.near > 0.9f) dot(out, y0, y1, x + 1, y + 1, ice, t - 8);
        }
      } else if (hail > 0.15f && i % 3 == 0) {
        for (int k = 0; k < 4; k++) dot(out, y0, y1, (int)f.x + (k & 1), (int)f.y + (k >> 1), ice, 30);
      } else {
        const int tall = 5 + (int)(8 * f.near);
        if (f.y < y0 - 1 || f.y - tall > y1) continue;
        for (int k = 0; k < tall; k++) dot(out, y0, y1, (int)(f.x - slant * k), (int)f.y - k, water, (uint32_t)((5 + 11 * f.near) * (1 - 0.6f * k / tall)));
      }
    }
  }

  float flash = 0, boltAge = 9;
  uint32_t boltsSeen = 0;
  Spot boltAt[18];
  APART void strikeBolt(float dt, const Hill &hill) {
    flash = most(0, flash - dt * 3.2f);
    boltAge += dt;
    if (hill.bolt.count != boltsSeen) {
      boltsSeen = hill.bolt.count;
      if (boltAge < 1.3f) return;  // it must not flicker, however fast the time goes
      boltAge = 0;
      flash = 1;
      const float x = hill.bolt.tree ? look.foot.x + hill.bolt.x : 86 + hill.bolt.x, y = hill.bolt.tree ? look.foot.y - hill.bolt.y : hill.bolt.y > 0 ? 238 - hill.bolt.y : groundAt(clamp(x, 0, 171)) + 3;
      const float from = x + random(-34, 34);
      for (int i = 0; i < 18; i++) {
        const float t = i / 17.0f;
        boltAt[i] = {mix(from, x, t) + (i && i < 17 ? random(-8, 8) : 0), y * t};
      }
    }
    if (boltAge < 0.12f || boltAge > 0.2f && boltAge < 0.3f) flash = most(flash, 0.55f);
  }

 public:
  // The bolt is brighter than everything else, so it comes last. Call it after step().
  void finish() {
    if (boltAge > 0.34f || boltAge > 0.12f && boltAge < 0.17f) return;
    for (int i = 0; i < 17; i++) {
      line(boltAt[i].x, boltAt[i].y, boltAt[i + 1].x, boltAt[i + 1].y, 2.2f, 0xAE1F, 0.5f);
      if (i == 6 || i == 10) line(boltAt[i].x, boltAt[i].y, boltAt[i].x + (i & 4 ? 20 : -22), boltAt[i].y + 26, 0.6f, 0xDEFF, 0.9f);
    }
    for (int i = 0; i < 17; i++) line(boltAt[i].x, boltAt[i].y, boltAt[i + 1].x, boltAt[i + 1].y, 0.9f, 0xFFFF, 1);
  }
};

}  // namespace tree

#undef APART
#pragma GCC pop_options
