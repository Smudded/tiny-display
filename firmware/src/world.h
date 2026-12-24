// A small world that makes its own history: land, weather, forests, towns, nations and faiths, all
// following simple rules that act on each other. Nothing that happens in it is scripted.
// Plain C++, so it also runs on a computer; see tools/world_lab.cpp.
//
// One step is one year. Everything is in one block without pointers, so saving it is copying it.
// People are counted in hundreds. Heights are in metres, temperatures in degrees Celsius.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <initializer_list>

namespace world {

constexpr int W = 86, H = 160, N = W * H;  // cells of 2 x 2 pixels
constexpr int TOWNS = 160, NATIONS = 40, FAITHS = 24, RUINS = 96, ORES = 28, VENTS = 7, EVENTS = 512, GREAT = 768;
constexpr int LINKS = 3;                   // towns that each town seeks trade with
constexpr int SKY_W = 7, SKY_H = 12;       // the grid of good and bad years
constexpr uint8_t NONE = 255;

inline float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float ramp(float a, float b, float v) {
  v = clamp((v - a) / (b - a), 0, 1);
  return v * v * (3 - 2 * v);
}

struct Random {
  uint32_t s;
  uint32_t next() {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return s;
  }
  float operator()() { return (next() >> 8) / 16777216.0f; }                 // 0 to 1
  float operator()(float a, float b) { return a + (b - a) * (*this)(); }
  int below(int n) { return (int)((*this)() * n); }
  bool chance(float p) { return (*this)() < p; }
  float bell() { return ((*this)() + (*this)() + (*this)() + (*this)() - 2) * 1.73f; }  // spread 1
};

// Peoples have a tongue, which decides how their names sound.
struct Name {
  uint32_t tongue, seed;
};
inline uint32_t hash(uint32_t h) {
  h = (h ^ h >> 16) * 0x45D9F3Bu;
  h = (h ^ h >> 16) * 0x45D9F3Bu;
  return h ^ h >> 16;
}
inline void spell(Name n, char *out) {  // up to 11 letters
  static const char *const STARTS[] = {"b", "d", "k", "t", "m", "n", "s", "v", "r", "l", "h", "z",
                                       "sh", "th", "kr", "tr", "g", "p", "y", "f", "br", "ch", "w", "st"};
  static const char *const VOWELS[] = {"a", "e", "i", "o", "u", "ae", "ia", "ou", "ei", "ua"};
  static const char *const ENDS[] = {"", "n", "r", "l", "s", "m", "th", "k", "sh", "nd", "x", "rn"};
  uint32_t r = hash(n.seed ^ n.tongue * 31) | 1;
  auto pick = [&](int slots, int all, uint32_t salt) {  // each tongue uses only a few of the sounds
    r = hash(r + 77);
    return (int)(hash(n.tongue * 7 + salt * 131 + r % slots) % all);
  };
  char *p = out;
  auto put = [&](const char *s) {
    while (*s && p < out + 11) *p++ = *s++;
  };
  const int parts = 2 + (hash(r) % 5 == 0) - (hash(r + 5) % 9 == 0);
  if (hash(r + 9) % 5) put(STARTS[pick(6, 24, 1)]);
  for (int i = 0; i < parts; i++) {
    if (i) put(STARTS[pick(6, 24, 1)]);
    put(VOWELS[pick(4, 10, 2)]);
  }
  put(ENDS[pick(4, 12, 3)]);
  *p = 0;
  if (*out >= 'a') *out -= 32;
}

enum Trait { BOLD, SEAFARING, DEVOUT, LEARNED, LOYAL, TRAITS };
enum Creed { OF_SUN, OF_SEA, OF_WAR, OF_PEACE, OF_TREES, OF_SILENCE, OF_BOOKS, CREEDS };
enum Mark { NO_MARK, FIRE, LAVA, ASH, BATTLE, SICK, SCORCHED, CRATER };
enum Age { STONE, BRONZE, IRON, SAIL, PRINT, STEAM, LIGHTNING, SKY, AGES };
constexpr float AGE_AT[AGES + 1] = {0, 2.2f, 4, 5.6f, 7.2f, 8.8f, 10.4f, 12, 99};
constexpr const char *AGE_NAMES[] = {"stone", "bronze", "iron", "sails", "printing", "steam", "lightning", "the sky"};
constexpr const char *CREED_NAMES[] = {"Sun", "Sea", "Sword", "Dove", "Trees", "Silence", "Books"};
constexpr int WONDERS = 5;
constexpr const char *WONDER_NAMES[] = {"Great Temple", "Lighthouse", "Star Tower", "Great Library", "Hanging Garden"};

// What the chronicle can tell of. The number is how much it matters.
#define WORLD_EVENTS(X)                                                                             \
  X(ARRIVAL, 5) X(FOUNDED, 1) X(REBUILT, 3) X(ABANDONED, 2) X(DROWNED, 3) X(FAMINE, 2) X(PLAGUE, 4)  \
  X(PLAGUE_END, 4) X(FIRST_MEETING, 2) X(WAR, 3) X(PEACE, 2) X(CAPTURED, 2) X(RAZED, 4) X(FALL, 5)   \
  X(REVOLT, 3) X(CIVIL_WAR, 4) X(UNION, 4) X(NEW_AGE, 4) X(DARK_AGE, 5) X(FAITH, 3) X(HOLY_WAR, 4)   \
  X(CONVERTED, 2) X(WONDER, 4) X(WONDER_LOST, 4) X(OLD_WAYS, 5) X(RULER, 3) X(ERUPTION, 4)           \
  X(BURIED, 5) X(NEW_ISLAND, 4) X(QUAKE, 3) X(METEOR, 5) X(ICE, 4) X(THAW, 4) X(LAND_BRIDGE, 4)      \
  X(DIVIDED, 4) X(GREAT_FIRE, 2) X(MINE_FOUND, 2) X(MINE_EMPTY, 3) X(DUST, 3) X(EMPIRE, 5)           \
  X(BURNING, 5) X(DEPARTURE, 5) X(SILENCE, 5) X(HEAT, 4) X(GOLDEN, 3) X(MIGRATION, 3)
enum Kind : uint8_t {
#define X(name, weight) name,
  WORLD_EVENTS(X)
#undef X
  KINDS
};
constexpr uint8_t EVENT_WEIGHT[] = {
#define X(name, weight) weight,
    WORLD_EVENTS(X)
#undef X
};
constexpr const char *EVENT_NAMES[] = {
#define X(name, weight) #name,
    WORLD_EVENTS(X)
#undef X
};

struct Event {
  uint32_t year;
  Name a, b;
  int16_t number;
  Kind kind;
  uint8_t x, y;
};

struct Town {
  Name name;
  uint32_t founded;
  float pop, stock, wealth, unrest, fed;  // fed: 1 = enough
  float peak;
  uint8_t x, y;
  uint8_t nation, faith;  // nation NONE: this place in the list is free
  uint8_t link[LINKS];
  uint8_t farms, sick, wonder;  // wonder: 0 or 1 + which
  uint8_t hungry;               // years in a row
  bool port, immune;
};
struct Nation {
  Name name;
  uint32_t founded;
  float trait[TRAITS];
  float tech, best, tired;  // best: most it ever knew; tired: of war
  float ruler[2];           // boldness and wisdom
  uint32_t rulerSeed;
  uint8_t reign, capital, hue;
  bool alive, ore, empire;
  uint8_t golden, crisis;   // years left of good times, and of doubt about who rules
  // Added up each year.
  uint16_t towns, links;
  float pop, hunger, riches;
};
struct Faith {
  Name name;
  float zeal;
  uint8_t creed;
  bool alive;
};
struct Ruin {
  Name town, nation;
  uint32_t year;
  float tech;
  uint8_t x, y, wonder;
};
struct Ore {
  uint8_t x, y;
  bool known;
  float left;
};
struct Vent {
  uint8_t x, y;
  float pressure, limit;
};

struct State {
  uint32_t seed, year;
  Random random;
  // The land.
  int16_t height[N];
  uint8_t rain[N], river[N], lake[N], forest[N], soil[N];
  uint8_t mass[N];                 // which piece of land this is; 0 = water
  uint8_t farm[N], owner[N], grip[N];  // the town that farms here; the nation, and how firmly
  uint8_t road[N], mark[N], since[N];  // mark: what happened here, and years until that has faded
  float sky[SKY_W * SKY_H];
  float windX, windY, windTurn;
  float phase[3], period[3];
  float dust, carbon, warmth, sea;
  float coal;                      // what engines burn; it takes ages to form again
  bool icy, hot, dirty;            // dirty: rivers have to be worked out again
  uint8_t masses;
  float share;                     // of the map that is land
  Vent vents[VENTS];
  Ore ores[ORES];
  // The people.
  Town towns[TOWNS];
  Nation nations[NATIONS];
  Faith faiths[FAITHS];
  Ruin ruins[RUINS];
  uint8_t nextRuin;
  int8_t liking[NATIONS][NATIONS];
  uint8_t war[NATIONS][NATIONS];   // years, 0 = peace
  uint8_t met[NATIONS][NATIONS];
  float lethal, toll;              // of the plague that is about
  uint8_t plagueYears;
  Name plagueName;
  uint32_t quiet;                  // years without anyone
  // The chronicle.
  Event events[EVENTS];
  uint32_t eventCount;
  Event great[GREAT];              // those that matter 4 or more, which go back further
  uint32_t greatCount;
};

class World {
 public:
  State s;

  // Room for working things out; nothing in it lasts from one step to the next.
  struct Scratch {
    uint32_t heap[N + 8];
    uint16_t order[N], cost[N];
    uint8_t down[N];
    struct Front {
      float distance;
      uint8_t a, b;
    } front[NATIONS][NATIONS];
  };
  Scratch *w;

