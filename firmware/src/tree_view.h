// Paints the tree of tree.h and its hill into a layer. Plain C++, so it also runs on a computer.
//
// The ground is only painted again when it has changed, and the tree whenever its branches have moved,
// which need not be for every frame. The layer does not hold colours, but what there is and which way it
// faces. tree_scene.h turns that into colours for every frame, so the light, the seasons and the snow on
// the ground can change without painting any of it again.
//
// A pixel of the layer: how much it covers (0 to 15) << 12 | material << 8 | shade << 4 | side. Shade is
// how much it faces the sky, and side goes from 0, facing left, to 15, facing right.
#pragma once
#include "quick.h"
#include "tree.h"
#include "tree_sway.h"

// What runs most often is kept in fast memory: both processors share one small cache for code.
#ifdef ESP_PLATFORM
#include <esp_attr.h>
#define TREE_IN_RAM __attribute__((noinline)) IRAM_ATTR
#else
#define TREE_IN_RAM
#endif

namespace tree {

constexpr int SCREEN_W = 172, SCREEN_H = 320;

enum Material : uint8_t {
  BARK, DEADWOOD, LEAF, LEAVES_END = LEAF + 6,  // six kinds of leaves, which turn one after the other
  BLOSSOM = LEAVES_END, NUT, WHITE,
  GRASS,    // shade: its texture, and which of it is covered with snow last
  FLOWER,   // shade: seen if there are more flowers than this; side: its colour
  LITTER,   // the same for leaves on the ground
  DARK, STRAW, MATERIALS
};
static_assert(MATERIALS == 16, "4 bits");

struct Spot {
  float x, y;
};

inline float groundAt(float x) {  // the top of the hill, in rows of the screen
  const float d = x - 86;
  return 265 + 0.0032f * d * d + 1.3f * sinf(x * 0.075f + 1) + 0.7f * sinf(x * 0.19f);
}

// What the scene has to know of the tree to put animals into it. In pixels of the screen.
struct Look {
  static constexpr int PERCHES = 28, TIPS = 64, TRUNK = 48;
  Spot foot;
  float height, left, right, middle;  // of the crown: from the foot, and its middle row
  int perchCount, tipCount, trunkCount;
  Spot perches[PERCHES], tips[TIPS], trunk[TRUNK];
  float trunkWidth[TRUNK];
  Spot nest, hollow;
  bool hasNest, hasHollow;
  uint32_t version;  // of the tree: as long as it is the same, so are the numbers of perches and tips
};

class View {
 public:
  static constexpr int GROUND_TOP = 232;  // the ground, with all that is on it, is below this row
  static constexpr int GROUND_PIXELS = SCREEN_W * (SCREEN_H - GROUND_TOP);
  static constexpr int EDGE = 1200;                            // pixels of the grass in front of the tree, at most
  static constexpr int GROUND_ROOM = GROUND_PIXELS + 2 * EDGE;  // for the ground, and then for each of those where it is and what
  static constexpr int BANDS = 8;

  // Lets the branches move on. wind: as Hill::air(), but smooth.
  void move(float dt, const Hill &hill, float wind) { sway.step(dt, hill, wind); }

  // To paint it all, call this, and then paintBand() for each of the bands and describe(), all of which can be
  // done at the same time. ground: GROUND_ROOM, which has to stay as it is.
  void begin(const Hill &hill, uint16_t *ground);
  // out: SCREEN_W * SCREEN_H pixels.
  void paintBand(int band, const uint16_t *ground, uint16_t *out) const;

  void describe(Look &l) const {
    const State &s = h->s;
    l.foot = foot, l.version = version;
    l.height = h->height, l.left = h->left, l.right = h->right;
    l.perchCount = l.tipCount = l.trunkCount = 0;
    int leaves = 0, perches = 0;
    float sum = 0;
    for (int i = 0; i < s.count; i++) {
      const Node &n = s.nodes[i];
      if (h->shows(n)) leaves++, sum += h->at[i].y;
      if (n.order() == 0 && n.is(Node::MAIN) && l.trunkCount < Look::TRUNK) l.trunk[l.trunkCount] = place(i), l.trunkWidth[l.trunkCount++] = n.width / 256.0f;
      perches += sits(i);
    }
    l.middle = foot.y - (leaves ? sum / leaves : h->height * 0.6f);
    int leaf = 0, perch = 0;
    for (int i = 0; i < s.count; i++) {
      if (h->shows(s.nodes[i]) && l.tipCount < Look::TIPS && leaf++ * Look::TIPS >= l.tipCount * leaves) l.tips[l.tipCount++] = place(i);
      if (sits(i) && l.perchCount < Look::PERCHES && perch++ * Look::PERCHES >= l.perchCount * perches) {
        const Spot p = place(i);
        l.perches[l.perchCount++] = {p.x, p.y - s.nodes[i].width / 512.0f};
      }
    }
    l.hasNest = s.nestAt >= 0, l.hasHollow = s.hollowAt >= 0;
    if (l.hasNest) l.nest = place(s.nestAt);
    if (l.hasHollow) l.hollow = place(s.hollowAt);
  }

 private:
  class Brush;
  bool sits(int i) const {  // whether a bird could
    const Node &n = h->s.nodes[i];
    return n.order() > 0 && n.width > 230 && n.width < 900 && fabsf(n.dy / 127.0f) < 0.75f && h->at[i].z > -20 && h->at[i].y > 18;
  }
  const Hill *h = nullptr;
  Sway sway;
  Spot foot = {86, 266};
  bool painted = false;
  uint32_t version = 0;
  int16_t stops[SCREEN_W];  // the last row of what is rooted
  int16_t order[NODES];     // from the back to the front
  bool tip[NODES];
  uint8_t ends[NODES];      // how much the tree turns where a node ends, 0 to 255
  struct Reach {
    int16_t from, to;  // rows that it may cover
  } reach[NODES];
  bool buried[NODES];  // its wood is not to be seen
  static constexpr int STRUCK = 80;
  int16_t struck[STRUCK];   // where lightning went down
  int struckCount = 0, edgeCount = 0;
  int16_t bands[BANDS + 1];  // the first row of each
  mutable uint8_t full[SCREEN_H][SCREEN_W / 8 + 2];  // a bit for each pixel that is covered; each band has its own rows
  // An ellipse: how much it covers is k - xx * x * x - xy * x * y - yy * y * y, up to 15, and it ends at wide and high.
  struct Oval {
    float k, xx, xy, yy, wide, high;
  };
  // Leaves, ready to be put down: 8 by 8 pixels, each with 4 bits for how much it covers. There is one for
  // each size, direction, and half of a pixel that it can be off by.
  static constexpr int SIZES = 5, TURNS = 8, OFF = 2;
  static constexpr float LEAST = 0.5f, MOST = 2.4f;
  struct Leaf {
    uint32_t covers[8];
    uint8_t any[8];  // a bit for each pixel that it covers at all
  } leaves[SIZES][TURNS][OFF][OFF];
  int8_t wave[256];  // a sine
  static constexpr int BARK_W = 64, BARK_H = 64;
  int8_t bark[BARK_H][BARK_W];  // its furrows, which repeat
  bool prepared = false;

