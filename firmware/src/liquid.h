// A 2D liquid in a box: a FLIP simulation (particles carry the velocity, a grid keeps the
// liquid incompressible), drawn as a smooth flat shape. Plain C++, so it also runs on a computer.
//
// Lengths are in grid cells and y points down the screen. The outer ring of cells is wall.
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

namespace liquid {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int VIEW_X = 22, VIEW_Y = 41;  // cells on screen; square to within 0.2%
constexpr int MARGIN = 1;                // the walls are this far outside the screen
constexpr int IN_X = VIEW_X + 2 * MARGIN, IN_Y = VIEW_Y + 2 * MARGIN;
constexpr int NX = IN_X + 2, NY = IN_Y + 2, CELLS = NX * NY;
constexpr int PER_CELL = 4;
constexpr int MAX_LEVEL = 70;  // percent of the box; more than this cannot keep up with the screen
constexpr int MAX_PARTICLES = IN_X * IN_Y * PER_CELL * MAX_LEVEL / 100;

constexpr float GRAVITY = 135;    // cells/s^2 for 1 g; slower than life, which looks right at this size
constexpr float MAX_SPEED = 90;   // cells/s
constexpr float FLIP = 0.93f;     // 1 = splashy and noisy, 0 = syrup
constexpr float BOUNCE = 0.2f;    // speed kept after hitting a wall
constexpr float EVEN_OUT = 0.05f, THIN = 2.0f;
constexpr int SOLVER_PASSES = 16;
constexpr int POUR_RATE = 600;    // particles/s

// The drawn shape is a field with two texels per cell and a border of one texel.
constexpr int FX = IN_X * 2 + 2, FY = IN_Y * 2 + 2;

struct Field {
  uint8_t amount[FX * FY];  // 128 = a full cell
};

class Simulation {
 public:
  void setLevel(int percent) {
    if (percent < 0) percent = 0;
    if (percent > MAX_LEVEL) percent = MAX_LEVEL;
    target = IN_X * IN_Y * PER_CELL * percent / 100;
  }

  int particles() const { return count; }

  // gx, gy: the pull on the liquid in g, in screen directions.
  void step(float dt, float gx, float gy) {
    steps++;
    if (count > target) count = target;
    pour(dt, gx, gy);
    move(dt, gx * GRAVITY, gy * GRAVITY);
    sort();
    separate();
    toGrid();
    solve();
    fromGrid();
  }

  // For what floats in it; x and y in cells. How fast the liquid flows there, in cells/s:
  void flow(float x, float y, float &fx, float &fy) const {
    const int c = cellAt(x, y);
    fx = fy = 0;
    if (!occupied(c)) return;
    fx = (u[c] + u[c + 1]) * 0.5f;
    fy = (v[c] + v[c + NX]) * 0.5f;
  }

  // Drag the liquid in that cell along, by share of the difference in speed.
  void nudge(float x, float y, float toX, float toY, float share) {
    const int c = cellAt(x, y);
    for (int k = first[c]; k < first[c + 1]; k++) {
      const int i = order[k];
      vx[i] += (toX - vx[i]) * share;
      vy[i] += (toY - vy[i]) * share;
    }
  }

  void draw(Field &out) {
    memset(amount, 0, sizeof amount);
    for (int i = 0; i < count; i++) {
      const float x = px[i] * 2 - 1.5f, y = py[i] * 2 - 1.5f;
      const int cx = (int)x, cy = (int)y;
      const float tx = x - cx, ty = y - cy, both = tx * ty;
      float *a = amount + cy * FX + cx;
      a[0] += 1 - tx - ty + both;
      a[1] += tx - both;
      a[FX] += ty - both;
      a[FX + 1] += both;
    }
    blur(amount);
    for (int c = 0; c < FX * FY; c++) {
      const int v = (int)(amount[c] * (128 / 16.0f));
      out.amount[c] = v > 255 ? 255 : v;
    }
    for (int y = 0; y < FY; y++) {
      closeGaps(out.amount + y * FX, 1);
      closeGaps(out.amount + y * FX + FX - 1, -1);
    }
    for (int x = 0; x < FX; x++) {
      closeGaps(out.amount + x, FX);
      closeGaps(out.amount + (FY - 1) * FX + x, -FX);
    }
  }