  void begin(uint32_t seed, Scratch *scratch) {
    w = scratch;
    memset((void *)&s, 0, sizeof s);
    s.seed = seed;
    s.random.s = hash(seed + 1) | 1;
    for (int i = 0; i < 20; i++) s.random.next();
    memset(s.farm, NONE, N);
    memset(s.owner, NONE, N);
    for (Town &t : s.towns) t.nation = NONE;
    makeLand();
    s.windTurn = s.random(0, 6.28f);
    for (int i = 0; i < 3; i++) s.phase[i] = s.random(0, 6.28f);
    s.period[0] = s.random(5200, 11000);
    s.period[1] = s.random(1900, 3900);
    s.period[2] = s.random(420, 900);
    s.coal = s.random(0.2f, 1.4f);
    climate(true);
    blow();
    flow();
    for (int i = 0; i < N; i++) {
      s.soil[i] = land(i) ? 130 : 0;
      s.forest[i] = (uint8_t)(255 * wild(i));
    }
    for (Ore &o : s.ores) newOre(o);
    const int peoples = 2 + s.random.below(5);
    for (int i = 0; i < peoples; i++) arrive(false);
  }

  void step() {
    s.year++;
    climate(false);
    weather();
    if (s.year % 8 == 0) blow();
    if (s.dirty || s.year % 40 == 0) flow();
    grow();
    fires();
    underground();
    feed();
    trade();
    plague();
    count();
    settle();
    fronts();
    rule();
    quarrel();
    believe();
    if (s.year % 4 == 0) claim();
    if (s.random.chance(1 / 2600.0f)) arrive(true);
    if (!people()) {
      if (s.quiet++ == 0) note(SILENCE);
      if (s.quiet > 60 && s.random.chance(1 / 120.0f)) arrive(false);
    } else {
      s.quiet = 0;
    }
  }

  // What tilting and shaking the display do.
  void blowFrom(float x, float y) {
    const float n = sqrtf(x * x + y * y);
    if (n < 0.1f) return;
    s.windTurn = atan2f(y, x);
    s.windX = x / n, s.windY = y / n;
  }
  void shake() { quake(s.random.below(W), s.random.below(H), 16); }

  // For looking at it.
  static int at(int x, int y) { return y * W + x; }
  bool land(int i) const { return s.height[i] >= s.sea; }
  float temperature(int i) const {
    const float up = s.height[i] - s.sea;
    return -1 + 29.0f * (i / W) / H + s.warmth - (up > 0 ? up * 0.0075f : 0);
  }
  float wetness(int i) const {  // this year
    return clamp(s.rain[i] / 255.0f * skyAt(i) + s.river[i] / 420.0f, 0, 1);
  }
  static int ageOf(float tech) {
    int a = 0;
    while (tech >= AGE_AT[a + 1]) a++;
    return a;
  }
  bool people() const {
    for (const Town &t : s.towns)
      if (t.nation != NONE) return true;
    return false;
  }

  // The nation with the most people, or -1.
  int leader() const {
    int best = -1;
    for (int n = 0; n < NATIONS; n++)
      if (s.nations[n].alive && s.nations[n].towns && (best < 0 || s.nations[n].pop > s.nations[best].pop)) best = n;
    return best;
  }

  // One line of the chronicle. out: 160 characters.
  static void tell(const Event &e, char *out) {
    char names[2][12];
    spell(e.a, names[0]);
    spell(e.b, names[1]);
    const char *a = names[0], *b = names[1];
    auto swapped = [&](const char *format) {  // for sentences that begin with the second name
      b = names[0], a = names[1];
      return format;
    };
    const int n = e.number;
    const char *f = "";
    switch (e.kind) {
      case ARRIVAL: f = n ? "Strangers called the %s land from beyond the edge of the map" : "The %s come ashore and make a home"; break;
      case FOUNDED: f = swapped("Settlers of %s found %s"); break;
      case REBUILT: f = "%s rises on the ruins of %s"; break;
      case ABANDONED: f = n == 1 ? "%s is abandoned to hunger" : n == 2 ? "Sickness empties %s" : "The last people leave %s"; break;
      case DROWNED: f = "The sea swallows %s"; break;
      case FAMINE: f = "Famine in %s"; break;
      case PLAGUE: f = swapped("A plague, the %s fever, breaks out in %s"); break;
      case PLAGUE_END: snprintf(out, 160, "The %s fever burns out. It took %d,%d00 lives", b, n / 10, n % 10); return;
      case FIRST_MEETING: f = "The %s and the %s meet for the first time"; break;
      case WAR: f = "The %s go to war with the %s"; break;
      case PEACE: f = "The %s and the %s make peace"; break;
      case CAPTURED: f = "%s falls to the %s"; break;
      case RAZED: f = swapped("The %s burn %s to the ground"); break;
      case FALL: f = "The last town of the %s is gone. So ends their nation"; break;
      case REVOLT: f = "%s breaks away from the %s"; break;
      case CIVIL_WAR: {
        static const char *const WHY[] = {"", " over faith", " as people starve", " over who is to rule", " between two shores"};
        snprintf(out, 160, "Civil war among the %s%s. %d towns follow %s", b, WHY[n >> 8], n & 255, a);
        return;
      }
      case UNION: f = "The %s and the %s become one people"; break;
      case NEW_AGE: snprintf(out, 160, "The %s enter the age of %s", a, AGE_NAMES[n]); return;
      case DARK_AGE: snprintf(out, 160, "The %s forget the ways of %s", a, AGE_NAMES[n]); return;
      case FAITH: snprintf(out, 160, "In %s, a prophet begins the Way of the %s", a, CREED_NAMES[n]); return;
      case HOLY_WAR: f = "The %s declare a holy war on the %s"; break;
      case CONVERTED: snprintf(out, 160, "The %s take up the Way of the %s", a, CREED_NAMES[n]); return;
      case WONDER: snprintf(out, 160, "%s completes its %s", a, WONDER_NAMES[n]); return;
      case WONDER_LOST: snprintf(out, 160, "The %s of %s is lost", WONDER_NAMES[n], a); return;
      case OLD_WAYS: f = "The %s learn forgotten arts in the ruins of %s"; break;
      case RULER: f = n ? "%s the Wise leads the %s" : "%s the Conqueror leads the %s"; break;
      case ERUPTION: f = "A volcano erupts"; break;
      case BURIED: f = "A volcano buries %s"; break;
      case NEW_ISLAND: f = "A new island rises from the sea"; break;
      case METEOR: f = "A star falls from the sky"; break;
      case ICE: f = "The ice spreads and the sea draws back"; break;
      case THAW: f = "The ice melts and the sea rises"; break;
      case LAND_BRIDGE: f = "Two lands become one"; break;
      case DIVIDED: f = "The sea cuts a land in two"; break;
      case GREAT_FIRE: f = "A great fire sweeps the forests"; break;
      case MINE_FOUND: f = "Ore is found near %s"; break;
      case MINE_EMPTY: f = "The mines of %s run dry"; break;
      case DUST: f = "Dust hides the sun. A year without summer"; break;
      case EMPIRE: f = "The %s rule most of the known world"; break;
      case BURNING: f = "The %s and the %s burn each other's cities in a single day"; break;
      case DEPARTURE: f = "Ships of the %s rise into the sky and do not return"; break;
      case SILENCE: f = "No one is left. The world is quiet"; break;
      case HEAT: f = "The air grows hot with smoke"; break;
      case GOLDEN: f = "A golden age begins for the %s"; break;
      case MIGRATION: f = "Starving people from %s crowd into %s"; break;
      default: break;
    }
    if (e.kind == QUAKE) f = "An earthquake shakes %s";
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-nonliteral"
#pragma GCC diagnostic ignored "-Wformat-security"
#pragma GCC diagnostic ignored "-Wformat-extra-args"
    snprintf(out, 160, f, a, b);
#pragma GCC diagnostic pop
  }

 private:
  Random &rnd() { return s.random; }

  void note(Kind k, Name a = {0, 0}, Name b = {0, 0}, int number = 0, int x = 0, int y = 0) {
    const Event e = {s.year, a, b, (int16_t)(number > 32767 ? 32767 : number), k, (uint8_t)x, (uint8_t)y};
    s.events[s.eventCount++ % EVENTS] = e;
    if (EVENT_WEIGHT[k] >= 4) s.great[s.greatCount++ % GREAT] = e;
  }
  static bool inside(int x, int y) { return x >= 0 && y >= 0 && x < W && y < H; }
  static float apart(int ax, int ay, int bx, int by) {
    const float dx = ax - bx, dy = ay - by;
    return sqrtf(dx * dx + dy * dy);
  }
  template <typename F>
  static void around(int x, int y, float r, F f) {  // f(cell, distance)
    const int n = (int)r;
    for (int v = -n; v <= n; v++)
      for (int u = -n; u <= n; u++) {
        const float d2 = u * u + v * v;
        if (d2 <= r * r && inside(x + u, y + v)) f(at(x + u, y + v), sqrtf(d2));
      }
  }
  void leave(int i, Mark m, int years) {
    s.mark[i] = m;
    s.since[i] = (uint8_t)years;
  }

  // ---- The land ----

  static float lattice(uint32_t seed, int x, int y) { return (hash(seed + x * 7919 + y * 104729) & 0xFFFF) / 65535.0f; }
  static float noise(uint32_t seed, float x, float y) {
    const int ix = (int)floorf(x), iy = (int)floorf(y);
    const float u = ramp(0, 1, x - ix), v = ramp(0, 1, y - iy);
    const float a = lattice(seed, ix, iy), b = lattice(seed, ix + 1, iy);
    const float c = lattice(seed, ix, iy + 1), d = lattice(seed, ix + 1, iy + 1);
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
  }
  static float layers(uint32_t seed, float x, float y) {  // about -1 to 1
    float sum = 0, size = 1;
    for (int o = 0; o < 5; o++, size *= 0.5f) sum += size * (noise(seed + o * 101, x * (1 << o), y * (1 << o)) - 0.5f);
    return sum * 1.6f;
  }