  Spot place(int i) const { return {foot.x + sway.x[i], foot.y - sway.y[i]}; }  // where a node ends now

  void prepare() {
    prepared = true;
    for (int i = 0; i < 256; i++) wave[i] = (int8_t)floorf(127 * quick::sine(i * (TAU / 256)) + 0.5f);
    for (int i = 0; i < SIZES; i++)
      for (int k = 0; k < TURNS; k++) {
        const float size = LEAST + i * ((MOST - LEAST) / (SIZES - 1));
        const Oval o = oval(size * 1.25f, size * 0.85f, k * (TAU / 2 / TURNS));
        for (int c = 0; c < OFF * OFF * 8; c++) {
          const float y = (c & 7) - 3.5f - (c / 8 / OFF - 0.5f) / OFF;
          uint32_t row = 0, any = 0;
          for (int j = 0; j < 8; j++) {
            const float x = j - 3.5f - (c / 8 % OFF - 0.5f) / OFF;
            const uint32_t cover = (uint32_t)clamp(o.k - o.xx * x * x - o.xy * x * y - o.yy * y * y, 0, 15);
            row |= cover << j * 4, any |= (cover > 0) << j;
          }
          Leaf &l = leaves[i][k][c / 8 / OFF][c / 8 % OFF];
          l.covers[c & 7] = row, l.any[c & 7] = (uint8_t)any;
        }
      }
    // Lumps, as many as make it repeat without a seam.
    constexpr int ACROSS = BARK_W / 8, UP = BARK_H / 8;
    for (int y = 0; y < BARK_H; y++)
      for (int x = 0; x < BARK_W; x++) {
        const int ix = x / 8, iy = y / 8;
        const float u = smooth((x & 7) / 8.0f), v = smooth((y & 7) / 8.0f);
        auto at = [&](int a, int b) { return hashed(3 + a % ACROSS * 7919 + b % UP * 104729); };
        const float n = (at(ix, iy) * (1 - u) + at(ix + 1, iy) * u) * (1 - v) + (at(ix, iy + 1) * (1 - u) + at(ix + 1, iy + 1) * u) * v;
        bark[y][x] = (int8_t)(3.4f * 16 * (n - 0.5f));
      }
  }

  static Oval oval(float rx, float ry, float turn) {
    const float c = quick::cosine(turn), s = quick::sine(turn), ox = quick::over(rx), oy = quick::over(ry);
    const float ax = c * ox, ay = s * ox, bx = -s * oy, by = c * oy;
    const float soft = 7.5f * least(rx, ry);  // half of 15, as 1 - d is about (1 - d * d) / 2 at the edge
    return {soft + 7.5f, soft * (ax * ax + bx * bx), 2 * soft * (ax * ay + bx * by), soft * (ay * ay + by * by),
            quick::root(rx * rx * c * c + ry * ry * s * s) + 0.5f, quick::root(rx * rx * s * s + ry * ry * c * c) + 0.5f};
  }
  static float smooth(float t) { return t * t * (3 - 2 * t); }
  static float lump(uint32_t seed, float x, float y) {
    const int ix = (int)x, iy = (int)y;
    const float u = smooth(x - ix), v = smooth(y - iy);
    auto at = [&](int a, int b) { return hashed(seed + a * 7919 + b * 104729); };
    return (at(ix, iy) * (1 - u) + at(ix + 1, iy) * u) * (1 - v) + (at(ix, iy + 1) * (1 - u) + at(ix + 1, iy + 1) * u) * v;
  }

  bool wasStruck(int i) const {
    for (int k = struckCount; k-- > 0;)
      if (struck[k] == i) return true;
    return false;
  }
  float turns(int i, int parent) const {  // the sine of the angle between them
    const int before = h->s.nodes[parent].parent;
    const Vec o = before < 0 ? Vec{0, 0, 0} : Vec{sway.x[before], sway.y[before], 0};
    const float ax = sway.x[parent] - o.x, ay = sway.y[parent] - o.y, bx = sway.x[i] - sway.x[parent], by = sway.y[i] - sway.y[parent];
    const float long_ = (ax * ax + ay * ay) * (bx * bx + by * by);
    return long_ < 0.01f || ax * bx + ay * by < 0 ? 1 : fabsf(ax * by - ay * bx) * quick::overRoot(long_);
  }
};

// Paints some rows of the layer. Two processors can each have one.
class View::Brush {
 public:
  // pixels: room for rows top to bottom - 1.
  Brush(const View &view, uint16_t *pixels, int top, int bottom) : v(view), h(view.h), foot(view.foot), pixels(pixels), top(top), bottom(bottom) {}

  void paintHill() {
    paintGround();
    rooted = true;
    if (h->s.stump.width > 0) paintStump();
    rooted = false;
    for (const Sprout &p : h->s.sprouts)
      if (p.size > 0) paintSprout(p);
  }
  void paintEdge() {
    for (int i = 0; i < 150; i++) {
      const float x = hashed(i * 3 + 1) * SCREEN_W, tall = 1.5f + 3.6f * hashed(i * 3 + 2) * (0.5f + 0.5f * lump(9, x / 14, 0)), bow = (hashed(i * 3 + 3) - 0.5f) * 3;
      const float y = groundAt(x) + 1.5f;
      line({x, y}, {x + bow, y - tall}, 0.42f, pixel(GRASS, 6 + 7 * hashed(i + 77), 7.5f + bow * 2));
    }
  }
  void paintRest() {  // all but the ground, and the grass in front
    hides = rooted = true;
    paintTree();
  }

