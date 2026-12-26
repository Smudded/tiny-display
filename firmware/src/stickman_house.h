// The stick figure's house: a living room, a dining room, a kitchen and a bedroom beside each other, each as wide as
// the screen, with the outdoors before the front door. The view moves along with him from one to the next.
//
// Its floor is whichever edge of the screen is down. Places in a room are given as u, from its left wall, and v, above
// the floor. Everything is laid out for both ways to hold the display, 172 or 320 pixels wide. Plain C++.
#pragma once
#include "stickman_scene.h"

namespace stickman {

class House {
 public:
  enum Room : uint8_t { OUTSIDE, LIVING, DINING, KITCHEN, BEDROOM, ROOMS };

  // What he is doing with the things in it. He sets these.
  struct Use {
    bool lamp, tv, burner, fridge;
    bool fold, tucked;  // the blanket: turned down, and whether he is under it
    bool chair;         // the one at the table is drawn up to him
    float dim;          // how dark it is, 0 to 1
    float recline;      // of the recliner and the pillow, 0 to 1
    Vec pan;            // where he moves it from its place on the stove
    float food, toss;   // what is in it, 0 to 1, and how high that is
    float carrot, chips;  // what is on the chopping board, 0 to 1
  } use = {};
  bool front = false;  // he is in or behind the furniture, not before it
  float served = 0;    // what is left of the meal on the table, 0 to 1. The plate stays there until he has left the room.

  Room room = LIVING;
  bool moving() const { return pan < 1; }
  bool turning() const { return shade > 0; }

  Vec right() const { return x; }
  Vec up() const { return y; }
  float width() const { return fabsf(x.x) > 0.5f ? SCREEN_W : SCREEN_H; }
  bool wide() const { return width() > 200; }
  bool fits(Vec up) const { return dot(up, y) > 0.9f; }

  // Where a place in this room is on the screen, and how far along the room something on the screen is
  Vec at(float u, float v) const { return corner() + x * (u + offset()) + y * v; }
  float along(Vec p) const { return dot(p - corner(), x) - offset(); }

  // Where he stands, or walks to
  float chair() const { return wide() ? 92 : 57; }
  float television() const { return width() - (wide() ? 74 : 38); }
  float table() const { return width() / 2 + 16; }
  float seat() const { return table() - 50; }
  float fridge() const { return wide() ? 14 : 5; }
  float board() const { return stove() - 58; }
  float stove() const { return width() - (wide() ? 96 : 34); }
  float bed() const { return wide() ? 64 : 4; }  // the left side of the nightstand beside it

  // Something to dust: where it is, and where he stands to reach it
  struct Spot {
    float u, v, from;
  };
  Spot dusty(int which) const {
    const float c = chair(), t = television(), m = table(), b = bed(), f = fridge(), st = stove();
    switch (room) {
      case LIVING: return which ? Spot{t - 22, 80, t - 48} : Spot{c - 31, 108, c - 5};
      case DINING: return which ? Spot{m + 61, 70, m + 36} : Spot{m - 4, 122, m - 24};
      case KITCHEN: return which ? Spot{st - 8, 112, st - 32} : Spot{f + 22, 110, f + 47};
      default: return which ? Spot{b + 92, wide() ? 82.0f : 124.0f, b + 68} : Spot{b + 13, 62, b + 40};
    }
  }

  // The left edge of the blanket
  float hem() const { return bed() + 72 + 58 * smooth(fold); }
  bool turnedDown() const { return fold >= 1; }
  void throwOff() { fold = 1, front = false; }

  // What is on television, for how long, and whether it has come to the exciting part
  enum Programme : uint8_t { SOCCER_MATCH, STORM, DANCE };
  Programme programme() const { return (Programme)channel; }
  float shown() const { return channelTime; }
  bool exciting() const { return channelTime > CLIMAX; }

  void go(int way) {
    served = 0;
    from = room;
    room = (Room)(room + way);
    direction = way;
    pan = 0;
  }