 private:
  float px[MAX_PARTICLES], py[MAX_PARTICLES], vx[MAX_PARTICLES], vy[MAX_PARTICLES];
  int count = 0;
  volatile int target = 0;  // may be set from another task
  uint32_t steps = 0, seed = 1;
  float owed = 0;

  // u and v live on the left and top faces of each cell.
  float u[CELLS], v[CELLS], changeU[CELLS], changeV[CELLS], weightU[CELLS], weightV[CELLS];
  float density[CELLS], correction[CELLS];
  int16_t middle[CELLS], edge[2 * (NX + NY)];  // cells holding liquid
  int middleCount = 0, edgeCount = 0;
  int16_t first[CELLS + 1], order[MAX_PARTICLES], cell[MAX_PARTICLES];
  float amount[FX * FY];

  float random() {  // 0..1
    seed = seed * 1664525 + 1013904223;
    return (seed >> 8) * (1.0f / 16777216);
  }

  // Liquid enters as a stream from whichever wall is currently on top.
  void pour(float dt, float gx, float gy) {
    owed += dt * POUR_RATE;
    int n = (int)owed;
    owed -= n;
    const bool sideways = fabsf(gx) > fabsf(gy);
    for (; n > 0 && count < target; n--, count++) {
      const float along = 0.5f + (random() - 0.5f) * (sideways ? 3.2f / IN_Y : 3.2f / IN_X);
      const float in = random() * 0.9f + 0.1f;
      if (sideways) {
        px[count] = gx > 0 ? 1 + in : NX - 1 - in;
        py[count] = 1 + along * IN_Y;
      } else {
        px[count] = 1 + along * IN_X;
        py[count] = gy >= 0 ? 1 + in : NY - 1 - in;
      }
      vx[count] = sideways ? (gx > 0 ? 40 : -40) : 0;
      vy[count] = sideways ? 0 : (gy >= 0 ? 40 : -40);
    }
  }

  // Particles that overshoot a wall come back by as much. Stopping them at the wall instead
  // would collect them there and leave a visible gap behind them.
  static void bounce(float &p, float &v, float low, float high) {
    if (p < low) {
      p = low + (low - p);
      if (v < 0) v *= -BOUNCE;
    } else if (p > high) {
      p = high - (p - high);
      if (v > 0) v *= -BOUNCE;
    }
  }

  void contain(int i) {
    bounce(px[i], vx[i], 1.001f, NX - 1.001f);
    bounce(py[i], vy[i], 1.001f, NY - 1.001f);
  }

  static float limit(float s) { return s > MAX_SPEED ? MAX_SPEED : s < -MAX_SPEED ? -MAX_SPEED : s; }

  void move(float dt, float ax, float ay) {
    ax *= dt;
    ay *= dt;
    for (int i = 0; i < count; i++) {
      vx[i] = limit(vx[i] + ax);
      vy[i] = limit(vy[i] + ay);
      px[i] += vx[i] * dt;
      py[i] += vy[i] * dt;
      contain(i);
    }
  }

  // List the particles of cell c in order[first[c]] up to order[first[c + 1]].
  void sort() {
    memset(first, 0, sizeof first);
    for (int i = 0; i < count; i++) first[cell[i] = (int)py[i] * NX + (int)px[i]]++;
    int sum = 0;
    for (int c = 0; c < CELLS; c++) first[c] = sum += first[c];
    first[CELLS] = sum;
    for (int i = 0; i < count; i++) order[--first[cell[i]]] = i;
  }

  // Nudge particles that sit almost on top of each other apart, so the liquid keeps its volume.
  // Each step looks around one particle in SHARE, which is enough and spreads the work evenly.
  void separate() {
    constexpr int SHARE = 4;
    constexpr float D = 0.4f, D2 = D * D;
    for (int i = steps % SHARE; i < count; i += SHARE) {
      float x = px[i], y = py[i];
      const int x0 = (int)(x - D), x1 = (int)(x + D), y0 = (int)(y - D), y1 = (int)(y + D);
      for (int cy = y0; cy <= y1; cy++) {
        const int16_t *k = order + first[cy * NX + x0], *end = order + first[cy * NX + x1 + 1];
        for (; k < end; k++) {
          const int j = *k;
          const float dx = px[j] - x, dy = py[j] - y, d2 = dx * dx + dy * dy;
          if (d2 >= D2 || j == i) continue;
          // Cheap stand-in for (D - distance) / distance / 2 that needs no square root.
          const float push = (D2 - d2) * (0.5f / D2);
          x -= dx * push;
          y -= dy * push;
          px[j] += dx * push;
          py[j] += dy * push;
        }
      }
      px[i] = x;
      py[i] = y;
    }
    for (int i = 0; i < count; i++) contain(i);
  }

