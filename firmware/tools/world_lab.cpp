// Tries out the rules of world.h on a computer, far faster than the display would.
// Run it from the folder firmware:
//
//   c++ -std=c++17 -O3 tools/world_lab.cpp -o /tmp/world_lab -lpthread -lz
//   /tmp/world_lab survey 240 20000   how different many worlds become, and whether any gets stuck
//   /tmp/world_lab story 7 5000 4     the chronicle of world 7, only events that matter 4 or more
//   /tmp/world_lab film worlds.html 6000 7 "A name" 12 "Another"
//                                     a page to watch worlds 7 and 12 on, for that many years
#include <zlib.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "../src/world_view.h"
using namespace world;

struct Lab {
  World w;
  World::Scratch scratch;
};

// What someone would see at a glance.
enum Form { SILENT, SCATTERED, PATCHWORK, RIVALS, EMPIRE_FORM, FORMS };
static const char *FORM_NAMES[] = {"no one", "a few villages", "many small nations", "rival powers", "one empire"};
struct Glance {
  Form form;
  int age, towns, nations;
  float pop, forest, land, warmth, soil, height;
  uint32_t leader, city;  // which nation and town are largest
  bool sane;
};
static Glance glance(const World &w) {
  const State &s = w.s;
  Glance g = {};
  g.sane = true;
  float best = 0, city = 0, tech = 0;
  std::vector<float> pops;
  float by[NATIONS] = {};
  for (int t = 0; t < TOWNS; t++) {
    const Town &o = s.towns[t];
    if (o.nation == NONE) continue;
    if (o.nation >= NATIONS || !s.nations[o.nation].alive || !(o.pop >= 0 && o.pop < 5000)) g.sane = false;
    g.towns++, g.pop += o.pop, by[o.nation % NATIONS] += o.pop;
    if (o.pop > city) city = o.pop, g.city = o.name.seed;
    for (uint8_t l : o.link)
      if (l != NONE && s.towns[l].nation == NONE) g.sane = false;
  }
  for (int n = 0; n < NATIONS; n++) {
    if (!s.nations[n].alive) continue;
    g.nations++;
    if (s.towns[s.nations[n].capital].nation != n) g.sane = false;
    pops.push_back(by[n]);
    if (by[n] > best) best = by[n], g.leader = s.nations[n].name.seed;
    if (by[n] > g.pop * 0.1f) tech = std::max(tech, s.nations[n].tech);
  }
  std::sort(pops.rbegin(), pops.rend());
  g.age = World::ageOf(tech);
  float top3 = 0;
  for (size_t i = 0; i < pops.size() && i < 3; i++) top3 += pops[i];
  g.form = !g.towns ? SILENT : g.towns < 10 ? SCATTERED : best > g.pop * 0.6f ? EMPIRE_FORM : top3 > g.pop * 0.7f ? RIVALS : PATCHWORK;
  int land = 0;
  for (int i = 0; i < N; i++)
    if (w.land(i)) land++, g.forest += s.forest[i] / 255.0f, g.soil += s.soil[i], g.height += s.height[i] - s.sea;
  g.land = land / (float)N;
  if (land) g.forest /= land, g.soil /= land, g.height /= land;
  g.warmth = s.warmth;
  return g;
}

struct Life {  // of one world
  std::vector<Glance> glances;  // every 100 years
  uint32_t kinds[KINDS] = {}, first[KINDS] = {};
  uint32_t longestGap = 0;      // years without anything that matters 4 or more
  std::vector<std::pair<uint32_t, Kind>> big;
};
template <typename F>
static void live(World &w, uint32_t years, F everyYear) {
  uint32_t told = 0;
  for (uint32_t y = 0; y < years; y++) {
    if (y) w.step();
    everyYear(told);
    told = w.s.eventCount;
  }
}

static int percent(size_t part, size_t of) { return of ? (int)(100.0 * part / of + 0.5) : 0; }
static uint32_t middle(std::vector<uint32_t> v, float at = 0.5f) {
  if (v.empty()) return 0;
  std::sort(v.begin(), v.end());
  return v[(size_t)((v.size() - 1) * at)];
}

