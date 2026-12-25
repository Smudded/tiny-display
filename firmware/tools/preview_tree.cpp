// The tree for a web page, see preview_tree.sh.
#include "../src/tree_scene.h"

using namespace tree;

// There is no library here to do these.
inline void *operator new(__SIZE_TYPE__, void *at) { return at; }
extern "C" void *memset(void *to, int value, __SIZE_TYPE__ n) { return __builtin_memset(to, value, n); }
extern "C" void *memcpy(void *to, const void *from, __SIZE_TYPE__ n) { return __builtin_memcpy(to, from, n); }

// Made when the page starts, as it would otherwise be in the file, mostly as zeros.
static struct All {
  Hill hill;
  View view;
  Scene scene;
  Look look;
  uint8_t clouds[Scene::CLOUD_BYTES];
  uint16_t layer[SCREEN_W * SCREEN_H], ground[View::GROUND_ROOM], rows[SCREEN_W * SCREEN_H];
  uint8_t image[SCREEN_W * SCREEN_H * 4];  // red, green, blue, opaque
} *all;
static float unpainted = 0;  // seconds since the branches were painted
constexpr float PAINT_EVERY = 1 / 30.0f;
static float part = 0;  // of the next tick
static char text[160];

static void paint() {
  unpainted = 0;
  all->view.begin(all->hill, all->ground);
  for (int band = 0; band < View::BANDS; band++) all->view.paintBand(band, all->ground, all->layer);
  all->view.describe(all->look);
  all->scene.show(all->layer, all->look);
}

#define PAGE(name) __attribute__((export_name(#name)))
extern "C" {
PAGE(begin) void begin(uint32_t seed) {
  if (!all) {
    all = new (reinterpret_cast<void *>(__builtin_wasm_memory_grow(0, (sizeof(All) + 65535) >> 16) << 16)) All;
    all->scene.begin(all->clouds, seed);
  }
  all->hill.begin(seed);
  part = 0;
  paint();
}

// dt in seconds, and how many days of the hill pass in each.
PAGE(step) void step(float dt, float days) {
  part += dt * days * TICKS;
  while (part >= 1) part -= 1, all->hill.step();
  all->view.move(dt, all->hill, all->scene.air());
  if ((unpainted += dt) > PAINT_EVERY - 0.004f) paint();
  all->scene.step(dt, all->hill, part, days);
  all->scene.finish();
}

// Whole days at once, so that the time of day stays and the years can fly past.
PAGE(skip) void skip(int days) {
  for (int i = 0; i < days * TICKS; i++) all->hill.step();
  all->scene.skipped(all->hill);
  paint();
}

PAGE(draw) const uint8_t *draw() {
  for (int y = 0; y < SCREEN_H; y += 32) all->scene.render(y, y + 32, all->rows + y * SCREEN_W);  // as the display does it
  uint8_t *to = all->image;
  for (uint16_t c : all->rows) {
    *to++ = (c >> 11) * 255 / 31;
    *to++ = (c >> 5 & 63) * 255 / 63;
    *to++ = (c & 31) * 255 / 31;
    *to++ = 255;
  }
  return all->image;
}

PAGE(ask) void ask(int weather) { all->hill.ask(weather); }
PAGE(blow) void blow(float x) { all->hill.blow(x); }
PAGE(shake) void shake() { all->hill.shake(); }
PAGE(knock) void knock() { all->hill.knock(); }

PAGE(weatherName) const char *weatherName(int i) { return i < 0 ? WEATHER_NAMES[all->hill.weather()] : i < WEATHERS ? WEATHER_NAMES[i] : ""; }

// What the page tells about the all->hill. In the order of FACTS in preview_tree.html.
PAGE(facts) const float *facts() {
  static float f[32];
  const State &s = all->hill.s;
  const float now[] = {(float)all->hill.year(), all->hill.season(), all->hill.hour(), s.temp, (float)s.alive, (float)all->hill.age(), (float)s.generation, all->hill.height, (float)s.count,
                       s.top * 0.4f + s.deep * 0.6f, s.sap, s.sugar, s.health, s.arid, s.harsh, s.wild, (float)s.birds, (float)s.squirrels, (float)s.owl, (float)s.woodpecker,
                       (float)s.deer, s.foxStays, s.beetles, s.caterpillars, s.nestAt >= 0 ? 1 + s.nestAge : 0, s.beesOut, (float)s.dry, (float)(s.asked < WEATHERS)};
  static_assert(sizeof now <= sizeof f, "");
  memcpy(f, now, sizeof now);
  return f;
}

// The diary. The last EVENTS of them are still there.
PAGE(eventCount) uint32_t eventCount() { return all->hill.s.eventCount; }
PAGE(eventTick) uint32_t eventTick(uint32_t i) { return all->hill.s.events[i % EVENTS].tick; }
PAGE(eventWeight) int eventWeight(uint32_t i) { return EVENT_WEIGHT[all->hill.s.events[i % EVENTS].kind]; }
PAGE(eventText) const char *eventText(uint32_t i) {
  Hill::describe(all->hill.s.events[i % EVENTS], text);
  return text;
}
}