  // Where a particle sits between grid points, for values on cell faces and cell centres.
  struct Place {
    int c;            // cell of the particle
    int left, up;     // offset to the cell whose centre is before the particle's
    float fx, fy;     // position within the cell
    float hx, hy;     // position between cell centres
    Place(float x, float y) {
      const int cx = (int)x, cy = (int)y;
      fx = x - cx;
      fy = y - cy;
      c = cy * NX + cx;
      left = fx < 0.5f ? 1 : 0;
      up = fy < 0.5f ? NX : 0;
      hx = fx < 0.5f ? fx + 0.5f : fx - 0.5f;
      hy = fy < 0.5f ? fy + 0.5f : fy - 0.5f;
    }
  };

  static void add(float *to, float *weight, float tx, float ty, float value) {
    const float w11 = tx * ty, w10 = tx - w11, w01 = ty - w11, w00 = 1 - tx - w01;
    to[0] += w00 * value;
    to[1] += w10 * value;
    to[NX] += w01 * value;
    to[NX + 1] += w11 * value;
    weight[0] += w00;
    weight[1] += w10;
    weight[NX] += w01;
    weight[NX + 1] += w11;
  }

  void toGrid() {
    memset(u, 0, sizeof u);
    memset(v, 0, sizeof v);
    memset(weightU, 0, sizeof weightU);
    memset(weightV, 0, sizeof weightV);
    memset(density, 0, sizeof density);
    for (int i = 0; i < count; i++) {
      const Place p(px[i], py[i]);
      const int cu = p.c - p.up, cv = p.c - p.left;
      add(u + cu, weightU + cu, p.fx, p.hy, vx[i]);
      add(v + cv, weightV + cv, p.hx, p.fy, vy[i]);
      float *d = density + p.c - p.left - p.up;
      const float both = p.hx * p.hy;
      d[0] += 1 - p.hx - p.hy + both;
      d[1] += p.hx - both;
      d[NX] += p.hy - both;
      d[NX + 1] += both;
    }

    // A particle beside a wall puts part of its share inside the wall. Hand that back to the
    // cell it is in, or the liquid looks thinner there than it is and piles up against the wall.
    foldRows(u);
    foldRows(weightU);
    foldColumns(v);
    foldColumns(weightV);
    foldRows(density);
    foldColumns(density);
    for (int x = 0; x < NX; x++) {  // continue the slope into the walls
      density[x] = 2 * density[NX + x] - density[2 * NX + x];
      density[(NY - 1) * NX + x] = 2 * density[(NY - 2) * NX + x] - density[(NY - 3) * NX + x];
    }
    for (int y = 0; y < NY; y++) {
      float *r = density + y * NX;
      r[0] = 2 * r[1] - r[2];
      r[NX - 1] = 2 * r[NX - 2] - r[NX - 3];
    }

    for (int c = 0; c < CELLS; c++) {
      if (weightU[c] > 0) u[c] /= weightU[c];
      if (weightV[c] > 0) v[c] /= weightV[c];
    }
    for (int y = 0; y < NY; y++) u[y * NX + 1] = u[y * NX + NX - 1] = 0;
    for (int x = 0; x < NX; x++) v[NX + x] = v[(NY - 1) * NX + x] = 0;
    memcpy(changeU, u, sizeof u);
    memcpy(changeV, v, sizeof v);

    middleCount = edgeCount = 0;
    for (int y = 1; y <= IN_Y; y++)
      for (int x = 1; x <= IN_X; x++) {
        const int c = y * NX + x;
        if (!occupied(c)) continue;
        const bool l = x > 1, r = x < IN_X, t = y > 1, b = y < IN_Y;
        // Crowded cells should spread out. Thin ones deep in the liquid should fill in,
        // otherwise fast swirls hollow out in the middle.
        const float crowd = density[c] - PER_CELL;
        const bool inside = (!l || occupied(c - 1)) && (!r || occupied(c + 1)) &&
                            (!t || occupied(c - NX)) && (!b || occupied(c + NX));
        correction[c] = crowd > 0 ? 2.0f * crowd : inside ? 1.5f * crowd : 0;
        if (l && r && t && b) middle[middleCount++] = c;
        else edge[edgeCount++] = c;
      }
  }