  void makeLand() {
    // A few broad rises, roughened. How many and how wide decides between continents and islands.
    struct Rise {
      float x, y, rx, ry, turn;
    } rises[9];
    const int count = 2 + rnd().below(8);
    const float size = rnd()(24, 34) / sqrtf(count) * 1.35f;
    for (int i = 0; i < count; i++)
      rises[i] = {rnd()(8, W - 8), rnd()(12, H - 12), size * rnd()(0.6f, 1.3f), size * rnd()(0.8f, 1.7f), rnd()(-0.8f, 0.8f)};
    const float rough = rnd()(0.55f, 1.0f);
    const uint32_t a = rnd().next(), b = rnd().next();
    for (int y = 0; y < H; y++)
      for (int x = 0; x < W; x++) {
        float base = -1;
        for (int i = 0; i < count; i++) {
          const Rise &r = rises[i];
          const float c = cosf(r.turn), n = sinf(r.turn), dx = x - r.x, dy = y - r.y;
          const float u = (dx * c + dy * n) / r.rx, v = (dy * c - dx * n) / r.ry;
          base = fmaxf(base, 1 - sqrtf(u * u + v * v) * 1.1f);
        }
        const float bumps = layers(a, x / 22.0f, y / 22.0f) * rough;
        const float ridge = 1 - fabsf(layers(b, x / 30.0f, y / 30.0f)) * 5;  // long and thin
        float h = base * 700 + bumps * 1300 + 40;
        if (h > 0 && ridge > 0) h += ridge * ramp(0, 500, h) * 1900;
        const float edge = fminf(fminf(x, W - 1 - x) - 1.5f, fminf(y, H - 1 - y) - 1.5f) / 9 + layers(a + 9, x / 13.0f, y / 13.0f) * 1.1f;
        if (edge < 1) h = h * fmaxf(edge, 0) - 700 * (1 - fmaxf(edge, 0));
        if (x < 2 || y < 2 || x >= W - 2 || y >= H - 2) h = fminf(h, -500);
        s.height[at(x, y)] = (int16_t)clamp(h, -2500, 3600);
      }
    for (Vent &v : s.vents) newVent(v);
  }
  void newVent(Vent &v) {
    v = {(uint8_t)(6 + rnd().below(W - 12)), (uint8_t)(8 + rnd().below(H - 16)), rnd()(0, 0.8f), rnd()(0.6f, 1.6f)};
  }
  void newOre(Ore &o) {
    o.known = false;
    o.left = rnd()(250, 1500);
    for (int n = 0; n < 60; n++) {
      const int x = 2 + rnd().below(W - 4), y = 2 + rnd().below(H - 4), h = s.height[at(x, y)] - (int)s.sea;
      o.x = x, o.y = y;
      if (h > 250 && h < 2200) return;
    }
  }

  void climate(bool first) {
    const float t = s.year;
    const float cycle = 0.55f * sinf(t * 6.2832f / s.period[0] + s.phase[0]) + 0.35f * sinf(t * 6.2832f / s.period[1] + s.phase[1]) +
                        0.15f * sinf(t * 6.2832f / s.period[2] + s.phase[2]);
    const bool wasDusty = s.dust > 1;
    s.dust *= 0.72f;
    if (wasDusty && s.dust <= 1) s.dust *= 0.5f;
    s.carbon *= 0.9965f;
    s.coal = fminf(1.4f, s.coal + 1 / 11000.0f);
    const float slow = 6.5f * tanhf(cycle * 1.9f) - 1.5f + s.carbon;
    s.warmth = slow - s.dust;
    const float goal = slow * 36;
    s.sea += first ? goal - s.sea : (goal - s.sea) * 0.015f;
    if (first) {
      s.icy = slow < -4.4f;
      return;
    }
    if (!s.icy && slow < -4.8f) s.icy = true, note(ICE);
    if (s.icy && slow > -3.2f) s.icy = false, note(THAW);
    if (!s.hot && s.carbon > 2.5f) s.hot = true, note(HEAT);
    if (s.hot && s.carbon < 1) s.hot = false;
  }

  // Good and bad years come in patches that wander and last.
  float skyAt(int i) const {
    const float x = (i % W) * (SKY_W - 1.001f) / W, y = (i / W) * (SKY_H - 1.001f) / H;
    const int ix = (int)x, iy = (int)y;
    const float u = x - ix, v = y - iy;
    const float *p = s.sky + iy * SKY_W + ix;
    return 1 + (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[SKY_W] * (1 - u) + p[SKY_W + 1] * u) * v;
  }
  void weather() {
    for (float &v : s.sky) v = clamp(v * 0.86f + rnd().bell() * 0.13f, -0.75f, 0.6f);
  }

  // Wind carries water from the sea, and drops it where the land rises.
  void blow() {
    s.windTurn += rnd().bell() * 0.12f;
    s.windX = cosf(s.windTurn), s.windY = sinf(s.windTurn);
    const float wx = fabsf(s.windX), wy = fabsf(s.windY), part = wx / (wx + wy);
    const int dx = s.windX > 0 ? 1 : -1, dy = s.windY > 0 ? 1 : -1;
    float above[W];  // the water in the air over the row before
    for (float &v : above) v = 0.8f;
    for (int n = 0, y = dy > 0 ? 0 : H - 1; n < H; n++, y += dy) {
      float before = 0.8f;
      for (int m = 0, x = dx > 0 ? 0 : W - 1; m < W; m++, x += dx) {
        const int i = at(x, y);
        float air = before * part + above[x] * (1 - part);
        const int from = at(m ? x - dx : x, y), over = at(x, n ? y - dy : y);
        const float rise = s.height[i] - fmaxf(s.sea, s.height[from] * part + s.height[over] * (1 - part));
        float fell;
        if (!land(i)) {
          fell = air * 0.05f;
          air += (1 - air) * 0.16f * clamp(0.75f + s.warmth * 0.05f, 0.35f, 1.1f);
        } else {
          fell = air * clamp(0.05f + (rise > 0 ? rise * 0.0009f : 0), 0, 0.5f);
          air -= fell;
          air += fell * (0.35f + s.forest[i] * 0.0018f);  // trees breathe some of it out again
        }
        const float now = clamp(fell * 14, 0, 1) * 255;
        s.rain[i] = (uint8_t)(s.year ? s.rain[i] * 0.7f + now * 0.3f : now);
        before = above[x] = air;
      }
    }
  }

  // A heap of (value << 16 | cell), smallest first.
  int heapSize;
  void push(uint32_t v) {
    int i = heapSize++;
    while (i && w->heap[(i - 1) / 2] > v) w->heap[i] = w->heap[(i - 1) / 2], i = (i - 1) / 2;
    w->heap[i] = v;
  }
  uint32_t pop() {
    const uint32_t top = w->heap[0], v = w->heap[--heapSize];
    int i = 0;
    for (;;) {
      int c = 2 * i + 1;
      if (c >= heapSize) break;
      if (c + 1 < heapSize && w->heap[c + 1] < w->heap[c]) c++;
      if (w->heap[c] >= v) break;
      w->heap[i] = w->heap[c];
      i = c;
    }
    w->heap[i] = v;
    return top;
  }
  static int beside(int i, int k) {  // the neighbour k of a cell, or -1
    static constexpr int8_t DX[8] = {0, -1, 1, 0, -1, 1, -1, 1}, DY[8] = {-1, 0, 0, 1, -1, -1, 1, 1};
    const int x = i % W + DX[k], y = i / W + DY[k];
    return inside(x, y) ? at(x, y) : -1;
  }
  static int back(int k) { return k < 4 ? 3 - k : 11 - k; }  // the opposite of neighbour k

  // Rivers and lakes: going up from the sea, every cell learns which way its water leaves.
  void flow() {
    s.dirty = false;
    heapSize = 0;
    int count = 0;
    uint16_t *level = w->cost;
    memset(w->down, 99, N);
    for (int i = 0; i < N; i++)
      if (!land(i)) {
        w->down[i] = 8;
        s.river[i] = s.lake[i] = 0;
        bool coast = false;
        for (int k = 0; k < 4; k++) {
          const int j = beside(i, k);
          coast |= j >= 0 && land(j);
        }
        level[i] = (uint16_t)(s.sea + 8000);
        if (coast) push((uint32_t)level[i] << 16 | i);
      }
    while (heapSize) {
      const int i = pop() & 0xFFFF;
      if (land(i)) w->order[count++] = i;
      for (int k = 0; k < 8; k++) {
        const int j = beside(i, k);
        if (j < 0 || w->down[j] != 99) continue;
        w->down[j] = back(k);
        const int h = s.height[j] + 8000;
        level[j] = (uint16_t)(h > level[i] ? h : level[i] + 1);
        s.lake[j] = level[j] > h + 45;
        push((uint32_t)level[j] << 16 | j);
      }
    }
    // Down again with the water, in the reverse order.
    uint32_t *water = w->heap;
    for (int i = 0; i < N; i++) water[i] = s.rain[i];
    for (int n = count - 1; n >= 0; n--) {
      const int i = w->order[n], j = beside(i, w->down[i]);
      if (j >= 0) water[j] += water[i];
      const float v = sqrtf(water[i]) - 48;
      s.river[i] = (uint8_t)clamp(v * 1.4f, 0, 255);
      // Moving water wears the land down.
      if (s.height[i] > s.sea + 30 && rnd().chance(water[i] * 0.000025f)) s.height[i]--;
    }
    s.share = count / (float)N;
    // Which cells are one piece of land.
    const int before = s.masses;
    memset(s.mass, 0, N);
    int masses = 0, big = 0;
    uint16_t *queue = w->order;
    for (int i = 0; i < N; i++) {
      if (s.mass[i] || !land(i)) continue;
      if (masses < 254) masses++;
      int head = 0, tail = 0;
      queue[tail++] = i;
      s.mass[i] = masses;
      while (head < tail) {
        const int c = queue[head++];
        for (int k = 0; k < 8; k++) {
          const int j = beside(c, k);
          if (j >= 0 && !s.mass[j] && land(j)) s.mass[j] = masses, queue[tail++] = j;
        }
      }
      big += tail > 250;
    }
    if (before && big < before) note(LAND_BRIDGE);
    if (before && big > before) note(DIVIDED);
    s.masses = big;
    for (Town &t : s.towns)
      if (t.nation != NONE) t.port = byTheSea(t.x, t.y);
  }
  bool byTheSea(int x, int y) const {
    for (int k = 0; k < 8; k++) {
      const int j = beside(at(x, y), k);
      if (j >= 0 && !land(j)) return true;
    }
    return false;
  }

  // How much forest a place would have if left alone, 0 to 1.
  float wild(int i) const {
    if (!land(i) || s.lake[i]) return 0;
    const float t = temperature(i);
    return ramp(0.14f, 0.4f, s.rain[i] / 255.0f + s.river[i] / 900.0f) * ramp(-1, 5, t) * (1 - 0.35f * ramp(26, 33, t));
  }

