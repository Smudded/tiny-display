// A marble maze, played by tilting the display. Plain C++, so it also runs on a computer.
//
// Every maze is new. It starts and ends in the two cells that are furthest apart, and has holes only
// in dead ends, so there is always a safe way. The board, which stays the same until the next maze,
// is painted once, a few rows per frame while the screen is black. The rest is drawn over it.
//
// Lengths are in pixels and y points down the screen.
#pragma once
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace maze {

constexpr int SCREEN_W = 172, SCREEN_H = 320;
constexpr int MIN_SIZE = 1, MAX_SIZE = 5, MAX_HOLES = 12;
constexpr int MAX_CELLS = 8 * 15, PIECES = 40;
constexpr int BUILD_ROWS = 16;  // painted per frame

constexpr float PULL = 36;          // cells/s^2 for 1 g; far slower than life, to be playable
constexpr float DRAG = 0.9f;        // part of the speed lost per second
constexpr float FRICTION = 0.015f;  // g; a marble on a level display comes to rest
constexpr float BOUNCE = 0.3f;      // speed kept after hitting a wall
constexpr float MAX_SPEED = 20;     // cells/s
constexpr int STEPS = 4;            // per frame

struct Layout {
  int cell, columns, rows, wall;  // wall: thickness
};
constexpr Layout LAYOUTS[] = {{42, 4, 7, 4}, {34, 5, 9, 4}, {28, 6, 11, 4}, {24, 7, 13, 3}, {21, 8, 15, 3}};

// All that changes from frame to frame.
struct View {
  float irisX, irisY, iris;      // only what is this close to that point can be seen
  float x, y, r;                 // the marble
  float axisX, axisY, axisZ;     // of the band around it
  float shade;                   // 1 = lit, 0 = black
  struct {
    int16_t x, y;
    uint8_t color;
  } pieces[PIECES];              // of confetti
  int pieceCount;
  char time[6];                  // empty, or what it took
  bool best;
};

class Game {
 public:
  // pixels: room for the board, one screenful.
  void begin(uint16_t *pixels, uint32_t seed) {
    board = pixels;
    random = seed ? seed : 1;
  }

  void setColor(uint8_t r, uint8_t g, uint8_t b) {
    red = r;
    green = g;
    blue = b;
  }

  // Takes effect with a new maze, which step() then starts.
  void setLayout(int size, int holes) {
    wantedSize = size < MIN_SIZE ? MIN_SIZE : size > MAX_SIZE ? MAX_SIZE : size;
    wantedHoles = holes < 0 ? 0 : holes > MAX_HOLES ? MAX_HOLES : holes;
  }

  // Call when the game comes back on screen: the maze starts over.
  void enter() {
    if (state == State::BUILDING) {
      painted = 0;
      return;
    }
    toStart();
    seconds = 0;
    go(State::OPENING);
  }

  // gx, gy: the pull on the marble in g, in screen directions.
  void step(float dt, float gx, float gy, View &out) {
    clock += dt;
    if ((wantedSize != size || wantedHoles != holesAsked) && state != State::CLOSING && state != State::BUILDING) {
      if (state == State::OPENING && clock <= dt) go(State::BUILDING);  // nothing to see yet
      else go(State::CLOSING);
    }
    float scale = 1, shade = 1, iris = SCREEN_W + SCREEN_H;
    switch (state) {
      case State::BUILDING:
        if (!painted) make();
        paintBoard(painted, painted + BUILD_ROWS);
        painted += BUILD_ROWS;
        iris = 0;
        if (painted >= SCREEN_H) {
          toStart();
          seconds = 0;
          go(State::OPENING);
        }
        break;
      case State::OPENING: {
        const float t = clock / 0.6f;
        iris = t * t * FAR;
        if (t >= 1) go(State::PLAYING);
        break;
      }
      case State::PLAYING:
        seconds += dt;
        roll(dt, gx, gy);
        break;
      case State::SINKING: {
        seconds += dt;
        const float t = clock / 0.4f;
        sink(dt, holes[fellInto]);
        scale = 1 - 0.55f * t;
        shade = 1 - t;
        if (t >= 1) {
          toStart();
          go(State::RETURNING);
          scale = 0;
        }
        break;
      }
      case State::RETURNING:
        seconds += dt;
        scale = clock / 0.25f;
        if (scale >= 1) {
          scale = 1;
          go(State::PLAYING);
        }
        break;
      case State::WON:
        sink(dt, goal);
        scale = clock < 0.35f ? 1 - clock / 0.35f : 0;
        moveConfetti(dt, gx, gy);
        if (clock > 2.4f) go(State::CLOSING);
        break;
      case State::CLOSING: {
        const float t = 1 - clock / 0.4f;
        iris = t > 0 ? t * t * FAR : 0;
        if (wonLast) scale = 0;
        if (t <= 0) go(State::BUILDING);  // the board may change once this black frame is drawn
        break;
      }
    }
    if (state != State::CLOSING && state != State::BUILDING) wonLast = state == State::WON;
    out.irisX = x;
    out.irisY = y;
    out.iris = iris;
    out.x = x;
    out.y = y;
    out.r = radius * scale;
    out.axisX = axisX;
    out.axisY = axisY;
    out.axisZ = axisZ;
    out.shade = shade > 0 ? shade : 0;
    const bool party = wonLast && state != State::BUILDING;
    out.pieceCount = party ? PIECES : 0;
    for (int i = 0; i < out.pieceCount; i++) out.pieces[i] = {(int16_t)bits[i].x, (int16_t)bits[i].y, (uint8_t)(i % 6)};
    out.time[0] = 0;
    out.best = best;
    if (party) writeTime(out.time);
  }

  // Draw screen rows y0 to y1 as big-endian RGB565, taking every step-th pixel in both directions.
  void render(const View &v, int y0, int y1, int step, uint16_t *out) const {
    const int columns = (SCREEN_W + step - 1) / step, rows = (y1 - y0 + step - 1) / step;
    if (v.iris <= 0) {
      memset(out, 0, columns * rows * 2);
      return;
    }
    for (int j = 0; j < rows; j++) {
      const uint16_t *from = board + (y0 + j * step) * SCREEN_W;
      if (step == 1) memcpy(out + j * columns, from, SCREEN_W * 2);
      else
        for (int i = 0; i < columns; i++) out[j * columns + i] = from[i * step];
    }
    if (v.r > 0.5f) drawMarble(v, y0, rows, columns, step, out);
    for (int k = 0; k < v.pieceCount; k++)
      fill(v.pieces[k].x, v.pieces[k].y, 6, 6, PARTY[v.pieces[k].color], y0, rows, columns, step, out);
    if (v.time[0]) drawTime(v, y0, rows, columns, step, out);
    if (v.iris < FAR) drawIris(v, y0, rows, columns, step, out);
  }

  // For testing.
  enum class State : uint8_t { BUILDING, OPENING, PLAYING, SINKING, RETURNING, WON, CLOSING };
  struct Spot {
    float x, y;
  };
  State now() const { return state; }
  Spot marble() const { return {x, y}; }
  Spot target() const { return goal; }
  float marbleRadius() const { return radius; }
  float took() const { return seconds; }
  int holeCount() const { return holeTotal; }
  Spot hole(int i) const { return holes[i]; }
  const Layout &layout() const { return in; }
  int cellAt(float px, float py) const { return (int)((py - top) / in.cell) * in.columns + (int)((px - left) / in.cell); }
  Spot middle(int cell) const {
    return {left + (cell % in.columns + 0.5f) * in.cell, top + (cell / in.columns + 0.5f) * in.cell};
  }
  // The cell next to this one (0 right, 1 down, 2 left, 3 up), or -1 if there is a wall between them.
  int next(int cell, int way) const {
    const int column = cell % in.columns, row = cell / in.columns;
    switch (way) {
      case 0: return column + 1 < in.columns && openRight[cell] ? cell + 1 : -1;
      case 1: return row + 1 < in.rows && openDown[cell] ? cell + in.columns : -1;
      case 2: return column && openRight[cell - 1] ? cell - 1 : -1;
      default: return row && openDown[cell - in.columns] ? cell - in.columns : -1;
    }
  }

 private:
  static constexpr float FAR = 364;  // from corner to corner of the screen
  static constexpr uint32_t PARTY[] = {0xFF5C58, 0xFFC83D, 0x36C9B4, 0x9678FF, 0xFF78BE, 0xF8F8F8};

  uint16_t *board = nullptr;
  uint32_t random = 1;
  uint8_t red = 61, green = 139, blue = 255;
  int wantedSize = 2, wantedHoles = 4;

  State state = State::BUILDING;
  float clock = 0, seconds = 0;  // since the state began, and since the marble was let go
  int painted = 0;               // rows of the board
  bool wonLast = false, best = false;
  float record[MAX_SIZE + 1] = {};  // s, since power-on

  int size = 0, holesAsked = -1;
  Layout in = LAYOUTS[0];
  float left = 0, top = 0, radius = 1;
  bool openRight[MAX_CELLS], openDown[MAX_CELLS];
  Spot start = {}, goal = {}, holes[MAX_HOLES];
  int holeTotal = 0, fellInto = 0;

  float x = 0, y = 0, vx = 0, vy = 0;
  float axisX = 0.3f, axisY = 0.8f, axisZ = 0.52f;
  struct {
    float x, y, vx, vy;
  } bits[PIECES];

  uint32_t next() {
    random ^= random << 13;
    random ^= random >> 17;
    return random ^= random << 5;
  }
  float fraction() { return (next() >> 8) / 16777216.0f; }

  void go(State to) {
    state = to;
    clock = 0;
    if (to == State::BUILDING) painted = 0;
  }

  void toStart() {
    x = start.x;
    y = start.y;
    vx = vy = 0;
  }

  // ---- Making a maze

  void make() {
    size = wantedSize;
    holesAsked = wantedHoles;
    in = LAYOUTS[size - 1];
    left = (SCREEN_W - in.columns * in.cell) / 2;
    top = (SCREEN_H - in.rows * in.cell) / 2;
    radius = (in.cell - in.wall) * 0.3f;
    const int cells = in.columns * in.rows;
    memset(openRight, 0, sizeof openRight);
    memset(openDown, 0, sizeof openDown);

    // Wander into unvisited cells at random. Now and then go on from an earlier cell instead, which
    // makes for more wrong turns.
    uint8_t trail[MAX_CELLS];
    bool visited[MAX_CELLS] = {};
    int length = 1;
    trail[0] = next() % cells;
    visited[trail[0]] = true;
    while (length) {
      const int from = next() % 4 ? length - 1 : next() % length;
      const int at = trail[from], column = at % in.columns, row = at / in.columns;
      int ways[4], count = 0;
      if (column + 1 < in.columns && !visited[at + 1]) ways[count++] = at + 1;
      if (row + 1 < in.rows && !visited[at + in.columns]) ways[count++] = at + in.columns;
      if (column && !visited[at - 1]) ways[count++] = at - 1;
      if (row && !visited[at - in.columns]) ways[count++] = at - in.columns;
      if (!count) {
        length--;
        memmove(trail + from, trail + from + 1, length - from);
        continue;
      }
      const int to = ways[next() % count], low = to < at ? to : at;
      (to - at == 1 || at - to == 1 ? openRight : openDown)[low] = true;
      visited[to] = true;
      trail[length++] = to;
    }

    const int first = furthest(0), last = furthest(first);
    start = middle(first);
    goal = middle(last);

    uint8_t ends[MAX_CELLS];
    int count = 0;
    for (int i = 0; i < cells; i++) {
      int exits = 0;
      for (int way = 0; way < 4; way++) exits += next(i, way) >= 0;
      if (exits == 1 && i != first && i != last) ends[count++] = i;
    }
    for (holeTotal = 0; holeTotal < holesAsked && count; holeTotal++) {
      const int pick = next() % count;
      holes[holeTotal] = middle(ends[pick]);
      ends[pick] = ends[--count];
    }
  }

  int furthest(int from) const {
    uint8_t queue[MAX_CELLS];
    bool seen[MAX_CELLS] = {};
    int head = 0, tail = 1;
    queue[0] = from;
    seen[from] = true;
    while (head < tail) {
      const int at = queue[head++];
      for (int way = 0; way < 4; way++) {
        const int to = next(at, way);
        if (to < 0 || seen[to]) continue;
        seen[to] = true;
        queue[tail++] = to;
      }
    }
    return queue[tail - 1];
  }

  // Is there a wall on this grid line, between it and the next line? Lines around the maze count.
  bool wallDown(int line, int row) const {  // a vertical one
    if (row < 0 || row >= in.rows) return false;
    return line == 0 || line == in.columns || !openRight[row * in.columns + line - 1];
  }
  bool wallAcross(int line, int column) const {
    if (column < 0 || column >= in.columns) return false;
    return line == 0 || line == in.rows || !openDown[(line - 1) * in.columns + column];
  }

  // ---- Playing

  void roll(float dt, float gx, float gy) {
    const float cell = in.cell, h = dt / STEPS;
    const float pull = sqrtf(gx * gx + gy * gy);
    if (pull > 1.5f) {  // a shake
      gx *= 1.5f / pull;
      gy *= 1.5f / pull;
    }
    const float beforeX = x, beforeY = y;
    for (int i = 0; i < STEPS; i++) {
      vx += gx * PULL * cell * h;
      vy += gy * PULL * cell * h;
      float speed = sqrtf(vx * vx + vy * vy);
      const float slower = speed * DRAG * h + FRICTION * PULL * cell * h;
      const float keep = speed > slower ? fminf(speed - slower, MAX_SPEED * cell) / speed : 0;
      vx *= keep;
      vy *= keep;
      x += vx * h;
      y += vy * h;
      for (int again = 0; again < 2; again++) hitWalls();

      for (int k = 0; k < holeTotal; k++)
        if (near(holes[k], radius)) {
          fellInto = k;
          go(State::SINKING);
          break;
        }
      if (state == State::PLAYING && near(goal, radius * 0.8f)) win();
      if (state != State::PLAYING) break;
    }
    turn((x - beforeX) / radius, (y - beforeY) / radius);
  }

  bool near(const Spot &s, float reach) const { return (s.x - x) * (s.x - x) + (s.y - y) * (s.y - y) < reach * reach; }

  // Only the lines around the marble's own cell can be in reach, but their neighbours' ends too.
  void hitWalls() {
    const int column = (int)((x - left) / in.cell), row = (int)((y - top) / in.cell);
    const float half = in.wall / 2.0f;
    for (int line = column; line <= column + 1; line++)
      for (int r = row - 1; r <= row + 1; r++)
        if (line >= 0 && line <= in.columns && wallDown(line, r)) {
          const float wx = left + line * in.cell, wy = top + r * in.cell;
          hit(wx - half, wy - half, wx + half, wy + in.cell + half);
        }
    for (int line = row; line <= row + 1; line++)
      for (int c = column - 1; c <= column + 1; c++)
        if (line >= 0 && line <= in.rows && wallAcross(line, c)) {
          const float wx = left + c * in.cell, wy = top + line * in.cell;
          hit(wx - half, wy - half, wx + in.cell + half, wy + half);
        }
  }

  void hit(float x0, float y0, float x1, float y1) {
    const float dx = x - fmaxf(x0, fminf(x, x1)), dy = y - fmaxf(y0, fminf(y, y1));
    const float squared = dx * dx + dy * dy;
    if (squared >= radius * radius || squared < 1e-6f) return;
    const float away = sqrtf(squared), nx = dx / away, ny = dy / away;
    x += nx * (radius - away);
    y += ny * (radius - away);
    const float into = vx * nx + vy * ny;
    if (into >= 0) return;
    const float push = -into * (into < -1.5f * in.cell ? 1 + BOUNCE : 1);  // rests against it if slow
    vx += nx * push;
    vy += ny * push;
  }

  // Turn the band the way the marble rolled, by this many radians.
  void turn(float dx, float dy) {
    const float before = axisX * dx + axisY * dy;
    axisX += dx * axisZ;
    axisY += dy * axisZ;
    axisZ -= before;
    const float length = sqrtf(axisX * axisX + axisY * axisY + axisZ * axisZ);
    axisX /= length;
    axisY /= length;
    axisZ /= length;
  }

  void sink(float dt, const Spot &to) {
    const float part = fminf(1, dt * 12);
    x += (to.x - x) * part;
    y += (to.y - y) * part;
  }

  void win() {
    best = record[size] == 0 || seconds < record[size];
    if (best) record[size] = seconds;
    for (auto &b : bits) {
      const float angle = fraction() * 6.2832f, speed = 60 + 260 * fraction();
      b = {goal.x, goal.y, cosf(angle) * speed, sinf(angle) * speed};
    }
    go(State::WON);
  }

  void moveConfetti(float dt, float gx, float gy) {
    const float keep = fmaxf(0, 1 - 1.6f * dt);
    for (auto &b : bits) {
      b.vx = (b.vx + gx * 260 * dt) * keep;
      b.vy = (b.vy + gy * 260 * dt) * keep;
      b.x = fmaxf(-20, fminf(SCREEN_W + 20, b.x + b.vx * dt));
      b.y = fmaxf(-20, fminf(SCREEN_H + 20, b.y + b.vy * dt));
    }
  }

  void writeTime(char *out) const {
    const int tenths = (int)(seconds * 10);
    if (tenths < 600) snprintf(out, 6, "%d.%d", tenths / 10, tenths % 10);
    else if (tenths < 60000) snprintf(out, 6, "%d:%02d", tenths / 600, tenths / 10 % 60);
    else strcpy(out, "99:59");
  }

  // ---- Drawing

  static uint16_t pack(int r, int g, int b) {
    const uint16_t c = (r >> 3) << 11 | (g >> 2) << 5 | b >> 3;
    return c << 8 | c >> 8;
  }

  // Mix a colour (0 to 255 each) into a pixel; part is 0 to 1.
  static void mix(uint16_t &pixel, float r, float g, float b, float part) {
    const uint16_t c = pixel << 8 | pixel >> 8;
    const float r0 = (c >> 11) * (255 / 31.0f), g0 = (c >> 5 & 63) * (255 / 63.0f), b0 = (c & 31) * (255 / 31.0f);
    pixel = pack((int)(r0 + (r - r0) * part), (int)(g0 + (g - g0) * part), (int)(b0 + (b - b0) * part));
  }

  bool isWall(int px, int py) const {
    const int half = in.wall / 2, odd = in.wall & 1;
    const int fx = px - (int)left + half, fy = py - (int)top + half;  // from the first line's near side
    if (fx < 0 || fy < 0) return true;
    const int column = fx / in.cell, row = fy / in.cell;
    const bool onColumn = fx % in.cell < 2 * half + odd, onRow = fy % in.cell < 2 * half + odd;
    if (column > in.columns || row > in.rows) return true;
    if ((column == in.columns && !onColumn) || (row == in.rows && !onRow)) return true;
    if (onColumn && onRow)
      return wallDown(column, row) || wallDown(column, row - 1) || wallAcross(row, column) || wallAcross(row, column - 1);
    if (onColumn) return wallDown(column, row);
    return onRow && wallAcross(row, column);
  }

  void paintBoard(int y0, int y1) {
    for (int py = y0; py < y1 && py < SCREEN_H; py++)
      for (int px = 0; px < SCREEN_W; px++) {
        int r, g, b;
        if (isWall(px, py)) {
          const int light = !isWall(px, py - 1) || !isWall(px - 1, py) ? 34 : !isWall(px, py + 1) ? -22 : 0;
          r = 126 + light, g = 74 + light, b = 38 + light;
        } else {
          // Wood: long grain that wavers a little.
          const int grain = (int)(9 * sinf(px * 0.55f + 2.2f * sinf(py * 0.021f)) + 5 * sinf(px * 1.7f + py * 0.03f));
          r = 226 + grain, g = 188 + grain, b = 138 + grain;
          const int dark = isWall(px - 1, py - 1) ? 90 : isWall(px - 2, py - 3) ? 55 : 0;  // the walls' shadow
          r -= dark, g -= dark, b -= dark;
        }
        board[py * SCREEN_W + px] = pack(r, g, b);
      }
    const float hole = radius * 1.2f;
    for (int i = 0; i < holeTotal; i++) {
      disc(holes[i].x + 0.7f, holes[i].y + 0.7f, hole + 0.8f, 250, 222, 180, y0, y1);  // the lit far edge
      disc(holes[i].x, holes[i].y, hole, 58, 36, 20, y0, y1);
      disc(holes[i].x - 0.5f, holes[i].y - 0.5f, hole - 1.5f, 14, 9, 6, y0, y1);
    }
    const float pad = (in.cell - in.wall) * 0.4f;
    disc(goal.x, goal.y, pad, 28, 140, 70, y0, y1);
    disc(goal.x, goal.y, pad * 0.72f, 245, 250, 240, y0, y1);
    disc(goal.x, goal.y, pad * 0.42f, 28, 140, 70, y0, y1);
  }

  void disc(float cx, float cy, float r, int red, int green, int blue, int y0, int y1) {
    const int from = (int)fmaxf(y0, cy - r - 1), to = (int)fminf(fminf(y1, SCREEN_H), cy + r + 2);
    for (int py = from; py < to; py++)
      for (int px = (int)fmaxf(0, cx - r - 1); px < cx + r + 2 && px < SCREEN_W; px++) {
        const float dx = px + 0.5f - cx, dy = py + 0.5f - cy, cover = r + 0.5f - sqrtf(dx * dx + dy * dy);
        if (cover > 0) mix(board[py * SCREEN_W + px], red, green, blue, fminf(1, cover));
      }
  }

  // Calls f(pixel, x, y) for the drawn pixels within reach of a point.
  template <typename F>
  static void around(float cx, float cy, float reach, int y0, int rows, int columns, int step, uint16_t *out, F f) {
    const int i0 = (int)fmaxf(0, (cx - reach) / step), i1 = (int)fminf(columns, (cx + reach) / step + 2);
    const int j0 = (int)fmaxf(0, (cy - reach - y0) / step), j1 = (int)fminf(rows, (cy + reach - y0) / step + 2);
    for (int j = j0; j < j1; j++)
      for (int i = i0; i < i1; i++) f(out[j * columns + i], i * step + 0.5f - cx, y0 + j * step + 0.5f - cy);
  }

  void drawMarble(const View &v, int y0, int rows, int columns, int step, uint16_t *out) const {
    const float r = v.r;
    if (v.shade >= 1)  // its shadow
      around(v.x + r * 0.35f, v.y + r * 0.45f, r + 1, y0, rows, columns, step, out,
             [&](uint16_t &pixel, float dx, float dy) {
               const float inside = r + 0.5f - sqrtf(dx * dx + dy * dy);
               if (inside > 0) mix(pixel, 40, 22, 10, 0.5f * fminf(1, inside / 2));
             });
    around(v.x, v.y, r + 1, y0, rows, columns, step, out, [&](uint16_t &pixel, float dx, float dy) {
      const float squared = dx * dx + dy * dy, cover = r + 0.5f - sqrtf(squared);
      if (cover <= 0) return;
      const float nx = dx / r, ny = dy / r, nz = sqrtf(fmaxf(0, 1 - squared / (r * r)));
      const float light = v.shade * (0.5f + 0.5f * fmaxf(0, -0.42f * nx - 0.52f * ny + 0.74f * nz));
      const bool band = fabsf(nx * v.axisX + ny * v.axisY + nz * v.axisZ) < 0.24f;
      const float white = band ? 0.75f : 0;
      const float shine = v.shade * fmaxf(0, (-0.3f * nx - 0.4f * ny + 0.87f * nz - 0.93f) / 0.07f) * 200;
      mix(pixel, fminf(255, (red + (255 - red) * white) * light + shine),
          fminf(255, (green + (255 - green) * white) * light + shine),
          fminf(255, (blue + (255 - blue) * white) * light + shine), fminf(1, cover));
    });
  }

  static void fill(int x, int y, int w, int h, uint32_t rgb, int y0, int rows, int columns, int step, uint16_t *out) {
    const uint16_t color = pack(rgb >> 16, rgb >> 8 & 255, rgb & 255);
    const int i0 = x > 0 ? (x + step - 1) / step : 0, j0 = y > y0 ? (y - y0 + step - 1) / step : 0;
    for (int j = j0; j < rows && y0 + j * step < y + h; j++)
      for (int i = i0; i < columns && i * step < x + w; i++) out[j * columns + i] = color;
  }

  static void drawTime(const View &v, int y0, int rows, int columns, int step, uint16_t *out) {
    // The strokes of each digit, as on a pocket calculator: top, upper left, upper right, middle,
    // lower left, lower right, bottom.
    static const uint8_t STROKES[] = {0x77, 0x24, 0x5D, 0x6D, 0x2E, 0x6B, 0x7B, 0x25, 0x7F, 0x6F};
    constexpr int W = 24, H = 46, T = 6, GAP = 7;
    int width = -GAP;
    for (const char *c = v.time; *c; c++) width += (*c == '.' || *c == ':' || *c == '1' ? T : W) + GAP;
    int x = (SCREEN_W - width) / 2;
    const int y = (SCREEN_H - H) / 2;
    fill(x - 14, y - 14, width + 28, H + 28, 0x2A1A10, y0, rows, columns, step, out);
    const uint32_t color = v.best ? 0xFFC83D : 0xF8F0E4;
    auto bar = [&](int bx, int by, int w, int h) { fill(bx, by, w, h, color, y0, rows, columns, step, out); };
    for (const char *c = v.time; *c; c++) {
      if (*c == '.' || *c == ':') {
        bar(x, *c == '.' ? y + H - T : y + H * 2 / 3, T, T);
        if (*c == ':') bar(x, y + H / 3 - T, T, T);
        x += T + GAP;
        continue;
      }
      if (*c == '1') {
        bar(x, y, T, H);
        x += T + GAP;
        continue;
      }
      const uint8_t s = STROKES[*c - '0'];
      const int mid = y + (H - T) / 2;
      if (s & 1) bar(x, y, W, T);
      if (s & 2) bar(x, y, T, H / 2);
      if (s & 4) bar(x + W - T, y, T, H / 2);
      if (s & 8) bar(x, mid, W, T);
      if (s & 16) bar(x, mid, T, H - (H - T) / 2);
      if (s & 32) bar(x + W - T, mid, T, H - (H - T) / 2);
      if (s & 64) bar(x, y + H - T, W, T);
      x += W + GAP;
    }
  }

  static void drawIris(const View &v, int y0, int rows, int columns, int step, uint16_t *out) {
    for (int j = 0; j < rows; j++) {
      uint16_t *const row = out + j * columns;
      const float dy = y0 + j * step + 0.5f - v.irisY, squared = v.iris * v.iris - dy * dy;
      const float half = squared > 0 ? sqrtf(squared) : -1;
      int from = half < 0 ? columns : (int)fmaxf(0, ceilf((v.irisX - half) / step));
      int to = half < 0 ? columns : (int)fminf(columns, (v.irisX + half) / step);
      if (from > columns) from = columns;
      if (to < from) to = from;
      memset(row, 0, from * 2);
      memset(row + to, 0, (columns - to) * 2);
    }
  }
};

constexpr uint32_t Game::PARTY[];

}  // namespace maze