 private:
  const View &v;
  const Hill *const h;
  const Spot foot;
  uint16_t *const pixels;
  const int top, bottom;
  bool rooted = false;  // whether what is being painted ends at the ground
  bool hides = false;   // whether what has been painted already is in front, so that most of what it hides can be left out

  static uint16_t pixel(int material, float shade, float side) {
    const int a = (int)(clamp(shade, 0, 15) + 0.5f), b = (int)(clamp(side, 0, 15) + 0.5f);
    return (uint16_t)(material << 8 | a << 4 | b);
  }

  void put(int x, int y, int cover, uint16_t what) {
    if (cover <= 0 || x < 0 || x >= SCREEN_W || y < top || y >= bottom) return;
    if (y > GROUND_TOP && rooted && y > v.stops[x]) return;
    dot(pixels + (y - top) * SCREEN_W + x, x, y, cover, what);
  }
  // Where it is covered by half, that is as good as all of it. cover: 1 or more.
  void dot(uint16_t *p, int x, int y, int cover, uint16_t what) {
    const int was = *p >> 12;
    if (!hides) {  // what comes later is in front
      if (cover >= 15) *p = 0xF000 | what;
      else if (!was || cover > 7) *p = (uint16_t)((cover > was ? cover : was) << 12 | what);
      return;
    }
    if (was == 15) return;
    if (cover >= 15) cover = 15, v.full[y][x >> 3] |= 1 << (x & 7);
    if (was <= 7 && (!was || cover > 7)) *p = (uint16_t)((cover > was ? cover : was) << 12 | what);
    else if (cover > was) *p = (uint16_t)(cover << 12 | (*p & 0xFFF));
  }

