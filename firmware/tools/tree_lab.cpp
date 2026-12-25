// Tries out the rules of tree.h on a computer, far faster than the display would.
// Run it from the folder firmware:
//
//   c++ -std=c++17 -O3 tools/tree_lab.cpp -o /tmp/tree_lab -lpthread
//   /tmp/tree_lab survey 240 400      how 240 hills fare over 400 years, and whether anything gets stuck
//   /tmp/tree_lab story 7 200 3       the diary of hill 7, only what matters 3 or more
//   /tmp/tree_lab life 7 60           what its tree is like in each summer
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../src/tree.h"
using namespace tree;

struct Result {
  std::vector<int> lives;       // years each tree lived
  int causes[CAUSES] = {};
  double weather[WEATHERS] = {}, seen[12] = {};  // ticks
  double dryTicks = 0;
  int events[KINDS] = {};
  int longestAway[12] = {};     // years without that animal
  int treeless = 0;             // years
  double heightAt[7] = {}, countAt[7] = {};
  int reached[7] = {};
  float lowest = 99, highest = -99;
  int stuck = 0;
  bool sane = true;
  double genes[TRAITS] = {};
  float arid = 0, harsh = 0, wild = 0;
};
static const int AT_AGE[7] = {1, 3, 8, 15, 30, 60, 120};
static const char *ANIMALS[12] = {"bees", "caterpillars", "songbirds", "squirrels", "owl", "woodpecker", "beetles", "deer", "fox", "fireflies", "mushrooms", "butterflies"};

static bool sane(const Hill &h) {
  const State &s = h.s;
  const float *all[] = {&s.temp, &s.cloud, &s.top, &s.deep, &s.sap, &s.sugar, &s.health, &s.nuts, &s.mice, &s.caterpillars, &s.groundNuts, &s.buried, &s.food, &s.wind};
  for (const float *v : all)
    if (!(*v > -200 && *v < 5000)) return false;
  if (s.count < 0 || s.count > NODES || s.nestAt >= s.count || s.hollowAt >= s.count) return false;
  for (int i = 0; i < s.count; i++)
    if (s.nodes[i].parent >= i || (i && s.nodes[i].parent < 0)) return false;
  for (int n : {(int)s.birds, (int)s.squirrels, (int)s.owl, (int)s.woodpecker, (int)s.deer})
    if (n < 0 || n > 8) return false;
  return true;
}

static void watch(uint32_t seed, int years, Result &r) {
  auto h = std::make_unique<Hill>();
  h->begin(seed);
  State &s = h->s;
  uint32_t told = 0;
  int away[12] = {};
  bool here[12] = {};
  for (uint32_t i = 0; i < (uint32_t)years * YEAR; i++) {
    h->step();
    r.weather[h->weather()]++;
    r.dryTicks += s.dry;
    r.lowest = std::min(r.lowest, s.temp), r.highest = std::max(r.highest, s.temp);
    const bool now[12] = {s.beesOut > 0.05f, s.caterpillars > 0.05f, s.birds > 0, s.squirrels > 0, s.owl > 0, s.woodpecker > 0, s.beetles > 0.1f,
                          s.deer > 0, s.foxStays > 0, s.fireflies > 0.2f, s.mushrooms > 0.25f, s.butterflies > 0.12f};
    for (int a = 0; a < 12; a++) r.seen[a] += now[a], here[a] |= now[a];
    for (; told < s.eventCount; told++) {
      const Event &e = s.events[told % EVENTS];
      r.events[e.kind]++;
      if (e.kind == DIED) r.lives.push_back(e.b), r.causes[e.a]++;
    }
    if (s.tick % YEAR == YEAR / 3) {
      if (!sane(*h)) r.sane = false;
      if (!s.count) r.treeless++;
      if (s.alive && h->age() > 30 && s.count < 60) r.stuck++;
      for (int k = 0; k < 7; k++)
        if (s.alive && (int)h->age() == AT_AGE[k]) r.reached[k]++, r.heightAt[k] += h->height, r.countAt[k] += s.count;
    }
    if (s.tick % YEAR == 0)
      for (int a = 0; a < 12; a++) {
        away[a] = here[a] ? 0 : away[a] + 1;
        r.longestAway[a] = std::max(r.longestAway[a], away[a]);
        here[a] = false;
      }
  }
  for (int t = 0; t < TRAITS; t++) r.genes[t] = s.genes[(Trait)t];
  r.arid = s.arid, r.harsh = s.harsh, r.wild = s.wild;
}

