// A tree on a small hill, with weather, seasons and animals. Nothing in its life is scripted: weather,
// soil, tree and animals only act on a few quantities that they share, and what happens to it
// follows from that. Plain C++, so it also runs on a computer; see tools/tree_lab.cpp.
//
// - Weather comes from slow swings of pressure and moisture and from fronts that pass. A drought is
//   what it is called when no front has come for long, and a thunderstorm needs heat and moist air.
// - Every twig of the tree collects light. What the tree can spend on growing goes to the twigs that get
//   the most of it, and those that get too little die. So each tree has its own shape.
// - It lives on water in two layers of soil, on sugar from its leaves, and on what rots in the ground.
// - Animals come when there is something for them, and go or starve when there is not.
// - When it dies, a seedling from one of its nuts takes over, with slightly other traits.
//
// One step is a tick, of which there are 96 in a day. A year only has 16 days, 4 for each season, and
// begins in spring. Everything that has to be saved is in State, without pointers, so saving it is
// copying it. Lengths are in pixels from the foot of the tree: x to the right, y up, z towards the viewer.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace tree {

constexpr int TICKS = 96, DAYS = 16;  // in a day, and in a year
constexpr int YEAR = TICKS * DAYS;    // ticks
constexpr float DAY_SECONDS = 120;    // how long a day takes at the normal pace
constexpr float DT = 1.0f / TICKS;    // days
constexpr int NODES = 1400, SPROUTS = 6, EVENTS = 256, FALLEN = 200;
constexpr float TAU = 6.2831853f;