  static int cellAt(float x, float y) {
    const int cx = x < 1 ? 1 : x >= IN_X ? IN_X : (int)x, cy = y < 1 ? 1 : y >= IN_Y ? IN_Y : (int)y;
    return cy * NX + cx;
  }

  bool occupied(int c) const { return first[c + 1] > first[c]; }

  static void foldRows(float *f) {
    for (int x = 0; x < NX; x++) {
      f[NX + x] += f[x];
      f[(NY - 2) * NX + x] += f[(NY - 1) * NX + x];
    }
  }

  static void foldColumns(float *f) {
    for (int y = 0; y < NY; y++) {
      f[y * NX + 1] += f[y * NX];
      f[y * NX + NX - 2] += f[y * NX + NX - 1];
    }
  }

  // Remove the flow into and out of every liquid cell, apart from the correction it needs.
  void solve() {
    constexpr float RELAX = 1.8f;
    for (int pass = 0; pass < SOLVER_PASSES; pass++) {
      // Cells next to a wall, where some faces cannot move.
      for (int k = 0; k < edgeCount; k++) {
        const int c = edge[k], x = c % NX;
        const bool l = x > 1, r = x < IN_X, t = c >= 2 * NX, b = c < IN_Y * NX;
        const float share = l + r + t + b == 2 ? RELAX / 2 : RELAX / 3;
        const float p = (u[c + 1] - u[c] + v[c + NX] - v[c] - correction[c]) * share;
        if (l) u[c] += p;
        if (r) u[c + 1] -= p;
        if (t) v[c] += p;
        if (b) v[c + NX] -= p;
      }
      // All the others. This loop is the hottest in the program.
      const int16_t *at = pass & 1 ? middle + middleCount - 1 : middle;
      const int next = pass & 1 ? -1 : 1;
      for (int k = middleCount; k > 0; k--, at += next) {
        const int c = *at;
        float *uc = u + c, *vc = v + c;
        const float left = uc[0], right = uc[1], top = vc[0], bottom = vc[NX];
        const float p = (right - left + bottom - top - correction[c]) * (RELAX / 4);
        uc[0] = left + p;
        uc[1] = right - p;
        vc[0] = top + p;
        vc[NX] = bottom - p;
      }
    }

    // Let liquid slide along the walls: inside a wall, the flow is that of the cell next to it.
    memcpy(u, u + NX, NX * sizeof *u);
    memcpy(u + (NY - 1) * NX, u + (NY - 2) * NX, NX * sizeof *u);
    memcpy(changeU, changeU + NX, NX * sizeof *u);
    memcpy(changeU + (NY - 1) * NX, changeU + (NY - 2) * NX, NX * sizeof *u);
    for (int y = 0; y < NY; y++) {
      float *r = v + y * NX, *was = changeV + y * NX;
      r[0] = r[1];
      r[NX - 1] = r[NX - 2];
      was[0] = was[1];
      was[NX - 1] = was[NX - 2];
    }
    for (int c = 0; c < CELLS; c++) {
      changeU[c] = u[c] - changeU[c];
      changeV[c] = v[c] - changeV[c];
    }
  }

  // The particle's own velocity plus the change on the grid, pulled slightly towards the grid's.
  static float blend(float own, const float *grid, const float *change, float tx, float ty) {
    const float w11 = tx * ty, w10 = tx - w11, w01 = ty - w11, w00 = 1 - tx - w01;
    const float now = w00 * grid[0] + w10 * grid[1] + w01 * grid[NX] + w11 * grid[NX + 1];
    const float delta = w00 * change[0] + w10 * change[1] + w01 * change[NX] + w11 * change[NX + 1];
    return FLIP * (own + delta) + (1 - FLIP) * now;
  }

  void fromGrid() {
    for (int i = 0; i < count; i++) {
      const Place p(px[i], py[i]);
      const int cu = p.c - p.up, cv = p.c - p.left;
      vx[i] = blend(vx[i], u + cu, changeU + cu, p.fx, p.hy);
      vy[i] = blend(vy[i], v + cv, changeV + cv, p.hx, p.fy);

      // Deep in the liquid, drift from crowded places towards thin ones. This keeps the
      // particles evenly spread, above all along the walls, where they would otherwise collect.
      const float *d = density + p.c - p.left - p.up;
      const float a = d[0], b = d[1], c = d[NX], e = d[NX + 1];
      if (a > THIN && b > THIN && c > THIN && e > THIN) {
        px[i] -= EVEN_OUT * (b - a + (e - c - b + a) * p.hy);
        py[i] -= EVEN_OUT * (c - a + (e - c - b + a) * p.hx);
      }
    }
  }