static void survey(int hills, int years) {
  std::vector<Result> all(hills);
  std::atomic<int> next{0};
  std::vector<std::thread> threads;
  for (unsigned t = 0; t < std::max(1u, std::thread::hardware_concurrency() - 2); t++)
    threads.emplace_back([&] { for (int i; (i = next++) < hills;) watch(i + 1, years, all[i]); });
  for (auto &t : threads) t.join();
  Result sum;
  int insane = 0, neverDied = 0, stuck = 0;
  double genes[TRAITS] = {}, gene2[TRAITS] = {};
  std::vector<int> away[12];
  for (auto &r : all) {
    sum.lives.insert(sum.lives.end(), r.lives.begin(), r.lives.end());
    neverDied += r.lives.empty(), insane += !r.sane, stuck += r.stuck, sum.treeless += r.treeless, sum.dryTicks += r.dryTicks;
    for (int i = 0; i < CAUSES; i++) sum.causes[i] += r.causes[i];
    for (int i = 0; i < WEATHERS; i++) sum.weather[i] += r.weather[i];
    for (int i = 0; i < KINDS; i++) sum.events[i] += r.events[i];
    for (int i = 0; i < 12; i++) sum.seen[i] += r.seen[i], away[i].push_back(r.longestAway[i]);
    for (int i = 0; i < 7; i++) sum.reached[i] += r.reached[i], sum.heightAt[i] += r.heightAt[i], sum.countAt[i] += r.countAt[i];
    sum.lowest = std::min(sum.lowest, r.lowest), sum.highest = std::max(sum.highest, r.highest);
    for (int t = 0; t < TRAITS; t++) genes[t] += r.genes[t] / hills, gene2[t] += r.genes[t] * r.genes[t] / hills;
  }
  const double ticks = (double)hills * years * YEAR, all_years = (double)hills * years;
  std::sort(sum.lives.begin(), sum.lives.end());
  auto part = [&](double p) { return sum.lives.empty() ? 0 : sum.lives[(size_t)(p * (sum.lives.size() - 1))]; };
  printf("%d hills, %d years each; broken: %d; stunted trees older than 30: %.2f%% of the time\n", hills, years, insane, 100.0 * stuck / hills / years);
  printf("trees that died: %zu, aged %d / %d / %d / %d / %d (5, 25, 50, 75, 95%%); before 20: %.0f%%; hills whose first tree still stands: %d; no tree %.1f%% of the time\n",
         sum.lives.size(), part(.05), part(.25), part(.5), part(.75), part(.95),
         100.0 * (std::lower_bound(sum.lives.begin(), sum.lives.end(), 20) - sum.lives.begin()) / std::max<size_t>(1, sum.lives.size()), neverDied, 100 * sum.treeless / all_years);
  static const char *WHY[] = {"thirst", "beetles", "hunger", "lightning", "storms", "age", "fire"};
  printf("of");
  for (int i = 0; i < CAUSES; i++) printf(" %s %d,", WHY[i], sum.causes[i]);
  printf("\nsize by age:");
  for (int i = 0; i < 7; i++) printf("  %dy %.0fpx %.0f", AT_AGE[i], sum.heightAt[i] / std::max(1, sum.reached[i]), sum.countAt[i] / std::max(1, sum.reached[i]));
  printf("\nweather (%% of time), %.0f to %.0f C, drought %.1f%%:\n ", sum.lowest, sum.highest, 100 * sum.dryTicks / ticks);
  for (int i = 0; i < WEATHERS - 1; i++) printf(" %s %.1f,", WEATHER_NAMES[i], 100 * sum.weather[i] / ticks);
  printf("\nanimals (%% of time there; longest absence in years, usual / worst):\n ");
  for (int i = 0; i < 12; i++) {
    std::sort(away[i].begin(), away[i].end());
    printf(" %s %.1f (%d/%d),", ANIMALS[i], 100 * sum.seen[i] / ticks, away[i][hills / 2], away[i].back());
  }
  printf("\nevents in 100 years:\n ");
  static const char *NAMES[] = {
#define X(name, weight) #name,
      TREE_EVENTS(X)
#undef X
  };
  for (int i = 0; i < KINDS; i++) printf(" %s %.1f,", NAMES[i], 100 * sum.events[i] / all_years);
  static const char *GENE[] = {"spread", "tower", "roots", "early", "generous", "guarded", "pink", "red"};
  printf("\ntraits at the end, and how much of that is chance (they begin at 0.50):");
  for (int t = 0; t < TRAITS; t++) printf(" %s %.2f+-%.2f", GENE[t], genes[t], sqrt((gene2[t] - genes[t] * genes[t]) / hills));
  // Whether the trees have come to suit their hill.
  auto suits = [&](const char *name, float Result::*kind, Trait trait) {
    double low = 0, high = 0, xy = 0, xx = 0, yy = 0, mx = 0, my = 0;
    int lows = 0, highs = 0;
    for (auto &r : all) mx += r.*kind / hills, my += r.genes[trait] / hills;
    for (auto &r : all) {
      const double x = r.*kind - mx, y = r.genes[trait] - my;
      xy += x * y, xx += x * x, yy += y * y;
      if (r.*kind < -0.33f) low += r.genes[trait], lows++;
      if (r.*kind > 0.33f) high += r.genes[trait], highs++;
    }
    printf("  %s: %.2f where there is little of it, %.2f where there is much (r = %.2f)\n", name, low / std::max(1, lows), high / std::max(1, highs), xy / sqrt(xx * yy + 1e-9));
  };
  printf("\nhow the traits suit the hills (chance alone: r within +-%.2f)\n", 2 / sqrt((double)hills));
  suits("roots and drought", &Result::arid, ROOTS);
  suits("early buds and late frost", &Result::harsh, EARLY);
  suits("guarded leaves and deer", &Result::wild, GUARDED);
}