  // A line from a to b, ra and rb wide to each side. F(along, across): along is 0 to 1, across -1 to 1.
  // Its ends are round, but reach no further than endA and endB. Where the next piece goes on in nearly
  // the same direction, more than that would only be painted over.
  template <typename F>
  void stroke(Spot a, Spot b, float ra, float rb, F what, float endA = 99, float endB = 99) {
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    const float one = l2 > 1e-4f ? quick::overRoot(l2) : 0, ux = one ? dx * one : 1, uy = dy * one, l = l2 * one;
    const float r = most(ra, rb) + 0.5f, before = -least(r, endA), after = l + least(r, endB);
    const int faint = r < 1 ? (int)(30 * (r - 0.5f)) : 15;
    const float overA = quick::over(most(ra, 0.5f)), overB = quick::over(most(rb, 0.5f));
    const float wider = (rb - ra) * one, thinner = (overB - overA) * one;
    const float reachY = fabsf(ux) * r, tops = least(before * uy, after * uy), lows = most(before * uy, after * uy);
    const int y0 = (int)most(top, a.y + tops - reachY), y1 = (int)least(bottom - 1, a.y + lows + reachY);
    const float overX = fabsf(ux) > 0.01f ? quick::over(ux) : 0, overY = fabsf(uy) > 0.01f ? quick::over(uy) : 0;
    const float reachX = r * fabsf(overY), slant = ux * overY;
    for (int y = y0; y <= y1; y++) {
      // Only the part of the row that it covers.
      const float py = y + 0.5f - a.y;
      float from = -1000, to = 1000;
      if (overY) from = py * slant - reachX, to = py * slant + reachX;
      if (overX) {
        const float p = (before - py * uy) * overX, q = (after - py * uy) * overX;
        from = most(from, least(p, q)), to = least(to, most(p, q));
      }
      const int x0 = (int)most(0, a.x + from);
      int x1 = (int)least(SCREEN_W - 1, a.x + to);
      if (y > GROUND_TOP && rooted)
        while (x1 >= x0 && y > v.stops[x1]) x1--;
      float along = (x0 + 0.5f - a.x) * ux + py * uy, off = (x0 + 0.5f - a.x) * uy - py * ux;
      for (int x = x0; x <= x1; x++, along += ux, off += uy) {
        const float in = along < 0 ? 0 : along > l ? l : along, past = along - in;
        const float cover = ra + in * wider + 0.5f - (past ? quick::root(off * off + past * past) : fabsf(off));
        if (cover <= 0) continue;
        put(x, y, cover >= 1 ? faint : (int)(faint * cover), what(in * one, clamp(off * (overA + in * thinner), -1, 1)));
      }
    }
  }
  // The same with whole numbers, for the many pieces of a tree. F(along, across): 0 to 256, and -256 to 256.
  template <typename F>
  TREE_IN_RAM void limb(Spot a, Spot b, float ra, float rb, float endA, float endB, F what) {
    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
    if (l2 < 0.01f) return;
    const float one = quick::overRoot(l2), ux = dx * one, uy = dy * one, l = l2 * one;
    const float r = most(ra, rb) + 0.5f, before = -least(r, endA), after = l + least(r, endB);
    const float reachY = fabsf(ux) * r, tops = least(before * uy, after * uy), lows = most(before * uy, after * uy);
    const int y0 = (int)most(top, a.y + tops - reachY), y1 = (int)least(bottom - 1, a.y + lows + reachY);
    if (y0 > y1) return;
    const float overX = fabsf(ux) > 0.01f ? quick::over(ux) : 0, overY = fabsf(uy) > 0.01f ? quick::over(uy) : 0;
    const float reachX = r * fabsf(overY), slant = ux * overY, across = quick::over(most(0.5f, (ra + rb) * 0.5f));
    constexpr float ONE = 65536;
    const int faint = r < 1 ? (int)(30 * (r - 0.5f)) : 15;
    const int stepU = (int)(ONE * ux), stepV = (int)(ONE * uy), end = (int)(ONE * l), wide = (int)(ONE * (ra + 0.5f));
    const int taper = (int)(256 * (rb - ra) * one), part = (int)(256 * 256 * one), side = (int)(256 * across);
    for (int y = y0; y <= y1; y++) {
      const float py = y + 0.5f - a.y;
      float from = -1000, to = 1000;  // the part of the row that it covers
      if (overY) from = py * slant - reachX, to = py * slant + reachX;
      if (overX) {
        const float p = (before - py * uy) * overX, q = (after - py * uy) * overX;
        from = most(from, least(p, q)), to = least(to, most(p, q));
      }
      const int x0 = (int)most(0, a.x + from);
      int x1 = (int)least(SCREEN_W - 1, a.x + to);
      if (y > GROUND_TOP && rooted)
        while (x1 >= x0 && y > v.stops[x1]) x1--;
      const float px = x0 + 0.5f - a.x;
      int along = (int)(ONE * (px * ux + py * uy)), off = (int)(ONE * (px * uy - py * ux));
      uint16_t *to_ = pixels + (y - top) * SCREEN_W + x0;
      for (int x = x0; x <= x1; x++, to_++, along += stepU, off += stepV) {
        if (*to_ >= 0xF000) continue;
        const int in = along < 0 ? 0 : along > end ? end : along, d = off < 0 ? -off : off, w = wide + (in >> 8) * taper;
        int cover = w - d;
        if (cover <= 0) continue;
        const int past = in > along ? in - along : along - in;
        if (past && cover - past < 65536) {  // near the edge of a round end
          const float p = past * (1 / ONE), o = d * (1 / ONE);
          cover = w - (int)(ONE * quick::root(o * o + p * p));
          if (cover <= 0) continue;
        }
        int c = (off >> 8) * side >> 8;
        c = c < -256 ? -256 : c > 256 ? 256 : c;
        const uint16_t color = what((in >> 8) * part >> 16, c);
        const int covers = cover >= 65536 ? faint : cover * faint >> 16;
        if (covers) dot(to_, x, y, covers, color);
      }
    }
  }
  template <typename T>
  static void swap(T &a, T &b) {
    const T c = a;
    a = b, b = c;
  }
  // The same for thin ones, which are most of them. what: from its one side to the other.
  TREE_IN_RAM void twig(Spot a, Spot b, float ra, float rb, const uint16_t *what) {
    float dx = b.x - a.x, dy = b.y - a.y;
    const bool steep = fabsf(dy) >= fabsf(dx);
    if (!steep) a = {a.y, a.x}, b = {b.y, b.x}, swap(dx, dy);
    // From here on it goes along y, and x is across.
    bool turned = steep ? dy < 0 : dy > 0;  // which of its sides comes first
    if (dy < 0) swap(a, b), swap(ra, rb), dx = -dx, dy = -dy;
    if (dy < 0.05f) return;
    const float one = quick::over(dy), slope = dx * one, wider = 1 + 0.42f * slope * slope;
    const float from = a.y - 0.6f * ra, to = b.y + 0.6f * rb;
    const int first = steep ? top : 0, last = steep ? bottom - 1 : SCREEN_W - 1;
    const int y0 = (int)most(first, from + 0.5f), y1 = (int)least(last, to - 0.5f);
    if (y0 > y1) return;
    constexpr float ONE = 65536;
    const int least_ = steep ? 0 : top, most_ = steep ? SCREEN_W - 1 : bottom - 1;
    const int stepC = (int)(ONE * slope), stepW = (int)(ONE * (rb - ra) * one * wider);
    const float in = y0 + 0.5f - a.y;
    int c = (int)(ONE * (a.x + in * slope)), w = (int)(ONE * wider * (ra + in * (rb - ra) * one));
    const bool low = rooted && (steep ? y1 : (int)most(a.x, b.x) + 3) > GROUND_TOP;
    for (int y = y0; y <= y1; y++, c += stepC, w += stepW) {
      int x0 = (c - w) >> 16, x1 = (c + w) >> 16;
      if (x0 < least_) x0 = least_;
      if (x1 > most_) x1 = most_;
      for (int x = x0; x <= x1; x++) {
        const int e = (x << 16) + 32768 - c, d = e < 0 ? -e : e;
        int cover = w + 32768 - d;
        if (cover > 2 * w) cover = 2 * w;
        const int covers = cover >= 65536 ? 15 : cover * 15 >> 16;
        if (covers <= 0) continue;
        const int k = e < 0 ? 2 * d > w ? 0 : 1 : 2 * d > w ? 3 : 2;
        const uint16_t color = what[turned ? 3 - k : k];
        if (low) {
          steep ? put(x, y, covers, color) : put(y, x, covers, color);
          continue;
        }
        steep ? dot(pixels + (y - top) * SCREEN_W + x, x, y, covers, color) : dot(pixels + (x - top) * SCREEN_W + y, y, x, covers, color);
      }
    }
  }
  void line(Spot a, Spot b, float r, uint16_t what) {
    stroke(a, b, r, r, [&](float, float) { return what; });
  }