  // Forests and soil change slowly, so each year only sees to every fourth row.
  void grow() {
    for (int i = 0; i < N; i++)  // but this would show as stripes
      if (s.since[i] && !--s.since[i]) s.mark[i] = NO_MARK;
    for (int y = s.year % 4; y < H; y += 4)
      for (int i = y * W; i < (y + 1) * W; i++) {
        if (s.road[i]) s.road[i] = s.road[i] > 2 ? s.road[i] - 2 : 0;
        if (!land(i)) {
          s.forest[i] = 0;
          s.farm[i] = NONE;
          s.road[i] = 0;
          if (s.soil[i] < 120) s.soil[i]++;
          continue;
        }
        const float goal = s.farm[i] != NONE ? 0 : 255 * wild(i);
        const float f = s.forest[i];
        s.forest[i] = (uint8_t)clamp(f + (goal > f ? (goal - f) * 0.045f + rnd()() * 1.5f : (goal - f) * 0.08f - rnd()()), 0, 255);
        // Fields tire. Rivers, and rest under trees, bring them back.
        const float best = 95 + 60 * ramp(0, 60, s.river[i]) + 40 * s.forest[i] / 255.0f;
        float d = (best - s.soil[i]) * 0.005f;
        if (s.farm[i] != NONE) d -= s.river[i] > 10 ? 0.12f : 0.42f;
        s.soil[i] = (uint8_t)clamp(floorf(s.soil[i] + d + rnd()()), 8, 255);
      }
  }

  void fires() {
    for (int n = 0; n < 3; n++) {
      const int i = rnd().below(N);
      if (s.forest[i] < 110 || !land(i)) continue;
      const float dry = 0.62f - wetness(i);
      if (dry < 0 || !rnd().chance(dry * 2.2f)) continue;
      if (burn(i, 0.17f + dry * 0.35f, 900) > 260) note(GREAT_FIRE, {}, {}, 0, i % W, i / W);
    }
  }
  int burn(int from, float spread, int most) {
    uint16_t *queue = w->order;
    int head = 0, tail = 0;
    queue[tail++] = from;
    leave(from, FIRE, 6);
    while (head < tail && tail < most) {
      const int c = queue[head++];
      s.forest[c] = 6;
      s.soil[c] = (uint8_t)fminf(255, s.soil[c] + 12);
      for (int k = 0; k < 8 && tail < most; k++) {
        const int j = beside(c, k);
        if (j < 0 || s.forest[j] < 60 || s.mark[j] == FIRE || s.river[j] > 90) continue;
        if (rnd().chance(spread * s.forest[j] / 200.0f)) leave(j, FIRE, 6), queue[tail++] = j;
      }
    }
    while (head < tail) s.forest[queue[head++]] = 6;
    return tail;
  }

  void underground() {
    for (Vent &v : s.vents) {
      v.pressure += rnd()() * 0.00055f;
      if (v.pressure > v.limit) erupt(v);
    }
    if (rnd().chance(1 / 420.0f)) quake(rnd().below(W), rnd().below(H), rnd()(7, 18));
    if (rnd().chance(1 / 9000.0f)) meteor(rnd().below(W), rnd().below(H));
    // The land rises here and sinks there, a little at a time. When much of the map is land, more of it sinks.
    if (s.year % 25 == 0) {
      const int x = rnd().below(W), y = rnd().below(H);
      const float r = rnd()(5, 14), up = rnd()(-9, 9) + clamp((0.35f - s.share) * 70, -9, 9);
      around(x, y, r, [&](int i, float d) {
        const int edge = fminf(fminf(i % W, W - 1 - i % W), fminf(i / W, H - 1 - i / W));
        if (edge > 3) s.height[i] = (int16_t)clamp(s.height[i] + up * (1 - d / r) * 3, -2500, 3600);
      });
    }
  }
  void erupt(Vent &v) {
    const float size = v.limit;
    const bool wet = !land(at(v.x, v.y));
    const float r = 3 + size * 5;
    around(v.x, v.y, r, [&](int i, float d) {
      const float near = 1 - d / r;
      const int edge = fminf(fminf(i % W, W - 1 - i % W), fminf(i / W, H - 1 - i / W));
      if (edge > 2) s.height[i] = (int16_t)clamp(s.height[i] + near * near * size * 420, -2500, 3000);
      if (!land(i)) return;
      if (near > 0.62f + 0.2f * rnd()()) {
        leave(i, LAVA, 30);
        s.forest[i] = 0, s.soil[i] = 20;
        s.road[i] = 0;
      } else {
        leave(i, ASH, 24);
        s.forest[i] /= 3;
        s.soil[i] = (uint8_t)fminf(255, s.soil[i] + 110);  // good for whoever comes later
      }
    });
    s.dirty = true;
    s.dust += size * size * 1.9f;
    note(wet && land(at(v.x, v.y)) ? NEW_ISLAND : ERUPTION, {}, {}, 0, v.x, v.y);
    if (s.dust > 3) note(DUST);
    for (int t = 0; t < TOWNS; t++) {
      Town &o = s.towns[t];
      if (o.nation == NONE) continue;
      const float d = apart(o.x, o.y, v.x, v.y);
      if (d < r * 0.45f) note(BURIED, o.name, {}, 0, o.x, o.y), o.pop *= 0.25f, end(t, 0);
      else if (d < r) o.pop *= 0.65f, o.unrest += 0.3f, omen(t, 0.25f);
    }
    if (rnd().chance(0.4f)) newVent(v);
    else v.pressure = 0, v.limit = rnd()(0.5f, 1.7f);
  }
  void quake(int x, int y, float r) {
    bool told = false;
    for (int t = 0; t < TOWNS; t++) {
      Town &o = s.towns[t];
      const float d = o.nation == NONE ? 99 : apart(o.x, o.y, x, y);
      if (d > r) continue;
      if (!told) note(QUAKE, o.name, {}, 0, x, y), told = true;
      o.pop *= 0.72f + 0.25f * d / r;
      o.wealth *= 0.6f;
      o.unrest += 0.15f;
      if (o.wonder && rnd().chance(0.35f)) note(WONDER_LOST, o.name, {}, o.wonder - 1, o.x, o.y), o.wonder = 0;
      omen(t, 0.08f);
    }
    const float up = rnd()(-14, 22);
    around(x, y, r, [&](int i, float d) { s.height[i] = (int16_t)(s.height[i] + up * (1 - d / r)); });
    s.dirty = true;
  }
  void meteor(int x, int y) {
    const float r = rnd()(3, 9);
    note(METEOR, {}, {}, 0, x, y);
    around(x, y, r, [&](int i, float d) {
      s.height[i] = (int16_t)clamp(s.height[i] + (d < r * 0.65f ? -r * 45 : r * 30), -2500, 3600);
      s.forest[i] = 0;
      if (land(i)) leave(i, CRATER, 240);
    });
    for (int t = 0; t < TOWNS; t++) {
      Town &o = s.towns[t];
      if (o.nation == NONE) continue;
      const float d = apart(o.x, o.y, x, y);
      if (d < r) o.pop *= 0.05f, end(t, 0);
      else if (d < r * 3) o.pop *= 0.7f, omen(t, 0.4f);
    }
    // What fell is worth digging for.
    Ore &o = s.ores[rnd().below(ORES)];
    o = {(uint8_t)x, (uint8_t)y, false, rnd()(1500, 4000)};
    s.dust += r * 0.55f;
    if (s.dust > 3) note(DUST);
    s.dirty = true;
  }

  // ---- Towns ----

  // What one field gives in a year, in hundreds of people fed.
  float yield(int i, float tech) const {
    if (!land(i) || s.lake[i]) return 0;
    const float t = temperature(i);
    const float good = ramp(0.08f, 0.36f, wetness(i)) * ramp(1, 11, t) * (1 - 0.6f * ramp(27, 35, t));
    const float high = 1 - ramp(700, 1700, s.height[i] - s.sea);
    return s.soil[i] / 160.0f * good * high * (0.9f + 0.12f * tech + 0.35f * ramp(8.6f, 12, tech));
  }
  float promise(int x, int y, float tech) const {  // how good a place looks for a town
    float sum = 0;
    for (int v = -2; v <= 2; v++)
      for (int u = -2; u <= 2; u++)
        if (inside(x + u, y + v) && s.farm[at(x + u, y + v)] == NONE) sum += yield(at(x + u, y + v), tech);
    return sum + (byTheSea(x, y) ? 2.5f : 0) + (s.river[at(x, y)] > 20 ? 2.5f : 0);
  }

  int townNear(int x, int y, float r) const {
    int best = -1;
    for (int t = 0; t < TOWNS; t++) {
      const Town &o = s.towns[t];
      if (o.nation == NONE) continue;
      const float d = apart(o.x, o.y, x, y);
      if (d < r) r = d, best = t;
    }
    return best;
  }
  int found(int x, int y, int nation, int faith, float pop, Name from) {
    int t = 0;
    while (t < TOWNS && s.towns[t].nation != NONE) t++;
    if (t == TOWNS) return -1;
    Nation &n = s.nations[nation];
    Town &o = s.towns[t];
    o = {};
    o.name = {n.name.tongue, rnd().next()};
    o.founded = s.year;
    o.pop = o.peak = pop;
    o.stock = pop;
    o.fed = 1;
    o.x = x, o.y = y;
    o.nation = nation, o.faith = faith;
    for (uint8_t &l : o.link) l = NONE;
    o.port = byTheSea(x, y);
    s.forest[at(x, y)] = 0;
    bool again = false;
    for (Ruin &r : s.ruins)
      if (r.year && apart(r.x, r.y, x, y) < 2.5f) {
        if (!again) note(REBUILT, o.name, r.town, 0, x, y);
        again = true;
        if (r.tech > n.tech + 1.2f) {
          note(OLD_WAYS, n.name, r.town, 0, x, y);
          n.tech += (r.tech - n.tech) * 0.5f;
        }
        if (r.wonder) o.wonder = r.wonder;
        r.year = 0;
      }
    if (!again && from.tongue) note(FOUNDED, o.name, from, 0, x, y);
    return t;
  }