  // Returns how far everything moves to the right on the screen, as the view goes the other way.
  float step(float dt, Vec up, bool steady) {
    clock += dt;
    if (clock > DAY) clock -= DAY;
    const float ease = fminf(1, dt * 3);
    dim += (use.dim - dim) * ease;
    approach(recline, use.recline, dt / 0.9f);
    approach(tucked, use.tucked, dt / 0.6f);
    approach(fold, use.fold, dt / 0.65f);
    approach(door, use.fridge, dt / 0.4f);
    approach(drawnUp, use.chair, dt / 0.6f);
    approach(light, use.lamp, dt / 0.25f);
    if (use.tv && screen == 0) channelTime = 0;
    approach(screen, use.tv, dt / 0.35f);
    channelTime += dt;
    if (channelTime > 7) channelTime = 0, channel = (channel + 1) % 3;
    // When another side of the display is down, the house is built anew on that side, in the dark.
    const Vec want = fabsf(up.x) > fabsf(up.y) ? Vec{up.x > 0 ? 1.0f : -1.0f, 0} : Vec{0, up.y > 0 ? 1.0f : -1.0f};
    const bool turn = steady && dot(want, y) < 0.5f && !moving();
    shade = clamp(shade + (turn || shadeOut ? dt : -dt) * 4, 0, 1);
    shadeOut = shade < 1 && (turn || shadeOut);
    if (shade >= 1 && dot(want, y) < 0.5f) {
      y = want;
      x = {-y.y, y.x};
    }
    if (!moving()) return 0;
    const float before = offset();
    pan = fminf(1, pan + dt / 1.1f);
    return offset() - before;
  }

  void drawBack(Scene &s) const {
    s.dark = (uint8_t)(dim * 24);
    if (moving()) drawRoom({s, corner() + x * (offset() - direction * width()), x, y}, from);
    drawRoom(easel(s), room);
    if (!front) drawFront(s);
    s.dark = 0;
    drawLight(s);
  }

  // What hides a part of him when he uses it
  void drawFront(Scene &s) const {
    const Easel e = easel(s);
    if (front) s.dark = (uint8_t)(dim * (room == BEDROOM ? 14 : 24));  // his bed is near the lamp
    if (room == LIVING) {
      const float c = chair();
      e.rect(c - 19, 6, c + 13, 31, 5, LEATHER);
      e.rect(c - 16, 27, c + 16, 34, 3.5f, LEATHER_DARK);
    } else if (room == DINING) {
      const float t = table();
      for (int k = -1; k <= 1; k += 2) e.rect(t + k * 25 - 2.5f, 3, t + k * 25 + 2.5f, 40, 0, WOOD_DARK);
      e.rect(t - 37, 38, t + 37, 44, 2, WOOD_LIGHT);
      if (served > 0) drawMeal(e, t - 22, 45, served);
      e.rect(t + 4, 44, t + 11, 52, 2, SKY);  // a vase
      for (int k = -1; k <= 1; k++) {
        e.line(t + 7.5f, 52, t + 7.5f + k * 5, 61 - k * k * 2, 0.7f, LEAF);
        e.dot(t + 7.5f + k * 5, 62 - k * k * 2, 2.2f, THING + (k + 1) * 3);
      }
    } else if (room == BEDROOM) {
      const float b = bed(), h = hem(), thick = 5 * smooth(fold), rise = 6 * tucked + 0.9f * tucked * sinf(clock * 1.9f) + thick;
      e.rect(h, 12, b + 150, 30 + rise, 6, CLOTH);
      for (int k = 0; k < 2; k++) {  // stripes, closer together where it is folded
        const float u = h + (b + 150 - h) * (0.33f + 0.31f * k), wide = 5 - thick * 0.6f;
        e.rect(u, 12, u + wide, 30 + rise, 0, CLOTH_DARK);
      }
      e.rect(h, 12, h + 8 - thick * 0.6f, 30.5f + rise, 3, CREAM);
    }
    if (front) s.dark = 0;
  }

  // At a place in the room: a plate with something on it. left: how much of it, 0 to 1.
  void drawMeal(Scene &s, Vec p, float left, float size) const {
    drawMeal(easel(s), dot(p - corner(), x) - offset(), dot(p - corner(), y), left, size);
  }

  uint8_t dish = 0;  // what he cooks

  void drawFood(Scene &s, Vec p, float left) const {
    const Vec half = x * (7.5f * left);
    static const uint8_t KINDS[3] = {WOOD_LIGHT, WHITE, EAR};  // a pancake, an egg or a steak
    s.line(p - half, p + half, 2, KINDS[dish]);
    if (dish == 1) s.dot(p + y * 1.2f, 2.2f * left, THING + 1);
    if (dish == 0) s.dot(p + y * 1.6f, 1.6f * left, CREAM);  // butter
  }

  void drawShade(Scene &s) const {
    if (shade > 0) s.rect({SCREEN_W / 2, SCREEN_H / 2}, {SCREEN_W / 2, SCREEN_H / 2}, 0, BACKGROUND, (int)(shade * 32));
  }

 private:
  static constexpr float DAY = 188.49556f;  // seconds, and 30 whole turns of a circle

