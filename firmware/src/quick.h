// Fast arithmetic. The board's processor has instructions for most of this, but the compiler calls
// functions that take many times as long.
#pragma once
#include <math.h>
#include <stdint.h>

namespace quick {

inline float least(float a, float b) { return a < b ? a : b; }
inline float most(float a, float b) { return a > b ? a : b; }

#ifdef __XTENSA__
inline int roundUp(float v) {
  int r;
  asm("ceil.s %0, %1, 0" : "=a"(r) : "f"(v));
  return r;
}
inline int roundDown(float v) {
  int r;
  asm("floor.s %0, %1, 0" : "=a"(r) : "f"(v));
  return r;
}
// These two start from the processor's estimate, and each further step doubles its digits.
inline float over(float v) {  // 1 / v
  float r;
  asm("recip0.s %0, %1" : "=f"(r) : "f"(v));
  r += r * (1 - v * r);
  return r + r * (1 - v * r);
}
inline float overRoot(float v) {  // 1 / sqrt(v), for v > 0
  float r;
  asm("rsqrt0.s %0, %1" : "=f"(r) : "f"(v));
  r += r * (0.5f - 0.5f * v * r * r);
  return r + r * (0.5f - 0.5f * v * r * r);
}
inline float roughOverRoot(float v) {  // to about 4 digits
  float r;
  asm("rsqrt0.s %0, %1" : "=f"(r) : "f"(v));
  return r + r * (0.5f - 0.5f * v * r * r);
}
#else
inline int roundUp(float v) { return (int)ceilf(v); }
inline int roundDown(float v) { return (int)floorf(v); }
inline float over(float v) { return 1 / v; }
inline float overRoot(float v) { return 1 / sqrtf(v); }
inline float roughOverRoot(float v) { return overRoot(v); }
#endif

inline float root(float v) { return v < 1e-12f ? 0 : v * overRoot(v); }

// To within 0.0001. Call prepare() first.
struct Waves {
  static constexpr int STEPS = 256;
  float at[STEPS + STEPS / 4 + 1];
};
inline Waves &waves() {
  static Waves w;
  return w;
}
inline void prepare() {
  for (int i = 0; i <= Waves::STEPS + Waves::STEPS / 4; i++) waves().at[i] = sinf(i * (6.2831853f / Waves::STEPS));
}
inline float wave(float x, int ahead) {
  const float t = x * (Waves::STEPS / 6.2831853f);
  const int i = roundDown(t);
  const float *w = waves().at + (i & (Waves::STEPS - 1)) + ahead;
  return w[0] + (w[1] - w[0]) * (t - i);
}
inline float sine(float x) { return wave(x, 0); }
inline float cosine(float x) { return wave(x, Waves::STEPS / 4); }

}  // namespace quick