  // why: 0 = already told, 1 = hunger, 2 = sickness, 3 = other, 4 = the sea, 5 = fire
  void end(int t, int why) {
    Town &o = s.towns[t];
    if (o.nation == NONE) return;
    const int n = o.nation;
    if (why == 4 && o.peak > 8) note(DROWNED, o.name, {}, 0, o.x, o.y);
    else if (why > 0 && why < 4 && (o.peak > 8 || o.wonder)) note(ABANDONED, o.name, {}, why, o.x, o.y);
    if (o.peak > 8 && why != 4) {
      s.ruins[s.nextRuin] = {o.name, s.nations[n].name, s.year, s.nations[n].tech, o.x, o.y, o.wonder};
      s.nextRuin = (s.nextRuin + 1) % RUINS;
    }
    const Town gone = o;
    o.nation = NONE;
    for (Town &p : s.towns)
      for (uint8_t &l : p.link)
        if (l == t) l = NONE;
    for (int i = 0; i < N; i++)
      if (s.farm[i] == t) s.farm[i] = NONE;
    // Those who are left look for another home.
    const int to = gone.pop > 0.2f ? townNear(gone.x, gone.y, 45) : -1;
    if (to >= 0) {
      Town &p = s.towns[to];
      if (gone.pop > 4 && gone.pop > p.pop * 0.15f) note(MIGRATION, gone.name, p.name, 0, p.x, p.y);
      p.unrest += fminf(0.4f, gone.pop / (p.pop + 1)) * (p.nation == n ? 0.5f : 1);
      p.pop += gone.pop * 0.7f;
      if (p.nation != n) like(p.nation, n, -12);
    }
    if (s.nations[n].alive && s.nations[n].capital == t) moveCapital(n);
  }
  void moveCapital(int n) {
    int best = -1;
    for (int t = 0; t < TOWNS; t++)
      if (s.towns[t].nation == n && (best < 0 || s.towns[t].pop > s.towns[best].pop)) best = t;
    if (best < 0) return fall(n);
    s.nations[n].capital = best;
    for (Town &t : s.towns)
      if (t.nation == n) t.unrest += 0.18f;
  }
  void fall(int n) {
    if (!s.nations[n].alive) return;
    s.nations[n].alive = false;
    if (s.year - s.nations[n].founded > 60) note(FALL, s.nations[n].name);
    for (int m = 0; m < NATIONS; m++) s.war[n][m] = s.war[m][n] = s.met[n][m] = s.met[m][n] = 0, s.liking[n][m] = s.liking[m][n] = 0;
  }

  void feed() {
    float food[TOWNS] = {};
    for (Town &t : s.towns) t.farms = 0;
    for (int i = 0; i < N; i++) {
      const int f = s.farm[i];
      if (f == NONE) continue;
      Town &t = s.towns[f];
      if (t.nation == NONE || !land(i)) {
        s.farm[i] = NONE;
        continue;
      }
      // Fields that nobody is left to work go back to the wild.
      if (t.farms > 5 + t.pop * 1.6f && rnd().chance(0.3f)) {
        s.farm[i] = NONE;
        continue;
      }
      if (t.farms < 254) t.farms++;
      const float got = yield(i, s.nations[t.nation].tech);
      food[f] += got;
      if (got < 0.2f && rnd().chance(0.03f)) s.farm[i] = NONE;  // not worth the work any more
    }
    for (int id = 0; id < TOWNS; id++) {
      Town &t = s.towns[id];
      if (t.nation == NONE) continue;
      if (!land(at(t.x, t.y))) {
        end(id, 4);
        continue;
      }
      const Nation &n = s.nations[t.nation];
      if (t.port) food[id] += 1.6f + n.trait[SEAFARING] * (1.4f + 0.5f * n.tech);
      food[id] += 0.5f;  // from hunting
      if (t.wonder == 5) food[id] *= 1.12f;
      // Friends send what they can spare.
      for (uint8_t l : t.link) {
        if (l == NONE) continue;
        Town &o = s.towns[l];
        const float give = clamp(fminf(t.pop * 0.25f, o.stock * 0.3f - o.pop * 0.15f), 0, 9);
        if (food[id] < t.pop && give > 0) food[id] += give, o.stock -= give, o.wealth += give * 0.05f;
      }
      // Everyone sends something to the capital.
      if (n.capital != id && n.towns > 2) {
        const float tax = food[id] * (0.05f + 0.06f * n.trait[LOYAL]);
        food[id] -= tax;
        s.towns[n.capital].stock += tax * 0.8f, s.towns[n.capital].wealth += tax * 0.02f;
      }
      const float ratio = (food[id] + t.stock * 0.5f) / (t.pop + 0.01f);
      t.fed += (clamp(ratio, 0, 1.4f) - t.fed) * 0.5f;
      if (food[id] >= t.pop) t.stock = fminf(t.stock + (food[id] - t.pop) * 0.6f, t.pop * 1.6f);
      else t.stock = fmaxf(0, t.stock - (t.pop - food[id]));
      if (ratio >= 1) {
        t.pop += t.pop * 0.018f * clamp((ratio - 1) * 2.5f, 0, 1);
        t.hungry = 0;
      } else {
        t.pop *= 1 - fminf(0.3f, (1 - ratio) * 0.42f);
        t.unrest += (1 - ratio) * 0.16f;
        if (ratio < 0.8f && t.hungry < 200 && ++t.hungry == 3 && t.pop > 10) note(FAMINE, t.name, {}, 0, t.x, t.y), omen(id, 0.05f);
      }
      if (t.pop > t.peak) t.peak = t.pop;
      t.wealth *= 0.975f;
      if (t.pop < 0.6f) {
        end(id, t.hungry ? 1 : t.sick ? 2 : 3);
        continue;
      }
      widen(id);
    }
  }
  void widen(int id) {  // look for another field
    Town &t = s.towns[id];
    if (t.farms > t.pop * 1.35f + 4 || t.farms > 240) return;
    const float r = fminf(2.2f + sqrtf(t.farms) * 0.72f, 9);
    const float tech = s.nations[t.nation].tech;
    const bool gentle = t.faith != NONE && s.faiths[t.faith].creed == OF_TREES;
    for (int go = 0; go < 1 + (int)(t.pop / 14); go++) {
      int best = -1;
      float most = 0.24f;
      for (int k = 0; k < 7; k++) {
        const int x = t.x + (int)roundf(rnd()(-r, r)), y = t.y + (int)roundf(rnd()(-r, r));
        if (!inside(x, y) || apart(x, y, t.x, t.y) > r) continue;
        const int i = at(x, y);
        if (s.farm[i] != NONE || i == at(t.x, t.y) || (gentle && s.forest[i] > 120)) continue;
        const float v = yield(i, tech) - 0.02f * apart(x, y, t.x, t.y);
        if (v > most) most = v, best = i;
      }
      if (best >= 0) s.farm[best] = id, s.forest[best] = 0;
    }
  }

  // How far apart two towns are for those who travel, or a large number if they cannot.
  float reach(const Town &a, const Town &b, float seaRange) const {
    const float d = apart(a.x, a.y, b.x, b.y);
    float best = 999;
    if (s.mass[at(a.x, a.y)] == s.mass[at(b.x, b.y)]) best = d;
    if (a.port && b.port && d < seaRange) best = fminf(best, d * 0.8f);
    return best;
  }
  int creedOf(const Nation &n) const {
    const uint8_t f = s.towns[n.capital].faith;
    return f == NONE ? -1 : s.faiths[f].creed;
  }
  float sails(const Nation &n) const { return (creedOf(n) == OF_SEA ? 24 : 6) + n.trait[SEAFARING] * 22 + n.tech * (3 + 4 * n.trait[SEAFARING]); }
  float walks(const Nation &n) const { return 12 + n.tech * 2.2f; }
  float hold(const Nation &n) const { return 6 + n.tech * 3.6f + 8 * n.trait[LOYAL]; }  // how far the capital's word carries
  bool silent(const Town &t) const { return t.faith != NONE && s.faiths[t.faith].creed == OF_SILENCE; }

  void trade() {
    for (int id = 0; id < TOWNS; id++) {
      Town &t = s.towns[id];
      if (t.nation == NONE) continue;
      const Nation &n = s.nations[t.nation];
      for (uint8_t &l : t.link) {
        if (l == NONE) continue;
        Town &o = s.towns[l];
        if (o.nation == NONE || s.war[t.nation][o.nation] || silent(t) || reach(t, o, sails(n) * 1.2f) > 200) {
          l = NONE;
          continue;
        }
        const float gain = 0.012f * sqrtf(t.pop * o.pop) / (4 + apart(t.x, t.y, o.x, o.y) * 0.3f);
        t.wealth += gain, o.wealth += gain;
        if (t.nation != o.nation) like(t.nation, o.nation, rnd().chance(0.16f));
        // Knowledge travels with goods.
        const float ahead = s.nations[o.nation].tech - n.tech;
        if (ahead > 0.3f) s.nations[t.nation].tech += 0.0009f * ahead;
      }
      if (silent(t)) continue;
      const int c = rnd().below(TOWNS);
      Town &o = s.towns[c];
      if (c == id || o.nation == NONE || silent(o) || s.war[t.nation][o.nation]) continue;
      const float d = reach(t, o, sails(n));
      if (d > (s.mass[at(t.x, t.y)] == s.mass[at(o.x, o.y)] ? walks(n) * 1.5f : 200)) continue;
      auto worth = [&](const Town &p) { return sqrtf(p.pop) / (5 + apart(t.x, t.y, p.x, p.y)); };
      int worst = 0;
      for (int k = 0; k < LINKS; k++) {
        if (t.link[k] == c) worst = -1;
        if (worst < 0) break;
        if (t.link[k] == NONE || (t.link[worst] != NONE && worth(s.towns[t.link[k]]) < worth(s.towns[t.link[worst]]))) worst = k;
      }
      if (worst >= 0 && (t.link[worst] == NONE || worth(s.towns[t.link[worst]]) < worth(o))) t.link[worst] = c;
    }
    // One road is built or repaired each year.
    for (int k = 0; k < 12; k++) {
      const int a = rnd().below(TOWNS);
      const Town &t = s.towns[a];
      if (t.nation == NONE || t.pop < 6) continue;
      const int b = t.link[rnd().below(LINKS)];
      if (b == NONE || s.mass[at(t.x, t.y)] != s.mass[at(s.towns[b].x, s.towns[b].y)]) continue;
      pave(t, s.towns[b]);
      break;
    }
  }
  void pave(const Town &a, const Town &b) {
    const int from = at(a.x, a.y), to = at(b.x, b.y);
    memset(w->cost, 255, sizeof w->cost);
    heapSize = 0;
    w->cost[from] = 0;
    w->down[from] = 8;
    push(from);
    while (heapSize) {
      const uint32_t v = pop();
      const int i = v & 0xFFFF;
      if (i == to) break;
      const int c = w->cost[i];
      if (c > 1500 || heapSize > N - 8) return;
      if ((int)(v >> 16) > c) continue;
      for (int k = 0; k < 8; k++) {
        const int j = beside(i, k);
        if (j < 0 || !land(j) || s.lake[j]) continue;
        const int climb = s.height[j] > s.height[i] ? s.height[j] - s.height[i] : s.height[i] - s.height[j];
        const int cost = c + (s.road[j] ? 3 : 7 + climb / 12 + (s.river[j] > 60 ? 8 : 0) + s.forest[j] / 64) * (k < 4 ? 2 : 3);
        if (cost < w->cost[j]) w->cost[j] = cost, w->down[j] = back(k), push((uint32_t)cost << 16 | j);
      }
    }
    if (w->cost[to] == 0xFFFF) return;
    for (int i = to, n = 0; i != from && n < 400; n++) {
      s.road[i] = 255;
      i = beside(i, w->down[i]);
      if (i < 0) return;
    }
  }