  Vec x = {1, 0}, y = {0, -1};
  Room from = LIVING;
  int direction = 1;
  float pan = 1;  // progress of moving to this room
  float shade = 0;
  bool shadeOut = false;
  static constexpr float CLIMAX = 4.2f;
  float clock = 20, dim = 0, channelTime = 0;
  float recline = 0, tucked = 0, fold = 0, door = 0, drawnUp = 0, light = 0, screen = 0;  // how far these are, 0 to 1
  uint8_t channel = 0;

  // Draws in a room.
  struct Easel {
    Scene &s;
    Vec o, x, y;
    Vec at(float u, float v) const { return o + x * u + y * v; }
    void rect(float u0, float v0, float u1, float v1, float r, uint8_t color, int alpha = 32) const {
      const Vec half = x * ((u1 - u0) / 2) + y * ((v1 - v0) / 2);
      s.rect(at((u0 + u1) / 2, (v0 + v1) / 2), {fabsf(half.x), fabsf(half.y)}, r, color, alpha);
    }
    void line(float u0, float v0, float u1, float v1, float r, uint8_t color, int alpha = 32) const {
      if (seen((u0 + u1) / 2, fabsf(u1 - u0) / 2 + r)) s.line(at(u0, v0), at(u1, v1), r, color, alpha);
    }
    void dot(float u, float v, float r, uint8_t color, int alpha = 32) const { line(u, v, u, v, r, color, alpha); }
    void ring(float u, float v, float radius, float r, uint8_t color, int alpha = 32) const {
      if (seen(u, radius + r)) s.ring(at(u, v), radius, r, color, alpha);
    }
    bool seen(float u, float reach) const {
      const float w = fabsf(x.x) > 0.5f ? SCREEN_W : SCREEN_H, left = (fabsf(x.x) > 0.5f ? o.x : o.y) * (x.x + x.y);
      const float start = x.x + x.y > 0 ? left : left + w;  // of the room, from the screen's own left
      return start + u + reach > 0 && start + u - reach < w;
    }
  };

  Vec corner() const { return {x.x + y.x > 0 ? 0.0f : SCREEN_W, x.y + y.y > 0 ? 0.0f : SCREEN_H}; }
  Easel easel(Scene &s) const { return {s, corner() + x * offset(), x, y}; }
  float offset() const { return direction * width() * (1 - pan * pan * (3 - 2 * pan)); }
  float ceiling() const { return wide() ? SCREEN_W : 206; }  // held upright, there is room for the roof above it
  float daylight() const { return clamp(0.5f + 1.6f * sinf(clock * (6.2831853f / DAY)), 0, 1); }

  // ---- The rooms

  void drawRoom(const Easel &e, Room which) const {
    if (which == OUTSIDE) return drawOutside(e);
    const float w = width(), ceiling = this->ceiling();
    e.rect(0, 0, w, ceiling, 0, WALL_LIVING + which - LIVING);
    if (!wide()) drawRoof(e, which, ceiling);
    if (which == BEDROOM)  // wallpaper
      for (float u = 12; u < w; u += 24) e.rect(u, 8, u + 3, ceiling, 0, WHITE, 1);
    if (which == KITCHEN || which == DINING) e.rect(0, 8, w, which == KITCHEN ? 78 : 34, 0, CREAM, which == KITCHEN ? 5 : 3);
    e.rect(0, 0, w, 5, 0, FLOOR);
    e.rect(0, 5, w, 8, 0, WOOD_DARK);
    if (which == LIVING) drawLiving(e);
    else if (which == DINING) drawDining(e);
    else if (which == KITCHEN) drawKitchen(e);
    else drawBedroom(e);
    // Half of the wall on either side, with a doorway in it
    if (which != LIVING) e.rect(0, 124, 4, ceiling, 0, CREAM);
    if (which != BEDROOM) e.rect(w - 4, 124, w, ceiling, 0, CREAM);
    else e.rect(w - 4, 0, w, ceiling, 0, CREAM);
    if (which == LIVING) {  // the front door is open
      e.rect(0, 124, 5, ceiling, 0, ROOF);
      e.rect(0, 0, 3, 124, 0, WOOD);
    }
  }