static void survey(int worlds, uint32_t years, uint32_t firstSeed) {
  std::vector<Life> lives(worlds);
  std::atomic<int> next{0};
  std::atomic<int> insane{0};
  const auto began = std::chrono::steady_clock::now();
  std::vector<std::thread> threads;
  const int helpers = std::max(1u, std::thread::hardware_concurrency() - 2);
  for (int k = 0; k < helpers; k++)
    threads.emplace_back([&] {
      auto lab = std::make_unique<Lab>();
      for (int i; (i = next++) < worlds;) {
        Life &l = lives[i];
        lab->w.begin(firstSeed + i, &lab->scratch);
        uint32_t last = 0;
        live(lab->w, years, [&](uint32_t told) {
          const State &s = lab->w.s;
          for (; told < s.eventCount; told++) {
            const Event &e = s.events[told % EVENTS];
            if (!l.kinds[e.kind]++) l.first[e.kind] = e.year;
            if (EVENT_WEIGHT[e.kind] >= 4) {
              l.longestGap = std::max(l.longestGap, e.year - last), last = e.year;
              l.big.push_back({e.year, e.kind});
            }
          }
          if (s.year % 100 == 0) {
            l.glances.push_back(glance(lab->w));
            if (!l.glances.back().sane) insane++;
          }
        });
      }
    });
  for (auto &t : threads) t.join();
  const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - began).count();
  printf("%d worlds of %u years in %.0f s (%.2f ms a year on each of %d threads). Broken states: %d\n", worlds, years, took,
         took * helpers * 1000 / worlds / years, helpers, (int)insane);

  const size_t samples = lives[0].glances.size();
  printf("\nWhat you would find    all the time |");
  std::vector<size_t> when;
  for (uint32_t y : {1000u, 3000u, 6000u, 10000u, 15000u, years - 100})
    if (y / 100 < samples) when.push_back(y / 100), printf(" year %-6u", y);
  printf("\n");
  for (int f = 0; f < FORMS; f++) {
    size_t all = 0;
    for (auto &l : lives)
      for (auto &g : l.glances) all += g.form == f;
    printf("  %-20s %8d%%     |", FORM_NAMES[f], percent(all, worlds * samples));
    for (size_t t : when) {
      size_t c = 0;
      for (auto &l : lives) c += l.glances[t].form == f;
      printf("  %3d%%      ", percent(c, worlds));
    }
    printf("\n");
  }
  for (int a = 0; a < AGES; a++) {
    size_t all = 0;
    for (auto &l : lives)
      for (auto &g : l.glances) all += g.towns && g.age == a;
    printf("  age of %-13s %8d%%     |", AGE_NAMES[a], percent(all, worlds * samples));
    for (size_t t : when) {
      size_t c = 0;
      for (auto &l : lives) c += l.glances[t].towns && l.glances[t].age == a;
      printf("  %3d%%      ", percent(c, worlds));
    }
    printf("\n");
  }

  printf("\nIs the world running down? averages  |");
  for (size_t t : when) printf(" year %-6zu", t * 100);
  printf("\n");
  auto row = [&](const char *name, const char *form, auto get) {
    printf("  %-34s |", name);
    for (size_t t : when) {
      double sum = 0;
      for (auto &l : lives) sum += get(l.glances[t]);
      printf(form, sum / worlds);
    }
    printf("\n");
  };
  row("land, % of the map", " %8.1f   ", [](const Glance &g) { return g.land * 100; });
  row("forest, % of the land", " %8.1f   ", [](const Glance &g) { return g.forest * 100; });
  row("height of the land, m", " %8.0f   ", [](const Glance &g) { return g.height; });
  row("soil", " %8.0f   ", [](const Glance &g) { return g.soil; });
  row("people, hundreds", " %8.0f   ", [](const Glance &g) { return g.pop; });
  row("towns", " %8.1f   ", [](const Glance &g) { return g.towns; });
  row("nations", " %8.1f   ", [](const Glance &g) { return g.nations; });

  printf("\nIf you look again after            500    1000    2500    5000   10000 years\n");
  auto changed = [&](const char *name, auto differs) {
    printf("  %-30s", name);
    for (size_t gap : {5, 10, 25, 50, 100}) {
      size_t c = 0, of = 0;
      for (auto &l : lives)
        for (size_t t = 10; t + gap < samples; t += 5) of++, c += differs(l.glances[t], l.glances[t + gap]);
      printf("  %4d%% ", percent(c, of));
    }
    printf("\n");
  };
  changed("another kind of world", [](auto &a, auto &b) { return a.form != b.form; });
  changed("another age", [](auto &a, auto &b) { return a.age != b.age; });
  changed("another nation leads", [](auto &a, auto &b) { return a.leader != b.leader; });
  changed("another city is largest", [](auto &a, auto &b) { return a.city != b.city; });
  changed("half or double the people", [](auto &a, auto &b) { return a.pop > b.pop * 2 || b.pop > a.pop * 2; });

  std::vector<uint32_t> gaps, stays, forms, kinds, late;
  std::map<int, int> stuck;
  for (auto &l : lives) {
    gaps.push_back(l.longestGap);
    std::set<int> seen;
    uint32_t longest = 0, run = 0;
    for (size_t t = 0; t < samples; t++) {
      seen.insert(l.glances[t].form * 10 + l.glances[t].age);
      run = t && l.glances[t].form == l.glances[t - 1].form && l.glances[t].age == l.glances[t - 1].age ? run + 1 : 0;
      longest = std::max(longest, run);
    }
    forms.push_back(seen.size());
    stays.push_back(longest * 100);
    int k = 0, n = 0;
    for (int e = 0; e < KINDS; e++) k += l.kinds[e] > 0, n += l.first[e] > years / 4;
    kinds.push_back(k), late.push_back(n);
  }
  printf("\nIn each world                                      least-varied 10%%   middle   most 10%%\n");
  auto spread = [&](const char *name, std::vector<uint32_t> &v) {
    printf("  %-52s %8u %8u %8u\n", name, middle(v, 0.1f), middle(v), middle(v, 0.9f));
  };
  spread("kinds of world and age it goes through", forms);
  spread("longest stay in one of them, years", stays);
  spread("longest wait between things that matter, years", gaps);
  spread("kinds of event that happen", kinds);
  spread("of those, first seen after a quarter of the time", late);

  printf("\nWorlds to watch: the first to see each of these\n");
  for (Kind e : {BURNING, DEPARTURE, SILENCE, HEAT, METEOR, ICE, EMPIRE}) {
    std::vector<std::pair<uint32_t, int>> found;
    for (int i = 0; i < worlds; i++)
      if (lives[i].kinds[e]) found.push_back({lives[i].first[e], (int)firstSeed + i});
    std::sort(found.begin(), found.end());
    printf("  %-10s", EVENT_NAMES[e]);
    for (size_t i = 0; i < found.size() && i < 6; i++) printf("  world %d in %u", found[i].second, found[i].first);
    printf("\n");
  }

  printf("\nEvent          per 1000 years   worlds that ever see it\n");
  for (int e = 0; e < KINDS; e++) {
    size_t sum = 0, in = 0;
    for (auto &l : lives) sum += l.kinds[e], in += l.kinds[e] > 0;
    printf("  %-14s %8.2f %12d%%\n", EVENT_NAMES[e], sum * 1000.0 / worlds / years, percent(in, worlds));
  }
}