  void plague() {
    int sick = 0;
    for (int id = 0; id < TOWNS; id++) {
      Town &t = s.towns[id];
      if (t.nation == NONE || !t.sick) continue;
      sick++;
      const float loss = t.pop * s.lethal * rnd()(0.5f, 1.3f);
      t.pop -= loss, s.toll += loss;
      t.unrest += 0.05f;
      t.sick--;
      if (!t.sick) t.immune = true;
      for (uint8_t l : t.link)
        if (l != NONE && !s.towns[l].immune && !s.towns[l].sick && rnd().chance(0.5f)) s.towns[l].sick = 2 + rnd().below(3);
      for (int k = 0; k < 2; k++) {
        Town &o = s.towns[rnd().below(TOWNS)];
        if (o.nation != NONE && !o.immune && !o.sick && apart(o.x, o.y, t.x, t.y) < 9) o.sick = 2 + rnd().below(3);
      }
      if (rnd().chance(0.04f)) omen(id, 0.5f);
    }
    if (s.plagueYears) {
      s.plagueYears++;
      if (!sick || s.plagueYears > 60) {
        note(PLAGUE_END, {}, s.plagueName, (int)(s.toll + 0.5f));
        s.plagueYears = 0;
        for (Town &t : s.towns) t.sick = 0, t.immune = false;
      }
      return;
    }
    // Crowded places are where they begin.
    const int id = rnd().below(TOWNS);
    Town &t = s.towns[id];
    if (t.nation == NONE) return;
    const float cure = clamp(1 - (s.nations[t.nation].tech - 7) * 0.2f, 0.12f, 1);
    if (!rnd().chance(t.pop * t.pop * 0.0000075f * TOWNS / 160 * cure + 0.00002f * t.pop)) return;
    s.plagueName = {rnd().next() | 1, rnd().next()};
    s.lethal = (0.04f + (rnd().chance(0.22f) ? 0.26f : 0.09f) * rnd()()) * (0.4f + 0.6f * cure);
    s.toll = 0;
    s.plagueYears = 1;
    t.sick = 4;
    note(PLAGUE, t.name, s.plagueName, 0, t.x, t.y);
  }

  void settle() {
    for (int id = 0; id < TOWNS; id++) {
      Town &t = s.towns[id];
      if (t.nation == NONE || t.pop < 9 || t.sick) continue;
      const Nation &n = s.nations[t.nation];
      const float crowded = t.fed < 1.12f ? 1.6f : 0.6f;
      if (!rnd().chance((0.0012f + 0.0045f * n.trait[BOLD]) * crowded)) continue;
      const bool sail = t.port && rnd().chance(0.25f + 0.6f * n.trait[SEAFARING]);
      const float far = sail ? sails(n) : walks(n);
      int best = -1;
      float most = 9.5f;
      for (int k = 0; k < 26; k++) {
        const int x = t.x + (int)rnd()(-far, far), y = t.y + (int)rnd()(-far, far);
        if (!inside(x, y)) continue;
        const int i = at(x, y);
        const float d = apart(x, y, t.x, t.y);
        if (!land(i) || s.lake[i] || d > far || d < 4) continue;
        if (s.mass[i] != s.mass[at(t.x, t.y)] && !(sail && byTheSea(x, y))) continue;
        if (s.owner[i] != NONE && s.owner[i] != t.nation && s.grip[i] > 60) continue;
        const float v = promise(x, y, n.tech) - d * 0.12f;
        if (v > most && townNear(x, y, 4.3f) < 0) most = v, best = i;
      }
      if (best < 0) continue;
      const float go = fminf(t.pop * 0.22f, 7);
      const int made = found(best % W, best / W, t.nation, t.faith, go, t.name);
      if (made < 0) continue;
      t.pop -= go, s.towns[made].link[0] = id;
      // Those who go too far answer to no one.
      const Town &home = s.towns[n.capital];
      if (apart(best % W, best / W, home.x, home.y) < hold(n) * 1.15f || rnd().chance(0.35f)) continue;
      const int free = newNation({rnd().chance(0.5f) ? n.name.tongue : rnd().next() | 1, rnd().next()}, &n);
      if (free < 0) continue;
      s.towns[made].nation = free, s.nations[free].capital = made;
      s.met[free][t.nation] = s.met[t.nation][free] = 1;
      like(free, t.nation, 30);
    }
  }

  // ---- Nations ----

  void like(int a, int b, float by) {
    if (a == b) return;
    s.liking[a][b] = s.liking[b][a] = (int8_t)clamp(s.liking[a][b] + by, -100, 100);
  }
  int newNation(Name name, const Nation *parent) {
    int n = 0;
    while (n < NATIONS && s.nations[n].alive) n++;
    if (n == NATIONS) return -1;
    Nation &o = s.nations[n];
    o = {};
    o.alive = true;
    o.name = name;
    o.founded = s.year;
    for (int k = 0; k < TRAITS; k++)
      o.trait[k] = clamp(parent ? parent->trait[k] + rnd().bell() * 0.2f : 0.5f + rnd().bell() * 0.27f, 0.02f, 0.98f);
    o.tech = parent ? parent->tech : rnd()(0, 0.8f);
    o.best = parent ? o.tech - 1.2f : o.tech;  // a small new nation forgets some, which is no dark age
    // The colour that is least like any other.
    int best = -1;
    for (int k = 0; k < 12; k++) {
      const uint8_t hue = rnd().next();
      int near = 128;
      for (int m = 0; m < NATIONS; m++)
        if (m != n && s.nations[m].alive) {
          const int d = (uint8_t)(hue - s.nations[m].hue), e = d > 128 ? 256 - d : d;
          if (e < near) near = e;
        }
      if (near > best) best = near, o.hue = hue;
    }
    for (int m = 0; m < NATIONS; m++) s.war[n][m] = s.war[m][n] = s.met[n][m] = s.met[m][n] = 0, s.liking[n][m] = s.liking[m][n] = 0;
    crown(n);
    return n;
  }
  void crown(int n) {
    Nation &o = s.nations[n];
    o.rulerSeed = rnd().next();
    o.reign = 12 + rnd().below(34);
    o.ruler[0] = rnd().bell() * 0.22f, o.ruler[1] = rnd().bell() * 0.22f;
    if (o.towns < 4) return;
    if (o.ruler[0] > 0.42f) note(RULER, {o.name.tongue, o.rulerSeed}, o.name, 0);
    else if (o.ruler[1] > 0.42f) o.founded = s.year - 60, note(RULER, {o.name.tongue, o.rulerSeed}, o.name, 1);
  }

  void arrive(bool strangers) {
    int best = -1;
    float most = 3;
    for (int k = 0; k < 300; k++) {
      const int x = 2 + rnd().below(W - 4), y = 2 + rnd().below(H - 4);
      if (!land(at(x, y)) || s.lake[at(x, y)] || townNear(x, y, 6) >= 0) continue;
      const float v = promise(x, y, 1) * rnd()(0.6f, 1);
      if (v > most) most = v, best = at(x, y);
    }
    if (best < 0) return;
    const Name name = {rnd().next() | 1, rnd().next()};
    const int n = newNation(name, nullptr);
    if (n < 0) return;
    Nation &o = s.nations[n];
    float ahead = 0;
    for (const Nation &m : s.nations)
      if (m.alive && m.tech > ahead) ahead = m.tech;
    if (strangers) {
      o.tech = o.best = clamp(ahead + rnd()(-2.5f, 1.5f), 0, 10);
      o.trait[BOLD] = clamp(o.trait[BOLD] + 0.25f, 0, 0.98f);
      o.trait[SEAFARING] = clamp(o.trait[SEAFARING] + 0.3f, 0, 0.98f);
    }
    const int t = found(best % W, best / W, n, NONE, strangers ? 12 : 5, {});
    if (t < 0) return void(o.alive = false);
    o.capital = t;
    note(ARRIVAL, name, {}, strangers, best % W, best / W);
  }

  void count() {
    for (Nation &n : s.nations) n.pop = n.hunger = n.riches = 0, n.towns = n.links = 0;
    for (const Town &t : s.towns) {
      if (t.nation == NONE) continue;
      Nation &n = s.nations[t.nation];
      n.pop += t.pop, n.towns++;
      n.hunger += clamp(1 - t.fed, 0, 1) * t.pop, n.riches += t.wealth;
      for (uint8_t l : t.link) n.links += l != NONE;
    }
    for (int n = 0; n < NATIONS; n++) {
      Nation &o = s.nations[n];
      if (!o.alive) continue;
      if (!o.towns) fall(n);
      else o.hunger /= o.pop + 0.01f;
    }
  }

  float strength(const Nation &n) const {
    return n.pop * (0.55f + 0.7f * n.trait[BOLD] + n.ruler[0] + (creedOf(n) == OF_WAR ? 0.4f : 0)) * (1 + 0.24f * n.tech) * (n.ore ? 1.3f : 1) / (1 + n.tired * 0.09f);
  }