  void drawRoof(const Easel &e, Room which, float ceiling) const {
    const float w = width();
    const uint8_t dark = e.s.dark;
    e.s.dark = 0;  // that is only inside
    drawSky(e, 0, ceiling, w, SCREEN_H);
    if (which == KITCHEN) {  // the chimney, over the stove
      const float c = stove();
      e.rect(c - 9, ceiling, c + 9, 284, 0, LEATHER_DARK);
      e.rect(c - 12, 282, c + 12, 288, 1, ROOF);
      if (use.burner)
        for (int k = 0; k < 4; k++) {
          const float t = part(clock * 0.4f + k * 0.25f);
          e.dot(c + 14 * t * t + 3 * sinf(clock + k), 290 + 26 * t, 3 + 6 * t, DUST, (int)(16 * (1 - t)));
        }
    }
    // It slopes down at both ends of the house.
    if (which == LIVING || which == BEDROOM) {
      for (int k = 0; k < 6; k++) {
        const float in = 8 + k * 11, v = ceiling + 5 + k * 8;
        if (which == LIVING) e.rect(in, v, w, v + 8.5f, 0, k & 1 ? ROOF : LEATHER_DARK);
        else e.rect(0, v, w - in, v + 8.5f, 0, k & 1 ? ROOF : LEATHER_DARK);
      }
    } else {
      for (int k = 0; k < 6; k++) e.rect(0, ceiling + 5 + k * 8, w, ceiling + 13.5f + k * 8, 0, k & 1 ? ROOF : LEATHER_DARK);
    }
    e.rect(0, ceiling, w, ceiling + 5, 0, CREAM);
    e.s.dark = dark;
  }

  static float part(float a) { return a - floorf(a); }

  // With stars at night, and a moon or a sun
  void drawSky(const Easel &e, float u0, float v0, float u1, float v1) const {
    const float day = daylight(), high = v1 - v0, across = u1 - u0;
    e.rect(u0, v0, u1, v1, 0, NIGHT);
    e.rect(u0, v0, u1, v1, 0, SKY, (int)(32 * day));
    if (day < 0.6f)
      for (int k = 0; k < (across > 100 ? 14 : 4); k++)
        e.dot(u0 + across * (0.08f + 0.84f * part(k * 0.618f + 0.2f)), v0 + high * (0.12f + 0.8f * part(k * k * 0.271f + 0.45f)),
              0.7f + 0.3f * sinf(clock * 2 + k), WHITE, (int)(28 * (0.6f - day) / 0.6f));
    const float r = fminf(9, fminf(high, across) * 0.16f), u = u0 + across * 0.72f, v = v0 + high * 0.7f;
    if (day > 0.4f) e.dot(u, v, r, THING + 1);
    else {
      e.dot(u, v, r, CREAM);
      e.dot(u + r * 0.5f, v + r * 0.3f, r * 0.85f, NIGHT);
    }
  }

  void drawWindow(const Easel &e, float u, float v, float wide, float high) const {
    e.rect(u - 3, v - 3, u + wide + 3, v + high + 3, 1, CREAM);
    drawSky(e, u, v, u + wide, v + high);
    e.rect(u + wide / 2 - 1, v, u + wide / 2 + 1, v + high, 0, CREAM);
    e.rect(u, v + high / 2 - 1, u + wide, v + high / 2 + 1, 0, CREAM);
  }

  void drawLiving(const Easel &e) const {
    const float c = chair(), t = television(), w = width();
    if (wide()) {
      drawWindow(e, 128, 78, 46, 52);
      e.rect(176, 8, 206, 74, 1, WOOD_DARK);  // books
      for (int k = 0; k < 15; k++)
        e.rect(179 + k % 5 * 5, 12 + k / 5 * 21, 183 + k % 5 * 5, 25 + k / 5 * 21 + k * 7 % 5, 0, THING + k * 5 % 8);
      drawPicture(e, c - 14, 122, 36, 26);
    } else {
      drawWindow(e, w / 2 - 6, 134, 48, 50);
      drawPicture(e, 22, 138, 32, 26);
    }
    e.rect(c - 40, 5, c + 62, 7, 1, ROOF);  // a rug
    // The floor lamp behind the recliner
    const float l = c - 33;
    e.rect(l - 7, 7, l + 7, 10, 1, METAL_DARK);
    e.rect(l - 1, 9, l + 1, 112, 0, METAL_DARK);
    e.rect(l - 10, 107, l + 10, 124, 4, LIGHT);
    // The television
    e.rect(t - 30, 8, t + 30, 32, 2, WOOD);
    e.rect(t - 27, 12, t - 1, 28, 1, WOOD_DARK);
    e.rect(t + 1, 12, t + 27, 28, 1, WOOD_DARK);
    e.rect(t - 8, 32, t + 8, 36, 0, METAL_DARK);
    e.rect(t - 30, 35, t + 30, 76, 2.5f, SHADE);
    if (screen > 0) {
      const uint8_t dark = e.s.dark;
      e.s.dark = 0;
      drawProgram(e, t);
      e.s.dark = dark;
    } else {
      e.line(t - 20, 68, t - 13, 72, 0.8f, METAL_DARK);
    }
    // The recliner, but for the side that is in front. The back leans, and the footrest comes up.
    const float back = smooth(recline), a = 0.12f + 0.55f * back, f = back * 1.35f;
    e.line(c - 17, 20, c - 17 - 44 * sinf(a), 20 + 44 * cosf(a), 7, LEATHER);
    e.line(c - 17 - 38 * sinf(a) + 5 * cosf(a), 20 + 38 * cosf(a) + 5 * sinf(a), c - 17 - 45 * sinf(a) + 5 * cosf(a),
           20 + 45 * cosf(a) + 5 * sinf(a), 4, LEATHER_DARK);
    e.line(c + 12, 20, c + 12 + 28 * sinf(f), 20 - 13 * cosf(f), 3.5f, LEATHER_DARK);
    e.rect(c - 20, 12, c + 16, 25, 4, LEATHER_DARK);
    e.rect(c - 15, 5, c + 10, 9, 0, METAL_DARK);
  }

