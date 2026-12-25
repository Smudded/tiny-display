// Notices when someone knocks on the display or shakes it.
//
// A knock is a jolt that is over at once: it can be several g and rattle the display for a tenth of a
// second, but then that lies as it did before. While it is being shaken or turned it does not, so this
// waits a moment to see. Measured on the board, with real knocks; pet.h has more on that.
#pragma once
#include <math.h>

class Touch {
 public:
  bool knocked = false, shaken = false;  // for one step each

  // Something else jolted it just now, like the button.
  void ignore() { untouched = calm = 0, maybe = -1, moving = true; }

  // x, y, z: the pull in g. turning: how fast it is being turned, in radians/s.
  void step(float dt, float x, float y, float z, float turning) {
    knocked = shaken = false;
    const float now[3] = {x, y, z};
    float jolt = 0, upset = 0;
    for (int i = 0; i < 3; i++) {
      jolt += (now[i] - before[i]) * (now[i] - before[i]);
      before[i] = now[i];
      quick[i] += (now[i] - quick[i]) * (dt < 0.05f ? dt / 0.05f : 1);
      slow[i] += (now[i] - slow[i]) * dt / 0.4f;
      upset += (quick[i] - slow[i]) * (quick[i] - slow[i]);
    }
    jolt = sqrtf(jolt), upset = sqrtf(upset);
    untouched += dt, sinceShake += dt;
    effort += (upset > 0.55f ? upset : -0.5f) * dt;
    if (effort < 0) effort = 0;
    if (effort > 0.25f && sinceShake > 1.5f) shaken = true, effort = sinceShake = 0;

    if (maybe < 0) {
      if (jolt > 0.15f || turning > 1) calm = 0;
      else calm += dt;
      if (calm > 0.08f) moving = false;
      if (jolt < 0.35f || moving || untouched < 0.15f) return;
      maybe = turned = 0, peak = jolt, samples = 0;
      for (int i = 0; i < 3; i++) lay[i] = slow[i], sum[i] = 0;
      return;
    }
    maybe += dt;
    if (jolt > peak) peak = jolt;
    if (maybe > 0.04f) {  // it rattles about how it lies
      for (int i = 0; i < 3; i++) sum[i] += now[i];
      turned += turning, samples++;
    }
    if (maybe < 0.15f) return;
    float off = 0;
    for (int i = 0; i < 3; i++) off += (sum[i] / samples - lay[i]) * (sum[i] / samples - lay[i]);
    maybe = -1, calm = 0;
    if (off < 0.42f * 0.42f && turned / samples < 2.2f && effort < 0.1f) knocked = peak > 1.3f;  // handling it jolts it by up to 1 g
    else moving = true;
  }

 private:
  float before[3] = {0, 1, 0}, quick[3] = {0, 1, 0}, slow[3] = {0, 1, 0}, lay[3] = {}, sum[3] = {};
  float maybe = -1, untouched = 0, calm = 0, peak = 0, turned = 0, effort = 0, sinceShake = 9;  // maybe: s since a jolt
  int samples = 0;
  bool moving = true;
};
