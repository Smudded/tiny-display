// Recognises a quick double twist of the wrist: over and back, twice.
//
// Each half of a twist is a swing: a fast turn in one direction. The gesture is a row of large
// swings in alternating directions about the same axis, which may be any axis that lies in the
// screen, as the display can be held in many ways. It counts as soon as the third swing is large
// enough: the fourth is often lazy.
#pragma once
#include <math.h>

namespace twist {

constexpr float MIN_RATE = 150;     // degrees/s; slower than this is not part of a swing
constexpr float MIN_ANGLE = 60;     // degrees that a swing has to cover
constexpr float MAX_PAUSE = 0.35f;  // s between two swings
constexpr float MAX_SWING = 0.5f;   // s that a swing may take
constexpr int SWINGS = 3;
constexpr float REST = 0.7f;        // s without swings before the next gesture can begin

class Detector {
 public:
  // x, y, z: rate of turn in degrees/s, z being the axis that points out of the screen.
  // Returns true once for every gesture.
  bool step(float dt, float x, float y, float z) {
    pause += dt;
    if (x * angleX + y * angleY < 0 || x * x + y * y < MIN_RATE * MIN_RATE) endSwing();
    if (x * x + y * y < MIN_RATE * MIN_RATE) return false;

    angleX += x * dt;
    angleY += y * dt;
    angleZ += z * dt;
    lasted += dt;
    const float angle = sqrtf(angleX * angleX + angleY * angleY);
    if (counted || angle < MIN_ANGLE || fabsf(angleZ) > angle || lasted > MAX_SWING) return false;

    // This is a swing. Does it continue the row?
    counted = true;
    const float along = (angleX * beforeX + angleY * beforeY) / angle;  // -1 if exactly the other way
    const bool follows = pause - lasted < MAX_PAUSE && along < -0.7f;
    if (resting) {
      if (pause - lasted < REST) return false;  // still the end of the last gesture
      resting = false;
    }
    row = follows ? row + 1 : 1;
    if (row < SWINGS) return false;
    row = 0;
    resting = true;
    return true;
  }

 private:
  float angleX = 0, angleY = 0, angleZ = 0, lasted = 0;  // of the swing going on
  bool counted = false;                                  // whether it is large enough
  float beforeX = 0, beforeY = 0;                        // direction of the last large swing
  float pause = 10;                                      // time since that one ended
  int row = 0;
  bool resting = false;

  void endSwing() {
    if (counted) {
      const float angle = sqrtf(angleX * angleX + angleY * angleY);
      beforeX = angleX / angle;
      beforeY = angleY / angle;
      pause = 0;
    }
    angleX = angleY = angleZ = lasted = 0;
    counted = false;
  }
};

}  // namespace twist