  void drawPicture(const Easel &e, float u, float v, float wide, float high) const {
    e.rect(u - 2, v - 2, u + wide + 2, v + high + 2, 0, WOOD_LIGHT);
    e.rect(u, v, u + wide, v + high, 0, SKY);
    e.line(u + 6, v + 3, u + wide * 0.4f, v + high * 0.6f, 3, LEAF);
    e.line(u + wide * 0.4f, v + high * 0.6f, u + wide - 6, v + 3, 3, LEAF);
    e.rect(u, v, u + wide, v + 5, 0, LEAF);
    e.dot(u + wide - 7, v + high - 7, 3, THING + 1);
  }

  // What is on: a soccer match, a boat in a storm, or somebody just like him. Each has its exciting part.
  void drawProgram(const Easel &e, float t) const {
    const float l = t - 27, r = t + 27, b = 38, top = 73, n = channelTime, late = n - CLIMAX;
    if (channel == SOCCER_MATCH) {
      e.rect(l, b, r, top, 0, LEAF);
      e.line(t, b + 1, t, top - 1, 0.5f, WHITE);
      e.ring(t, 55, 7, 0.5f, WHITE);
      e.rect(r - 5, 47, r, 63, 0, WHITE, 14);  // the goal
      e.rect(r - 5.5f, 47, r - 4.5f, 63, 0, WHITE);
      for (int k = 0; k < 6; k++) {
        const float hop = late > 0 && k & 1 ? 3 * fabsf(sinf(n * 9 + k)) : 0;
        e.dot(t + 19 * sinf(n * (0.8f + k * 0.13f) + k * 2), 55 + 12 * cosf(n * (0.7f + k * 0.17f) + k) + hop, 2, k & 1 ? THING : THING + 7);
      }
      const float shot = smooth((late + 0.35f) / 0.35f);  // from wherever it was
      const Vec ball = mix({18 * sinf(n * 2.1f), 10 * sinf(n * 2.9f)}, {24.5f, 0}, shot);
      e.dot(t + ball.x, 55 + ball.y, 1.5f, WHITE);
      if (late > 0)
        for (int k = 0; k < 9; k++)  // confetti
          e.dot(l + 3 + k * 6, b + 2 + 31 * (1 - part(late * 0.6f + k * 0.37f)), 1, THING + k % MAX_THINGS);
    } else if (channel == STORM) {
      const bool flash = late > 0 && late < 0.9f && part(late * 4) < 0.45f;
      e.rect(l, b, r, top, 0, flash ? WHITE : SKY);
      if (!flash) e.rect(l, b, r, top, 0, NIGHT, (int)(22 * smooth(n / CLIMAX)));
      if (late > 0 && late < 1) {
        e.line(t + 14, top - 1, t + 9, 64, 0.8f, THING + 1);
        e.line(t + 9, 64, t + 14, 62, 0.8f, THING + 1);
        e.line(t + 14, 62, t + 10, 52, 0.8f, THING + 1);
      }
      const float wild = 1 + 1.6f * smooth(n / CLIMAX);
      const float u = t - 18 + n * 5, v = 51 + 2 * wild * sinf(n * 3), a = 3 * wild * cosf(n * 3);
      e.line(u - 6, v - a * 0.4f, u + 6, v + a * 0.4f, 2, THING);
      e.line(u, v, u - a * 0.6f, v + 15, 0.7f, WOOD_DARK);
      e.line(u + 2, v + 5, u + 4 - a * 0.5f, v + 10, 2.4f, WHITE);
      for (int k = 0; k < 7; k++) e.dot(l + 4 + k * 7.7f, 42.5f + 1.5f * wild * sinf(n * 3 + k * 1.4f), 5, CLOTH);
      e.rect(l, 35, r, b, 0, SHADE);  // the waves reach over the edge
    } else {
      e.rect(l, b, r, top, 0, CREAM);
      for (int k = 0; late > 0 && k < 5; k++)  // spotlights
        e.dot(t - 20 + k * 10, 57 + 9 * sinf(n * 4 + k * 2), 5, THING + (k + (int)(n * 5)) % MAX_THINGS, 14);
      const float u = t + 14 * sinf(n * 1.4f), hop = 5 * fabsf(sinf(n * 6)), k = (late > 0 ? 6 : 4) * sinf(n * 6);
      e.ring(u, 64 + hop, 4, 0.9f, SHADE);
      e.line(u, 60 + hop, u, 51 + hop, 0.9f, SHADE);
      e.line(u, 58 + hop, u - 6, 58 + hop + k, 0.9f, SHADE);
      e.line(u, 58 + hop, u + 6, 58 + hop - k, 0.9f, SHADE);
      e.line(u, 51 + hop, u - 4, 43 + hop, 0.9f, SHADE);
      e.line(u, 51 + hop, u + 4, 43 + hop, 0.9f, SHADE);
      e.rect(l, b, r, 42, 0, THING + 3);
    }
    if (screen < 1) {  // the picture opens from a line in the middle, and closes to one
      const float shut = 17.5f * (1 - smooth(screen));
      e.rect(l, b - 1, r, b + shut, 0, SHADE);
      e.rect(l, top - shut, r, top, 0, SHADE);
      e.rect(l + 27 * (1 - screen), 54.5f, r - 27 * (1 - screen), 56.5f, 0, WHITE, (int)(32 * (1 - screen)));
    }
  }