  void blob(float cx, float cy, const Oval &o, uint16_t what) {
    const int x0 = (int)most(0, cx - o.wide), x1 = (int)least(SCREEN_W - 1, cx + o.wide);
    const int y0 = (int)most(top, cy - o.high), y1 = (int)least(bottom - 1, cy + o.high);
    constexpr float ONE = 4096;
    const float px = x0 + 0.5f - cx;
    const int bends = (int)(-2 * ONE * o.xx);
    for (int y = y0; y <= y1; y++) {
      const float py = y + 0.5f - cy;
      // From one pixel to the next, that only takes two sums.
      int cover = (int)(ONE * (o.k - px * (o.xx * px + o.xy * py) - o.yy * py * py)), more = (int)(-ONE * (o.xx * (2 * px + 1) + o.xy * py));
      uint16_t *to = pixels + (y - top) * SCREEN_W + x0;
      const bool ends = rooted && y > GROUND_TOP;
      for (int x = x0; x <= x1; x++, to++, cover += more, more += bends) {
        if (cover < (int)ONE || ends && y > v.stops[x]) continue;
        dot(to, x, y, cover >> 12, what);
      }
    }
  }
  void blob(float cx, float cy, float rx, float ry, float turn, uint16_t what) { blob(cx, cy, oval(rx, ry, turn), what); }
  // x and y have 8 bits for parts of a pixel.
  TREE_IN_RAM void leaf(int x, int y, int size, int turn, uint16_t what) {
    const int left = ((x + 128) >> 8) - 4, up = ((y + 128) >> 8) - 4;
    if (left <= -8 || left >= SCREEN_W || up <= top - 8 || up >= bottom) return;
    const Leaf &l = v.leaves[size][turn < TURNS ? turn : 0][((y + 128) & 255) * OFF >> 8][((x + 128) & 255) * OFF >> 8];
    if (left < 0 || left > SCREEN_W - 8 || up > GROUND_TOP - 8) {  // it goes over an edge
      for (int j = 0; j < 8; j++)
        for (int i = 0; i < 8; i++) put(left + i, up + j, l.covers[j] >> i * 4 & 15, what);
      return;
    }
    const int first = up < top ? top - up : 0, last = up + 8 > bottom ? bottom - up : 8, bit = left & 7;
    uint8_t *full = v.full[up + first] + (left >> 3);
    uint16_t *to = pixels + (up + first - top) * SCREEN_W + left;
    for (int j = first; j < last; j++, to += SCREEN_W, full += sizeof v.full[0]) {
      const uint32_t is = full[0] | full[1] << 8;
      uint32_t left_ = l.any[j] & ~(is >> bit), now = 0;  // the pixels that are not hidden, and those that will be full
      if (!left_) continue;
      uint32_t w = l.covers[j];
      uint16_t *p = to;
      for (uint32_t one = 1; left_; left_ >>= 1, w >>= 4, p++, one <<= 1) {
        if (!(left_ & 1)) continue;
        const uint32_t c = w & 15, was = *p >> 12;
        if (c == 15) now |= one;
        if (was <= 7 && (!was || c > 7)) *p = (uint16_t)((c > was ? c : was) << 12 | what);
        else if (c > was) *p = (uint16_t)(c << 12 | (*p & 0xFFF));
      }
      if (now) now <<= bit, full[0] |= now, full[1] |= now >> 8;
    }
  }

  // -------------------------------------------------------------------------------------------
  // The hill

  void paintGround() {
    const State &s = h->s;
    const float crown = h->size() > 0.1f ? (h->right - h->left) * 0.5f : 0;
    for (int x = 0; x < SCREEN_W; x++) {
      const float top = groundAt(x + 0.5f), faces = 7.5f + 0.05f * (x - 86);
      for (int y = (int)top; y < SCREEN_H; y++) {
        const float deep = y - top;
        // Tufts, which look larger and further apart towards the viewer.
        const float size = 1 + deep * 0.03f, bow = 5 * lump(4, x / 23.0f + 3, y / 17.0f);
        const uint32_t r = hash(x * 911 + y * 3571 + 5);
        const float n = lump(1, (x + bow) / (1.7f * size) + 40, (y + bow) / (2.6f * size)) * 0.42f + lump(2, (x + 2 * bow) / 13.0f, y / 7.0f) * 0.42f + (r & 255) * (0.16f / 255);
        float shade = 4.8f + 8 * n - deep * 0.045f;
        if (crown > 0) shade -= 2.6f * ramp(1, 0.2f, fabsf(x - foot.x) / (crown + 8)) * ramp(26, 2, deep);
        uint16_t what = pixel(GRASS, clamp(shade, 0.6f, 15), faces + ((r >> 9 & 255) / 255.0f - 0.5f) * 2.4f);
        if (deep > 2 && r % 83 == 0) what = pixel(FLOWER, 1 + (r >> 8) % 14, (r >> 16) % 6);
        else if (r % 11 == 1) {
          const float far = fabsf(x - foot.x) / (crown + 20);
          what = pixel(LITTER, 2 + ((r >> 8) & 7) + 7 * far, (r >> 20) & 15);
        }
        put(x, y, (int)(15 * clamp(deep + 0.7f, 0, 1)), what);
        if ((what >> 8 & 15) == FLOWER && y + 1 < SCREEN_H) put(x + 1, y, 15, what);
      }
    }
    (void)s;
  }

  // Blades of grass that stand out against what is behind them, also in front of the trunk.
  void paintStump() {
    const auto &p = h->s.stump;
    const float x = 86 + p.x, y = groundAt(x), w = p.width * 0.62f, rotten = clamp(p.age / 22, 0, 1), up = 6.5f * (1 - 0.55f * rotten);
    // The trunk lies where it fell, and sinks in.
    const float l = p.length * (1 - 0.35f * rotten), x2 = x + p.side * (w + 5), x3 = x2 + p.side * l;
    const float thick = w * 0.62f * (1 - 0.75f * rotten);
    if (thick > 0.8f)
      stroke({x2, groundAt(x2) + 5 - thick * 0.6f}, {x3, groundAt(x3) + 6 - thick * 0.3f}, thick, thick * 0.5f, [&](float t, float a) {
        return pixel(DEADWOOD, 8 + 5 * a * p.side + 3 * lump(5, t * 30 + 1, a * 2 + 5), 7.5f);
      });
    auto wood = [&](float t, float a) { return pixel(BARK, 5 + 5 * lump(6, a * 3.5f + 9, t * 2) - 2 * rotten, 7.5f + 3 * a); };
    for (int k = 0; k < 4; k++) {  // its roots
      const float out = (k < 2 ? -1 : 1) * (1.25f + 0.55f * (k & 1));
      stroke({x + out * w * 0.45f, y - up * 0.4f}, {x + out * w, y + 3}, w * 0.4f, w * 0.14f, wood);
    }
    for (int row = (int)(y - up); row < y + 6; row++) {
      const float t = clamp((row - y + up) / (up + 4), 0, 1), half = w * (0.96f + 0.2f * t * t);
      for (int column = (int)(x - half); column <= x + half; column++) {
        const float a = (column + 0.5f - x) / half;
        if (fabsf(a) <= 1) put(column, row, 15, pixel(BARK, 4 + 6 * lump(6, a * 3.5f + 9, t * 1.5f) - 2 * rotten, 7.5f + 6 * a));
      }
    }
    blob(x, y - up, w * 0.96f, w * 0.34f, 0, pixel(DEADWOOD, 13 - 6 * rotten, 7.5f));
    blob(x, y - up, w * 0.66f, w * 0.23f, 0, pixel(DEADWOOD, 9 - 5 * rotten, 7.5f));
    blob(x, y - up, w * 0.5f, w * 0.17f, 0, pixel(DEADWOOD, 12 - 7 * rotten, 7.5f));
  }