static void story(uint32_t seed, uint32_t years, int least) {
  auto lab = std::make_unique<Lab>();
  lab->w.begin(seed, &lab->scratch);
  live(lab->w, years, [&](uint32_t told) {
    const State &s = lab->w.s;
    for (; told < s.eventCount; told++) {
      const Event &e = s.events[told % EVENTS];
      char line[160];
      if (EVENT_WEIGHT[e.kind] < least) continue;
      World::tell(e, line);
      printf("%6u  %s\n", e.year, line);
    }
    if (s.year % 500 == 0) {
      const Glance g = glance(lab->w);
      printf("%6u  -- %s, age of %s: %d nations, %d towns, %.0f00 people, %+.1f degrees\n", s.year, FORM_NAMES[g.form], AGE_NAMES[g.age],
             g.nations, g.towns, g.pop, g.warmth);
    }
  });
}

static std::string film(uint32_t seed, uint32_t years, const std::string &name) {
  constexpr int EVERY = 10, PIXELS = SCREEN_W * SCREEN_H;
  auto lab = std::make_unique<Lab>();
  View view;
  std::vector<uint16_t> now(PIXELS), before(PIXELS);
  std::vector<uint8_t> packed(1 << 20);
  std::string data, frames, chronicle;
  z_stream z = {};
  deflateInit2(&z, 9, Z_DEFLATED, -15, 9, Z_DEFAULT_STRATEGY);
  auto squeeze = [&](const void *from, size_t bytes, int how) {
    z.next_in = (Bytef *)from, z.avail_in = (uInt)bytes;
    do {
      z.next_out = packed.data(), z.avail_out = (uInt)packed.size();
      deflate(&z, how);
      data.append((char *)packed.data(), packed.size() - z.avail_out);
    } while (!z.avail_out);
  };
  lab->w.begin(seed, &lab->scratch);
  char line[400], text[160];
  live(lab->w, years + 1, [&](uint32_t told) {
    const State &s = lab->w.s;
    for (; told < s.eventCount; told++) {
      const Event &e = s.events[told % EVENTS];
      if (EVENT_WEIGHT[e.kind] < 2) continue;
      World::tell(e, text);
      snprintf(line, sizeof line, "%s[%u,%d,%d,%d,\"%s\"]", chronicle.empty() ? "" : ",", e.year, EVENT_WEIGHT[e.kind], e.x, e.y, text);
      chronicle += line;
    }
    if (s.year % EVERY) return;
    // Each frame is stored as what changed, so that it can be played both ways.
    view.paint(lab->w, s.year * 3, now.data());
    // Changes too slight to see wait until they add up, or the page would be several times as large.
    for (int i = 0; i < PIXELS; i++) {
      const int a = before[i], b = now[i];
      if (abs((a >> 11) - (b >> 11)) + abs((a >> 5 & 63) - (b >> 5 & 63)) / 2 + abs((a & 31) - (b & 31)) < 7) now[i] = a;
      before[i] ^= now[i];
    }
    squeeze(before.data(), PIXELS * 2, Z_NO_FLUSH);
    before = now;
    const Glance g = glance(lab->w);
    std::vector<int> order;
    for (int n = 0; n < NATIONS; n++)
      if (s.nations[n].alive) order.push_back(n);
    std::sort(order.begin(), order.end(), [&](int a, int b) { return s.nations[a].pop > s.nations[b].pop; });
    snprintf(line, sizeof line, "%s[%d,%d,%d,%d,%d,[", frames.empty() ? "" : ",", (int)(g.pop + 0.5f), g.age, g.form, (int)roundf(g.warmth * 10), g.nations);
    frames += line;
    for (size_t i = 0; i < order.size() && i < 6; i++) {
      const Nation &n = s.nations[order[i]];
      spell(n.name, text);
      const Color c = hueColor(n.hue);
      snprintf(line, sizeof line, "%s[\"%s\",\"%02x%02x%02x\",%d,%d]", i ? "," : "", text, (int)c.r, (int)c.g, (int)c.b, (int)(n.pop + 0.5f), World::ageOf(n.tech));
      frames += line;
    }
    frames += "]]";
  });
  squeeze(nullptr, 0, Z_FINISH);
  deflateEnd(&z);
  static const char *const DIGITS = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string text64;
  for (size_t i = 0; i < data.size(); i += 3) {
    const uint32_t v = (uint8_t)data[i] << 16 | (i + 1 < data.size() ? (uint8_t)data[i + 1] : 0) << 8 | (i + 2 < data.size() ? (uint8_t)data[i + 2] : 0);
    for (int k = 0; k < 4; k++) text64 += i + k <= data.size() ? DIGITS[v >> (18 - 6 * k) & 63] : '=';
  }
  printf("world %u: %.1f MB\n", seed, text64.size() / 1e6);
  return "{\"seed\":" + std::to_string(seed) + ",\"name\":\"" + name + "\",\"every\":" + std::to_string(EVERY) + ",\"frames\":[" + frames +
         "],\"chronicle\":[" + chronicle + "],\"pictures\":\"" + text64 + "\"}";
}
static std::string whole(const char *path) {
  std::string all;
  if (FILE *f = fopen(path, "rb")) {
    char part[4096];
    for (size_t n; (n = fread(part, 1, sizeof part, f));) all.append(part, n);
    fclose(f);
  }
  return all;
}