inline float clamp(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float least(float a, float b) { return a < b ? a : b; }
inline float most(float a, float b) { return a > b ? a : b; }
inline float mix(float a, float b, float t) { return a + (b - a) * t; }
inline float ramp(float a, float b, float v) {
  v = clamp((v - a) / (b - a), 0, 1);
  return v * v * (3 - 2 * v);
}
inline uint32_t hash(uint32_t h) {
  h = (h ^ h >> 16) * 0x45D9F3Bu;
  h = (h ^ h >> 16) * 0x45D9F3Bu;
  return h ^ h >> 16;
}
inline float hashed(uint32_t h) { return (hash(h) & 0xFFFF) / 65536.0f; }  // 0 to 1

struct Random {
  uint32_t s;
  uint32_t next() {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return s;
  }
  float operator()() { return (next() >> 8) / 16777216.0f; }  // 0 to 1
  float operator()(float a, float b) { return a + (b - a) * (*this)(); }
  bool chance(float p) { return (*this)() < p; }
  float bell() { return ((*this)() + (*this)() + (*this)() + (*this)() - 2) * 1.73f; }  // spread 1
};

struct Vec {
  float x, y, z;
};
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline Vec unit(Vec a) {
  const float l = sqrtf(dot(a, a));
  return l > 1e-5f ? a * (1 / l) : Vec{0, 1, 0};
}

// The weather as someone would call it. The app and tinydisplay.py can ask for it with these numbers.
enum Weather : uint8_t {
  SUNSHINE, SOME_CLOUDS, OVERCAST, FOG, LIGHT_RAIN, RAIN, THUNDERSTORM, HAIL,
  FREEZING_RAIN, SNOW, BLIZZARD, GALE, HEAT_WAVE, FROST, DROUGHT, WEATHERS
};
constexpr const char *WEATHER_NAMES[] = {"Sunshine", "Some clouds", "Overcast", "Fog", "Light rain", "Rain storm", "Thunderstorm", "Hail",
                                         "Freezing rain", "Snow", "Blizzard", "Gale", "Heat wave", "Frost", "Drought"};

// Traits that a tree hands on, each 0 to 1.
enum Trait { SPREAD, TOWER, ROOTS, EARLY, GENEROUS, GUARDED, PINK, RED, TRAITS };
struct Genes {
  uint8_t g[TRAITS];
  float operator[](Trait t) const { return g[t] / 255.0f; }
};

enum Cause : uint8_t { OF_THIRST, OF_BEETLES, OF_HUNGER, OF_LIGHTNING, OF_STORMS, OF_AGE, OF_FIRE, CAUSES };

#define TREE_EVENTS(X)                                                                                 \
  X(SPROUTED, 5) X(HEIR, 5) X(DIED, 5) X(FELL, 4) X(FIRST_BLOSSOM, 4) X(RICH_CROP, 3) X(LATE_FROST, 3)  \
  X(DRY, 3) X(DRY_OVER, 2) X(LIMB_LOST, 3) X(STRUCK, 5) X(HOLLOW, 4) X(OWL_CAME, 4) X(OWL_LEFT, 3)      \
  X(NESTING, 1) X(FLEDGED, 2) X(NEST_LOST, 3) X(SQUIRREL_CAME, 3) X(SQUIRRELS_GONE, 3) X(BEETLES, 4)    \
  X(BEETLES_GONE, 3) X(WOODPECKER, 3) X(CATERPILLARS, 3) X(SEEDLING, 1) X(SEEDLING_EATEN, 1)            \
  X(GRASS_FIRE, 5) X(BIG_SNOW, 2) X(NORTHERN_LIGHTS, 3) X(RAINBOW, 1) X(TALLER, 3) X(HUNGRY_WINTER, 3)
enum Kind : uint8_t {
#define X(name, weight) name,
  TREE_EVENTS(X)
#undef X
  KINDS
};
constexpr uint8_t EVENT_WEIGHT[] = {  // how much it matters, 1 to 5
#define X(name, weight) weight,
    TREE_EVENTS(X)
#undef X
};
struct Event {
  uint32_t tick;
  uint8_t kind, a;
  uint16_t b;
};

// A piece of the tree, from the end of its parent on. A parent always comes before its children.
struct Node {
  enum : uint8_t { MAIN = 1, DEAD = 2, STUB = 4, SCAR = 8, ORDER = 16 };  // MAIN: goes on where its parent ended
  int16_t parent;                                                       // -1: it stands on the ground
  int8_t dx, dy, dz;                                                    // direction, 127 = 1
  uint8_t len;                                                          // 1/16 pixel
  uint16_t width;                                                       // 1/256 pixel
  uint8_t flags, age;                                                   // ORDER and above: how many forks from the trunk; years
  uint8_t grown;                                                        // 255 when it has its full length
  uint8_t light;                                                        // what reaches it, 255 = open sky
  uint8_t whole;                                                        // how much of its leaves is not eaten or torn
  uint8_t grain;                                                        // random: how strong it is, and how it looks
  bool is(int f) const { return flags & f; }
  int order() const { return flags >> 4; }
};

struct Sprout {  // a seedling, which waits for light
  float size;    // 0 if there is none; 1 is as large as they get
  int8_t x;
  uint8_t days;
  Genes genes;
};

struct State {
  uint32_t tick;
  Random random;
  uint32_t eventCount;
  Event events[EVENTS];

  // What kind of hill it is, each -1 to 1. It stays like that, and the trees slowly come to suit it.
  float arid, harsh, wild;  // little rain, late frosts, many deer
  float parched, frosted, browsed;  // and what the last twenty years or so were like for a seedling

  // Air
  float high;             // spread 1; keeps fronts away while it is large. It changes within days,
  float era;              // and this over some years: whether they tend to be dry
  float moist, warm;      // moisture 0 to 1, and degrees above what is usual
  float frontAge, frontLength, frontPower;  // days, days, 0 to 1; no front if its length is 0
  uint8_t frontKind;
  float temp;             // degrees Celsius
  float cloud, rain, snow, hail, glaze, thunder, fog;  // 0 to 1
  float wind, windGoal;   // about -1.5 to 1.5, to the right if positive
  float energy;           // that a thunderstorm can use up
  float rainbow, aurora;
  uint8_t asked;          // weather that someone wants to see
  float askedFor;         // days that it stays

  // Ground
  float top, deep;        // water in the soil, 0 to 1
  float cover;            // snow on the ground, 0 to 1.5
  float food;             // what rots there, 0 to 1
  float litter;           // leaves that lie about
  float grass, meadow;    // how green it is, and its flowers
  float burnt, fire;      // black ground 0 to 1, and days a fire has left
  float sinceRain;        // days
  bool dry;               // it is a drought

  // The tree
  int16_t count;          // of nodes
  Node nodes[NODES];
  int8_t base;            // where it stands
  Genes genes;
  uint32_t born, generation;
  bool alive;
  float deadFor;          // days
  float sap, sugar, health, root, rot;  // 0 to 1
  float warmth;           // days times degrees since midwinter; opens the buds
  float leaf, turn, held; // how far they are unfolded, coloured, and what part of them has not fallen
  bool resting;           // from when the leaves are gone until the buds open
  float flowers, bloom, pollinated, nuts;  // how many, how far open (0 to 1 to 2 when over), and what comes of them
  float load, ice;        // snow and ice on it, 0 to 1
  float hurt[CAUSES];     // what has harmed it lately
  uint16_t tallest;       // pixels; for the diary
  bool blossomed;
  struct {
    float x, width, age;  // years; no stump if its width is 0
    int8_t side;          // where the trunk fell
    float length;
  } stump;
  Sprout sprouts[SPROUTS];

  // Animals
  float caterpillars, butterflies, bees, beesOut;  // 0 to 1
  float beetles, mice, fireflies, mushrooms;
  int8_t birds, squirrels, owl, woodpecker, deer;  // how many are there now
  float deerStays, foxStays;                       // days
  int16_t nestAt, hollowAt;                        // nodes, or -1
  float nestAge, nestFed, hollow;                  // days; and how large the hollow is
  uint8_t fledged;                                 // last year
  float groundNuts, buried;                        // how many
  float owlFed, squirrelFed;
  float scare;                                     // 0 to 1, after a knock or a shake
  float eaten, forage;                             // by caterpillars, 0 to 1; and what the bees found this year
  float pecks;                                     // days until the woodpecker has finished
  bool infested;                                   // the diary has told of the beetles

  float push;             // wind by whoever tilts the display
  float gust;             // and by who shakes it
};

class Hill {
 public:
  State s;

  // What the picture needs to know of what has just happened. Not saved.
  struct Bolt {
    uint32_t count;
    float x, y;       // where it struck
    bool tree;
  } bolt = {};
  struct Limb {
    Vec a, b;
    float width;
    bool leafy;
  } fallen[FALLEN];
  uint32_t fallCount = 0;
  int fallenCount = 0;
  bool wholeTree = false;       // it was the trunk that fell
  uint32_t changes = 0;         // goes up when the tree looks different
  uint32_t knocked = 0;

  // Where each node ends, and how the crown is made up. Kept up to date by locate().
  Vec at[NODES];
  float height = 0, left = 0, right = 0;
  int leafy = 0;

  void begin(uint32_t seed) {
    memset(&s, 0, sizeof s);
    s.random.s = hash(seed + 1) | 1;
    s.tick = TICKS * 7 / 24;  // it begins in the morning
    for (int i = 0; i < 8; i++) s.random.next();
    s.arid = s.random(-1, 1), s.harsh = s.random(-1, 1), s.wild = s.random(-1, 1);
    s.moist = 0.5f;
    s.temp = 6;
    s.top = 0.7f, s.deep = 0.75f, s.food = 0.5f, s.grass = 0.7f;
    s.wind = s.windGoal = 0.2f;
    s.bees = 0.4f, s.mice = 0.2f, s.butterflies = 0.1f;
    s.nestAt = s.hollowAt = -1;
    s.asked = WEATHERS;
    Genes g;
    for (int t = 0; t < TRAITS; t++) g.g[t] = (uint8_t)clamp(127 + 45 * s.random.bell(), 0, 255);
    plant(g, 0, 0.35f);
    s.generation = 1;
    tell(SPROUTED);
  }

  // After State was loaded.
  void resume() {
    locate();
    gauge();
    changes++;
  }

  // -------------------------------------------------------------------------------------------
  // The calendar

  uint32_t year() const { return s.tick / YEAR; }
  uint32_t age() const { return (s.tick - s.born) / YEAR; }
  static float season(float ticks) {  // 0 = first day of spring, 0.25 summer, 0.5 autumn, 0.75 winter
    const float y = ticks / YEAR;
    return y - floorf(y);
  }
  float season() const { return (s.tick % YEAR) / (float)YEAR; }
  float hour() const { return (s.tick % TICKS) / (float)TICKS; }  // 0 = midnight, 0.5 = noon
  static float dayLength(float season) { return 0.5f + 0.13f * sinf(TAU * (season - 0.03f)); }
  // How high the sun is: 1 would be overhead, and it is below the horizon if negative.
  static float sun(float season, float hour) {
    const float day = dayLength(season), from = 0.5f - day / 2;
    const float high = 0.72f + 0.26f * sinf(TAU * (season - 0.03f));
    if (hour > from && hour < from + day) return high * sinf(3.14159f * (hour - from) / day);
    const float night = 1 - day, since = hour > 0.5f ? hour - from - day : hour + 1 - from - day;
    return -0.8f * sinf(3.14159f * since / night);
  }
  float sun() const { return sun(season(), hour()); }
  float light() const { return most(0, sun()) * (1 - 0.72f * s.cloud) * (1 - 0.5f * s.fog); }  // that reaches the ground
  float air() const { return clamp(s.wind + s.push + s.gust * (s.wind < 0 ? -1.3f : 1.3f), -1.9f, 1.9f); }  // all the wind there is

  Weather weather() const {
    if (s.hail > 0.15f) return HAIL;
    if (s.thunder > 0.25f) return THUNDERSTORM;
    if (s.snow > 0.05f) return s.snow > 0.45f && fabsf(s.wind) > 0.6f ? BLIZZARD : SNOW;
    if (s.glaze > 0.08f) return FREEZING_RAIN;
    if (s.rain > 0.4f) return RAIN;
    if (fabsf(s.wind) > 0.75f) return GALE;
    if (s.rain > 0.03f) return LIGHT_RAIN;
    if (s.fog > 0.35f) return FOG;
    if (s.temp > 27.5f) return HEAT_WAVE;
    if (s.temp < -1 && s.cloud < 0.6f) return FROST;
    return s.cloud > 0.72f ? OVERCAST : s.cloud > 0.28f ? SOME_CLOUDS : SUNSHINE;
  }

  // -------------------------------------------------------------------------------------------
  // What people can do

  void ask(int weather) {
    if (weather < 0 || weather >= WEATHERS) return;
    s.asked = (uint8_t)weather;
    s.askedFor = weather == DROUGHT ? 14 : weather == HEAT_WAVE ? 3 : weather == SNOW || weather == BLIZZARD ? 1 : 0.7f;
    s.frontLength = 0;
  }
  void blow(float x) { s.push = clamp(x, -1.3f, 1.3f); }  // for as long as it is called
  void shake() { s.gust = 1, s.scare = 1; }
  void knock() {
    s.scare = 1;
    knocked++;
    s.load *= 0.45f;
    const float drop = s.nuts > 0.05f && season() > 0.4f ? 0.12f : 0;
    s.groundNuts += drop * s.nuts * crop();
    s.nuts *= 1 - drop;
    changes++;
  }

  void step() {
    const float before = hour();
    s.tick++;
    doWeather();
    doGround();
    doTree();
    doAnimals();
    if (before < 0.3f && hour() >= 0.3f) everyDay();
    if (s.tick % YEAR == 0) everyYear();
  }

  // 0 to about 1: how much tree there is.
  float size() const { return s.count / 1000.0f; }
  float crop() const { return 70 * least(1, size()); }  // nuts, when it bears all it can
  float leafage() const { return s.leaf * s.held; }
  bool sunny() const { return sun() > 0.12f && s.cloud < 0.55f && s.rain + s.snow < 0.02f; }

  // out: at least 100 characters.
  static void describe(const Event &e, char *out) {
    static const char *const WHY[] = {"thirst", "bark beetles", "hunger", "lightning", "storms", "old age", "fire"};
    static const char *const BROKE[] = {"The wind", "The weight of snow", "The weight of ice", "Decay"};
    char *p = out;
    auto put = [&](const char *t) { while (*t) *p++ = *t++; *p = 0; };
    auto number = [&](int n) {
      char digits[8];
      int k = 0;
      do digits[k++] = (char)('0' + n % 10); while (n /= 10);
      while (k) *p++ = digits[--k];
      *p = 0;
    };
    *p = 0;
    switch (e.kind) {
      case SPROUTED: put("A chestnut has sprouted on the hill"); break;
      case HEIR: put(e.a ? "A jay dropped a chestnut on the bare hill, and it sprouted" : "One of its seedlings takes the old tree's place"); break;
      case DIED: put("The tree has died of "), put(WHY[e.a % CAUSES]), put(" at "), number(e.b), put(e.b == 1 ? " year" : " years"); break;
      case FELL: put("The dead trunk has fallen"); break;
      case FIRST_BLOSSOM: put("The tree blossoms for the first time"); break;
      case RICH_CROP: put("The branches are heavy with chestnuts"); break;
      case LATE_FROST: put("A late frost has killed the blossom"); break;
      case DRY: put("It has not rained for long. A drought"); break;
      case DRY_OVER: put("Rain at last. The drought is over"); break;
      case LIMB_LOST: put(BROKE[e.a & 3]), put(" has broken off a "), put(e.b > 40 ? "great limb" : "branch"); break;
      case STRUCK: put("Lightning has struck the tree"); break;
      case HOLLOW: put("The woodpecker has made a hollow"); break;
      case OWL_CAME: put("An owl has moved into the hollow"); break;
      case OWL_LEFT: put("The owl has left, as there was too little to hunt"); break;
      case NESTING: put("Songbirds are building a nest"); break;
      case FLEDGED: number(e.a), put(" young birds have left the nest"); break;
      case NEST_LOST: put(e.a == 1 ? "The storm has blown down the nest" : e.a == 2 ? "The nest has been robbed" : "The chicks have starved, as there were too few caterpillars"); break;
      case SQUIRREL_CAME: put("A squirrel has moved in"); break;
      case SQUIRRELS_GONE: put("The squirrels have gone hungry and left"); break;
      case BEETLES: put("Bark beetles are attacking the weakened tree"); break;
      case BEETLES_GONE: put("The tree has got rid of the beetles"); break;
      case WOODPECKER: put("A woodpecker is looking for beetles"); break;
      case CATERPILLARS: put("Caterpillars are eating the tree bare"); break;
      case SEEDLING: put("A forgotten chestnut has sprouted"); break;
      case SEEDLING_EATEN: put("A deer has eaten a seedling"); break;
      case GRASS_FIRE: put("Lightning has set the dry grass on fire"); break;
      case BIG_SNOW: put("The hill is deep in snow"); break;
      case NORTHERN_LIGHTS: put("Northern lights over the hill"); break;
      case RAINBOW: put("A rainbow"); break;
      case TALLER: put("The tree has become taller than ever: "), number(e.b), put(" feet"); break;
      case HUNGRY_WINTER: put("There were no chestnuts. The winter will be hungry"); break;
    }
  }

 private:
  Random &random = s.random;
  enum { PLAIN, THUNDERY, ICY, WINDY };

  void tell(Kind kind, int a = 0, int b = 0) {
    s.events[s.eventCount++ % EVENTS] = {s.tick, kind, (uint8_t)a, (uint16_t)b};
  }

  // -------------------------------------------------------------------------------------------
  // Weather

  void wander(float &v, float to, float days, float spread) {
    v += (to - v) * DT / days + spread * sqrtf(2 * DT / days) * random.bell();
  }

  void doWeather() {
    const float t = season(), up = sun(), day = most(0, up);
    const float winter = 0.5f + 0.5f * cosf(TAU * (t - 0.87f));  // 1 in January, 0 in July
    wander(s.era, 0, 45, 0.6f);
    wander(s.high, 0, 4.5f, 1);
    wander(s.warm, 0, 1.3f, 3.5f);
    const bool forced = s.asked < WEATHERS;
    if (forced && (s.askedFor -= DT) <= 0) s.asked = WEATHERS;
    if (s.asked == DROUGHT) s.high = most(s.high, 2.2f);
    const float settled = s.high + s.era + 0.3f * s.arid;
    wander(s.moist, clamp(0.52f - 0.17f * settled + 0.08f * winter + 0.12f * (s.top - 0.5f), 0.08f, 0.95f), 0.5f, 0.1f);
    s.moist = clamp(s.moist, 0, 1);

    // Fronts
    if (!forced && s.frontLength <= 0 && random.chance(DT * 1.15f * expf(-0.95f * settled))) {
      s.frontAge = 0;
      s.frontLength = random(0.18f, 0.75f);
      s.frontPower = random(0.35f, 1);
      s.frontKind = winter > 0.45f && random.chance(0.35f) || s.frontPower > 0.9f ? WINDY : PLAIN;
      if (s.temp < 2.5f && s.temp > -3 && random.chance(0.2f)) s.frontKind = ICY;
    }
    // Sun on moist ground and air stores up energy, until it breaks loose or the evening comes.
    s.energy += DT * (7.5f * most(0, s.temp - 15) / 8 * s.moist * light() - s.energy * 0.9f);
    if (!forced && s.energy > 0.34f && s.frontKind != THUNDERY && random.chance(DT * 9 * (s.energy - 0.3f) * (s.frontLength > 0 ? 8 : 2.5f))) {
      s.frontAge = 0;
      s.frontLength = random(0.16f, 0.3f);
      s.frontPower = clamp(0.5f + 0.75f * s.energy, 0, 1);
      s.frontKind = THUNDERY;
    }
    float front = 0;
    if (s.frontLength > 0) {
      s.frontAge += DT;
      front = s.frontPower * sinf(3.14159f * least(1, s.frontAge / s.frontLength));
      if (s.frontKind == THUNDERY) s.energy *= 1 - 5 * DT;
      if (s.frontAge >= s.frontLength) {
        s.frontLength = 0;
        s.warm -= random.chance(0.14f + 0.1f * s.harsh) ? random(6, 11) : 1.2f;  // now and then the air behind it comes from the pole
        if (s.frontKind == THUNDERY) s.frontKind = PLAIN;
      }
    }

    // What that makes of the sky
    float cloud = clamp((s.moist - 0.38f) * 1.5f, 0, 0.75f) + 1.5f * front + 0.3f * day * ramp(0.35f, 0.7f, s.moist);
    float falls = clamp((front * (0.45f + s.moist) - 0.28f) * 1.5f, 0, 1);
    float gale = front * (s.frontKind == WINDY ? 1.25f : s.frontKind == THUNDERY ? 0.75f : 0.35f);
    float thunder = s.frontKind == THUNDERY ? ramp(0.2f, 0.7f, front) : 0;
    float hail = thunder * ramp(0.93f, 1, s.frontPower) * ramp(0.55f, 0.8f, front);
    float ice = s.frontKind == ICY ? 1 : 0;
    float heat = 0;
    float fog = ramp(0.56f, 0.72f, s.moist) * ramp(0.3f, -0.15f, up) * ramp(0.35f, 0.15f, fabsf(s.wind)) * (falls > 0.05f ? 0 : 1) * (0.5f + 0.5f * winter);
    if (forced) {
      const float on = ramp(0, 0.08f, s.askedFor);
      falls = gale = thunder = hail = ice = fog = 0;
      cloud = 0.05f;
      switch (s.asked) {
        case SOME_CLOUDS: cloud = 0.5f; break;
        case OVERCAST: cloud = 0.95f; break;
        case FOG: cloud = 0.3f, fog = 1; break;
        case LIGHT_RAIN: cloud = 0.8f, falls = 0.2f; break;
        case RAIN: cloud = 1, falls = 0.9f, gale = 0.6f; break;
        case THUNDERSTORM: cloud = 1, falls = 0.95f, gale = 0.75f, thunder = 1; break;
        case HAIL: cloud = 1, falls = 0.4f, gale = 0.5f, thunder = 0.6f, hail = 1; break;
        case FREEZING_RAIN: cloud = 1, falls = 0.55f, ice = 1, heat = -1 - usual(t); break;
        case SNOW: cloud = 0.9f, falls = 0.5f, heat = -5 - usual(t); break;
        case BLIZZARD: cloud = 1, falls = 1, gale = 1.3f, heat = -8 - usual(t); break;
        case GALE: cloud = 0.6f, gale = 1.45f; break;
        case HEAT_WAVE: heat = 33 - usual(t); break;
        case FROST: heat = -9 - usual(t); break;
        case DROUGHT: heat = 4; break;
      }
      falls *= on, gale *= on, thunder *= on, hail *= on;
    }
    const float quick = DT / 0.035f;
    s.cloud += (clamp(cloud, 0, 1) - s.cloud) * quick;
    s.fog += (fog - s.fog) * DT / 0.06f;
    s.thunder += (thunder - s.thunder) * quick;
    s.hail += (hail - s.hail) * quick;

    // Temperature
    const float goal = usual(t) + s.warm + 2.8f * clamp(settled, -1, 2) * (winter < 0.5f ? 1 : -0.7f) +
                       (up > 0 ? 6.5f * up - 2 : 2.6f * up - 2) * (1 - 0.6f * s.cloud) - 3 * front + (forced ? heat : 0);
    s.temp += (goal - s.temp) * DT / (forced ? 0.02f : 0.11f);

    const bool frozen = s.temp < 0.6f;
    const float icy = ice > 0 && s.temp < 3 ? 1 : 0;
    if ((s.asked == SNOW || s.asked == BLIZZARD) && !frozen) falls = 0;  // it has to get cold first
    s.rain += ((frozen && !icy ? 0 : falls * (1 - icy)) - s.rain) * quick;
    s.snow += ((frozen && !icy ? falls : 0) - s.snow) * quick;
    s.glaze += (falls * icy - s.glaze) * quick;

    // It blows from the left more often than from the right.
    if (random.chance(DT * 1.4f)) s.windGoal = random(0.05f, 0.42f) * (random.chance(0.7f) ? 1 : -1);
    const float side = s.windGoal < 0 ? -1 : 1;
    s.wind += (s.windGoal + side * gale - s.wind) * DT / 0.05f;
    s.gust *= 1 - DT / 0.035f;
    s.push *= 1 - DT / 0.03f;
    s.scare = most(0, s.scare - DT / 0.12f);

    // Things to look at
    const bool shower = s.rain > 0.02f && s.rain < 0.45f && s.cloud < 0.85f || s.rainbow > 0.05f && s.cloud < 0.6f && s.sinceRain < 0.12f;
    const float bow = shower && up > 0.08f && up < 0.62f && hashed(s.tick / 40) < 0.45f ? 1 : 0;
    if (bow > 0 && s.rainbow < 0.5f && s.rainbow + DT / 0.05f >= 0.5f) tell(RAINBOW);
    s.rainbow = clamp(s.rainbow + (bow > 0 ? DT / 0.05f : -DT / 0.06f), 0, 1);
    if (s.tick % TICKS == 0 && t > 0.55f && random.chance(0.05f) && s.cloud < 0.4f) s.aurora = 1.5f, tell(NORTHERN_LIGHTS);
    if (up > -0.05f || s.cloud > 0.7f) s.aurora = most(0, s.aurora - DT / 0.05f);

    if (s.thunder > 0.3f && random.chance(DT * 45 * s.thunder)) lightning();
  }

  static float usual(float season) { return 9.5f - 11 * cosf(TAU * (season - 0.87f)); }  // degrees at this time of year

  void lightning() {
    bolt.count++;
    bolt.tree = s.count > 30 && random.chance(0.0035f * ramp(40, 200, height));
    bolt.x = random(-80, 80), bolt.y = random(-10, 40);
    if (bolt.tree) return strike();
    // Dry grass burns, and what is in it.
    if (s.grass < 0.3f && s.top < 0.16f && s.cover < 0.02f && s.fire <= 0 && random.chance(0.03f)) {
      s.fire = 0.5f;
      bolt.y = 0;
      tell(GRASS_FIRE);
    }
  }

  void strike() {
    int tip = 0;
    for (int i = 1; i < s.count; i++)
      if (at[i].y > at[tip].y) tip = i;
    bolt.x = at[tip].x, bolt.y = at[tip].y;
    tell(STRUCK);
    s.health *= random(0.55f, 0.9f);
    s.hurt[OF_LIGHTNING] += 0.6f;
    s.rot = least(1, s.rot + 0.12f);
    // It kills everything above some fork, and leaves a scar down to the ground.
    int from = tip;
    const float stop = at[tip].y * random(0.45f, 0.9f);
    while (s.nodes[from].parent > 0 && at[from].y > stop) from = s.nodes[from].parent;
    for (int i = from; i >= 0; i = s.nodes[i].parent) s.nodes[i].flags |= Node::SCAR;
    kill(from);
    if (s.beetles < 0.05f) s.beetles = 0.05f;
    changes++;
  }

  // -------------------------------------------------------------------------------------------
  // Ground

  void doGround() {
    const float sunlight = light(), warm = most(0, s.temp);
    const float melt = s.cover > 0 ? least(s.cover, DT * (0.05f * warm + 0.35f * sunlight + s.rain * 0.4f)) : 0;
    s.cover = clamp(s.cover - melt + s.snow * DT * 2.4f, 0, 1.5f);
    if (s.cover > 1 && s.snow > 0.05f && s.cover - s.snow * DT * 2.4f <= 1) tell(BIG_SNOW);
    s.top += melt * 0.22f + (s.rain + 0.7f * s.glaze + 0.3f * s.hail) * DT * 0.95f;
    s.top -= DT * s.top * (0.035f + 0.42f * sunlight * (0.3f + warm / 22) * (1 + 0.4f * fabsf(s.wind)));
    const float sinks = most(0, s.top - 0.42f) * DT * 0.8f;
    s.top = clamp(s.top - sinks, 0, 1);
    s.deep = clamp(s.deep + sinks * 0.8f - DT * 0.03f * s.deep, 0, 1);

    s.sinceRain = s.rain + s.snow + s.glaze > 0.03f ? 0 : s.sinceRain + DT;
    if (!s.dry && s.top < 0.13f && s.deep < 0.5f && s.sinceRain > 1.5f) s.dry = true, tell(DRY);
    if (s.dry && s.top > 0.4f) s.dry = false, tell(DRY_OVER);

    // Grass turns green with water and warmth, and yellow without.
    const float green = clamp(s.top * 2.2f, 0, 1) * (0.55f + 0.45f * ramp(2, 11, s.temp)) * (1 - s.burnt);
    s.grass += (green - s.grass) * DT / (green > s.grass ? 1.6f : 2.2f);
    s.burnt = most(0, s.burnt - DT / 9);
    const float t = season();
    const float blooms = ramp(0.03f, 0.14f, t) * ramp(0.55f, 0.36f, t) * ramp(0.15f, 0.45f, s.top) * (1 - s.burnt) * (s.deerStays > 0 ? 0.6f : 1);
    s.meadow += (blooms - s.meadow) * DT / 1.2f;

    // Leaves rot and feed the tree.
    const float rots = s.litter * DT * 0.2f * ramp(0, 14, s.temp) * (0.3f + s.top);
    s.litter = most(0, s.litter - rots);
    s.food = clamp(s.food + rots * 0.45f - DT * 0.02f * s.food, 0, 1);

    constexpr float FORGETS = DT / (20 * DAYS);
    s.parched += (most(0, 0.34f - s.top) * (t < 0.55f) - s.parched) * FORGETS;
    s.frosted += ((t > 0.08f && t < 0.26f ? ramp(4, -4, s.temp) : 0) - s.frosted) * FORGETS;
    s.browsed += (s.deer - s.browsed) * FORGETS;

    if (s.fire > 0) {
      s.fire -= DT * (1 + 9 * s.rain);
      s.burnt = least(1, s.burnt + DT * 3);
      s.grass = most(0, s.grass - DT * 2);
      s.meadow = 0, s.litter *= 1 - 4 * DT, s.food = least(1, s.food + 0.2f * DT);
      for (Sprout &p : s.sprouts)
        if (random.chance(DT * 5)) p.size = 0;
      // The bark of a thick trunk saves it.
      const float bark = s.count ? s.nodes[0].width / 256.0f : 0;
      const float harm = DT * 1.6f * ramp(11, 3, bark);
      s.health -= harm, s.hurt[OF_FIRE] += harm;
      s.beetles *= 1 - 2 * DT, s.mice *= 1 - 2 * DT;
    }
  }

  // -------------------------------------------------------------------------------------------
  // The tree

  void plant(const Genes &g, int base, float size) {
    s.genes = g;
    s.base = (int8_t)base;
    s.born = s.tick;
    s.alive = true;
    s.deadFor = 0;
    s.count = 0;
    s.sap = 0.8f, s.sugar = 0.6f, s.health = 0.85f, s.root = 0.12f, s.rot = 0;
    s.leaf = 0, s.turn = 0, s.held = 1;
    s.resting = true;
    s.flowers = s.bloom = s.pollinated = s.nuts = 0;
    s.load = s.ice = 0;
    s.tallest = 60;
    s.blossomed = false;
    s.beetles = 0;
    s.nestAt = s.hollowAt = -1, s.hollow = 0;
    for (float &h : s.hurt) h = 0;
    const int first = 1 + (int)(size * 5);
    for (int i = 0; i < first; i++) add(i - 1, {random(-0.12f, 0.12f), 1, random(-0.1f, 0.1f)}, Node::MAIN, 4 + 1.5f * size);
    for (int i = 0; i < s.count; i++) s.nodes[i].grown = 255;
    locate();
    thicken();
    changes++;
  }

  int add(int parent, Vec dir, uint8_t flags, float len) {
    if (s.count >= NODES) return -1;
    dir = unit(dir);
    Node &n = s.nodes[s.count];
    n = {};
    n.parent = (int16_t)parent;
    n.dx = (int8_t)(dir.x * 127), n.dy = (int8_t)(dir.y * 127), n.dz = (int8_t)(dir.z * 127);
    n.len = (uint8_t)clamp(len * 16, 16, 255);
    n.width = 200;
    n.flags = flags;
    n.whole = 255, n.light = 200;
    n.grain = (uint8_t)random.next();
    at[s.count] = (parent < 0 ? Vec{0, 0, 0} : at[parent]) + dir * len;
    return s.count++;
  }

 public:
  void locate() {
    height = left = right = 0;
    leafy = 0;
    for (int i = 0; i < s.count; i++) {
      const Node &n = s.nodes[i];
      const float l = n.len / 16.0f * (0.15f + 0.85f * n.grown / 255.0f) / 127;
      at[i] = (n.parent < 0 ? Vec{0, 0, 0} : at[n.parent]) + Vec{n.dx * l, n.dy * l, n.dz * l};
      height = most(height, at[i].y);
      if (at[i].x < left) left = at[i].x;
      if (at[i].x > right) right = at[i].x;
      leafy += bears(n);
    }
  }
  // Leaves only grow on young or thin wood.
  static bool bears(const Node &n) { return (n.age < 3 || n.width < 480) && n.width < 4 * 256 && !n.is(Node::DEAD | Node::STUB); }
  // The same, but with the leaves that wither on a tree that has died.
  bool shows(Node n) const {
    if (!s.alive && s.leaf > 0) n.flags &= ~Node::DEAD;
    return bears(n);
  }

 private:
  // Room to work things out for each node, for one step at a time.
  float main[NODES], side[NODES], sum[NODES], share[NODES];
  int16_t many[NODES];
  bool hasMain[NODES], hasSide[NODES], gone[NODES];
  // How much shade there is, in cells of 8 pixels.
  static constexpr int GX = 24, GY = 30, GZ = 16;
  static constexpr float CELL = 8;
  uint8_t shade[GY][GZ][GX];

  static int cellX(float x) { return (int)clamp(x / CELL + GX / 2, 0, GX - 1); }
  static int cellY(float y) { return (int)clamp(y / CELL, 0, GY - 1); }
  static int cellZ(float z) { return (int)clamp(z / CELL + GZ / 2, 0, GZ - 1); }
  float lightAt(Vec p) const { return clamp(1.1f - shade[cellY(p.y)][cellZ(p.z)][cellX(p.x)] / 46.0f, 0, 1); }

  void castShade() {
    memset(shade, 0, sizeof shade);
    static constexpr uint8_t DARK[] = {4, 3, 2, 1, 1};  // 1/46, for each layer further down
    for (int i = 0; i < s.count; i++) {
      if (!bears(s.nodes[i])) continue;
      const int x = cellX(at[i].x), y = cellY(at[i].y), z = cellZ(at[i].z);
      for (int d = 0; d < 5 && d <= y; d++)
        for (int k = z - d < 0 ? 0 : z - d; k <= z + d && k < GZ; k++)
          for (int c = x - d < 0 ? 0 : x - d; c <= x + d && c < GX; c++) {
            uint8_t &v = shade[y - d][k][c];
            if (v < 240) v += DARK[d];
          }
    }
  }

  // Where it gets lighter.
  Vec towardsLight(Vec p) const {
    const int x = cellX(p.x), y = cellY(p.y), z = cellZ(p.z);
    auto dark = [&](int cx, int cy, int cz) {
      return (float)shade[cy < 0 ? 0 : cy >= GY ? GY - 1 : cy][cz < 0 ? 0 : cz >= GZ ? GZ - 1 : cz][cx < 0 ? 0 : cx >= GX ? GX - 1 : cx];
    };
    const Vec d = {dark(x - 1, y, z) - dark(x + 1, y, z), dark(x, y - 1, z) - dark(x, y + 1, z), dark(x, y, z - 1) - dark(x, y, z + 1)};
    const float l = sqrtf(dot(d, d));
    return l > 1 ? d * (1 / l) : Vec{0, 0, 0};
  }

  void doTree() {
    const float t = season(), size = least(1.3f, this->size());
    // Snow stays on leaves much better than on bare twigs, and wind blows it off.
    const float carries = 0.35f + 0.65f * leafage();
    s.load += s.snow * DT * 3.4f * carries;
    s.load -= s.load * DT * (0.9f + 2.5f * most(0, s.temp) * 0.2f + 4 * light() * (s.temp > -3) + 5 * ramp(0.5f, 1.2f, fabsf(air())));
    s.load = clamp(s.load, 0, 1);
    s.ice = clamp(s.ice + s.glaze * DT * 3.2f - s.ice * DT * (0.3f + 1.6f * most(0, s.temp - 0.5f)), 0, 1);

    if (!s.alive) return beDead();
    if (!s.count) return;

    // Water. Deep roots reach what the sun cannot dry out, but the large crown needs more.
    const float leaves = leafy ? leafage() * wholeness : 0;
    const float wants = 0.1f + leaves * light() * (0.35f + most(0, s.temp) / 20) * (0.45f + 0.6f * size) * 2.1f;
    const float gets = (s.temp > 0 ? 1 : 0.35f) * (s.top * 0.55f + s.deep * (0.15f + 0.75f * s.root)) * 1.35f;
    s.sap += (clamp(gets / wants, 0, 1) - s.sap) * DT / 0.5f;
    const float drinks = DT * 0.115f * least(wants, gets) * (0.3f + 0.7f * size);
    const float fromDeep = s.deep * s.root / (s.deep * s.root + s.top + 0.01f);
    s.deep = most(0, s.deep - drinks * fromDeep), s.top = most(0, s.top - drinks * (1 - fromDeep));
    s.root = clamp(s.root + DT * (0.006f + 0.045f * (1 - s.sap)) * (0.5f + s.genes[ROOTS]) * s.sugar * (1.1f - s.root), 0, 1);

    // Sugar
    const float warm = ramp(1, 17, s.temp) * ramp(41, 29, s.temp);
    const float makes = 0.565f * leaves * light() * warm * s.sap * (0.55f + 0.45f * s.food) * (1 - 0.3f * s.beetles);
    const float upkeep = (0.008f + 0.018f * ramp(-2, 24, s.temp)) * (0.75f + 0.38f * size + 0.10f * s.genes[ROOTS] + 0.14f * s.genes[GUARDED]) * (1 + 0.4f * s.rot);
    s.sugar = clamp(s.sugar + DT * (makes - upkeep), 0, 1);
    s.food = most(0, s.food - DT * 0.022f * leaves * size);

    // Health follows from all that, slowly.
    const float fit = clamp(1.7f * s.sugar + (leafy ? 0.1f * ramp(0, 0.06f, s.sugar) : 0), 0, 1) * (0.25f + 0.75f * s.sap);
    const float better = fit - s.health;
    s.health += better * DT / (better > 0 ? 9 : 11);
    if (s.sugar < 0.2f) s.hurt[OF_HUNGER] += DT * 0.2f;
    if (s.sap < 0.4f) s.hurt[OF_THIRST] += DT * 0.5f;
    const float bitten = DT * 0.085f * s.beetles;
    s.health -= bitten, s.hurt[OF_BEETLES] += bitten * 5;
    // Heartwood decays in the end, faster through wounds.
    const float years = (s.tick - s.born) / (float)YEAR;
    const float decay = DT * (0.0001f + 0.0011f * ramp(80, 270, years));
    s.rot = clamp(s.rot + decay - DT * 0.0006f * s.health * (s.rot > 0.1f), 0, 1);
    const float worn = DT * 0.034f * ramp(0.55f, 1, s.rot);
    s.health -= worn, s.hurt[OF_AGE] += worn * 6 + DT * 0.02f * ramp(150, 300, years);
    for (float &h : s.hurt) h *= 1 - DT / 26;
    if (s.health < 0.03f) return die();

    doLeaves(t);
    doNuts(t);

    // Young shoots stretch.
    bool longer = false;
    for (int i = 0; i < s.count; i++)
      if (s.nodes[i].grown < 255) {
        s.nodes[i].grown = (uint8_t)least(255, s.nodes[i].grown + 4);
        longer = true;
      }
    if (longer) {
      locate();
      if (s.tick % 6 == 0) changes++;
    }

    if (fabsf(air()) > 0.62f || s.load > 0.25f || s.ice > 0.2f) strain();
  }

  void doLeaves(float t) {
    if (s.resting) {
      if (t > 0.8f || t < 0.5f) s.warmth += DT * most(0, s.temp - 4);
      if (s.warmth > 8.5f - 5 * s.genes[EARLY] && t < 0.6f || t > 0.2f && t < 0.45f) {
        s.resting = false;
        s.leaf = s.turn = 0, s.held = 1, s.bloom = 0, s.pollinated = 0;
        for (int i = 0; i < s.count; i++) s.nodes[i].whole = 255;
        wholeness = 1;
      }
      return;
    }
    const float before = s.leaf + s.held;
    if (s.leaf < 1 && s.turn < 0.1f) s.leaf = least(1, s.leaf + DT * 0.75f * ramp(2, 13, s.temp));
    // Short days and cold turn them. So does thirst, but then it is the edges that go brown first.
    if (t > 0.46f && t < 0.97f) s.turn = least(1, s.turn + DT * 0.42f * ramp(0.46f, 0.6f, t) * (1 + ramp(9, 0, s.temp)));
    else if (s.sap < 0.25f && t > 0.2f) s.turn = least(0.75f, s.turn + DT * 0.12f);
    else if (t > 0.1f && t < 0.45f) s.turn = most(0, s.turn - DT * 0.05f);
    const float gale = ramp(0.35f, 1.3f, fabsf(air()));
    const float falls = s.turn > 0.5f ? DT * (0.22f * ramp(0.5f, 1, s.turn) + 1.8f * gale + 0.5f * ramp(1, -4, s.temp)) : DT * 0.02f * gale;
    const float drop = s.held * falls * (s.leaf > 0.3f ? 1 : 0);
    s.held -= drop;
    s.litter = least(1.5f, s.litter + drop * least(1, size()) * 0.9f);
    if (s.temp < -1.5f && s.turn < 0.4f && s.leaf > 0.1f) {  // young leaves freeze
      for (int i = 0; i < s.count; i++)
        if (random.chance(DT * 2)) s.nodes[i].whole = (uint8_t)(s.nodes[i].whole * 0.7f);
      changes += s.tick % 8 == 0;
    }
    if (s.hail > 0.2f) {
      for (int i = 0; i < s.count; i++)
        if (random.chance(DT * 3 * s.hail)) s.nodes[i].whole = (uint8_t)(s.nodes[i].whole * 0.8f);
      changes += s.tick % 4 == 0;
    }
    if (s.held < 0.03f || t > 0.94f && s.held < 0.2f) {
      s.resting = true;
      s.leaf = 0, s.held = 1, s.turn = 0, s.warmth = 0;
      changes++;
    }
    if ((int)(before * 40) != (int)((s.leaf + s.held) * 40)) changes++;
  }

  void doNuts(float t) {
    // It opens its flowers when the leaves are half out. How many was decided the autumn before.
    if (!s.resting && s.flowers > 0 && s.leaf > 0.25f && s.bloom < 2 && t < 0.6f) {
      const float before = s.bloom;
      s.bloom = least(2, s.bloom + DT * (s.bloom < 1 ? 1.3f : 0.55f));
      if (before < 0.5f && s.bloom >= 0.5f && !s.blossomed && s.flowers > 0.12f) s.blossomed = true, tell(FIRST_BLOSSOM);
      if (s.temp < 0) {
        const float killed = s.flowers * DT * 9;
        if (s.flowers > 0.15f && s.flowers - killed <= 0.15f) tell(LATE_FROST);
        s.flowers -= killed;
      }
      s.pollinated = least(1, s.pollinated + DT * 2.2f * s.beesOut * (1 - s.pollinated) + DT * 0.03f);
      if ((int)(before * 12) != (int)(s.bloom * 12)) changes++;
      if (s.bloom >= 2) {
        s.nuts = s.flowers * s.pollinated;
        s.flowers = 0;
      }
    }
    if (s.nuts > 0) {
      if (t < 0.5f) {
        s.sugar = most(0, s.sugar - DT * 0.03f * s.nuts);
        if (s.sugar < 0.22f || s.sap < 0.3f) s.nuts = most(0, s.nuts - DT * 0.35f);
      } else {
        const float drop = s.nuts * DT * (0.35f + 1.5f * ramp(0.4f, 1.2f, fabsf(air()))) * ramp(0.5f, 0.56f, t);
        s.nuts -= drop;
        s.groundNuts += drop * crop();
        if (s.nuts < 0.02f) s.groundNuts += s.nuts * crop(), s.nuts = 0, changes++;
        if (s.tick % 12 == 0) changes++;
      }
    }
  }

  // Wind, snow and ice pull at every branch. The weakest goes first.
  void strain() {
    const float blowing = air(), force = blowing * blowing * (0.3f + 0.7f * leafage());
    for (int i = 0; i < s.count; i++) many[i] = 0;
    for (int i = s.count - 1; i >= 0; i--) {
      many[i]++;
      if (s.nodes[i].parent >= 0) many[s.nodes[i].parent] += many[i];
    }
    int weakest = -1;
    float worst = 1;
    for (int i = 1; i < s.count; i++) {
      const Node &n = s.nodes[i];
      if (n.is(Node::STUB) || many[i] < 3) continue;
      const float w = n.width / 256.0f;
      const float lies = 1 - fabsf(n.dy / 127.0f) * 0.75f;
      const float pull = many[i] * (force * (0.35f + at[i].y / 260) + (s.load * (0.5f + leafage()) * 1.15f + s.ice * 0.95f) * lies);
      float strength = w * w * w * 0.7f * (0.7f + 0.9f * n.grain / 255.0f) + 1.4f * w * w;
      if (n.is(Node::DEAD)) strength *= 0.35f;
      if (n.is(Node::SCAR)) strength *= 0.75f;
      strength *= 1 - 0.45f * s.rot;
      if (pull > worst * strength) worst = pull / strength, weakest = i;
    }
    if (weakest < 0 || !random.chance(0.35f)) return;
    const int cause = s.nodes[weakest].is(Node::DEAD) ? 3 : s.ice > 0.2f ? 2 : s.load > 0.25f ? 1 : 0, lost = many[weakest];
    if (lost > 12) {
      tell(LIMB_LOST, cause, lost);
      s.rot = least(1, s.rot + 0.0004f * lost);
      const float harm = 0.35f * lost / s.count;
      s.health -= harm, s.hurt[OF_STORMS] += harm * 2;
    }
    breakOff(weakest);
  }

  // The branch from there on falls down.
  void breakOff(int from) {
    memset(gone, 0, sizeof gone);
    gone[from] = true;
    fallenCount = 0;
    wholeTree = from == 0;
    const bool leaves = leafage() > 0.3f && !s.nodes[from].is(Node::DEAD);
    for (int i = from + 1; i < s.count; i++) gone[i] = s.nodes[i].parent >= from && gone[s.nodes[i].parent];
    // If that is too much to show, the thinnest twigs are left out.
    int thin = 0;
    for (int all = FALLEN + 1; all > FALLEN; thin = thin ? thin * 9 / 8 : 200) {
      all = 0;
      for (int i = from; i < s.count; i++) all += gone[i] && s.nodes[i].width >= thin;
      if (all <= FALLEN) break;
    }
    for (int i = from; i < s.count; i++) {
      const Node &n = s.nodes[i];
      if (gone[i] && n.width >= thin && fallenCount < FALLEN)
        fallen[fallenCount++] = {n.parent < 0 ? Vec{0, 0, 0} : at[n.parent], at[i], n.width / 256.0f, leaves && bears(n)};
    }
    fallCount++;
    const int parent = s.nodes[from].parent;
    if (parent > 0) s.nodes[parent].flags |= Node::SCAR;  // the foot has one only from lightning, which is how View knows
    if (from && s.nodes[from].width > 2.4f * 256) {  // a stub of it stays
      gone[from] = false;
      s.nodes[from].flags |= Node::DEAD | Node::STUB;
      s.nodes[from].len = (uint8_t)(s.nodes[from].len * 0.55f);
    }
    sweep();
  }

  void sweep() {  // takes out the nodes that are gone
    int to = 0;
    int nest = -1, hollow = -1;
    for (int i = 0; i < s.count; i++) {
      if (gone[i]) continue;
      if (i == s.nestAt) nest = to;
      if (i == s.hollowAt) hollow = to;
      many[i] = (int16_t)to;
      Node n = s.nodes[i];
      if (n.parent >= 0) n.parent = many[n.parent];
      s.nodes[to++] = n;
    }
    if (s.nestAt >= 0 && nest < 0) s.nestAge = 0, tell(NEST_LOST, 1);
    if (s.hollowAt >= 0 && hollow < 0) s.hollow = 0, s.owl = 0;
    s.nestAt = (int16_t)nest, s.hollowAt = (int16_t)hollow;
    s.count = (int16_t)to;
    locate();
    changes++;
  }

  void kill(int from) {  // all of it from there on
    memset(gone, 0, sizeof gone);
    for (int i = from; i < s.count; i++)
      if (i == from || s.nodes[i].parent >= from && gone[s.nodes[i].parent]) gone[i] = true, s.nodes[i].flags |= Node::DEAD;
  }

  void thicken() {  // so that each branch can feed what grows on it
    constexpr float E = 2.4f;
    for (int i = 0; i < s.count; i++) sum[i] = 0;
    for (int i = s.count - 1; i >= 0; i--) {
      Node &n = s.nodes[i];
      const float w = powf(sum[i] + 0.8f, 1 / E) * 256;
      if (!n.is(Node::DEAD) && w > n.width) n.width = (uint16_t)least(w, 30 * 256);
      if (n.parent >= 0) sum[n.parent] += powf(n.width / 256.0f, E) * (n.is(Node::DEAD) ? 0.7f : 1);
    }
  }

  void everyDay() {
    if (s.alive && s.count) {
      gauge();
      const float t = season();
      if (s.leaf > 0.6f && s.turn < 0.2f && t < 0.46f) grow();
      if (s.nodes[0].width > 0) thicken();
      dropDead();
    }
    growSprouts();
  }

  // What light each twig gets, and how whole the leaves are.
  float wholeness = 1;
  void gauge() {
    castShade();
    float all = 0;
    int n = 0;
    for (int i = 0; i < s.count; i++) {
      s.nodes[i].light = (uint8_t)(255 * lightAt(at[i]));
      if (bears(s.nodes[i])) all += s.nodes[i].whole, n++;
    }
    wholeness = n ? all / n / 255 : 1;
  }

  // The trunk stays bare up to here. What grows out of it further down is given up while it is thin.
  float bare() const { return height > 45 ? height * 0.21f : 0; }
  bool isLow(int i) const {
    const Node &n = s.nodes[i];
    return n.order() == 1 && !n.is(Node::MAIN | Node::STUB) && !s.nodes[n.parent].order() && at[n.parent].y < bare();
  }

  void grow() {
    // Light is summed up from the twigs to the trunk, and what there is to spend is handed out from the trunk to the twigs.
    for (int i = 0; i < s.count; i++) main[i] = side[i] = 0, hasMain[i] = hasSide[i] = false;
    for (int i = 1; i < s.count; i++) {
      const Node &n = s.nodes[i];
      (n.is(Node::MAIN) ? hasMain : hasSide)[n.parent] = true;
    }
    const float low = bare();
    auto sideBud = [&](int i) {
      const Node &n = s.nodes[i];
      return !hasSide[i] && !n.is(Node::DEAD) && (n.order() || at[i].y > low) && (i > 2 || s.count < 12) && (n.age < 1 || n.light > 130 && (n.width < 700 || s.count < 80) || n.is(Node::SCAR) && n.light > 90);
    };
    float budget = 0;
    for (int i = s.count - 1; i >= 0; i--) {
      const Node &n = s.nodes[i];
      if (n.is(Node::DEAD)) {
        sum[i] = 0;
        continue;
      }
      const float light = n.light / 255.0f;
      if (!hasMain[i]) main[i] += light, budget += light;
      if (sideBud(i)) side[i] += light * 0.8f, budget += light * 0.8f;
      sum[i] = main[i] + side[i];
      if (n.parent >= 0) (n.is(Node::MAIN) ? main : side)[n.parent] += sum[i];
    }
    const float spare = clamp((s.sugar - 0.22f) * 2.2f, 0, 1) * (0.3f + 0.7f * s.sap) * (0.6f + 0.4f * s.food);
    share[0] = budget * mix(0.72f, 0.28f, least(1, size() * 1.3f)) * spare;
    s.sugar -= 0.028f * spare * (1.2f - 0.4f * least(1, size()));
    const int count = s.count;
    const float tower = mix(0.5f, 0.57f, s.genes[TOWER]);
    const float limit = mix(178, 214, s.genes[TOWER]) * (0.88f + 0.12f * s.root);
    for (int i = 0; i < count; i++) {
      const Node n = s.nodes[i];
      if (n.is(Node::DEAD)) {
        share[i] = main[i] = side[i] = 0;
        continue;
      }
      const float all = tower * main[i] + (1 - tower) * side[i];
      if (i) {  // what its parent has left for it; there main and side are shares by now
        const int p = n.parent;
        share[i] = n.is(Node::MAIN) ? main[p] : side[p] * sum[i];
      }
      const float forMain = all > 0 ? share[i] * tower * main[i] / all : 0;
      const float forSide = all > 0 ? (share[i] - forMain) / most(side[i], 0.001f) : 0;  // for each unit of light
      const bool bud = sideBud(i);
      main[i] = forMain, side[i] = forSide;
      // Water hardly gets further up than this, and there is no room further out.
      const float out = (at[i].x + s.base) / 86, high = most(0, at[i].y - 0.55f * limit) / (0.46f * limit);
      const float room = ramp(1.08f, 0.72f, sqrtf(out * out + high * high)) * ramp(62, 44, fabsf(at[i].z));
      if (!hasMain[i]) shoot(i, true, forMain * room);
      if (bud) shoot(i, false, forSide * n.light / 255 * 0.8f * room);
    }
    locate();
    changes++;
    if (height > s.tallest + 30) tell(TALLER, 0, (int)((s.tallest = (uint16_t)height) * 0.45f));
  }

  void shoot(int from, bool straight, float vigor) {
    const Node n = s.nodes[from];
    int pieces = (int)(least(vigor, 1.8f) + random());
    if (s.count > NODES - 60) pieces = 0;
    const int order = n.order() + !straight;
    Vec dir = {n.dx / 127.0f, n.dy / 127.0f, n.dz / 127.0f};
    int last = from;
    for (int k = 0; k < pieces; k++) {
      Vec d = dir;
      if (!straight && !k) {  // out to the side, each further round the branch than the one before
        const float open = mix(0.62f, 1.12f, s.genes[SPREAD]) + 0.12f * random.bell();
        const float round = 2.4f * from + n.grain * 0.004f;
        const Vec a = unit(cross(dir, fabsf(dir.y) > 0.9f ? Vec{1, 0, 0} : Vec{0, 1, 0})), b = cross(dir, a);
        d = dir * cosf(open) + (a * cosf(round) + b * sinf(round)) * sinf(open);
        d.z *= 0.8f;
      }
      const float up = order == 0 ? 0.2f : 0.07f;
      d = d + towardsLight(at[last]) * 0.2f + Vec{0.15f * random.bell(), up + 0.09f * random.bell(), 0.13f * random.bell()};
      d.x += 0.05f * s.windGoal * (at[last].y / 100);  // it leans away from the wind
      d = unit(d);
      const float len = (order == 0 ? random(5.4f, 7.4f) : random(4.4f, 6.4f)) * clamp(0.55f + s.count / 60.0f, 0, 1);
      const int i = add(last, d, (uint8_t)((straight || k ? Node::MAIN : 0) | (order > 14 ? 14 : order) * Node::ORDER), len);
      if (i < 0) return;
      last = i, dir = d;
    }
  }

  // Dead twigs fall one by one. A low limb goes at once, or it would stand in front of the trunk.
  void dropDead() {
    for (int i = 1; i < s.count; i++)
      if (s.nodes[i].is(Node::DEAD) && isLow(i)) return breakOff(i);
    for (int i = s.count - 1; i > 0; i--) {
      const Node &n = s.nodes[i];
      if (n.is(Node::DEAD) && !n.is(Node::STUB) && !s.nodes[n.parent].is(Node::DEAD) && random.chance(n.width < 500 ? 0.25f : 0.03f)) {
        breakOff(i);
        return;
      }
    }
  }

  void everyYear() {
    for (Sprout &p : s.sprouts)
      if (p.size > 0 && p.days < 250) p.days++;
    if (s.stump.width > 0 && (s.stump.age += 1) > 22) s.stump.width = 0, changes++;
    s.bees = clamp(s.bees * 0.55f + 0.5f * s.meadow + (s.blossomed ? 0.18f : 0.05f) + s.forage * 0.25f, 0.06f, 1);
    s.forage = 0;
    if (!s.alive || !s.count) return;
    gauge();
    // Twigs that get too little light die, more of them the more there are. A limb dies when hardly any are left on it.
    for (int i = 0; i < s.count; i++) sum[i] = 0, many[i] = 0, gone[i] = false;
    for (int i = s.count - 1; i >= 0; i--) {
      Node &n = s.nodes[i];
      if (bears(n)) sum[i] += n.light / 255.0f, many[i]++;
      if (n.parent >= 0) sum[n.parent] += sum[i], many[n.parent] = (int16_t)(many[n.parent] + many[i]);
    }
    const float needs = 0.16f + 0.4f * ramp(0.5f, 1, s.count / (float)NODES) + 0.25f * (1 - s.health);
    for (int i = 1; i < s.count; i++) {
      Node &n = s.nodes[i];
      if (gone[n.parent]) {
        gone[i] = true;
        continue;
      }
      const float light = many[i] ? sum[i] / many[i] : 0;
      const bool low = isLow(i) && many[i] * 2 < many[0];  // but not if it is most of the tree
      const bool poor = n.age >= 2 && (!many[i] || low || light < needs * (1 - ramp(3, 16, many[i])) * (0.6f + 0.5f * n.grain / 255.0f) && random.chance(0.7f));
      if (!poor || n.is(Node::DEAD)) continue;
      if (many[i] < 9 && !low) gone[i] = true;
      else {
        for (int k = i; k < s.count; k++)
          if (k == i || s.nodes[k].parent >= i && s.nodes[s.nodes[k].parent].is(Node::DEAD)) s.nodes[k].flags |= Node::DEAD;
      }
    }
    sweep();
    for (int i = 0; i < s.count; i++)
      if (s.nodes[i].age < 255) s.nodes[i].age++;
    // How much it will blossom depends on what it has left. A rich crop makes for a poor one the next time.
    s.flowers = ramp(60, 260, (float)s.count) * ramp(0.26f, 0.62f, s.sugar) * (0.5f + 0.5f * s.genes[GENEROUS]) * random(0.6f, 1.2f);
    if (s.flowers > 1) s.flowers = 1;
    s.bloom = 0;
  }

  void die() {
    int why = 0;
    for (int i = 1; i < CAUSES; i++)
      if (s.hurt[i] > s.hurt[why]) why = i;
    tell(DIED, why, (int)age());
    s.alive = false;
    s.deadFor = 0;
    s.nuts = s.flowers = 0;
    for (int i = 0; i < s.count; i++) s.nodes[i].flags |= Node::DEAD;
    s.turn = 1;
    changes++;
  }

  void beDead() {
    s.deadFor += DT;
    if (s.count) {
      s.held = most(0, s.held - DT * 0.4f);
      if (s.leaf > 0 && s.held < 0.03f) s.leaf = 0, changes++;
      if (s.tick % 16 == 0 && s.leaf > 0) changes++;
      if (s.tick % 24 == 0) dropDead();
      if (fabsf(air()) > 0.62f || s.load > 0.25f) strain();
      if (!s.count) return;
      const float stands = s.nodes[0].width > 1500 ? 26 : 6;  // days
      if (s.deadFor > stands && random.chance(DT * (0.06f + 0.8f * ramp(0.5f, 1.2f, fabsf(air()))))) {
        s.stump = {(float)s.base, s.nodes[0].width / 256.0f, 0, (int8_t)(air() < 0 ? -1 : 1), least(70, height * 0.45f)};
        if (s.stump.width < 4) s.stump.width = 0;
        breakOff(0);
        tell(FELL);
        s.count = 0;
        s.nestAt = s.hollowAt = -1, s.hollow = 0, s.owl = 0;
        s.food = least(1, s.food + 0.3f);
        locate();
      }
      return;
    }
    // Now there is light for the seedlings.
    int best = -1;
    for (int i = 0; i < SPROUTS; i++)
      if (s.sprouts[i].size > 0.4f && (best < 0 || suits(s.sprouts[i].genes) > suits(s.sprouts[best].genes))) best = i;
    const float t = season();
    if (best >= 0) {
      const Sprout p = s.sprouts[best];
      s.sprouts[best].size = 0;
      s.generation++;
      plant(p.genes, p.x, p.size);
      tell(HEIR);
    } else if (s.deadFor > 40 && t > 0.1f && t < 0.3f && s.top > 0.3f && random.chance(DT * 0.2f)) {
      s.generation++;
      // Of the many nuts that sprout on the bare hill, the one wins that suits it best.
      Genes winner = child();
      for (int i = 0; i < 7; i++) {
        const Genes other = child();
        if (suits(other) > suits(winner)) winner = other;
      }
      plant(winner, (int)random(-18, 18), 0);
      tell(HEIR, 1);
    }
  }

  Genes child() {
    Genes g = s.genes;
    for (uint8_t &v : g.g) v = (uint8_t)clamp(v + 26 * random.bell(), 0, 255);
    return g;
  }

  // -------------------------------------------------------------------------------------------
  // Seedlings

  void takeRoot(Sprout &p, int x) {
    p = {0.12f, (int8_t)x, 0, child()};
    s.buried = most(0, s.buried - 1);
    tell(SEEDLING);
  }

  // How well these traits suit the hill, going by what it has been like for the last years: deep roots
  // help in dry soil, an early start is good until there is frost, and bitter leaves keep deer away.
  // All of that costs strength, the more the further it goes.
  float suits(const Genes &g) const {
    const float r = g[ROOTS], e = g[EARLY], b = g[GUARDED];
    return ((43 * s.parched - 0.26f) * r - 0.5f * r * r) + (0.8f * e - 68 * s.frosted * e * e) + ((10 * s.browsed - 0.05f) * b - 0.5f * b * b);
  }

  void growSprouts() {
    const float t = season();
    if (t > 0.02f && t < 0.25f && s.buried > 0.4f && s.top > 0.25f && s.temp > 4) {
      if (random.chance(least(0.8f, 0.15f * s.buried))) {
        int x = (int)random(-46, 46);
        if (x + 6 > s.base - 14 && x - 6 < s.base + 14 && s.count) x = 127;  // not in the old one's roots
        for (Sprout &p : s.sprouts) {
          if (p.size > 0 || x == 127) continue;
          takeRoot(p, x);
          x = 127;
          break;
        }
        // With no room left, the weakest gives way.
        int least_ = 0;
        for (int i = 1; i < SPROUTS; i++)
          if (suits(s.sprouts[i].genes) < suits(s.sprouts[least_].genes)) least_ = i;
        Sprout &weakest = s.sprouts[least_];
        if (x < 127 && weakest.size > 0 && weakest.days > 2) takeRoot(weakest, x);
      }
      s.buried *= 0.94f;  // the others rot
    }
    for (Sprout &p : s.sprouts) {
      if (p.size <= 0) continue;
      float light = 1;
      if (s.count && s.alive) light = most(0.12f, clamp(fabsf((float)p.x - s.base) / 80, 0, 1) * 0.5f + 0.5f * (1 - least(1, size())));
      if (t < 0.55f) {
        const float thirst = most(0, 0.34f - s.top) * (1.5f - 1.4f * p.genes[ROOTS]);
        const float frost = t > 0.08f && t < 0.26f ? ramp(4, -4, s.temp) * p.genes[EARLY] : 0;
        p.size += 0.035f * light * s.top - 0.07f * thirst - 0.09f * frost;
      }
      if (p.size > (s.count && s.alive ? 0.62f : 1)) p.size = s.count && s.alive ? 0.62f : 1;
      if (p.size > 0 && p.size < 0.04f || p.days > 30 + 10 * p.genes[GUARDED]) p.size = 0;  // it cannot wait forever
    }
  }

  // -------------------------------------------------------------------------------------------
  // Animals

  void doAnimals() {
    const float t = season(), up = sun(), size = least(1, this->size()), leaves = leafage();
    const bool night = up < -0.08f, calm = s.rain + s.snow + s.hail < 0.15f && fabsf(s.wind) < 0.7f && s.scare < 0.3f;

    // Caterpillars like young leaves, and birds like caterpillars. What is left of them turns into butterflies.
    const float tender = s.leaf * (t < 0.38f ? 1 : 0) * (s.turn < 0.1f);
    s.caterpillars += DT * (0.012f * tender * (0.3f + 2 * s.butterflies) + s.caterpillars * (4.3f * tender * ramp(6, 15, s.temp) * (1 - s.caterpillars) - 0.34f * s.birds - 0.6f * s.rain - 0.4f));
    s.caterpillars = clamp(s.caterpillars, 0, 1);
    if (t > 0.38f && s.caterpillars > 0) {
      const float turned = least(s.caterpillars, DT * 0.5f);
      s.caterpillars -= turned;
      s.butterflies = least(1, s.butterflies + turned * 1.4f);
    }
    const float wasEaten = s.eaten;
    s.eaten += (s.caterpillars - s.eaten) * DT / 0.8f;
    if (wasEaten < 0.36f && s.eaten >= 0.36f && size > 0.15f) tell(CATERPILLARS);
    if (s.caterpillars > 0.12f && s.tick % 8 == 0) {
      for (int i = 0; i < s.count; i++)
        if (random.chance(s.caterpillars * 0.075f)) s.nodes[i].whole = (uint8_t)(s.nodes[i].whole * 0.72f);
      changes++;
    }
    s.butterflies = clamp(s.butterflies + DT * (0.05f * s.meadow - s.butterflies * (t > 0.6f ? 0.5f : 0.06f + 0.1f * s.rain)), 0.03f, 1);

    // Bees only fly when it is warm and dry.
    const float flying = sunny() && s.temp > 11 && fabsf(s.wind) < 0.6f ? 1 : 0;
    s.beesOut += (flying * s.bees - s.beesOut) * DT / 0.03f;
    const float blossom = s.flowers * (s.bloom > 0.2f && s.bloom < 1.9f);
    s.forage += s.beesOut * (blossom * size + 0.4f * s.meadow) * DT;

    // Songbirds
    const int room = size > 0.08f ? 2 + (s.fledged > 0) + (size > 0.5f) + (s.caterpillars > 0.25f) : 0;
    if (t > 0.03f && t < 0.42f && s.birds < room && calm && random.chance(DT * 1.4f)) s.birds++;
    if (t > 0.62f && s.birds > (size > 0.4f) && calm && random.chance(DT * 1.6f)) s.birds--;
    if (s.cover > 0.9f && s.birds && random.chance(DT * 0.3f)) s.birds--;
    if (s.nestAt < 0 && s.birds >= 2 && leaves > 0.45f && t < 0.3f && s.count > 140 && calm && random.chance(DT * 1.1f)) {
      s.nestAt = (int16_t)fork(0.45f, 0.8f);
      s.nestAge = 0, s.nestFed = 0.4f;
      if (s.nestAt >= 0) tell(NESTING), changes++;
    }
    if (s.nestAt >= 0) {
      s.nestAge += DT;
      const bool chicks = s.nestAge > 1.3f && s.nestAge < 3.2f;
      if (chicks) s.nestFed = clamp(s.nestFed + DT * (2.4f * s.caterpillars + 0.3f * s.butterflies + 0.24f * (s.rain < 0.1f) - 0.36f), 0, 1);
      const bool robbed = chicks && random.chance(DT * (0.025f * s.squirrels + 0.03f * s.owl));
      if (chicks && s.nestFed <= 0 || robbed) {
        tell(NEST_LOST, robbed ? 2 : 0);
        s.nestAge = 3.2f, s.fledged = 0;
      } else if (s.nestAge >= 3.2f && s.nestAge - DT < 3.2f) {
        s.fledged = (uint8_t)(2 + (s.nestFed > 0.6f) + (s.nestFed > 0.9f));
        s.birds = (int8_t)least(6, s.birds + s.fledged);
        tell(FLEDGED, s.fledged);
      }
      if (t > 0.7f) s.nestAt = -1, changes++;  // it does not last the winter
    }

    // Nuts feed squirrels and mice, and a few are forgotten.
    const float stock = s.groundNuts + s.buried;
    if (size > 0.28f && s.squirrels < 1 + (stock > 14) + (stock > 34) && (stock > 4 || s.nuts > 0.1f) && random.chance(DT * 0.22f)) {
      if (!s.squirrels) tell(SQUIRREL_CAME);
      s.squirrels++, s.squirrelFed = 0.7f;
    }
    if (s.squirrels) {
      const float buries = least(s.groundNuts, DT * 5 * s.squirrels * (t > 0.48f) * calm * !night);
      s.groundNuts -= buries, s.buried += buries;
      const float eats = DT * 0.62f * s.squirrels;
      const float from = least(s.groundNuts, eats), dug = least(most(0, s.buried - 2.5f), eats - from);  // some they never find again
      s.groundNuts -= from, s.buried -= dug;
      s.squirrelFed = clamp(s.squirrelFed + ((from + dug) / eats - 0.5f) * DT * 0.45f + (t < 0.5f ? DT * 0.17f : 0), 0, 1);
      if (s.squirrelFed <= 0 || s.owl && night && random.chance(DT * 0.02f)) {
        if (!--s.squirrels) tell(SQUIRRELS_GONE);
        else s.squirrelFed = 0.4f;
      }
      if (!s.alive && s.squirrels && random.chance(DT * 0.2f)) s.squirrels--;
    }
    const float grub = ramp(0, 25, s.groundNuts + 0.3f * s.buried) + 0.35f * s.grass;
    s.mice = clamp(s.mice + DT * (0.01f + s.mice * (0.55f * grub * (1 - s.mice) - 0.11f - 0.22f * s.owl - 0.5f * (s.foxStays > 0) - 0.12f * (s.cover > 0.7f))), 0.01f, 1);
    s.groundNuts = most(0, s.groundNuts - DT * (0.9f * s.mice + 0.05f * s.groundNuts));

    // An owl needs a hollow, and something to hunt.
    if (!s.owl && s.hollowAt >= 0 && s.mice > 0.18f && random.chance(DT * 0.12f)) s.owl = 1, s.owlFed = 0.7f, tell(OWL_CAME);
    if (s.owl) {
      s.owlFed = clamp(s.owlFed + DT * (0.75f * s.mice + 0.03f * s.squirrels - 0.115f), 0, 1);
      if (s.owlFed <= 0) s.owl = 0, tell(OWL_LEFT);
    }

    // Beetles kill weak trees, but a healthy one drowns them in resin.
    const float guard = s.alive ? clamp(0.72f * s.health + 0.27f * s.sap + 0.25f * (s.genes[GUARDED] - 0.5f), 0, 1) : 0.25f;
    const float warm = ramp(8, 20, s.temp), was = s.beetles;
    if (s.count > 60) s.beetles += DT * (0.004f * warm * (guard < 0.73f) + s.beetles * (warm * 1.6f * (0.81f - guard) * (1 - s.beetles) - 0.42f * s.woodpecker - 0.12f * (s.temp < -6)));
    if (guard > 0.83f) s.beetles -= s.beetles * DT * 0.5f;
    s.beetles = clamp(s.beetles, 0, 1);
    if (s.alive && was < 0.2f && s.beetles >= 0.2f) tell(BEETLES), s.infested = true;
    if (s.infested && s.beetles < 0.05f) s.infested = false, s.alive ? tell(BEETLES_GONE) : void();
    if (!s.woodpecker && s.count > 200 && calm && !night && random.chance(DT * (0.9f * ramp(0.08f, 0.4f, s.beetles) + 0.012f + (s.alive ? 0 : 0.1f)))) {
      s.woodpecker = 1, s.pecks = random(1.5f, 4);
      if (s.beetles > 0.1f) tell(WOODPECKER);
    }
    if (s.woodpecker) {
      if (s.beetles < 0.06f) s.pecks -= DT;
      if (s.alive && s.hollowAt < 0 && s.count > 420 && !night) {
        s.hollow += DT * 0.22f * (0.4f + s.rot + 0.5f * s.beetles);
        if (s.hollow >= 1) {
          s.hollowAt = (int16_t)trunkAt(0.36f);
          if (s.hollowAt >= 0) tell(HOLLOW), s.rot = least(1, s.rot + 0.03f);
          else s.hollow = 0.6f;
          changes++;
        }
      }
      if (s.pecks <= 0) s.woodpecker = 0;
    }

    // Deer come at dawn and dusk, and a fox at night.
    const bool dim = up > -0.25f && up < 0.3f;
    if (s.deerStays > 0) {
      s.deerStays -= DT * (s.scare > 0.3f ? 40 : 1);
      s.groundNuts = most(0, s.groundNuts - DT * 9 * s.deer);
      s.food = least(1, s.food + DT * 0.05f * s.deer);
      for (Sprout &p : s.sprouts)
        if (p.size > 0 && random.chance(DT * 0.3f * s.deer * (1.25f - 1.2f * p.genes[GUARDED]))) p.size = 0, tell(SEEDLING_EATEN);
      if (s.alive && s.count && random.chance(DT * 3)) browse();
      if (s.deerStays <= 0) s.deer = 0;
    } else if (dim && calm && s.foxStays <= 0 && s.fire <= 0 && random.chance(DT * (0.8f + 2 * ramp(2, 20, s.groundNuts) + (s.cover > 0.5f) * 0.8f) * (1 + 0.7f * s.wild))) {
      s.deerStays = random(0.12f, 0.35f);
      s.deer = (int8_t)(1 + random.chance(0.4f));
    }
    if (s.foxStays > 0) s.foxStays -= DT * (s.scare > 0.3f ? 40 : 1);
    else if ((night || dim) && calm && s.deerStays <= 0 && s.fire <= 0 && random.chance(DT * (0.25f + 1.6f * s.mice))) s.foxStays = random(0.08f, 0.22f);

    const float glows = night && t > 0.17f && t < 0.5f ? ramp(12, 19, s.temp) * ramp(0.12f, 0.45f, s.top) * (s.rain < 0.1f) : 0;
    s.fireflies += (glows - s.fireflies) * DT / 0.07f;
    const float grows = t > 0.42f && t < 0.82f && s.temp > 2 ? ramp(0.45f, 0.75f, s.top) * (0.35f + 0.65f * least(1, s.litter * 1.5f + (s.stump.width > 0))) : 0;
    s.mushrooms += (grows - s.mushrooms) * DT / 1.1f;

    if (s.tick % YEAR == (uint32_t)(0.7f * YEAR) && s.squirrels && stock < 3 && s.blossomed) tell(HUNGRY_WINTER);
    if (s.tick % YEAR == (uint32_t)(0.5f * YEAR) && s.nuts > 0.5f) tell(RICH_CROP);
  }

  int fork(float low, float high) {  // a place for a nest
    int best = -1;
    float good = 0;
    for (int i = 1; i < s.count; i++) {
      const Node &n = s.nodes[i];
      if (n.is(Node::DEAD) || n.is(Node::MAIN) || at[i].y < height * low || at[i].y > height * high || at[i].z < -8) continue;
      const float g = random(0.5f, 1) * n.width / (1 + 0.02f * fabsf(at[i].x));
      if (g > good) good = g, best = s.nodes[i].parent;
    }
    return best;
  }
  int trunkAt(float part) {  // up the thickest wood, as a limb can have taken over from the first shoot
    int i = 0;
    for (int next = 0; next >= 0 && at[i].y < height * part; i = next >= 0 ? next : i) {
      next = -1;
      for (int k = i + 1; k < s.count; k++)
        if (s.nodes[k].parent == i && !s.nodes[k].is(Node::DEAD) && (next < 0 || s.nodes[k].width > s.nodes[next].width)) next = k;
    }
    return s.nodes[i].width > 6.5f * 256 && at[i].y > 24 ? i : -1;
  }

  void browse() {  // what a deer can reach
    for (int k = 0; k < 12; k++) {
      const int i = (int)(random() * s.count);
      if (i < 2 || at[i].y > 30 || s.nodes[i].width > 420 || s.nodes[i].age > 2) continue;
      memset(gone, 0, sizeof gone);
      for (int j = i; j < s.count; j++) gone[j] = j == i || s.nodes[j].parent >= i && gone[s.nodes[j].parent];
      s.health -= s.count < 25 ? 0.03f : 0.002f;
      sweep();
      return;
    }
  }
};

}  // namespace tree