  void rule() {
    float everyone = 0;
    for (const Nation &n : s.nations)
      if (n.alive) everyone += n.pop;
    for (int id = 0; id < NATIONS; id++) {
      Nation &n = s.nations[id];
      if (!n.alive) continue;
      // Young nations hold together. What bound them fades over the centuries, for some much sooner.
      const float years = s.year - n.founded;
      const float fray = -0.22f + 0.36f * ramp(60, 350 + 900 * n.trait[LOYAL], years);
      for (float &t : n.trait) t = clamp(t + rnd().bell() * 0.006f + (0.5f - t) * 0.0008f, 0.02f, 0.98f);
      n.tired = fmaxf(0, n.tired - 0.35f);
      const Town &home = s.towns[n.capital];
      const int creed = home.faith == NONE ? -1 : s.faiths[home.faith].creed;

      // Mines.
      n.ore = false;
      for (Ore &o : s.ores) {
        const int near = n.tech > 1.8f ? s.owner[at(o.x, o.y)] : NONE;
        if (near != id) continue;
        const int t = townNear(o.x, o.y, 11);
        if (t < 0) continue;
        if (!o.known) o.known = true, note(MINE_FOUND, s.towns[t].name, {}, 0, o.x, o.y);
        n.ore = true;
        o.left -= 0.2f + 0.05f * n.tech + n.pop * 0.0001f * n.tech;
        s.towns[t].wealth += 0.12f;
        if (o.left < 0) {
          note(MINE_EMPTY, s.towns[t].name, {}, 0, o.x, o.y);
          newOre(o);
        }
      }

      // What a people can know depends on how many share it, and on peace, metal and schooling.
      const float minds = n.pop + n.links * 1.2f;
      float goal = 1.02f * log2f(1 + minds / 7) * (0.52f + 0.62f * n.trait[LEARNED] + n.ruler[1] * 0.3f) + (n.ore ? 1.1f : 0);
      goal += creed == OF_BOOKS ? 1.3f : creed == OF_SILENCE ? -2.5f : creed == OF_TREES ? -0.6f : 0;
      goal += clamp(n.riches / (n.pop + 5) * 1.5f, 0, 0.9f) - n.hunger * 2;
      if (home.wonder == 3 || home.wonder == 4) goal += 0.5f;
      if (n.tech > 7.6f && s.coal > 0.1f) goal += 3.4f;  // machines help to make machines, as long as there is something to feed them
      if (n.tech > AGE_AT[STEAM]) s.coal = fmaxf(0, s.coal - n.pop * (n.tech - 8) * 0.0000013f);
      const int age = ageOf(n.tech);
      n.tech = clamp(n.tech + (goal > n.tech ? (n.tech > 8.5f ? 0.009f : 0.0026f) * fminf(goal - n.tech, 2) : 0.011f * fmaxf(goal - n.tech, -3)), 0, 14);
      if (n.tech > n.best) {
        if (ageOf(n.tech) > age && ageOf(n.best) < ageOf(n.tech)) note(NEW_AGE, n.name, {}, ageOf(n.tech));
        n.best = n.tech;
      } else if (n.best > 4 && n.tech < n.best - 2.4f) {
        note(DARK_AGE, n.name, {}, ageOf(n.best));
        n.best = n.tech + 0.4f;
      }
      if (n.tech > AGE_AT[STEAM]) s.carbon += n.pop * (n.tech - 8) * 0.000012f;
      if (n.tech > AGE_AT[SKY] + 0.3f && n.riches > 12 && rnd().chance(0.006f)) depart(id);

      // Rulers come and go. The larger the realm, the worse a bad succession.
      if (n.crisis) n.crisis--;
      if (n.reign) n.reign--;
      else {
        crown(id);
        if (rnd().chance(0.1f + 0.022f * n.towns - 0.32f * n.trait[LOYAL])) {
          n.crisis = 12;
          for (Town &t : s.towns)
            if (t.nation == id) t.unrest += rnd()(0, 0.55f);
        }
      }

      // Good times.
      if (n.golden) n.golden--;
      else if (n.towns > 5 && n.tired < 1 && n.hunger < 0.02f && n.riches > n.pop * 0.11f && rnd().chance(0.004f)) n.golden = 60, note(GOLDEN, n.name);
      Town &c = s.towns[n.capital];
      if (!c.wonder && c.pop > 32 && c.wealth > 2.5f && rnd().chance(n.golden ? 0.02f : 0.0035f)) {
        c.wonder = 1 + rnd().below(WONDERS);
        c.wealth *= 0.3f;
        note(WONDER, c.name, {}, c.wonder - 1, c.x, c.y);
      }
      const bool most = n.towns > 12 && n.pop > everyone * 0.6f;
      if (most && !n.empire) n.empire = true, note(EMPIRE, n.name);
      if (n.empire && n.pop < everyone * 0.3f) n.empire = false;

      // Discontent in each town.
      const float hand = hold(n);
      for (int t = 0; t < TOWNS; t++) {
        Town &o = s.towns[t];
        if (o.nation != id) continue;
        const float d = apart(o.x, o.y, c.x, c.y);
        const bool over = s.mass[at(o.x, o.y)] != s.mass[at(c.x, c.y)];
        float want = 0.42f * d / hand + (over ? 0.16f : 0) + 0.007f * n.towns + 0.03f * n.tired + 0.12f + fray;
        want += o.faith != c.faith ? 0.1f + 0.22f * n.trait[DEVOUT] : -0.08f;
        want += (o.name.tongue != n.name.tongue ? 0.14f : 0) - 0.34f * n.trait[LOYAL] - 0.35f * n.ruler[1];
        want -= clamp(o.wealth * 0.05f, 0, 0.15f) + (n.golden ? 0.12f : 0) + (c.wonder == 1 ? 0.06f : 0);
        o.unrest = clamp(o.unrest + (want - o.unrest) * 0.07f + rnd().bell() * 0.035f, 0, 2);
      }
      const int t = rnd().below(TOWNS);
      for (int k = 0; k < TOWNS; k++) {
        const int e = (t + k) % TOWNS;
        if (s.towns[e].nation == id && e != n.capital && s.towns[e].unrest > 0.92f && rnd().chance(0.12f)) {
          revolt(e);
          break;
        }
      }
    }
  }

  void revolt(int from) {
    Town &t = s.towns[from];
    const int old = t.nation;
    const int n = newNation({hash(t.name.tongue + s.year) % 2 ? t.name.tongue : (hash(t.name.tongue + s.year) | 1), rnd().next()}, &s.nations[old]);
    if (n < 0) return void(t.unrest = 0.5f);
    s.nations[n].capital = from;
    int followed = 0;
    for (Town &o : s.towns)
      if (o.nation == old && (&o == &t || (&o != &s.towns[s.nations[old].capital] && o.unrest > 0.42f && apart(o.x, o.y, t.x, t.y) < 30))) {
        o.nation = n;
        o.unrest = 0.1f;
        followed++;
      }
    s.met[n][old] = s.met[old][n] = 1;
    s.nations[n].towns = followed;
    if (followed > 3) {
      const Nation &o = s.nations[old];
      const Town &home = s.towns[o.capital];
      const int why = t.fed < 0.93f ? 2 : t.faith != home.faith ? 1 : o.crisis ? 3 : s.mass[at(t.x, t.y)] != s.mass[at(home.x, home.y)] ? 4 : 0;
      note(CIVIL_WAR, s.nations[n].name, o.name, why << 8 | followed, t.x, t.y);
      // Those who stay have settled something, for a while.
      s.nations[old].founded = s.year > 150 && o.founded < s.year - 150 ? s.year - 150 : o.founded;
      for (Town &p : s.towns)
        if (p.nation == old) p.unrest *= 0.4f;
    }
    else note(REVOLT, t.name, s.nations[old].name, 0, t.x, t.y);
    like(n, old, -45);
    if (rnd().chance(0.35f + 0.5f * s.nations[old].trait[BOLD])) s.war[n][old] = s.war[old][n] = 1;
  }

  void fronts() {  // where each two nations are closest
    for (auto &row : w->front)
      for (auto &f : row) f.distance = 999;
    for (int a = 0; a < TOWNS; a++) {
      const Town &t = s.towns[a];
      if (t.nation == NONE) continue;
      const float land = walks(s.nations[t.nation]), sea = sails(s.nations[t.nation]);
      for (int b = 0; b < TOWNS; b++) {
        const Town &o = s.towns[b];
        if (o.nation == NONE || o.nation == t.nation) continue;
        const int dx = t.x - o.x, dy = t.y - o.y;
        if (dx * dx + dy * dy > 3600) continue;
        const float d = reach(t, o, sea);
        auto &f = w->front[t.nation][o.nation];
        if (d < f.distance && (d < land || d <= sea * 0.8f)) f = {d, (uint8_t)a, (uint8_t)b};
      }
    }
  }