  // Hard impacts can leave the liquid briefly thin along a wall. Where it is solid just behind,
  // draw it solid up to the wall, unless there is really next to nothing there.
  static void closeGaps(uint8_t *wall, int inward) {
    const int solid = wall[6 * inward];
    for (int k = 2; k < 6; k++) {
      const int here = wall[k * inward], raised = (here - 24) * 4;
      const int v = raised < solid ? raised : solid;
      if (v > here) wall[k * inward] = v;
    }
  }

  // Weights 1 2 1 in both directions, so the result is 16 times larger.
  static void blur(float *f) {
    float above[FX] = {0};
    for (int y = 0; y < FY; y++) {
      float *r = f + y * FX, before = 0;
      for (int x = 0; x < FX - 1; x++) {
        const float here = r[x];
        r[x] = before + here + here + r[x + 1];
        before = here;
      }
    }
    for (int y = 0; y < FY - 1; y++) {
      float *r = f + y * FX;
      for (int x = 0; x < FX; x++) {
        const float here = r[x];
        r[x] = above[x] + here + here + r[x + FX];
        above[x] = here;
      }
    }
  }
};

// The colour for each amount of liquid: background, a bright surface, then the body.
class Palette {
 public:
  // swapBytes gives big-endian pixels, which is what the display controller takes.
  void set(uint8_t r, uint8_t g, uint8_t b, bool swapBytes = false) {
    swap = swapBytes;
    const float base[3] = {r / 255.0f, g / 255.0f, b / 255.0f};
    for (int a = 0; a < 256; a++) {
      const float level = a / 128.0f;
      const float cover = ramp(level, 0.30f, 0.42f);    // antialiased edge
      const float surface = 1 - ramp(level, 0.45f, 0.70f);
      int out[3];
      for (int k = 0; k < 3; k++) {
        const float body = base[k] * 0.8f, bright = base[k] + (1 - base[k]) * 0.45f;
        const float c = body + (bright - body) * surface;
        out[k] = (int)((cover * c + (1 - cover) * base[k] * 0.05f) * 255 + 0.5f);
      }
      const uint16_t c = (out[0] >> 3) << 11 | (out[1] >> 2) << 5 | out[2] >> 3;
      color[a] = swapBytes ? c << 8 | c >> 8 : c;
    }
  }

  // As RGB565, without swapped bytes.
  uint16_t at(int amount) const { return swap ? (uint16_t)(color[amount] << 8 | color[amount] >> 8) : color[amount]; }

  // Draw screen rows y0 to y1 as RGB565, taking every step-th pixel in both directions.
  void render(const Field &f, int y0, int y1, int step, uint16_t *out) const {
    constexpr int32_t DX = (VIEW_X * 2 << 16) / SCREEN_W, DY = (VIEW_Y * 2 << 16) / SCREEN_H;
    constexpr int32_t START = (MARGIN * 2 << 16) + 32768;  // texel 0 is the border, centred at -0.5
    uint32_t mixed[FX];
    for (int y = y0; y < y1; y += step) {
      const int32_t fy = START + y * DY + DY / 2;
      const uint32_t t = fy >> 8 & 255;
      const uint8_t *a = f.amount + (fy >> 16) * FX, *b = a + FX;
      for (int x = 0; x < FX; x++) mixed[x] = a[x] * (256 - t) + b[x] * t;
      int32_t fx = START + DX / 2;
      for (int x = 0; x < SCREEN_W; x += step, fx += DX * step) {
        const uint32_t s = fx >> 8 & 255, *m = mixed + (fx >> 16);
        *out++ = color[(m[0] * (256 - s) + m[1] * s) >> 16];
      }
    }
  }

 private:
  uint16_t color[256];
  bool swap = false;

  static float ramp(float x, float from, float to) {
    const float t = (x - from) / (to - from);
    return t < 0 ? 0 : t > 1 ? 1 : t;
  }
};

}  // namespace liquid