int main(int argc, char **argv) {
  const std::string mode = argc > 1 ? argv[1] : "";
  auto number = [&](int i, int otherwise) { return argc > i ? atoi(argv[i]) : otherwise; };
  if (mode == "survey") survey(number(2, 240), number(3, 20000), number(4, 1));
  else if (mode == "story") story(number(2, 1), number(3, 5000), number(4, 4));
  else if (mode == "film" && argc > 5) {
    std::string page = whole("tools/world_film.html");
    const size_t at = page.find("/*WORLDS*/");
    if (at == std::string::npos) return fprintf(stderr, "Run this from the folder firmware\n"), 1;
    std::vector<std::string> films((argc - 4) / 2);
    std::vector<std::thread> threads;
    for (size_t i = 0; i < films.size(); i++)
      threads.emplace_back([&, i] { films[i] = film(atoi(argv[4 + i * 2]), number(3, 6000), argv[5 + i * 2]); });
    for (auto &t : threads) t.join();
    std::string all;
    for (auto &f : films) all += (all.empty() ? "" : ",") + f;
    page.replace(at, 10, all);
    FILE *f = fopen(argv[2], "wb");
    if (!f || fwrite(page.data(), 1, page.size(), f) != page.size() || fclose(f)) return perror(argv[2]), 1;
  }
  else return fprintf(stderr, "world_lab survey [worlds] [years] [first seed]\nworld_lab story [seed] [years] [least weight]\n"), 1;
}
