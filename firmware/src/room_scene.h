// What stands still in the room behind the glass, for the display (room.h) and for the program that
// works out how it is lit (tools/bake_room.cpp). After changing this, run that program again.
//
// Lengths are in pixels at the glass. x points right, y down and z into the room. The glass is at
// z = 0 with its middle at x = y = 0, and the room is exactly as wide and high as the screen.
#pragma once
#include <math.h>
#include <stdint.h>

#include <initializer_list>

#include "quick.h"

namespace room {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr float HALF_W = SCREEN_W / 2, HALF_H = SCREEN_H / 2, DEPTH = 260;
constexpr float EYE = 300;                       // from the eye to the glass
constexpr float FAR_SCALE = EYE / (EYE + DEPTH);  // size on screen of things at the back wall

struct V3 {
  float x, y, z;
};
inline V3 operator+(V3 a, V3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(V3 a, V3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(V3 a, float f) { return {a.x * f, a.y * f, a.z * f}; }
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline V3 normal(V3 a) { return a * quick::overRoot(dot(a, a) + 1e-12f); }

// The hole in the back wall, and how far out its panes are.
constexpr float WINDOW_X0 = -66, WINDOW_X1 = 14, WINDOW_Y0 = -90, WINDOW_Y1 = 30, PANE_Z = 272;
constexpr V3 LAMP_HOOK = {0, -160, 104};
constexpr float LAMP_CORD = 72;  // from the hook to the bulb
constexpr float FIRE_X0 = 42, FIRE_X1 = 66, FIRE_Y0 = 104, FIRE_Y1 = 134, FIRE_Z = 196;
constexpr float PICTURE_Z0 = 128, PICTURE_Z1 = 186, PICTURE_Y0 = -58, PICTURE_Y1 = 0;  // on the right wall
constexpr float DOOR_Z0 = 16, DOOR_Z1 = 36, DOOR_Y = 122;                             // on the left wall
constexpr float HOLE_Z = 30, HOLE_X = 19;  // mouse holes in the right wall and in the back wall

// ---- The walls' pictures
//
// Each wall is a picture of numbered colours. Its rows run along the wall, parallel to the glass,
// except that the back wall's are ordinary rows. Across, the pictures are not spread evenly over the
// depth but the way it looks from the front, so that none of the detail is wasted. Smaller copies
// are for when a wall is seen at a sharp angle.
enum Wall { LEFT, RIGHT, FLOOR, CEILING, BACK, WALLS };
constexpr int ALONG[WALLS] = {240, 240, 128, 128, 104};
constexpr int ACROSS[WALLS] = {96, 96, 128, 128, 192};
constexpr int COPIES[WALLS] = {3, 3, 2, 2, 1};
constexpr int COLORS = 256;    // per wall
constexpr int COLOR_PARTS = 12;  // for each light: red, green, blue, and the part that takes the wallpaper's colour
constexpr float COLOR_ONE = 16384, LIGHT_MOST = 2;
enum Light { LAMP, FIRE, MOON, LIGHTS };

// Outside, seen through the window: something very far away, and something closer in front of it.
constexpr int SKY_W = 240, SKY_H = 256, SKY_X = 130, SKY_Y = 145;     // the middle of the view is at x, y
constexpr int YARD_W = 128, YARD_H = 144, YARD_X = 78, YARD_Y = 88;
constexpr float YARD_AWAY = 3;  // times as far as the glass

constexpr int wallBytes(int wall) {
  return ALONG[wall] * (ACROSS[wall] + (COPIES[wall] > 1 ? ACROSS[wall] / 2 : 0) + (COPIES[wall] > 2 ? ACROSS[wall] / 4 : 0));
}

// ---- Furniture

struct Color {
  uint8_t r, g, b;
};

enum Faces { FRONT = 1, TO_RIGHT = 2, TO_LEFT = 4, TOP = 8, UNDER = 16, ALL = 31 };

// S gets everything as flat pieces with corners p, p + u, p + v and p + u + v, each to be lit at a
// grid of points: s.piece(p, u, v, normal, color, columns, rows). What s.solid() gets is in the way of light.
template <typename S>
void box(S &s, V3 a, V3 b, Color c, int faces = ALL, float cell = 26) {
  const V3 d = b - a;
  auto cells = [&](float length) { return length <= cell ? 1 : (int)ceilf(length / cell); };
  s.solid(a, b, c);
  if (faces & FRONT) s.piece(a, V3{d.x, 0, 0}, V3{0, d.y, 0}, V3{0, 0, -1}, c, cells(d.x), cells(d.y));
  if (faces & TO_RIGHT) s.piece(V3{b.x, a.y, a.z}, V3{0, 0, d.z}, V3{0, d.y, 0}, V3{1, 0, 0}, c, cells(d.z), cells(d.y));
  if (faces & TO_LEFT) s.piece(a, V3{0, 0, d.z}, V3{0, d.y, 0}, V3{-1, 0, 0}, c, cells(d.z), cells(d.y));
  if (faces & TOP) s.piece(a, V3{d.x, 0, 0}, V3{0, 0, d.z}, V3{0, -1, 0}, c, cells(d.x), cells(d.z));
  if (faces & UNDER) s.piece(V3{a.x, b.y, a.z}, V3{d.x, 0, 0}, V3{0, 0, d.z}, V3{0, 1, 0}, c, cells(d.x), cells(d.z));
}

// A pipe from a to b with eight sides.
template <typename S>
void pipe(S &s, V3 a, V3 b, float r, Color c, int cells) {
  const V3 along = b - a, side = fabsf(along.y) > fabsf(along.z) ? V3{1, 0, 0} : V3{0, 1, 0};
  const V3 other = normal(cross(along, side));
  for (int i = 0; i < 8; i++) {
    const float t0 = i * 0.7854f, t1 = t0 + 0.7854f, tm = t0 + 0.3927f;
    const V3 p0 = side * (cosf(t0) * r) + other * (sinf(t0) * r), p1 = side * (cosf(t1) * r) + other * (sinf(t1) * r);
    s.piece(a + p0, p1 - p0, along, side * cosf(tm) + other * sinf(tm), c, 1, cells);
  }
  const float q = r * 0.8f;
  s.solid({fminf(a.x, b.x) - q, fminf(a.y, b.y) - q, fminf(a.z, b.z) - q},
          {fmaxf(a.x, b.x) + q, fmaxf(a.y, b.y) + q, fmaxf(a.z, b.z) + q}, c);
}

template <typename S>
void furniture(S &s) {
  const Color BEAM = {96, 62, 38}, WOOD = {150, 98, 58}, DARK = {88, 54, 34}, WHITE = {226, 218, 200};
  const Color IRON = {62, 62, 68}, IRON2 = {84, 84, 92}, BRASS = {214, 170, 84}, CLOTH = {160, 44, 48};
  static const Color BOOKS[] = {{176, 58, 52}, {52, 96, 130}, {214, 170, 84}, {70, 120, 84}, {128, 74, 120},
                                {222, 208, 176}, {196, 108, 50}, {60, 64, 92}, {92, 146, 150}, {150, 40, 60}};
  uint32_t pick = 7;
  auto next = [&](int n) { return (int)((pick = pick * 1103515245 + 12345) >> 16 & 0x7FFF) % n; };

  for (float z : {50.0f, 134.0f, 218.0f}) box(s, {-86, -160, z}, {86, -147, z + 13}, BEAM, FRONT | UNDER, 29);

  // The window: the wall's thickness, the panes' bars, the frame around it, the sill and the curtains.
  const float x0 = WINDOW_X0, x1 = WINDOW_X1, y0 = WINDOW_Y0, y1 = WINDOW_Y1, t = PANE_Z - DEPTH + 4;
  s.piece({x0, y0, DEPTH}, {0, 0, t}, {0, y1 - y0, 0}, {1, 0, 0}, WHITE, 1, 4);
  s.piece({x1, y0, DEPTH}, {0, 0, t}, {0, y1 - y0, 0}, {-1, 0, 0}, WHITE, 1, 4);
  s.piece({x0, y0, DEPTH}, {x1 - x0, 0, 0}, {0, 0, t}, {0, 1, 0}, WHITE, 3, 1);
  s.piece({x0, y1, DEPTH}, {x1 - x0, 0, 0}, {0, 0, t}, {0, -1, 0}, WHITE, 3, 1);
  for (float x : {x0, (x0 + x1) / 2 - 1.5f, x1 - 3}) box(s, {x, y0, PANE_Z}, {x + 3, y1, PANE_Z + 3}, WHITE, FRONT | TO_RIGHT | TO_LEFT, 40);
  for (float y : {y0, y0 + 39, y0 + 79, y1 - 3}) box(s, {x0, y, PANE_Z}, {x1, y + 3, PANE_Z + 3}, WHITE, FRONT | TOP | UNDER, 40);
  box(s, {x0 - 5, y0 - 5, 256}, {x0, y1, 260}, WHITE, FRONT | TO_RIGHT | TO_LEFT, 40);
  box(s, {x1, y0 - 5, 256}, {x1 + 5, y1, 260}, WHITE, FRONT | TO_RIGHT | TO_LEFT, 40);
  box(s, {x0, y0 - 5, 256}, {x1, y0, 260}, WHITE, FRONT | UNDER, 40);
  box(s, {x0 - 7, y1, 247}, {x1 + 7, y1 + 4, 260}, WHITE, ALL, 40);
  box(s, {x0 - 18, y0 - 13, 250}, {x1 + 18, y0 - 10, 253}, BRASS, FRONT | UNDER | TOP, 40);
  for (int side = 0; side < 2; side++)
    for (int i = 0; i < 5; i++) {
      const float x = (side ? x1 - 3 : x0 - 16) + i * 4, za = i & 1 ? 248 : 253, zb = i & 1 ? 253 : 248;
      s.piece({x, y0 - 11, za}, {4, 0, zb - za}, {0, y1 - y0 + 24, 0}, normal({zb - za, 0, -4}), CLOTH, 1, 5);
    }

  // A low bookcase under the window.
  box(s, {-76, 92, 232}, {10, 96, 260}, WOOD, FRONT | TOP | TO_RIGHT, 22);
  box(s, {-74, 96, 235}, {-71, 160, 260}, WOOD, FRONT | TO_RIGHT, 32);
  box(s, {5, 96, 235}, {8, 160, 260}, WOOD, FRONT | TO_RIGHT | TO_LEFT, 32);
  box(s, {-71, 125, 236}, {5, 128, 260}, WOOD, FRONT | TOP | UNDER, 26);
  box(s, {-71, 154, 236}, {5, 160, 260}, WOOD, FRONT | TOP, 26);
  s.piece({-71, 96, 259}, {76, 0, 0}, {0, 58, 0}, {0, 0, -1}, DARK, 3, 2);
  for (int row = 0; row < 2; row++) {
    const float base = row ? 154 : 125;
    for (float x = -70; x < (row ? -4 : 0);) {
      const float w = 5 + next(4), h = 18 + next(8);
      if (next(9)) box(s, {x, base - h, (float)(240 + next(4))}, {x + w - 0.6f, base, 259}, BOOKS[next(10)], FRONT | TOP | TO_RIGHT | TO_LEFT, 60);
      x += w;
    }
  }

  // The stove, on short legs, with a pipe into the wall.
  for (float x : {34.0f, 69.0f}) box(s, {x, 148, 204}, {x + 5, 160, 210}, IRON, FRONT | TO_RIGHT | TO_LEFT, 30);
  box(s, {32, 92, 198}, {76, 149, 240}, IRON, FRONT | TO_RIGHT | TO_LEFT | UNDER, 15);
  box(s, {29, 87, 195}, {79, 92, 243}, IRON2, FRONT | TO_RIGHT | TO_LEFT | TOP, 17);
  const float fx0 = FIRE_X0, fx1 = FIRE_X1, fy0 = FIRE_Y0, fy1 = FIRE_Y1, fz = FIRE_Z - 2;
  box(s, {fx0 - 4, fy0 - 4, fz}, {fx1 + 4, fy0, 199}, IRON2, FRONT | UNDER | TOP, 40);
  box(s, {fx0 - 4, fy1, fz}, {fx1 + 4, fy1 + 4, 199}, IRON2, FRONT | TOP | UNDER, 40);
  box(s, {fx0 - 4, fy0, fz}, {fx0, fy1, 199}, IRON2, FRONT | TO_RIGHT | TO_LEFT, 40);
  box(s, {fx1, fy0, fz}, {fx1 + 4, fy1, 199}, IRON2, FRONT | TO_RIGHT | TO_LEFT, 40);
  box(s, {fx0 - 3, fy0 + 12, fz - 4}, {fx0 - 1, fy0 + 20, fz}, BRASS, FRONT | TOP | TO_RIGHT | TO_LEFT, 40);
  pipe(s, {54, 87, 222}, {54, 26, 222}, 5.5f, IRON, 4);
  pipe(s, {54, 26, 217}, {54, 26, 260}, 5.5f, IRON, 2);

  // The cuckoo clock's house. Its hands, door and pendulum move, so they are not here.
  box(s, {36, -78, 246}, {72, -36, 260}, WOOD, FRONT | TO_RIGHT | TO_LEFT | UNDER, 21);
  s.piece({54, -100, 241}, {-26, 24, 0}, {0, 0, 19}, normal({-24, -26, 0}), DARK, 2, 1);
  s.piece({54, -100, 241}, {26, 24, 0}, {0, 0, 19}, normal({24, -26, 0}), DARK, 2, 1);
  s.piece({54, -98, 246}, {-20, 20, 0}, {20, 20, 0}, {0, 0, -1}, WOOD, 1, 1);
  s.piece({54, -101, 240.5f}, {-27, 25, 0}, {0, 4, 0}, {0, 0, -1}, BRASS, 2, 1);
  s.piece({54, -101, 240.5f}, {27, 25, 0}, {0, 4, 0}, {0, 0, -1}, BRASS, 2, 1);

  // A shelf on the left wall.
  box(s, {-86, 2, 66}, {-64, 5, 146}, WOOD, ALL, 27);
  for (float z = 70; z < 112;) {
    const float w = 5 + next(4), h = 20 + next(9);
    box(s, {-85, 2 - h, z}, {(float)(-68 + next(3)), 2, z + w - 0.6f}, BOOKS[next(10)], FRONT | TOP | TO_RIGHT, 60);
    z += w;
  }

  // The frame of the picture on the right wall.
  const float z0 = PICTURE_Z0, z1 = PICTURE_Z1, p0 = PICTURE_Y0, p1 = PICTURE_Y1;
  box(s, {82, p0 - 4, z0 - 4}, {86, p0, z1 + 4}, BRASS, FRONT | TO_LEFT | TOP | UNDER, 40);
  box(s, {82, p1, z0 - 4}, {86, p1 + 4, z1 + 4}, BRASS, FRONT | TO_LEFT | TOP | UNDER, 40);
  box(s, {82, p0, z0 - 4}, {86, p1, z0}, BRASS, FRONT | TO_LEFT, 40);
  box(s, {82, p0, z1}, {86, p1, z1 + 4}, BRASS, FRONT | TO_LEFT, 40);

  // The little table for the goldfish.
  box(s, {44, 112, 74}, {82, 115, 112}, WOOD, ALL, 13);
  for (float x : {47.0f, 76.0f})
    for (float z : {77.0f, 106.0f}) box(s, {x, 115, z}, {x + 3, 160, z + 3}, DARK, FRONT | TO_RIGHT | TO_LEFT, 23);
}

}  // namespace room