  void paintSprout(const Sprout &p) {
    const float x = 86.0f + p.x, y = groundAt(x) + 2, tall = 4 + 20 * p.size, green = h->leafage();
    const float bow = (hashed(p.x + 200) - 0.5f) * 4 * p.size;
    line({x, y}, {x + bow, y - tall}, 0.45f + 0.5f * p.size, pixel(BARK, 9, 7.5f));
    for (int i = 0; i < 3 + (int)(9 * p.size); i++) {
      const uint32_t r = hash(p.x * 31 + i * 77 + 900);
      const float up = tall * (0.4f + 0.62f * (r & 255) / 255.0f), side = (r >> 8 & 1 ? 1 : -1) * (1.6f + 2.6f * (r >> 9 & 127) / 127.0f * (0.4f + p.size));
      line({x + bow * up / tall, y - up + 1}, {x + bow * up / tall + side, y - up}, 0.3f, pixel(BARK, 9, 7.5f));
      if ((r >> 16 & 255) / 255.0f < green) blob(x + bow * up / tall + side, y - up - 0.5f, 1.9f, 1.2f, side > 0 ? 0.5f : -0.5f, pixel(LEAF + (r >> 24) % 6, 8 + (r >> 3 & 5), 7.5f + side * 1.5f));
    }
  }

  // -------------------------------------------------------------------------------------------
  // The tree

  Spot place(int i) const { return v.place(i); }

  void paintTree() {
    const State &s = h->s;
    const int n = s.count;
    if (!n) return;
    if (s.hollowAt >= 0) {
      const Spot p = place(s.hollowAt);
      const float w = clamp(s.nodes[s.hollowAt].width / 256.0f * 0.24f, 1.6f, 4);
      blob(p.x, p.y, w, w * 1.35f, 0, pixel(DARK, 2, 7.5f));
      blob(p.x, p.y, w + 1.1f, w * 1.35f + 1.1f, 0, pixel(BARK, 13, 7.5f));
    }
    // Where lightning went down, which is all the way to the ground. Other scars are from lost branches.
    for (int k = 0; k < v.struckCount; k++) {
      const int i = v.struck[k];
      const Node &o = s.nodes[i];
      const Spot a = o.parent < 0 ? Spot{foot.x, foot.y} : place(o.parent), b = place(i);
      const float w = o.width / 512.0f;
      stroke({a.x + w * 0.2f, a.y}, {b.x + w * 0.2f, b.y}, w * 0.15f, w * 0.15f, [&](float, float c) { return pixel(DEADWOOD, 7.5f, 7.5f + 5 * c); });
    }
    const float middle = (h->left + h->right) * 0.5f, half = quick::over(most(8, (h->right - h->left) * 0.5f));
    for (int k = n - 1; k >= 0; k--) {
      const int i = v.order[k];
      if (v.reach[i].from >= bottom || v.reach[i].to < top) continue;
      const Node &o = s.nodes[i];
      if (i == s.nestAt) paintNest(place(i));
      const float round = (h->at[i].x - middle) * half;  // which side of the crown it is on
      if (h->shows(o)) paintLeaves(i, o, round);
      paintWood(i, o);
    }
  }

  void paintWood(int i, const Node &o) {
    const State &s = h->s;
    if (v.buried[i]) return;
    const Spot a = o.parent < 0 ? Spot{foot.x, foot.y + 2} : place(o.parent), b = place(i);
    const float height = h->at[i].y, long_ = o.len / 16.0f;  // the bark does not move along it
    const float rb = o.width / 512.0f;
    float ra = o.parent < 0 ? rb * 1.25f : least(s.nodes[o.parent].width / 512.0f, rb * (o.is(Node::MAIN) ? 1.2f : 1.45f));
    const bool dead = o.is(Node::DEAD);
    const int material = dead ? DEADWOOD : BARK;
    const float dx = b.x - a.x, dy = b.y - a.y, one = quick::overRoot(dx * dx + dy * dy + 0.01f);
    const float nx = dy * one, ny = dx * one;  // across it; the second one is how much that points up
    const float depth = h->at[i].z * 0.03f, open = 5.5f + depth + o.light * (2.5f / 255);
    // Snow lies on what does not stand upright.
    const float lies = fabsf(dx) * one;
    if (s.load > 0.04f && lies > 0.3f) {
      const float thick = least(2.4f, 0.4f + 2.3f * s.load) * lies * (0.4f + 0.6f * least(1, rb));
      line({a.x, a.y - ra * 0.8f - thick * 0.4f}, {b.x, b.y - rb * 0.8f - thick * 0.4f}, thick * 0.6f, pixel(WHITE, 12 + depth, 7.5f));
    }
    if (o.is(Node::STUB) && rb > 1.3f) blob(b.x, b.y, least(1.7f, rb * 0.33f), least(2, rb * 0.4f), 0, pixel(BARK, 2.5f, 7.5f)), blob(b.x, b.y, least(2.6f, rb * 0.5f), least(3, rb * 0.6f), 0, pixel(BARK, 13, 9));  // a knot
    const float endA = o.is(Node::MAIN) && o.parent >= 0 ? 1.5f + ra * v.ends[o.parent] * (1 / 255.0f) : 99, endB = 1.5f + rb * v.ends[i] * (1 / 255.0f);
    // Shades and sides have 4 bits more than in a pixel, and what is across goes from -256 to 256.
    const int base = (int)(open * 16) + 8, lit = (int)(ny * 5 * 16), faces = (int)(nx * 7 * 16);
    if (rb > 1.6f) {
      const int column = (8 + o.order()) * 8, row = (int)((300 - height + long_) * (0.22f * 8 * 256)), rows = (int)(-long_ * (0.22f * 8));
      limb(a, b, ra, rb, endA, endB, [&](int t, int c) {
        const int shade = base + (lit * c >> 8) + v.bark[(row + rows * t) >> 8 & (BARK_H - 1)][(column + (c * 25 >> 8)) & (BARK_W - 1)], side = 128 + (faces * c >> 8);
        return (uint16_t)(material << 8 | (shade < 0 ? 0 : shade > 255 ? 15 : shade >> 4) << 4 | side >> 4);
      });
    } else {  // no furrows
      uint16_t what[4];
      for (int k = 0; k < 4; k++) what[k] = pixel(material, open + ny * (k - 1.5f) * 2.5f, 7.5f + nx * (k - 1.5f) * 3.5f);
      twig(a, b, ra, rb, what);
    }
    if (o.parent < 0 && rb > 2)  // the roots
      for (int k = 4; k >= 0; k--) {
        const float side = (k - 2) * 0.62f, out = rb * (1.1f + 0.35f * hashed(k + 50));
        stroke({foot.x + side * rb * 0.55f, foot.y - rb * 1.1f}, {foot.x + side * out * 1.3f, foot.y + 2.5f + 0.8f * (k & 1)}, rb * 0.42f, rb * 0.16f,
               [&](float, float c) { return pixel(material, 6 + 1.5f * c, 7.5f + side * 4 + 3 * c); });
      }
  }