  void drawDining(const Easel &e) const {
    const float t = table(), w = width();
    if (wide()) {
      drawWindow(e, 34, 82, 44, 52);
      drawCabinet(e, w - 54);
    } else {
      drawWindow(e, 18, 134, 40, 50);
      drawPicture(e, w - 44, 140, 28, 34);
    }
    const float ceiling = this->ceiling();  // a lamp over the table
    e.rect(t - 0.8f, 138, t + 0.8f, ceiling, 0, METAL_DARK);
    e.line(t - 11, 129, t + 11, 129, 3, THING + 4);
    e.line(t - 5, 134, t + 5, 134, 3, THING + 4);
    e.dot(t, 125, 3.5f, LIGHT);
    e.dot(t, 118, 30, LIGHT, 2);
    for (int k = -1; k <= 1; k += 2) {  // chairs
      // His own is under the table, until he draws it up to sit on.
      const float c = t + k * 50 + (k < 0 ? 9 * (1 - smooth(drawnUp)) : 0), back = c + k * 11;
      e.rect(back - 2, 4, back + 2, 66, 1, WOOD);
      e.rect(c - k * 9 - 2, 4, c - k * 9 + 2, 20, 0, WOOD);
      e.rect(c - 13, 18, c + 13, 23, 1.5f, WOOD);
      e.rect(back - 3, 48, back + 3, 66, 2, WOOD_LIGHT);
    }
  }

  void drawCabinet(const Easel &e, float u) const {
    e.rect(u - 2, 8, u + 34, 96, 1, WOOD_DARK);
    e.rect(u, 10, u + 32, 38, 1, WOOD);
    for (int k = 0; k < 2; k++) {
      e.rect(u, 42 + k * 27, u + 32, 65 + k * 27, 0, WALL_LIVING);
      for (int i = 0; i < 3; i++) e.dot(u + 6 + i * 10, 48 + k * 27, 4, k ? SKY : CREAM);
    }
  }

