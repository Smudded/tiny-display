// How the branches of tree.h move in the wind. Plain C++, so it also runs on a computer.
//
// Each piece of the tree turns a little at the joint with the one before, and takes everything that
// grows on it along. How far it turns is up to a spring. There is a spring for each thickness, as a limb
// swings slowly and a twig fast, and for each thickness there are many, which are never in step. So
// branches move on their own, the thin end of one lags behind or runs ahead of its thick part, and a gust
// arrives on one side of the crown before it gets to the other.
#pragma once
#include "quick.h"
#include "tree.h"

#pragma GCC push_options
#pragma GCC optimize("O3")

namespace tree {

class Sway {
 public:
  // Where each node ends now, as Hill::at does without wind, and how far it has turned to the right.
  float x[NODES], y[NODES], turn[NODES];
  float flutters = 0, rush = 0;  // how much leaves tremble, and the angle for a sine of it

  // wind: as Hill::air(), but smooth.
  void step(float dt, const Hill &hill, float wind) {
    if (dt > 0.05f) dt = 0.05f;
    if (!ready) begin();
    time += dt * (0.8f + 0.9f * fabsf(wind));
    if (time > 6000) time = 0;
    if (hill.knocked != knocks || hill.fallCount != falls) {  // a jolt goes through all of it
      const float jolt = hill.knocked != knocks ? 1.1f : hill.fallenCount > 8 ? 0.7f : 0.15f;
      for (Spring &s : springs) s.leans += jolt * random(-1, 1) * s.pace, s.bobs += jolt * random(-1, 1) * s.pace;
      knocks = hill.knocked, falls = hill.fallCount;
    }
    // What the wind was like lately, for the parts of the crown that it gets to later.
    const float gust = wind * (0.72f + 0.38f * quick::sine(time * 1.1f) + 0.22f * quick::sine(time * 2.7f + 1));
    since += dt;
    if (since > EVERY) since = 0, last = (last + 1) % PAST, past[last] = gust;
    const float rough = 0.05f + fabsf(gust);
    for (int i = 0; i < THICKS * KINDS; i++) {
      Spring &s = springs[i];
      const int zone = i % ZONES, late = wind > 0 ? zone : ZONES - 1 - zone;
      const float here = past[(last + PAST - late * 3) % PAST];
      const float a = quick::sine(time * s.fast + s.phase), b = quick::sine(time * s.fast * 1.62f + s.phase * 2.3f);
      // They all lean with the wind, but what they do around that is mostly their own.
      const float leanTo = 0.1f * wind + 0.35f * here + rough * (0.55f * a + 0.35f * b);
      const float bobTo = rough * (0.9f * b - 0.6f * a);
      s.leans += dt * s.pace * (s.pace * (leanTo - s.lean) - 0.42f * s.leans);
      s.lean += dt * s.leans;
      s.bobs += dt * s.pace * (s.pace * (bobTo - s.bob) - 0.36f * s.bobs);
      s.bob += dt * s.bobs;
    }
    flutters = clamp(1.3f * fabsf(gust) + 0.04f, 0, 1.4f);
    rush += dt * (5 + 7 * fabsf(gust));
    if (rush > 6000) rush = 0;
  }

  // Bends the tree the way the springs are now.
  void pose(const Hill &hill) {
    if (!ready) begin();
    const State &s = hill.s;
    for (int i = 0; i < s.count; i++) {
      const Node &n = s.nodes[i];
      const int p = n.parent;
      const Vec from = p < 0 ? Vec{0, 0, 0} : hill.at[p], to = hill.at[i];
      const float dx = to.x - from.x, dy = to.y - from.y;
      if (p < 0 || !n.is(Node::MAIN)) {  // a branch begins, and goes by the same kind of spring up to its tip
        const int zone = (int)clamp((to.x + 2 * ZONE) * (1 / ZONE), 0, ZONES - 1);
        const uint32_t any = hash(n.grain * 41u + (uint8_t)n.dx * 257u + (uint8_t)n.dz) >> 7;
        kind[i] = (uint8_t)(any % (KINDS / ZONES) * ZONES + zone);
      } else kind[i] = kind[p];
      const float width = n.width / 256.0f;
      const Spring &own = springs[thickness(width) * KINDS + kind[i]];
      const float along = quick::root(dx * dx + dy * dy), gives = (n.order() ? LIMBS : TRUNK) / (width + 1.1f);
      // The trunk hardly moves, as what it does all the others do too.
      // Wind pushes hardest on what stands up. What reaches out to the side goes up and down instead.
      bent[i] = (p < 0 ? 0 : bent[p]) + gives * (dy * own.lean + 0.6f * along * own.bob);
      const float a = turn[i] = bent[i] / (1 + fabsf(bent[i]) * (1 / MOST));  // the further, the harder it gets
      const float sine = a * (1 - a * a * (1 / 6.0f)), cosine = 1 - a * a * 0.5f;
      x[i] = (p < 0 ? 0 : x[p]) + dx * cosine + dy * sine;
      y[i] = (p < 0 ? 0 : y[p]) + dy * cosine - dx * sine;
    }
  }

 private:
  static constexpr int THICKS = 8, ZONES = 4, KINDS = 32, PAST = 16;
  static constexpr float ZONE = 34, TRUNK = 0.009f, LIMBS = 0.026f, MOST = 0.32f, EVERY = 0.07f;
  struct Spring {
    float lean, leans, bob, bobs;  // how far, and how fast that changes
    float pace, fast, phase;
  } springs[THICKS * KINDS];
  uint8_t kind[NODES];
  float bent[NODES];
  float past[PAST] = {};
  float time = 0, since = 0;
  int last = 0;
  bool ready = false;
  uint32_t knocks = 0, falls = 0;
  Random random = {77};

  static int thickness(float width) {
    static constexpr float UP_TO[] = {1.1f, 1.6f, 2.4f, 3.8f, 6, 10, 17};
    int k = 0;
    while (k < THICKS - 1 && width > UP_TO[k]) k++;
    return k;
  }
  void begin() {
    ready = true;
    for (int i = 0; i < THICKS * KINDS; i++) {
      const float seconds = (0.85f + 0.4f * (i / KINDS)) * random(0.78f, 1.28f);  // that it takes to swing once
      springs[i] = {0, 0, 0, 0, TAU / seconds, random(0.8f, 1.9f), random(0, TAU)};
    }
  }
};

}  // namespace tree

#pragma GCC pop_options