  void paintLeaves(int i, const Node &o, float round) {
    const State &s = h->s;
    const Spot p = place(i);
    // What does not change when others fall off, so its leaves stay where they are.
    const uint32_t me = o.grain * 2654435761u + (uint8_t)o.dx * 40503u + (uint8_t)o.dz * 977u + o.len * 131u;
    const float open = s.leaf * o.grown * (1 / 255.0f), depth = h->at[i].z * (1 / 60.0f), lit = o.light * (1 / 255.0f);
    const float bright = 2.2f + 7.5f * lit + 2.4f * depth;
    const int group = (int)clamp(5.9f * (0.55f * hashed(me) + 0.45f * (1 - lit)), 0, 5);
    if (v.tip[i]) {
      const float chance = hashed(me + 5);
      if (s.load > 0.08f && (open > 0.3f || chance < 0.5f)) blob(p.x, p.y - 1.6f, 1.2f + 2.2f * s.load * (0.5f + open), 0.6f + 1.1f * s.load, 0, pixel(WHITE, 11 + 3 * depth, 7.5f + 4 * round));
      if (s.nuts > 0.02f && hashed(me + 9) < s.nuts * 0.8f) blob(p.x + 1, p.y + 2, 1.7f, 1.7f, 0, pixel(NUT, bright + 3, 7.5f + 5 * round));
      if (s.flowers > 0 && s.bloom > 0.02f && s.bloom < 2 && chance < 0.15f + 0.85f * s.flowers) {  // candles
        const float full = ramp(0, 0.8f, s.bloom) * ramp(2, 1.35f, s.bloom);
        const float tall = (3.5f + 3.5f * hashed(me + 6)) * (0.4f + 0.6f * full);
        if (hashed(me + 8) < full + 0.25f)
          for (int k = 4; k >= 0; k--) {
            const float up = k / 4.0f, w = (1.5f - 0.9f * up) * (0.5f + 0.5f * full);
            blob(p.x + (k & 1 ? 0.5f : -0.5f) * (1 - up), p.y - 1 - tall * up, w, w * 0.85f, 0, pixel(BLOSSOM, bright + 3 + 2 * up, 7.5f + 5 * round + (k & 1 ? 2 : -2)));
          }
      }
    }
    if (open <= 0.02f) return;
    // Whole numbers from here on: positions have 8 bits for parts of a pixel, and a circle is 256.
    const float shiver = v.sway.flutters * quick::sine(v.sway.rush * (0.75f + 0.5f * hashed(me + 11)) + (me & 1023));
    const int px = (int)(256 * (p.x + 0.35f * shiver)), py = (int)(256 * p.y), turned = (int)(v.sway.turn[i] * (256 / TAU) + 256), trembles = (int)(0.3f * 256 / TAU * 8 * shiver);
    const int reach = (int)(256 * (0.45f + 0.55f * open)), held = (int)(s.held * 256), whole = o.whole * 278 >> 8;
    const int small = (int)(256 * (SIZES - 1) * (1.55f * (0.3f + 0.7f * open) - LEAST) * (1 / (MOST - LEAST))) + 128, larger = (int)(256 * (SIZES - 1) * 0.95f * (0.3f + 0.7f * open) * (1 / (MOST - LEAST)));
    const int shade = (int)(256 * (bright - 0.6f)), side = (int)(256 * (8 + 5.2f * round));
    for (int k = 7; k >= 0; k--) {
      const uint32_t r = hash(me + k * 7919);
      if ((int)(r & 255) > held || (int)(r >> 8 & 255) > whole) continue;
      // Leaves tremble, each group of them for itself.
      const int a = (int)(r >> 16 & 255) + turned + ((k & 1 ? trembles : -trembles) >> 3), far = (307 + (int)(r >> 24) * 1382 / 256) * reach >> 8;
      const int ox = v.wave[(a + 64) & 255] * far >> 7, oy = (v.wave[a & 255] * far >> 7) * 205 >> 8;
      const uint32_t q = hash(r);
      const int size = (small + ((int)(q & 255) * larger >> 8)) >> 8;
      const int up = (shade - oy * 9 / 16 + (int)(q >> 8 & 511)) >> 8, faces = (side + ox * 3 / 4) >> 8;
      const int kind = group + ((r >> 5 & 7) == 7);
      leaf(px + ox, py + oy, size < 0 ? 0 : size > SIZES - 1 ? SIZES - 1 : size, ((a & 255) * TURNS >> 8) + 1,
           (uint16_t)((LEAF + (kind > 5 ? 0 : kind)) << 8 | (up < 0 ? 0 : up > 15 ? 15 : up) << 4 | (faces < 0 ? 0 : faces > 15 ? 15 : faces)));
    }
  }