  void quarrel() {
    for (int a = 0; a < NATIONS; a++) {
      if (!s.nations[a].alive) continue;
      for (int b = 0; b < a; b++) {
        if (!s.nations[b].alive) continue;
        Nation &n = s.nations[a], &m = s.nations[b];
        const float d = fminf(w->front[a][b].distance, w->front[b][a].distance);
        if (d > 200) {
          if (s.war[a][b] && ++s.war[a][b] > 25) peace(a, b);
          continue;
        }
        if (!s.met[a][b]) {
          s.met[a][b] = s.met[b][a] = 1;
          if (n.name.tongue != m.name.tongue) note(FIRST_MEETING, n.name, m.name);
          like(a, b, rnd().bell() * 18 + (n.name.tongue == m.name.tongue ? 14 : 0));
        }
        if (s.war[a][b]) {
          fight(a, b);
          continue;
        }
        const Town &ca = s.towns[n.capital], &cb = s.towns[m.capital];
        const bool same = ca.faith == cb.faith;
        const float devout = (n.trait[DEVOUT] + m.trait[DEVOUT]) / 2, bold = (n.trait[BOLD] + m.trait[BOLD]) / 2;
        float by = rnd().bell() * 3.2f - s.liking[a][b] * 0.022f - (d < 9 ? 1.3f : 0.3f) * bold * 1.5f - (n.hunger + m.hunger) * 7;
        by += same ? 0.7f : -1.5f * devout;
        by -= (n.ruler[0] + m.ruler[0]) * 1.2f;
        for (int f : {ca.faith, cb.faith})
          if (f != NONE) by += s.faiths[f].creed == OF_PEACE ? 2.2f : s.faiths[f].creed == OF_WAR ? -1.8f : 0;
        const float whole = s.liking[a][b] + by + 0.5f;
        s.liking[a][b] = s.liking[b][a] = (int8_t)clamp(floorf(whole), -100, 100);
        if (s.liking[a][b] < -48 && n.tired + m.tired < 7 && rnd().chance(0.03f + 0.12f * bold)) {
          const bool holy = !same && devout > 0.55f && ca.faith != NONE && cb.faith != NONE;
          const bool first = strength(n) > strength(m);
          note(holy ? HOLY_WAR : WAR, first ? n.name : m.name, first ? m.name : n.name);
          s.war[a][b] = s.war[b][a] = 1;
        } else if (s.liking[a][b] > 62 && same && apart(ca.x, ca.y, cb.x, cb.y) < hold(n.pop > m.pop ? n : m) && rnd().chance(0.006f)) {
          join(n.pop > m.pop ? a : b, n.pop > m.pop ? b : a);
          if (!n.alive) break;
        }
      }
    }
  }
  void join(int big, int small) {
    note(UNION, s.nations[big].name, s.nations[small].name);
    Nation &n = s.nations[big], &m = s.nations[small];
    n.tech = fmaxf(n.tech, m.tech);
    for (int k = 0; k < TRAITS; k++) n.trait[k] = (n.trait[k] * n.pop + m.trait[k] * m.pop) / (n.pop + m.pop);
    n.pop += m.pop, n.towns += m.towns;
    for (Town &t : s.towns)
      if (t.nation == small) t.nation = big, t.unrest = 0.2f;
    m.founded = s.year;  // not a fall
    fall(small);
  }
  void peace(int a, int b) {
    s.war[a][b] = s.war[b][a] = 0;
    s.liking[a][b] = s.liking[b][a] = -12;
    note(PEACE, s.nations[a].name, s.nations[b].name);
  }

  void fight(int a, int b) {
    if (s.war[a][b] < 250) s.war[a][b]++, s.war[b][a] = s.war[a][b];
    Nation &n = s.nations[a], &m = s.nations[b];
    n.tired += 0.62f, m.tired += 0.62f;
    // Two peoples who can end everything sometimes do.
    if (n.tech > 10.6f && m.tech > 10.6f && rnd().chance(0.02f)) return burning(a, b);
    // Usually it is the stronger who attacks.
    const float sa = strength(n), sb = strength(m);
    const bool first = rnd().chance(clamp(sa / (sa + sb) * 1.3f - 0.15f, 0.05f, 0.95f));
    const int from = first ? a : b, on = first ? b : a;
    const auto &f = w->front[from][on];
    if (f.distance < 200 && rnd().chance(0.62f)) {
      Town &goal = s.towns[f.b];
      if (goal.nation == on && s.towns[f.a].nation == from) {
        const Town &heart = s.towns[s.nations[on].capital];
        const float attack = (first ? sa : sb) * expf(rnd().bell() * 0.45f) / (1 + f.distance / 16);
        const float defend = (first ? sb : sa) * expf(rnd().bell() * 0.45f) * 0.75f / (1 + apart(goal.x, goal.y, heart.x, heart.y) / 30) + goal.pop * 1.1f;
        leave(at(goal.x, goal.y), BATTLE, 5);
        goal.pop *= 0.93f, s.towns[f.a].pop *= 0.96f;
        if (attack > defend) take(f.b, from, on);
      }
    }
    if (!s.nations[on].alive) return;
    const float will = 9 + 9 * (n.trait[BOLD] + m.trait[BOLD]);
    if (fmaxf(n.tired, m.tired) > will || rnd().chance(0.03f)) peace(a, b);
  }
  void take(int t, int by, int from) {
    Town &o = s.towns[t];
    const bool capital = s.nations[from].capital == t;
    const Town &home = s.towns[s.nations[by].capital];
    if (apart(o.x, o.y, home.x, home.y) > hold(s.nations[by]) * 1.3f) {  // too far to keep, so they only plunder it
      s.towns[s.nations[by].capital].wealth += o.wealth * 0.6f;
      o.wealth *= 0.4f, o.stock = 0, o.pop *= 0.8f;
      if (rnd().chance(0.4f)) peace(by, from);
      return;
    }
    if (rnd().chance(0.05f + 0.22f * s.nations[by].trait[BOLD]) && o.pop < 45) {
      note(RAZED, o.name, s.nations[by].name, 0, o.x, o.y);
      around(o.x, o.y, 2.5f, [&](int i, float) {
        if (land(i)) leave(i, FIRE, 8);
      });
      o.pop *= 0.35f;
      return end(t, 0);
    }
    note(CAPTURED, o.name, s.nations[by].name, 0, o.x, o.y);
    o.nation = by;
    o.unrest = 0.45f;
    o.pop *= 0.88f;
    s.nations[by].riches += o.wealth * 0.5f, o.wealth *= 0.5f;
    if (o.wonder && rnd().chance(0.12f)) note(WONDER_LOST, o.name, {}, o.wonder - 1, o.x, o.y), o.wonder = 0;
    if (capital) moveCapital(from);
    if (s.nations[from].alive && rnd().chance(0.1f)) peace(by, from);
  }
  void burning(int a, int b) {
    note(BURNING, s.nations[a].name, s.nations[b].name);
    for (int t = 0; t < TOWNS; t++) {
      Town &o = s.towns[t];
      if ((o.nation != a && o.nation != b) || o.pop < 14 || !rnd().chance(0.75f)) continue;
      around(o.x, o.y, 3.5f, [&](int i, float) {
        if (land(i)) leave(i, SCORCHED, 250), s.soil[i] = 8, s.forest[i] = 0;
      });
      o.pop *= 0.08f;
      if (o.pop < 3) end(t, 5);
    }
    s.dust += 9;
    note(DUST);
    if (s.nations[a].alive) s.nations[a].tech *= 0.62f, s.nations[a].tired = 30;
    if (s.nations[b].alive) s.nations[b].tech *= 0.62f, s.nations[b].tired = 30;
    for (int n : {a, b}) s.nations[n].best = s.nations[n].tech;  // no need to tell that they forgot
    if (s.war[a][b] && s.nations[a].alive && s.nations[b].alive) peace(a, b);
  }
  void depart(int n) {
    note(DEPARTURE, s.nations[n].name);
    for (int t = 0; t < TOWNS; t++) {
      Town &o = s.towns[t];
      if (o.nation != n) continue;
      o.pop *= rnd()(0.02f, 0.35f);
      o.unrest += 0.5f, o.wealth = 0;
    }
    s.nations[n].tech *= 0.5f;
    s.nations[n].best = s.nations[n].tech;
  }

  // Who holds which land.
  void claim() {
    memset(s.grip, 0, N);
    for (const Town &t : s.towns) {
      if (t.nation == NONE) continue;
      const float r = fminf(3.2f + sqrtf(t.pop) * 0.85f, 11);
      const int mass = s.mass[at(t.x, t.y)];
      around(t.x, t.y, r, [&](int i, float d) {
        const uint8_t v = (uint8_t)(1 + 250 * (1 - d / (r + 0.5f)));
        if (land(i) && s.mass[i] == mass && v > s.grip[i]) s.grip[i] = v, s.owner[i] = t.nation;
      });
    }
    for (int i = 0; i < N; i++)
      if (!s.grip[i]) s.owner[i] = NONE;
  }

  // ---- Faiths ----

  void omen(int t, float chance) {  // hard times make prophets
    Town &o = s.towns[t];
    if (o.nation == NONE || !rnd().chance(chance * s.nations[o.nation].trait[DEVOUT] * 1.6f)) return;
    int f = 0;
    while (f < FAITHS && s.faiths[f].alive) f++;
    if (f == FAITHS) return;
    s.faiths[f] = {o.name, rnd()(0.5f, 1), (uint8_t)rnd().below(CREEDS), true};
    o.faith = f;
    note(FAITH, o.name, {}, s.faiths[f].creed, o.x, o.y);
  }
  void believe() {
    uint8_t held[FAITHS] = {};
    for (int id = 0; id < TOWNS; id++) {
      Town &t = s.towns[id];
      if (t.nation == NONE) continue;
      const Nation &n = s.nations[t.nation];
      if (t.faith != NONE) {
        const Faith &f = s.faiths[t.faith];
        held[t.faith] = 1;
        for (uint8_t l : t.link) {
          if (l == NONE || s.towns[l].faith == t.faith) continue;
          Town &o = s.towns[l];
          const float guard = o.faith == NONE ? 0.25f : 0.35f + s.faiths[o.faith].zeal;
          if (!rnd().chance(f.zeal * 0.02f * (0.3f + s.nations[o.nation].trait[DEVOUT]) / guard)) continue;
          o.faith = t.faith;
          if (s.nations[o.nation].capital == l && s.nations[o.nation].towns > 3) note(CONVERTED, s.nations[o.nation].name, {}, f.creed, o.x, o.y);
        }
        // The capital's faith presses on the others.
        const int own = s.towns[n.capital].faith;
        if (own != NONE && own != t.faith && rnd().chance(0.006f * n.trait[DEVOUT])) t.faith = own;
        // Learning, comfort and time wear it away.
        if (rnd().chance(0.0009f * n.tech * (1.1f - n.trait[DEVOUT]) * (1.3f - f.zeal))) t.faith = NONE;
      }
    }
    for (int f = 0; f < FAITHS; f++) {
      Faith &o = s.faiths[f];
      if (!o.alive) continue;
      o.zeal = clamp(o.zeal * 0.9994f + rnd().bell() * 0.006f, 0.05f, 1);
      if (!held[f]) {
        o.alive = false;
        for (Town &t : s.towns)
          if (t.nation != NONE && t.faith == f) o.alive = true;
      }
    }
    // A faith can also split, or be renewed.
    if (rnd().chance(0.004f)) omen(rnd().below(TOWNS), 0.7f);
  }
};

}  // namespace world