static void story(uint32_t seed, int years, int weight) {
  auto h = std::make_unique<Hill>();
  h->begin(seed);
  uint32_t told = 0;
  static const char *SEASON[] = {"spring", "summer", "autumn", "winter"};
  for (int i = 0; i < years * YEAR; i++) {
    h->step();
    for (; told < h->s.eventCount; told++) {
      const Event &e = h->s.events[told % EVENTS];
      if (EVENT_WEIGHT[e.kind] < weight) continue;
      char text[120];
      Hill::describe(e, text);
      printf("%4u %s  %s\n", e.tick / YEAR, SEASON[e.tick % YEAR * 4 / YEAR], text);
    }
  }
}

static void life(uint32_t seed, int years) {
  auto h = std::make_unique<Hill>();
  h->begin(seed);
  const State &s = h->s;
  printf("year height nodes leafy trunk | sap sugar health root rot food | top deep | flowers nuts | beetles birds squirrels\n");
  for (int i = 0; i < years * YEAR; i++) {
    h->step();
    if (s.tick % YEAR == YEAR * 45 / 100)
      printf("%4u %4.0f %5d %5d %5.1f | %.2f %.2f %.2f %.2f %.2f %.2f | %.2f %.2f | %.2f %.2f | %.2f %d %d\n", h->year(), h->height, s.count, h->leafy,
             s.count ? s.nodes[0].width / 256.0 : 0, s.sap, s.sugar, s.health, s.root, s.rot, s.food, s.top, s.deep, s.flowers, s.nuts, s.beetles, s.birds, s.squirrels);
  }
}

int main(int argc, char **argv) {
  const std::string what = argc > 1 ? argv[1] : "";
  auto number = [&](int i, int otherwise) { return argc > i ? atoi(argv[i]) : otherwise; };
  if (what == "survey") survey(number(2, 240), number(3, 400));
  else if (what == "story") story(number(2, 7), number(3, 200), number(4, 3));
  else if (what == "life") life(number(2, 7), number(3, 60));
  else return printf("survey, story or life; see the top of tools/tree_lab.cpp\n"), 1;
}