  void drawKitchen(const Easel &e) const {
    const float st = stove(), w = width(), end = w - 6, start = wide() ? 60 : 40;
    // The refrigerator, with a drawing on it
    const float f = fridge();
    e.rect(f, 5, f + 32, 106, 3, METAL);
    e.rect(f, 68, f + 32, 70, 0, METAL_DARK);
    e.rect(f + 26, 74, f + 28, 90, 1, METAL_DARK);
    if (door > 0) {
      e.rect(f + 2, 8, f + 30, 66, 1, CREAM);
      e.rect(f + 2, 8, f + 30, 66, 1, LIGHT, 12);
      for (int k = 0; k < 3; k++) {
        const float v = 10 + k * 19;
        e.rect(f + 2, v, f + 30, v + 1.5f, 0, METAL_DARK);
        e.rect(f + 14, v + 1.5f, f + 19, v + 10 - k, 1, THING + k * 3);
        e.dot(f + 24, v + 5, 3, k & 1 ? THING + 4 : THING + 5);
      }
    }
    const float ajar = smooth(door), leaf = 32 - 25 * ajar;  // it swings open towards us, so it gets narrow
    e.rect(f, 5 - 2 * ajar, f + leaf, 68 + 2 * ajar, 3 - 2 * ajar, METAL);
    if (door > 0) e.rect(f + leaf - 1.5f, 5 - 2 * ajar, f + leaf, 68 + 2 * ajar, 0, METAL_DARK);
    e.rect(f + leaf - 6 + 3 * ajar, 48, f + leaf - 4 + 3 * ajar, 64, 1, METAL_DARK);
    e.rect(f + 7, 78, f + 19, 92, 0, WHITE);
    e.dot(f + 13, 87, 2, THING);
    e.line(f + 13, 85, f + 13, 81, 0.6f, THING + 7);
    // Cupboards and the worktop
    e.rect(start, 5, end, 41, 0, WOOD);
    for (float u = start + 2; u + 24 < end; u += 26) {
      e.rect(u, 9, u + 24, 38, 1, WOOD_LIGHT);
      e.dot(u + 20, 32, 1.2f, WOOD_DARK);
    }
    e.rect(start - 2, 41, end + 2, 46, 1, CREAM);
    for (float u = start; u + 28 < st - 14; u += 30) {
      e.rect(u, 108, u + 28, 140, 1, WOOD);
      e.rect(u + 2, 110, u + 26, 138, 1, WOOD_LIGHT);
      e.dot(u + 23, 114, 1.2f, WOOD_DARK);
    }
    // The stove and its hood
    e.rect(st - 18, 5, st + 18, 46, 1, METAL);
    e.rect(st - 14, 10, st + 14, 33, 2, SHADE);
    if (use.burner) e.rect(st - 12, 12, st + 12, 31, 2, FLAME, 9);
    e.rect(st - 14, 34, st + 14, 36, 0, METAL_DARK);
    for (int k = -1; k <= 1; k++) e.dot(st + k * 8, 41, 1.8f, METAL_DARK);
    e.rect(st - 7, 122, st + 7, ceiling(), 0, METAL_DARK);
    e.rect(st - 19, 114, st + 19, 124, 2, METAL);
    if (use.burner)
      for (int k = -2; k <= 2; k++)
        e.line(st + k * 4, 46, st + k * 4, 49 + 1.5f * sinf(clock * 19 + k * 2), 1.2f, k & 1 ? FLAME : THING + 7);
    if (wide()) {  // the sink, under a window
      drawWindow(e, 128, 58, 40, 44);
      e.line(146, 46, 146, 54, 1, METAL);
      e.line(146, 54, 152, 53, 1, METAL);
    } else {
      drawWindow(e, 62, 152, 40, 36);
    }
    // The pan is always on the stove.
    const Vec p = e.at(st + use.pan.x, 51 + use.pan.y);
    if (use.food > 0) drawFood(e.s, p + y * (3 + 34 * use.toss), use.food);
    e.s.line(p - x * 10, p + x * 10, 1.8f, METAL_DARK);
    e.s.line(p - x * 11 + y * 1, p - x * 21 + y * 3, 1.3f, SHADE);
    // A chopping board and what is on it: a carrot, and the slices of it
    const float b = board();
    e.rect(b - 11, 46, b + 11, 48, 0, WOOD_LIGHT);
    if (use.carrot > 0.05f) {
      e.line(b + 8 - 13 * use.carrot, 49.6f, b + 7, 49.6f, 1.7f, THING + 4);
      e.line(b + 8, 49.6f, b + 11, 51, 1, LEAF);
    }
    for (int k = 0; k < (int)(use.chips * 5.99f); k++) e.dot(b - 8 + k * 2.6f, 49.2f + (k & 1) * 1.6f, 1.5f, k % 3 == 2 ? LEAF : THING + 4);
  }