  void paintNest(Spot p) {
    blob(p.x, p.y - 3, 3.4f, 0.8f, 0, pixel(DARK, 6, 7.5f));
    for (int k = 0; k < 9; k++) {
      const float a = hashed(k + 300) * 8 - 4;
      line({p.x + a - 1.5f, p.y - 0.5f - hashed(k + 320) * 2.4f}, {p.x + a + 1.5f, p.y - 0.5f - hashed(k + 340) * 2.4f}, 0.35f, pixel(STRAW, 5 + 9 * hashed(k + 360), 7.5f + a));
    }
    blob(p.x, p.y - 1.5f, 5, 2.4f, 0, pixel(STRAW, 7, 7.5f));
  }
};

inline void View::begin(const Hill &hill, uint16_t *ground) {
  if (!prepared) prepare();
  h = &hill;
  const State &s = hill.s;
  foot = {86.0f + s.base, groundAt(86.0f + s.base) + 1.5f};
  const bool changed = !painted || hill.changes != version;
  if (changed) {
    if (!painted) {  // the grass in front of the tree is always the same
      memset(ground, 0, GROUND_PIXELS * 2);
      Brush(*this, ground, GROUND_TOP, SCREEN_H).paintEdge();
      uint16_t *to = ground + GROUND_PIXELS;
      edgeCount = 0;
      for (int i = 0; i < GROUND_PIXELS && edgeCount < EDGE; i++)
        if (ground[i] >> 12) *to++ = (uint16_t)i, *to++ = ground[i], edgeCount++;
    }
    painted = true, version = hill.changes;
    for (int x = 0; x < SCREEN_W; x++) stops[x] = (int16_t)(groundAt(x) + 3.5f + 1.5f * hashed(x + 600));
    memset(ground, 0, GROUND_PIXELS * 2);
    Brush(*this, ground, GROUND_TOP, SCREEN_H).paintHill();
  }
  sway.pose(hill);

  const int n = s.count;
  constexpr int DEPTHS = 14;
  auto depth = [&](int i) { return (int)clamp((h->at[i].z + 63) * (DEPTHS / 126.0f), 0, DEPTHS - 1); };
  int from[DEPTHS + 1] = {};
  if (changed) {
    for (int i = 0; i < n; i++) from[depth(i) + 1]++;
    for (int d = 0; d < DEPTHS; d++) from[d + 1] += from[d];
    for (int i = 0; i < n; i++) order[from[depth(i)]++] = (int16_t)i, tip[i] = true, ends[i] = 255;
  }
  for (int i = 1; i < n; i++) {
    const Node &o = s.nodes[i];
    if (o.parent < 0) continue;
    if (changed && !o.is(Node::STUB)) tip[o.parent] = false;
    if (o.is(Node::MAIN)) ends[o.parent] = (uint8_t)least(255, 255 * turns(i, o.parent));
  }
  // So that there is about as much to do in each of the bands.
  constexpr int PART = 8;  // rows
  int work[SCREEN_H / PART], all = 0;
  for (int &w : work) w = 12;
  struckCount = 0;
  for (int i = 0; i < n; i++) {
    const Node &o = s.nodes[i];
    // What is left of a lost branch can be all inside of the other.
    buried[i] = o.is(Node::STUB) && o.parent >= 0 && o.len * 32 < s.nodes[o.parent].width;
    const float a = o.parent < 0 ? foot.y : place(o.parent).y, b = place(i).y;
    const float w = most(o.width * (0.75f / 256) + 5, hill.shows(o) || i == s.nestAt ? 12 : 0);
    reach[i].from = (int16_t)(least(a, b) - w - (tip[i] ? 4 : 0));
    reach[i].to = (int16_t)(most(a, b) + w);
    // Lightning goes all the way to the ground. Other scars are from lost branches.
    if (o.is(Node::SCAR) && struckCount < STRUCK && !o.is(Node::STUB) && o.width >= 900 && (o.parent < 0 || wasStruck(o.parent))) struck[struckCount++] = (int16_t)i;
    const int middle = (int)clamp((a + b) * (0.5f / PART), 0, SCREEN_H / PART - 1);
    work[middle] += 14 + (o.width * o.len >> 13) + (hill.shows(o) ? 20 : 0);
  }
  if (struckCount < 3) struckCount = 0;  // lost branches have left such a mark in older saves
  for (const int w : work) all += w;
  bands[0] = 0;
  for (int k = 0, band = 1, sum = 0; band <= BANDS; k++) {
    if (k < SCREEN_H / PART) sum += work[k];
    while (band <= BANDS && sum * BANDS >= all * band) bands[band++] = (int16_t)((k + 1) * PART);
  }
  bands[BANDS] = SCREEN_H;
}

inline void View::paintBand(int band, const uint16_t *ground, uint16_t *out) const {
  const int top = bands[band], bottom = bands[band + 1], air = top > GROUND_TOP ? top : bottom < GROUND_TOP ? bottom : GROUND_TOP;
  if (top == bottom) return;
  uint16_t *const to = out + top * SCREEN_W;
  memset(to, 0, (bottom - top) * SCREEN_W * 2);
  memset(full[top], 0, (bottom - top) * sizeof full[0]);
  if (bottom > GROUND_TOP)
    for (const uint16_t *e = ground + GROUND_PIXELS, *const end = e + 2 * edgeCount; e < end; e += 2) {
      const int at = e[0] + GROUND_TOP * SCREEN_W, y = at / SCREEN_W, x = at - y * SCREEN_W;
      if (y < top) continue;
      if (y >= bottom) break;
      out[at] = e[1];
      if (e[1] >= 0xF000) full[y][x >> 3] |= 1 << (x & 7);
    }
  Brush(*this, to, top, bottom).paintRest();
  // The ground is behind all of it.
  const uint16_t *from = ground + (air - GROUND_TOP) * SCREEN_W;
  for (uint16_t *p = out + air * SCREEN_W, *const end = out + bottom * SCREEN_W; p < end; p++, from++) {
    const int was = *p >> 12, c = *from >> 12;
    if (was == 15 || !c) continue;
    if (!was) *p = *from;
    else if (was <= 7 && c > 7) *p = *from;
    else if (c > was) *p = (uint16_t)(c << 12 | (*p & 0xFFF));
  }
}

}  // namespace tree