  void drawBedroom(const Easel &e) const {
    const float b = bed(), w = width();
    if (wide()) {
      drawWindow(e, b + 74, 84, 50, 50);
      e.rect(w - 62, 6, w - 14, 116, 2, WOOD);  // a wardrobe
      e.rect(w - 59, 10, w - 39, 112, 1, WOOD_LIGHT);
      e.rect(w - 37, 10, w - 17, 112, 1, WOOD_LIGHT);
      e.dot(w - 41, 60, 1.3f, WOOD_DARK);
      e.dot(w - 35, 60, 1.3f, WOOD_DARK);
    } else {
      drawWindow(e, b + 88, 128, 50, 54);
      drawPicture(e, 28, 138, 34, 28);
    }
    // The nightstand and its lamp
    e.rect(b, 6, b + 22, 30, 1, WOOD);
    e.rect(b + 3, 18, b + 19, 27, 1, WOOD_LIGHT);
    e.dot(b + 11, 22.5f, 1.2f, WOOD_DARK);
    e.rect(b + 7, 30, b + 15, 33, 1, METAL_DARK);
    e.rect(b + 10, 32, b + 12, 45, 0, METAL_DARK);
    e.rect(b + 3, 44, b + 19, 57, 3, light > 0.5f ? LIGHT : WOOD_LIGHT);
    // The bed
    e.rect(b + 25, 5, b + 31, 64, 2, WOOD_DARK);
    e.rect(b + 148, 5, b + 153, 34, 2, WOOD_DARK);
    e.rect(b + 29, 8, b + 150, 17, 0, WOOD);
    e.rect(b + 30, 15, b + 150, 27, 3, CREAM);
    const float high = 6 * smooth(recline);  // the pillow, up against the headboard to read
    e.rect(b + 32, 25, b + 56 - high, 36 + high * 2.5f, 4.5f, WHITE);
  }

  // What lights up the dark
  void drawLight(Scene &s) const {
    const Easel e = easel(s);
    if (room == BEDROOM && light > 0) {
      const float u = bed() + 11, flicker = 0.4f * sinf(clock * 3);
      for (int k = 0; k < 3; k++) e.dot(u + k * 6, 52, (68 - k * 21) * (0.6f + 0.4f * light) + flicker, LIGHT, 3);
      e.rect(u - 8, 44, u + 8, 57, 3, LIGHT, (int)(32 * light));
    }
    if (room == LIVING && screen > 0) {
      const float t = television();
      static const uint8_t TINT[3] = {LEAF, SKY, CREAM};
      const float glow = smooth(screen);
      e.dot(t - 12, 55, (62 + 2 * sinf(clock * 11)) * glow, TINT[channel], 3);
      e.dot(t - 6, 55, 42 * glow, TINT[channel], exciting() ? 5 : 3);
    }
  }

  void drawMeal(const Easel &e, float u, float v, float left, float size = 1) const {
    e.line(u - 9 * size, v + 1, u + 9 * size, v + 1, 1.2f * size, WHITE);
    if (left > 0.08f) drawFood(e.s, e.at(u, v + 3.4f), left);
    if (left > 0.5f)
      for (int k = -1; k <= 1; k++) {
        const float t = part(clock * 0.7f + k * 0.33f);
        e.dot(u + k * 4 + 1.5f * sinf(clock * 3 + k), v + 8 + 12 * t, 1.2f, WHITE, (int)(14 * (1 - t)));
      }
  }

  // Grass under the sky, and the house on the right with a lantern by its door
  void drawOutside(const Easel &e) const {
    const float w = width(), day = daylight(), top = wide() ? SCREEN_W : SCREEN_H;
    e.rect(0, 0, w, top, 0, SKY, (int)(8 * day));  // never bright, as he would not stand out
    if (day < 0.6f)
      for (int k = 0; k < 16; k++)
        e.dot(w * (0.05f + 0.8f * part(k * 0.618f)), top * (0.5f + 0.46f * part(k * k * 0.271f + 0.3f)), 0.8f, DUST, 20);
    e.rect(0, 0, w, 3.5f, 0, LEAF, 20);
    for (float u = 5; u < w - 16; u += 11) {
      const float bow = 1.6f * sinf(clock * 1.3f + u * 0.1f);
      e.line(u, 2, u + 2 + bow, 8 + part(u * 0.37f) * 4, 0.7f, LEAF, 24);
    }
    e.rect(w - 6, 124, w, top, 0, ROOF);
    e.rect(w - 3, 0, w, 124, 0, WOOD);
    e.rect(w - 26, 0, w, 3.5f, 0, WOOD_DARK);
    e.rect(w - 14, 130, w - 7, 140, 1.5f, LIGHT);
    e.dot(w - 10, 134, 20, LIGHT, 3);
  }
};

}  // namespace stickman
