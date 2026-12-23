// A room behind the glass. Tilting the display moves the eye, so that one can look around in it.
// Plain C++, so it also runs on a computer.
//
// What goes on in there:
// - The lamp and the pendulum swing, the ball rolls and the water in the bowl stays level as gravity
//   has it. Upside down, things fall to the ceiling.
// - A knock on the display switches the lamp off or on. It also goes out when nobody has touched the
//   display for a while, and on again when somebody does.
// - The cat sleeps until there is a knock or the ball hits it. Then it looks at whoever is watching,
//   or at the mouse.
// - Now and then: the cuckoo, the mouse, a shooting star, a flying saucer that is after a cow or, if
//   there is a Christmas tree, Santa.
// - Only in the dark: the stars on the ceiling, a ghost, the cat's eyes.
// - Only from an angle: the picture of a stick figure on the right wall, who waves, and is angry
//   about knocks; somebody behind the little door at the front of the left wall; a snowman and a
//   cabin outside.
#pragma once
#include "room_canvas.h"

namespace room {

class Room {
 public:
  // How the display is held and moved, in directions of the room (x right, y down, z into it).
  struct Movement {
    V3 pull;  // of gravity and jolts, in g
    V3 turn;  // radians/s
  };

  bool begin(const uint8_t *baked, size_t bytes, Canvas::Fast *fast, Canvas::Lists *lists, Canvas::Slow *slow, uint32_t seed) {
    random = seed ? seed : 1;
    for (auto &s : flakes) s = {between(-100, 100), between(-140, 140), between(285, 480)};
    ready = canvas.begin(baked, bytes, fast, lists, slow);
    return ready;
  }

  void set(uint8_t r, uint8_t g, uint8_t b, bool christmas) {
    paper = {channel(r), channel(g), channel(b)};
    tree = christmas;
  }

  // Call when the room comes on screen.
  void enter() {
    lampOn = true;
    lamp = 0;
    lampSince = -0.5f;  // dark at first
    idleOff = false;
    stillFor = untouched = 0;
    sight = {0, 0, -1};
    roll = 0;
    swing = {0, 1, 0};
    swinging = {0, 0, 0};
    ball = {-22, 150, 92};
    ballSpeed = {0, 0, 0};
    ghost = 0;
    mouseAt = -1;
    nextCuckoo = clock + 14;
    nextMouse = clock + 24;
    nextVisitor = clock + 34;
    nextStar = clock + 7;
    calm = 0;
  }

  void step(float dt, const Movement &m) {
    clock += dt;
    // A number that keeps growing loses its precision. Everything that swings does so at a number of
    // radians/s with at most two decimals, so nothing jumps when this much is taken off.
    constexpr float LAP = 628.31853f;
    if (clock > 2 * LAP)
      for (float *t : {&clock, &nextCuckoo, &nextMouse, &nextVisitor, &nextStar, &doorClosed}) *t -= LAP;
    seconds += dt;
    if (seconds > 60) {
      seconds -= 60;
      minutes = (minutes + 1) % 720;
    }
    follow(dt, m);
    if (knocked(dt, m)) knock();
    switchLamp(dt);
    burn(dt);
    move(dt);
    compose();
  }

  // Rows y0 to y0 + Canvas::STRIP, as big-endian RGB565. Two may do this at the same time, as painter 0 and 1.
  void paint(int y0, uint16_t *out, int painter) const { canvas.paint(y0, out, painter); }

  // For testing.
  const Canvas &drawing() const { return canvas; }
  V3 eyeAt() const { return eye; }
  V3 gravity() const { return down; }
  V3 ballAt() const { return ball; }
  V3 lampWay() const { return swing; }
  bool isLampOn() const { return lampOn; }
  uint32_t knocks() const { return knockCount; }
  float lastJolt() const { return strongest; }
  void look(float x, float y) { forced = true, eye = {x, y, -EYE}; }
  void knock() {
    knockCount++;
    lampOn = !lampOn;
    lampSince = 0;
    idleOff = false;
    untouched = 0;
    awake = 7;
    angry = 3.5f;
    hurry = true;
  }
  enum Event { CUCKOO, MOUSE, VISITOR, STAR, DOOR };
  void happen(Event e) {
    (e == CUCKOO ? nextCuckoo : e == MOUSE ? nextMouse : e == VISITOR ? nextVisitor : nextStar) = clock;
    if (e == DOOR) lookedLeft = 2;
  }

 private:
  Canvas canvas;
  bool ready = false, tree = false;
  V3 paper = {0.1f, 0.2f, 0.2f};
  uint32_t random = 1;
  float clock = 0;
  float seconds = 0;
  int minutes = 608;  // what the cuckoo clock says

  // The viewer
  V3 sight = {0, 0, -1};  // the way to the eye
  V3 eye = {0, 0, -EYE};
  V3 slowTurn = {0, 0, 0}, bias = {0, 0, 0}, slowPull = {0, 1, 0}, quickPull = {0, 1, 0}, before = {0, 1, 0};
  float roll = 0, stillFor = 0, sway = 0, untouched = 0;
  bool forced = false;
  V3 down = {0, 1, 0}, jolt = {0, 0, 0};
  float calm = 0, strongest = 0;
  uint32_t knockCount = 0;

  // The light
  bool lampOn = true, idleOff = false;
  float lamp = 0, lampSince = 0, glow = 1, glowTo = 1;
  static constexpr int HEAT_W = 16, HEAT_H = 20;
  uint8_t heat[HEAT_W * (HEAT_H + 1)] = {};
  int burnt = 0;

  // Things that move
  V3 swing = {0, 1, 0}, swinging = {0, 0, 0};
  V3 water = {0, 1, 0}, watering = {0, 0, 0};
  V3 ball = {-22, 150, 92}, ballSpeed = {0, 0, 0}, ballAxis = {0.5f, 0.3f, 0.8f};
  float pendulum = 0;
  float awake = 0, risen = 0, blink = 0;
  V3 catLook = {0, 0, -1};
  float angry = 0, waving = 0, upsideDown = 0;
  float mouseAt = -1;
  bool hurry = false;
  float ghost = 0, door = 0, lookedLeft = 0, doorClosed = 0;
  float nextCuckoo = 14, nextMouse = 24, nextVisitor = 34, nextStar = 7;
  V3 flakes[44], star = {0, 0, 0};

  uint32_t next() {
    random ^= random << 13;
    random ^= random >> 17;
    return random ^= random << 5;
  }
  float between(float a, float b) { return a + (b - a) * ((next() >> 8) / 16777216.0f); }
  static float ease(float t) {
    t = limit(t, 0, 1);
    return t * t * (3 - 2 * t);
  }
  static float toward(float v, float to, float by) { return v < to ? least(v + by, to) : most(v - by, to); }

  // ---- Where the eye is, and which way is down

  void follow(float dt, const Movement &m) {
    // The gyroscope is off by a few degrees/s, which shows while the display lies still.
    slowTurn = slowTurn + (m.turn - slowTurn) * least(1, dt * 4);
    const V3 shake = m.turn - slowTurn, drift = m.pull - slowPull;
    if (dot(shake, shake) < 0.0009f && dot(slowTurn, slowTurn) < 0.03f && dot(drift, drift) < 0.0025f) {
      stillFor += dt;
      if (stillFor > 0.5f) bias = bias + (m.turn - bias) * least(1, dt * 1.5f);
    } else {
      stillFor = 0;
    }
    const V3 w = m.turn - bias;

    // What stays where it is in the world turns the other way as seen from the display. However it
    // is held soon counts as straight ahead.
    sight = sight - cross(w, sight) * dt;
    const float back = dt / (stillFor > 1.5f ? 2.5f : 9);
    sight = normal(sight + (V3{0, 0, -1} - sight) * back);
    const float aside = root(sight.x * sight.x + sight.y * sight.y);
    if (aside > 0.55f || sight.z > 0) {
      const float k = 0.55f / most(aside, 0.01f);
      sight = {sight.x * k, sight.y * k, -0.835f};
    }
    // Left alone, the view wanders a little by itself.
    sway = toward(sway, stillFor > 4 ? 1 : 0, dt * (stillFor > 4 ? 0.3f : 1.5f));
    if (!forced) {
      const float x = -EYE * sight.x / sight.z + ease(sway) * 62 * sine(clock * 0.37f);
      const float y = -EYE * sight.y / sight.z + ease(sway) * 30 * sine(clock * 0.23f + 1);
      eye = {150 * x * overRoot(150 * 150 + x * x), 165 * y * overRoot(165 * 165 + y * y), -EYE};
    }

    quickPull = quickPull + (m.pull - quickPull) * least(1, dt * 18);
    slowPull = slowPull + (m.pull - slowPull) * least(1, dt * 6);
    jolt = m.pull - slowPull;
    // Which side is down comes from gravity, unless the display lies flat. How far it leans back does
    // not matter, only changes of that.
    roll = (roll + w.z * dt) * (1 - least(1, dt / 3));
    const float across = root(quickPull.x * quickPull.x + quickPull.y * quickPull.y), sure = ease((across - 0.3f) / 0.3f);
    V3 to = {-sine(roll) * (1 - sure), cosine(roll) * (1 - sure), 0};
    if (across > 0.01f) to = to + V3{quickPull.x, quickPull.y, 0} * (sure / across);
    to.z = sight.y;
    down = normal(to + down * 0.02f);
  }

  // A knock is a jolt out of the blue, without a turn.
  bool knocked(float dt, const Movement &m) {
    const V3 d = m.pull - before;
    before = m.pull;
    const float size = root(dot(d, d)), turning = dot(m.turn - bias, m.turn - bias);
    strongest = most(size, strongest * (1 - dt));
    const bool hit = size > KNOCK && calm > 0.25f && turning < 1.5f;
    if (size > KNOCK * 0.45f || turning > 2) calm = 0;
    else calm += dt;
    return hit;
  }
  static constexpr float KNOCK = 0.22f;  // g within a frame

  void switchLamp(float dt) {
    lampSince += dt;
    if (stillFor > 0) untouched += dt;
    else untouched = 0;
    if (!stillFor && idleOff) {
      idleOff = false;
      lampOn = true;
      lampSince = 0;
    }
    if (untouched > 45) {  // by turns
      untouched = 0;
      lampOn = !lampOn;
      idleOff = !lampOn;
      lampSince = 0;
    }
    const bool stutter = lampOn && (lampSince < 0 || (lampSince > 0.07f && lampSince < 0.2f) || (lampSince > 0.26f && lampSince < 0.33f));
    lamp += ((lampOn && !stutter ? 1 : 0) - lamp) * least(1, dt * 28);
  }

  void burn(float dt) {
    glowTo += between(-1, 1) * dt * 9;
    glowTo += (0.85f - glowTo) * dt * 2.5f;
    glow += (limit(glowTo, 0.55f, 1.15f) - glow) * least(1, dt * 14);
    burnt ^= 1;
    if (burnt) return;
    for (int x = 0; x < HEAT_W; x++) {
      const int edge = x < HEAT_W / 2 ? x : HEAT_W - 1 - x;
      heat[HEAT_H * HEAT_W + x] = (uint8_t)limit(((next() >> 11 & 3) ? 23 + edge * 2 : 6) * most(glow, 0.8f) + (int)(next() >> 9 & 3), 0, 31);
    }
    for (int y = 0; y < HEAT_H; y++) {
      const uint8_t *under = heat + (y + 1) * HEAT_W, *lower = y + 2 <= HEAT_H ? under + HEAT_W : under;
      const int lean = (int)(next() >> 9) % 7 == 0;
      for (int x = 0; x < HEAT_W; x++) {
        const int left = x ? x - 1 : 0, right = x < HEAT_W - 1 ? x + 1 : x;
        const int sum = under[left] + under[x] * (2 - lean) + under[right] * (1 + lean) + lower[x] * 2;
        const int v = sum / 6 - ((next() >> 10 & 7) < 3);
        heat[y * HEAT_W + x] = v < 0 ? 0 : v;
      }
    }
  }

  // ---- What moves

  // Something that hangs or lies level: `at` is drawn towards gravity and overshoots.
  static void dangle(V3 &at, V3 &speed, V3 to, float pull, float drag, float dt) {
    V3 force = to * pull - at * (dot(to, at) * pull);
    speed = (speed + force * dt) * (1 - drag * dt);
    speed = speed - at * dot(speed, at);
    at = normal(at + speed * dt);
  }

  void move(float dt) {
    const V3 pull = down + jolt * 1.4f;
    dangle(swing, swinging, pull + V3{0.0004f, 0, 0.0003f}, 34, 0.45f, dt);
    if (swing.y < 0.1f) {  // against the ceiling
      swing = normal({swing.x + (fabsf(swing.x) < 0.02f ? 0.02f : 0), 0.1f, swing.z});
      swinging = {swinging.x * 0.6f, fabsf(swinging.y) * 0.3f, swinging.z * 0.6f};
    }
    dangle(water, watering, pull, 110, 2.2f, dt);
    pendulum += dt * 5.2f;
    if (pendulum > 6.2831853f) pendulum -= 6.2831853f;
    rollBall(dt, pull);

    // The cat
    awake = most(0, awake - dt);
    if (mouseAt >= 0 && awake > 0) awake = most(awake, 1);
    risen = toward(risen, awake > 0 ? 1 : 0, dt * (awake > 0 ? 3.5f : 0.8f));
    blink = blink > 0 ? blink - dt : (next() & 255) == 0 ? 0.16f : 0;

    angry = most(0, angry - dt);
    waving = eye.x < -55 ? waving + dt : 0;
    upsideDown = toward(upsideDown, down.y < -0.25f ? 1 : down.y > 0.25f ? 0 : upsideDown, dt * 3);

    // The mouse
    if (clock > nextMouse && mouseAt < 0) mouseAt = 0;
    if (mouseAt >= 0) {
      const bool sniffing = !hurry && ((mouseAt > 0.3f && mouseAt < 0.31f) || (mouseAt > 0.62f && mouseAt < 0.63f));
      mouseAt += dt * (sniffing ? 0.006f : hurry ? 0.55f : 0.2f);
      if (mouseAt >= 1) {
        mouseAt = -1;
        nextMouse = clock + between(25, 60);
      }
    }
    if (mouseAt < 0) hurry = false;

    // Somebody lives behind the little door.
    lookedLeft = eye.x > 70 ? lookedLeft + dt : most(0, lookedLeft - dt * 2);
    const bool open = lookedLeft > 1 && clock > doorClosed;
    if (open && lookedLeft > 9) {
      lookedLeft = 0;
      doorClosed = clock + 12;
    }
    door = toward(door, open ? 1 : 0, dt * 1.6f);

    ghost = toward(ghost, !lampOn && lampSince > 5 ? 1 : 0, dt * (lampOn ? 3 : 0.4f));
    if (clock > nextCuckoo + 5.2f) nextCuckoo = clock + between(45, 75);
    if (clock > nextVisitor + 13) nextVisitor = clock + between(40, 80);
    if (clock > nextStar + 0.7f) {
      nextStar = clock + between(9, 26);
      const float way = between(-1, 1) < 0 ? -1 : 1;  // somewhere in view
      star = {(between(WINDOW_X0, WINDOW_X1) - eye.x) * FAR_SCALE - way * 14, (between(-84, -44) - eye.y) * FAR_SCALE, way};
    }

    // The snow outside follows the view, or there would have to be a lot more of it.
    for (int i = 0; i < 44; i++) {
      V3 &s = flakes[i];
      s.y += dt * (26 + i % 5 * 6);
      s.x += dt * 9 * sine(clock * 0.8f + i);
      const float k = (EYE + s.z) * (1 / (EYE + DEPTH));
      const float cx = eye.x + ((WINDOW_X0 + WINDOW_X1) / 2 - eye.x) * k, cy = eye.y + ((WINDOW_Y0 + WINDOW_Y1) / 2 - eye.y) * k;
      if (s.x < cx - 75) s.x += 150;
      if (s.x > cx + 75) s.x -= 150;
      if (s.y > cy + 100) s.y -= 200;
      if (s.y < cy - 100) s.y += 200;
    }
  }

  static constexpr float BALL = 9;

  void rollBall(float dt, V3 pull) {
    struct Block {
      V3 a, b;
    };
    static const Block BLOCKS[] = {
        {{-76, 92, 232}, {10, 160, 260}}, {{29, 87, 195}, {79, 160, 243}},  // bookcase, stove
        {{44, 111, 74}, {82, 116, 112}},  {{47, 116, 77}, {50, 160, 80}},   {{76, 116, 77}, {79, 160, 80}},  // table
        {{47, 116, 106}, {50, 160, 109}}, {{76, 116, 106}, {79, 160, 109}}, {{-86, -30, 66}, {-64, 5, 146}},  // shelf
        {{-60, 138, 158}, {-40, 160, 178}},                                                                   // pot
        {{-86, -160, 50}, {86, -147, 63}},  {{-86, -160, 134}, {86, -147, 147}},
    };
    constexpr int STEPS = 3;
    const V3 was = ball;
    dt /= STEPS;
    for (int k = 0; k < STEPS; k++) {
      ballSpeed = ballSpeed + pull * (520 * dt);
      const float speed = root(dot(ballSpeed, ballSpeed));
      if (speed > 700) ballSpeed = ballSpeed * (700 / speed);
      ball = ball + ballSpeed * dt;
      auto wall = [&](float &at, float &v, float low, float high, float &o1, float &o2) {
        if (at >= low && at <= high) return;
        at = at < low ? low : high;
        const bool in = at == low ? v < 0 : v > 0;
        if (in) v = fabsf(v) < 25 ? 0 : -v * 0.62f;
        o1 *= 1 - 0.9f * dt, o2 *= 1 - 0.9f * dt;  // rolling is not free
        o1 = toward(o1, 0, 9 * dt), o2 = toward(o2, 0, 9 * dt);
      };
      wall(ball.x, ballSpeed.x, -HALF_W + BALL, HALF_W - BALL, ballSpeed.y, ballSpeed.z);
      wall(ball.y, ballSpeed.y, -HALF_H + BALL, HALF_H - BALL, ballSpeed.x, ballSpeed.z);
      wall(ball.z, ballSpeed.z, BALL + 1, DEPTH - BALL, ballSpeed.x, ballSpeed.y);
      for (const Block &b : BLOCKS) {
        const V3 near = {limit(ball.x, b.a.x, b.b.x), limit(ball.y, b.a.y, b.b.y), limit(ball.z, b.a.z, b.b.z)};
        bounce(near, BALL, 0.55f);
      }
      if (bounce(V3{CAT.x, CAT.y - 11, CAT.z}, BALL + 18, 0.5f)) awake = 6;
      bounce({63, 98, 93}, BALL + 15, 0.5f);  // the bowl
    }
    // Turn it the way it rolled, as if over the nearest surface.
    const V3 gone = ball - was;
    V3 up = {0, -1, 0};
    if (ball.x < -HALF_W + BALL + 1) up = {1, 0, 0};
    else if (ball.x > HALF_W - BALL - 1) up = {-1, 0, 0};
    if (ball.y > HALF_H - BALL - 1) up = {0, -1, 0};
    if (ball.y < -HALF_H + BALL + 1) up = {0, 1, 0};
    ballAxis = normal(ballAxis + cross(cross(up, gone) * (1 / BALL), ballAxis));
  }

  bool bounce(V3 from, float reach, float keep) {
    const V3 d = ball - from;
    const float far = dot(d, d);
    if (far >= reach * reach || far < 1e-4f) return false;
    const float length = root(far);
    const V3 n = d * over(length);
    ball = ball + n * (reach - length);
    const float into = dot(ballSpeed, n);
    if (into < 0) ballSpeed = ballSpeed - n * (into * (into < -25 ? 1 + keep : 1));
    return into < -40;
  }

  // ---- The picture

  static constexpr V3 CAT = {12, 160, 142};

  void compose() {
    const V3 bulb = LAMP_HOOK + swing * LAMP_CORD;
    canvas.bulb = bulb;
    const float dark = 1 - lamp;
    canvas.sun[LAMP] = V3{1.12f, 0.86f, 0.58f} * lamp;
    canvas.sun[FIRE] = V3{1.5f, 0.56f, 0.17f} * (glow * (0.42f + 0.7f * dark));
    canvas.sun[MOON] = V3{0.42f, 0.62f, 1.1f} * (0.3f + 0.95f * dark);
    canvas.setFire(heat, HEAT_W, HEAT_H);
    canvas.start(eye, paper);
    outside();
    hangLamp(bulb);
    stove();
    cuckooClock();
    drawCat();
    drawBall();
    fishbowl();
    if (tree) christmasTree();
    else plant();
    stickFigure();
    littleDoor();
    if (mouseAt >= 0) drawMouse();
    if (ghost > 0) drawGhost();
  }

  void outside() {
    for (const V3 &s : flakes) canvas.flake(s, s.z < 350 ? 2 : 1, {0.75f, 0.8f, 0.95f});
    if (clock > nextStar && clock < nextStar + 0.7f) {
      const float t = (clock - nextStar) / 0.7f;
      for (int i = 0; i < 7; i++) {
        const float p = t * 46 - i * 1.6f;
        if (p > 0) canvas.dot(star.x + p * star.z, star.y + p * 0.42f, 1, 1, V3{1, 1, 0.9f} * ((7 - i) / 7.0f * (1 - t * 0.7f)));
      }
    }
    const float t = clock - nextVisitor;
    if (t < 0 || t > 13) return;
    if (tree) {  // from right to left, past the moon
      const float x = 26 - t * 7.5f;
      auto y = [&](float at) { return -33 + 4 * sine(at * 0.09f) + 0.03f * at; };
      for (int i = 0; i < 4; i++) {
        const float dx = x + i * 5, dy = y(dx) + 0.8f * sine(clock * 9 + i * 2);
        const V3 fur = {0.3f, 0.14f, 0.06f};
        canvas.dot(dx, dy, 3, 1, fur);
        canvas.dot(dx - 1, dy - 1, 1, 1, i ? fur : V3{1, 0.08f, 0.05f});  // that nose
        canvas.dot(dx + (((int)(clock * 8) + i) & 1), dy + 1, 1, 1, fur);
        canvas.dot(dx + 2, dy + 1, 1, 1, fur);
      }
      const float sx = x + 21, sy = y(sx);
      canvas.dot(sx, sy, 6, 2, {0.7f, 0.05f, 0.05f});
      canvas.dot(sx - 1, sy + 2, 8, 1, {0.8f, 0.6f, 0.2f});
      canvas.dot(sx + 1, sy - 2, 2, 2, {0.8f, 0.06f, 0.05f});
      canvas.dot(sx + 1, sy - 3, 2, 1, {1, 0.95f, 0.9f});
      canvas.dot(sx + 4, sy - 2, 3, 2, {0.35f, 0.2f, 0.1f});
      for (int i = 0; i < 8; i++)
        if (next() & 1) canvas.dot(sx + 8 + i * 2.4f, y(sx + 8 + i * 2.4f) + between(-1, 3), 1, 1, V3{1, 0.8f, 0.35f} * ((8 - i) / 8.0f));
      return;
    }
    // The saucer comes, takes the cow, and is off.
    const float x = t < 2.5f ? -80 + 73 * ease(t / 2.5f) : t < 10 ? -7 + 1.2f * sine(t * 2) : -7 + 260 * (t - 10) * (t - 10);
    const float y = -16 + 1.2f * sine(t * 3) - (t > 10 ? 60 * (t - 10) * (t - 10) : 0), cow = 10 - 25 * ease((t - 4) / 4.5f);
    if (t > 3 && t < 9.4f)
      for (int i = 0; i < 26; i++)
        canvas.dot(x - 0.5f - i * 0.13f, y + 3 + i, (int)(1.5f + i * 0.27f), 1, {0.45f, 1, 0.5f}, (i + (int)(clock * 14)) % 4 ? 0.4f : 0.62f);
    if (t < 8.5f && t > 1) {
      const float at = -9 + (t > 4 ? 0.7f * sine(t * 7) : 0);
      canvas.dot(at, cow, 4, 2, {0.85f, 0.85f, 0.85f});
      canvas.dot(at + 1, cow, 1, 1, {0.02f, 0.02f, 0.02f});
      canvas.dot(at - 1, cow - 1, 2, 1, {0.02f, 0.02f, 0.02f});
      canvas.dot(at, cow + 2, 1, 1, {0.5f, 0.5f, 0.5f});
      canvas.dot(at + 3, cow + 2, 1, 1, {0.5f, 0.5f, 0.5f});
    }
    canvas.dot(x - 2, y - 2, 4, 2, {0.3f, 0.75f, 0.8f});
    canvas.dot(x - 6, y, 12, 2, {0.45f, 0.47f, 0.55f});
    canvas.dot(x - 4, y + 2, 8, 1, {0.25f, 0.26f, 0.32f});
    for (int i = 0; i < 4; i++)
      if ((i + (int)(clock * 6)) % 2) canvas.dot(x - 5 + i * 3, y + 1, 1, 1, i & 1 ? V3{1, 0.2f, 0.1f} : V3{1, 0.9f, 0.2f});
  }

  void hangLamp(V3 bulb) {
    const V3 u = normal(cross(swing, V3{0, 0, 1})), v = cross(swing, u);
    canvas.stroke(LAMP_HOOK, bulb - swing * 12, 0.7f, {0.02f, 0.02f, 0.02f});
    const V3 top = LAMP_HOOK + swing * (LAMP_CORD - 13), bottom = LAMP_HOOK + swing * (LAMP_CORD + 9);
    constexpr int SIDES = 14;
    const V3 cloth = {0.75f, 0.42f, 0.2f};
    for (int i = 0; i < SIDES; i++) {
      const float a = i * 6.2831853f / SIDES, b = a + 6.2831853f / SIDES, c = (a + b) / 2;
      auto on = [&](float t) { return u * cosine(t) + v * sine(t); };
      const V3 p0 = top + on(a) * 9, p1 = top + on(b) * 9, q0 = bottom + on(a) * 25, q1 = bottom + on(b) * 25;
      const V3 n = normal(on(c) * 22 - swing * 16);
      const bool outer = dot(n, eye - q0) > 0;
      V3 upper, lower;
      if (outer) {
        const V3 lit = times(cloth, canvas.sun[MOON] * (0.3f + 0.25f * n.x) + canvas.sun[FIRE] * (0.12f + 0.1f * n.z));
        upper = lit + V3{0.85f, 0.42f, 0.14f} * lamp, lower = lit + V3{1.25f, 0.72f, 0.3f} * lamp;
      } else {
        upper = V3{0.05f, 0.05f, 0.07f} + V3{1.9f, 1.5f, 0.9f} * lamp, lower = V3{0.05f, 0.05f, 0.07f} + V3{1.5f, 1.05f, 0.55f} * lamp;
      }
      canvas.triangle(p0, p1, q0, upper, upper, lower);
      canvas.triangle(p1, q1, q0, upper, lower, lower);
      canvas.stroke(q0, q1, 0.9f, V3{0.1f, 0.04f, 0.02f} + V3{0.6f, 0.3f, 0.1f} * lamp);
    }
    canvas.spot(bulb, 5.5f, 5.5f, V3{0.12f, 0.12f, 0.12f} + V3{2.4f, 2.2f, 1.7f} * lamp);
    canvas.haze(Canvas::GLOW, bulb + V3{0, 0, -26}, 62, 62, {1.6f, 1.15f, 0.6f}, 0.42f * lamp);
  }

  void stove() {
    // Two logs in front of the flames, and light around the window.
    canvas.stroke({45, 132, 195.5f}, {60, 130, 195.5f}, 2.2f, {0.05f, 0.015f, 0.01f});
    canvas.stroke({50, 129, 195.6f}, {64, 133, 195.6f}, 1.8f, {0.09f, 0.025f, 0.01f});
    canvas.haze(Canvas::GLOW, {54, 119, 185}, 42, 40, {1.3f, 0.42f, 0.08f}, glow * (0.2f + 0.2f * (1 - lamp)));
    // The kettle
    const V3 red = {0.42f, 0.05f, 0.05f}, k = {62, 79, 212};
    canvas.egg(k, 9, 7.5f, red);
    canvas.stroke(k + V3{-7, 0, -3}, k + V3{-14, -7, -3}, 1.8f, 1.2f, red, red);
    canvas.ball(k + V3{0, -8, 0}, 1.6f, {0.5f, 0.35f, 0.1f});
    canvas.stroke(k + V3{-6, -5, 0}, k + V3{-4, -13, 0}, 0.7f, {0.03f, 0.03f, 0.03f});
    canvas.stroke(k + V3{-4, -13, 0}, k + V3{5, -13, 0}, 0.9f, {0.03f, 0.03f, 0.03f});
    canvas.stroke(k + V3{5, -13, 0}, k + V3{7, -5, 0}, 0.7f, {0.03f, 0.03f, 0.03f});
    for (int i = 0; i < 4; i++) {
      const float t = fmodf(clock * 0.42f + i * 0.25f, 1);
      const V3 at = k + V3{-15 + 3 * sine(t * 5 + i * 2), -8, -3} - down * (t * 44);
      canvas.haze(Canvas::PUFF, at, 3 + t * 8, 3 + t * 8, V3{0.6f, 0.6f, 0.62f} * (0.35f + 0.65f * lamp), 0.55f * (1 - t) * least(1, t * 6));
    }
  }

  void cuckooClock() {
    const V3 on = canvas.lightOn({54, -55, 246}, {0, 0, -1}) + canvas.sun[MOON] * 0.1f;
    const V3 dial = {54, -51, 245.4f}, black = {0.015f, 0.01f, 0.01f};
    canvas.spot(dial, 11, 11, times({0.35f, 0.2f, 0.08f}, on));
    canvas.spot(dial + V3{0, 0, -0.3f}, 9.5f, 9.5f, times({0.85f, 0.78f, 0.6f}, on));
    const float hour = minutes * (6.2831853f / 720), minute = (minutes + seconds / 60) * (6.2831853f / 60);
    canvas.stroke(dial + V3{0, 0, -0.6f}, dial + V3{5 * sine(hour), -5 * cosine(hour), -0.6f}, 1.1f, black);
    canvas.stroke(dial + V3{0, 0, -0.6f}, dial + V3{8 * sine(minute), -8 * cosine(minute), -0.6f}, 0.8f, black);

    // The bird comes out three times.
    const float t = clock - nextCuckoo;
    float open = 0, out = 0;
    if (t > 0 && t < 5) {
      open = ease(t / 0.4f) * ease((5 - t) / 0.4f);
      const float call = fmodf(t - 0.5f, 1.35f) / 1.35f;
      if (t > 0.5f && t < 4.55f) out = ease(call * 4) * ease((1 - call) * 4);
    }
    const V3 hinge = {48, -76, 245.3f};
    const float c = cosine(open * 1.9f), s = sine(open * 1.9f);
    canvas.quad({48, -76, 245.7f}, {60, -76, 245.7f}, {60, -63, 245.7f}, {48, -63, 245.7f}, {0.015f, 0.01f, 0.01f});
    const V3 edge = hinge + V3{12 * c, 0, -12 * s};
    canvas.quad(hinge, edge, edge + V3{0, 13, 0}, hinge + V3{0, 13, 0}, times({0.55f, 0.12f, 0.08f}, on * (1 - 0.35f * s)));
    if (out > 0.02f) {
      const V3 b = {54, -68, 246 - 24 * out};
      const V3 blue = {0.12f, 0.4f, 0.75f};
      canvas.stroke({54, -66, 246}, b, 0.7f, {0.3f, 0.2f, 0.05f});
      canvas.egg(b, 4.2f, 5, blue);
      canvas.ball(b + V3{0, -5, -2}, 3.6f, blue);
      const float gape = call(t) * 1.6f;
      canvas.stroke(b + V3{0, -5 - gape * 0.5f, -5}, b + V3{-4.5f, -5 - gape, -8}, 1.1f, 0.3f, {1, 0.55f, 0.05f}, {1, 0.55f, 0.05f});
      canvas.stroke(b + V3{0, -5 + gape * 0.5f, -5}, b + V3{-4.5f, -5 + gape, -8}, 1.1f, 0.3f, {0.8f, 0.4f, 0.05f}, {0.8f, 0.4f, 0.05f});
      canvas.spot(b + V3{-1.5f, -6.5f, -5.4f}, 0.9f, 0.9f, {0.01f, 0.01f, 0.01f});
    }

    // Gravity decides which way the pendulum hangs.
    const float a = atan2f(down.x, fabsf(down.y) + fabsf(down.x) < 0.05f ? 1 : down.y) + 0.33f * sine(pendulum);
    const V3 from = {54, -36, 250}, tip = from + V3{33 * sine(a), 33 * cosine(a), 0};
    if (tip.y > -34) {
      canvas.stroke(from, tip, 0.8f, times({0.6f, 0.42f, 0.15f}, on));
      canvas.egg(tip, 5.5f, 5.5f, {0.75f, 0.5f, 0.16f});
    }
  }
  static float call(float t) {
    const float c = fmodf(t - 0.5f, 1.35f) / 1.35f;
    return c > 0.25f && c < 0.45f ? 1 : c > 0.5f && c < 0.72f ? 0.7f : 0;
  }

  V3 mousePlace(float t, V3 &way) const {
    static const V3 PATH[] = {{84, 160, 30}, {62, 160, 44}, {40, 160, 88}, {48, 160, 140}, {26, 160, 182}, {19, 160, 258}};
    const float at = limit(t, 0, 0.9999f) * 5;
    const int i = (int)at;
    const V3 d = PATH[i + 1] - PATH[i];
    way = normal(d);
    return PATH[i] + d * (at - i);
  }

  void drawMouse() {
    V3 way;
    const V3 p = mousePlace(mouseAt, way), side = {way.z, 0, -way.x}, fur = {0.24f, 0.21f, 0.2f}, pink = {0.75f, 0.35f, 0.32f};
    const float hop = fabsf(sine(mouseAt * 160)) * 1.2f;
    const V3 b = p + V3{0, -4 - hop, 0};
    canvas.shadow(p, 7, 5, 0.4f);
    canvas.egg(b, 4.5f + 2.5f * fabsf(way.x), 4, fur);
    const V3 h = b + way * 6 + V3{0, -1, 0};
    canvas.ball(h, 3, fur);
    canvas.ball(h + way * 2.6f, 1.2f, pink);
    for (int k = -1; k <= 1; k += 2) {
      canvas.ball(h + side * (2.4f * k) + V3{0, -2.8f, 0} - way, 1.9f, pink);
      canvas.spot(h + side * (1.6f * k) + way * 1.9f + V3{0, -0.8f, -1.2f}, 0.7f, 0.7f, {0.01f, 0.01f, 0.01f});
    }
    const V3 t0 = b - way * 5, t1 = t0 - way * 6 + side * (3 * sine(clock * 14)) + V3{0, 2, 0};
    canvas.stroke(t0, t1, 0.7f, 0.4f, times(pink, V3{0.5f, 0.5f, 0.5f}), times(pink, V3{0.5f, 0.5f, 0.5f}));
  }

  void drawCat() {
    const V3 fur = {0.8f, 0.34f, 0.08f}, stripe = {0.46f, 0.15f, 0.03f}, cream = {0.95f, 0.82f, 0.62f};
    const float breath = sine(clock * (awake > 0 ? 2.4f : 1.5f)), up = ease(risen);
    const V3 c = CAT;
    canvas.shadow(c + V3{-1, 0, -3}, 34, 24, 0.55f);
    canvas.egg(c + V3{0, -13.5f - breath * 0.4f, 2}, 25, 14 + breath * 0.7f, fur);
    canvas.egg(c + V3{14, -11, -6}, 12.5f, 11, fur);
    for (int i = 0; i < 4; i++) {  // stripes over its back
      const float x = -9 + i * 7.5f;
      canvas.egg(c + V3{x, -21.5f + 0.03f * x * x - breath, -6}, 1.7f, 5.5f, stripe, 0.03f * x);
    }
    canvas.egg(c + V3{-7, -3.4f, -17}, 6, 3.2f, cream);  // a paw
    // The tail lies around it, and its tip never quite sleeps.
    V3 t = c + V3{25, -4.5f, -4};
    for (int i = 0; i < 9; i++) {
      const float a = i * 0.36f, flick = i > 4 ? (i - 4) * (awake > 0 ? 1.1f : 0.35f) * sine(clock * (awake > 0 ? 3.4f : 1.1f) + i * 0.4f) : 0;
      t = c + V3{25 * cosine(a), -4 - most(0, flick), -4 - 15 * sine(a)};
      canvas.ball(t, 3.7f - i * 0.17f, i > 6 ? cream : i & 1 ? stripe : fur);
    }

    // The head: it lies down to sleep, and turns to what is interesting.
    const V3 h = blend(c + V3{-19, -12, -11}, c + V3{-17, -31 - breath * 0.4f, -9}, up);
    V3 to = {eye.x - h.x, eye.y - h.y, -EYE - h.z};
    V3 way;
    if (mouseAt >= 0) to = mousePlace(mouseAt, way) - h;
    to = normal(to);
    if (to.z > -0.35f) to = normal({to.x, to.y, -0.35f});  // necks have limits
    const V3 rest = normal({-0.25f, 0.35f, -1});
    catLook = normal(catLook + (blend(rest, to, up) - catLook) * 0.12f);
    const V3 f = catLook, r = normal(cross(V3{0, 1, 0}, f)) * -1.0f, u = cross(f, r) * (cross(f, r).y > 0 ? -1.0f : 1.0f);
    auto at = [&](float right, float above, float front) { return h + (r * right + u * above + f * front) * 1.25f; };
    canvas.egg(h, 13.5f, 12, fur);
    if (up > 0.05f) canvas.egg(blend(c + V3{-14, -14, -2}, h, 0.4f), 9, 11, fur);  // the neck
    const V3 inner = {0.75f, 0.32f, 0.26f}, on = canvas.lightOn(h, normal({0, -0.4f, -1}));
    for (int k = -1; k <= 1; k += 2) {
      const float twitch = k > 0 && sine(clock * 0.9f) > 0.96f ? 1.5f * sine(clock * 40) : 0;
      const V3 tip = at(k * 9.2f + twitch, 15.5f, 0), a = at(k * 2.6f, 8.6f, 1), b = at(k * 10.2f, 4.5f, 1);
      canvas.triangle(a, b, tip, times(fur, on));
      canvas.triangle(blend(a, tip, 0.12f) + f, blend(b, tip, 0.2f) + f, blend(tip, a, 0.2f) + f, times(inner, on * 0.8f));
    }
    for (int k = -1; k <= 1; k++) canvas.stroke(at(k * 2.6f, k ? 9.0f : 9.6f, 4), at(k * 2.2f, 5.6f, 9), 0.8f, times(stripe, on));
    canvas.egg(at(-2.3f, -3.6f, 9), 3.9f, 3.1f, cream);
    canvas.egg(at(2.3f, -3.6f, 9), 3.9f, 3.1f, cream);
    canvas.spot(at(0, -1.7f, 12.6f), 1.8f, 1.3f, times({0.85f, 0.3f, 0.28f}, on));
    const float dark = 1 - lamp;
    const bool open = up > 0.5f && blink <= 0;
    for (int k = -1; k <= 1; k += 2) {
      if (open) {
        const V3 iris = V3{0.45f, 0.7f, 0.12f} * (0.6f + 0.7f * lamp) + V3{0.5f, 1.1f, 0.25f} * dark;
        canvas.spot(at(k * 4.5f, 2.2f, 10.4f), 3.6f, 3.6f, iris);
        canvas.spot(at(k * 4.5f, 2.2f, 11.2f), 1.2f + 1.3f * dark, 2.9f, {0.005f, 0.005f, 0.005f});
        canvas.spot(at(k * 4.5f - 0.9f, 3.2f, 11.9f), 0.8f, 0.8f, {1, 1, 1});
      } else {
        const V3 line = V3{0.02f, 0.008f, 0.004f};
        canvas.stroke(at(k * 6.6f, 2.8f, 9.4f), at(k * 4.5f, 1.2f, 10.6f), 0.9f, line);
        canvas.stroke(at(k * 4.5f, 1.2f, 10.6f), at(k * 2.4f, 2.6f, 10.8f), 0.9f, line);
      }
    }
    if (up < 0.02f)  // Zzz
      for (int i = 0; i < 2; i++) {
        const float s = fmodf(clock * 0.28f + i * 0.5f, 1), size = 2.5f + 3 * s;
        const V3 z = h + V3{-6 - 9 * s + 2 * sine(s * 9), -14 - 34 * s, -10};
        const V3 ink = V3{0.9f, 0.92f, 1} * (least(1, s * 5) * (1 - s) * 1.3f);
        if (s > 0.85f) continue;
        canvas.stroke(z + V3{-size, -size, 0}, z + V3{size, -size, 0}, 0.7f, ink);
        canvas.stroke(z + V3{size, -size, 0}, z + V3{-size, size, 0}, 0.7f, ink);
        canvas.stroke(z + V3{-size, size, 0}, z + V3{size, size, 0}, 0.7f, ink);
      }
  }

  void drawBall() {
    const float high = HALF_H - BALL - ball.y;
    canvas.shadow(ball, BALL * (1 + high * 0.01f), BALL * (1 + high * 0.01f), 0.55f - high * 0.006f);
    canvas.striped(ball, BALL, {0.75f, 0.05f, 0.06f}, {1, 0.95f, 0.85f}, ballAxis);
  }

  void fishbowl() {
    const V3 c = {63, 97.5f, 93};
    const V3 on = canvas.lightOn(c, {0, -0.8f, -0.6f}) + canvas.sun[MOON] * 0.2f;
    canvas.spot(c + V3{0, 14, 0}, 9, 2.2f, times({0.05f, 0.05f, 0.06f}, on));
    // The fish swims in circles around the direction of gravity.
    const V3 u = normal(cross(water, V3{0, 0, 1})), v = cross(water, u);
    const float a = clock * 0.9f + 0.5f * sine(clock * 0.6f), turn = 0.9f + 0.3f * cosine(clock * 0.6f);
    const V3 p = c + u * (8 * cosine(a)) + v * (7 * sine(a)) + water * (4 + 2.5f * sine(clock * 0.7f));
    const V3 way = normal(v * (cosine(a) * turn) - u * (sine(a) * turn)), orange = {1.1f, 0.36f, 0.04f};
    const float flat = 0.45f + 0.55f * fabsf(way.x);
    const V3 tail = p - way * 3.6f, end = p - way * (7.5f) + V3{0, 0, 2 * sine(clock * 11)};
    canvas.egg(p, 4 * flat + 0.5f, 2.6f, orange, 0);
    canvas.triangle(tail, end - water * 2.8f, end + water * 2.8f, times(orange, on * 0.9f));
    canvas.spot(p + way * 2.4f + V3{0, -0.6f, -2.4f}, 0.6f, 0.6f, {0.01f, 0.01f, 0.01f});
    for (int i = 0; i < 2; i++) {
      const float t = fmodf(clock * 0.5f + i * 0.43f, 1);
      canvas.spot(p + way * 5 - water * (t * 9) + V3{sine(t * 20), 0, -2}, 0.7f, 0.7f, times({0.5f, 0.75f, 0.8f}, on));
    }
    const float level = -0.32f, inPlane = root(water.x * water.x + water.y * water.y) + 0.001f;
    canvas.haze(Canvas::BOWL, c + V3{0, 0, -14}, 15.5f, 15.5f, times({0.2f, 0.55f, 0.75f}, on * 0.9f), 0.35f + 0.65f * least(1, on.x + on.z),
                water.x / inPlane, water.y / inPlane, level);
  }

  void plant() {
    const V3 p = {-50, 160, 168}, clay = {0.55f, 0.2f, 0.1f};
    canvas.shadow(p, 22, 20, 0.5f);
    auto ring = [&](float a, float y, float r) { return p + V3{cosine(a) * r, y, sine(a) * r}; };
    for (int i = 0; i < 10; i++) {
      const float a = i * 0.6283f, b = a + 0.6283f;
      const V3 n = normal({cosine(a + 0.3142f), 0.1f, sine(a + 0.3142f)});
      const V3 c = times(clay, canvas.lightOn(ring(a, -12, 12), n));
      if (dot(n, eye - ring(a, 0, 9)) > 0) {
        canvas.quad(ring(a, -20, 13), ring(b, -20, 13), ring(b, 0, 9), ring(a, 0, 9), c);
        canvas.quad(ring(a, -23, 14.5f), ring(b, -23, 14.5f), ring(b, -18, 14.5f), ring(a, -18, 14.5f), c * 1.2f);
      }
      canvas.triangle(p + V3{0, -21, 0}, ring(a, -21, 13.5f), ring(b, -21, 13.5f), times({0.07f, 0.035f, 0.02f}, canvas.lightOn(p, {0, -1, 0})));
    }
    // Leaves on long stalks, moving a little in the warm air.
    for (int i = 0; i < 11; i++) {
      const float a = i * 2.4f, high = 62 + 13 * (i % 4) + i, wide = 15 + 6 * (i % 3), wave = 0.05f * sine(clock * 0.9f + i * 1.7f);
      const V3 out = {cosine(a + wave), 0, sine(a + wave)}, side = {-out.z, 0, out.x};
      const V3 root = p + V3{0, -20, 0} + out * 3, tip = p + out * wide + V3{8 * wave, -high, 0}, mid = blend(root, tip, 0.6f) + V3{0, -8, 0} - out * 4;
      const V3 stalk = times({0.1f, 0.22f, 0.05f}, canvas.lightOn(mid, normal({0, -0.5f, -0.8f})));
      canvas.stroke(root, mid, 0.9f, stalk);
      canvas.stroke(mid, tip, 0.8f, stalk);
      const float l = 13 + i % 3 * 2;
      const V3 heart = tip + out * (l * 0.45f) + V3{0, 1, 0}, end = tip + out * (l * 1.15f) + V3{0, 9 + 14 * wave, 0};
      const V3 le = heart + side * (l * 0.5f) + V3{0, 2, 0}, ri = heart - side * (l * 0.5f) + V3{0, 2, 0};
      const V3 green = {0.09f, 0.34f, 0.1f};
      auto lit = [&](V3 n) {
        if (n.y > 0) n = n * -1.0f;
        return times(green, canvas.lightOn(heart, n) + canvas.sun[MOON] * 0.12f);
      };
      const V3 c1 = lit(normal(out * 0.4f + side * 0.6f + V3{0, -0.8f, 0})), c2 = lit(normal(out * 0.4f - side * 0.6f + V3{0, -0.8f, 0}));
      canvas.triangle(tip, le, heart, c1 * 0.8f, c1, c1 * 0.7f);
      canvas.triangle(heart, le, end, c1 * 0.7f, c1, c1 * 1.2f);
      canvas.triangle(tip, heart, ri, c2 * 0.8f, c2 * 0.7f, c2);
      canvas.triangle(heart, end, ri, c2 * 0.7f, c2 * 1.2f, c2);
    }
  }

  void christmasTree() {
    const V3 p = {-50, 160, 168};
    canvas.shadow(p, 34, 30, 0.6f);
    canvas.stroke(p + V3{0, 0, 0}, p + V3{0, -20, 0}, 4, times({0.2f, 0.1f, 0.05f}, canvas.lightOn(p, {0, 0, -1})));
    static const float PEAK[] = {-62, -88, -112, -134}, HEM[] = {-14, -44, -73, -101}, WIDE[] = {34, 28, 21, 13};
    constexpr int SIDES = 14;
    for (int k = 0; k < 4; k++)
      for (int i = 0; i < SIDES; i++) {
        const float a = i * 6.2831853f / SIDES + k * 0.4f, b = a + 6.2831853f / SIDES, c = (a + b) / 2;
        const V3 n = normal({cosine(c), -0.6f, sine(c)});
        if (dot(n, eye - p - V3{0, HEM[k], 0}) < -60) continue;
        auto on = [&](float t, float r, float y) { return p + V3{cosine(t) * r, y, sine(t) * r}; };
        const V3 top = p + V3{0, PEAK[k], 0}, e0 = on(a, WIDE[k] * 0.86f, HEM[k] - 5), e1 = on(b, WIDE[k] * 0.86f, HEM[k] - 5), low = on(c, WIDE[k], HEM[k]);
        const V3 light = canvas.lightOn(low, n) + canvas.sun[MOON] * 0.08f;
        const V3 dim = times({0.02f, 0.1f, 0.035f}, light), bright = times({0.06f, 0.3f, 0.09f}, light);
        canvas.triangle(top, e0, low, dim, i & 1 ? dim : bright, bright);
        canvas.triangle(top, low, e1, dim, bright, i & 1 ? bright : dim);
      }
    // Lights that take turns, along a line that winds up around it, and baubles.
    static const V3 BULBS[] = {{2, 0.15f, 0.1f}, {2, 1.3f, 0.2f}, {0.2f, 1.4f, 0.3f}, {0.3f, 0.6f, 2.2f}};
    static const V3 GLASS[] = {{0.8f, 0.04f, 0.05f}, {0.85f, 0.55f, 0.1f}, {0.1f, 0.25f, 0.7f}};
    for (int i = 0; i < 26; i++) {
      const float t = i / 26.0f, a = i * 0.93f, y = -18 - 108 * t, r = 33 * (1 - t) + 4;
      const V3 at = p + V3{cosine(a) * r, y, sine(a) * r};
      if (at.z > p.z + 6) continue;  // behind it
      const float on = 0.5f + 0.5f * sine(clock * 2.6f + (i & 3) * 1.571f);
      canvas.spot(at, 1.5f, 1.5f, BULBS[i & 3] * (0.12f + on * on));
      if (on > 0.7f) canvas.haze(Canvas::GLOW, at + V3{0, 0, -2}, 6, 6, BULBS[i & 3], (on - 0.7f) * (1 + (1 - lamp)));
    }
    for (int i = 0; i < 12; i++) {
      const float t = i / 12.0f, a = i * 2.17f + 0.6f, y = -14 - 92 * t, r = 33 * (1 - t) + 3;
      const V3 at = p + V3{cosine(a) * r, y + 2 + sine(clock * 1.3f + i) * 0.3f, sine(a) * r};
      if (at.z < p.z + 6) canvas.ball(at, 3.1f, GLASS[i % 3]);
    }
    const V3 s = p + V3{0, -138, 0}, gold = V3{1.5f, 1.05f, 0.25f} * (0.55f + 0.45f * lamp);
    for (int i = 0; i < 5; i++) {
      const float a = i * 1.2566f - 1.5708f + 0.12f * sine(clock);
      canvas.triangle(s + V3{8.5f * cosine(a), 8.5f * sine(a), 0}, s + V3{3.6f * cosine(a + 1.0f), 3.6f * sine(a + 1.0f), 0},
                      s + V3{3.6f * cosine(a - 1.0f), 3.6f * sine(a - 1.0f), 0}, gold);
    }
    canvas.quad(s + V3{-3, -3, -0.2f}, s + V3{3, -3, -0.2f}, s + V3{3, 3, -0.2f}, s + V3{-3, 3, -0.2f}, gold);
    canvas.haze(Canvas::GLOW, s + V3{0, 0, -4}, 18, 18, {1.5f, 1, 0.3f}, 0.4f);
    present({-46, 160, 118}, 20, 14, 16, {0.65f, 0.05f, 0.08f}, {0.9f, 0.7f, 0.2f});
    present({-68, 160, 128}, 14, 20, 14, {0.08f, 0.3f, 0.55f}, {0.9f, 0.9f, 0.92f});
    present({-28, 160, 132}, 12, 9, 12, {0.1f, 0.42f, 0.16f}, {0.8f, 0.06f, 0.08f});
  }

  void present(V3 p, float w, float h, float d, V3 color, V3 ribbon) {
    canvas.shadow(p + V3{2, 0, 0}, w * 0.75f, d * 0.8f, 0.45f);
    const V3 a = p + V3{-w / 2, -h, -d / 2}, b = p + V3{w / 2, 0, d / 2};
    auto face = [&](V3 c0, V3 c1, V3 c2, V3 c3, V3 n) {
      if (dot(n, eye - c0) <= 0) return;
      const V3 on = canvas.lightOn((c0 + c2) * 0.5f, n);
      canvas.quad(c0, c1, c2, c3, times(color, on));
      const V3 lift = n * 0.4f, m0 = blend(c0, c1, 0.4f) + lift, m1 = blend(c0, c1, 0.6f) + lift, m2 = blend(c3, c2, 0.6f) + lift, m3 = blend(c3, c2, 0.4f) + lift;
      canvas.quad(m0, m1, m2, m3, times(ribbon, on));
    };
    face(a, {b.x, a.y, a.z}, {b.x, b.y, a.z}, {a.x, b.y, a.z}, {0, 0, -1});
    face({a.x, a.y, a.z}, {b.x, a.y, a.z}, {b.x, a.y, b.z}, {a.x, a.y, b.z}, {0, -1, 0});
    face({b.x, a.y, a.z}, {b.x, a.y, b.z}, {b.x, b.y, b.z}, {b.x, b.y, a.z}, {1, 0, 0});
    face({a.x, a.y, a.z}, {a.x, a.y, b.z}, {a.x, b.y, b.z}, {a.x, b.y, a.z}, {-1, 0, 0});
    const V3 bow = p + V3{0, -h - 1.5f, 0};
    canvas.egg(bow + V3{-2.6f, 0, 0}, 2.8f, 1.6f, ribbon, 0.5f);
    canvas.egg(bow + V3{2.6f, 0, 0}, 2.8f, 1.6f, ribbon, -0.5f);
  }

  // He lives in the picture on the right wall. The first coordinate goes towards the back of the room.
  void stickFigure() {
    if (eye.x > 80) return;  // seen from behind
    const float middle = (PICTURE_Y0 + PICTURE_Y1) / 2, tumble = ease(upsideDown) * 3.14159f, cs = cosine(tumble), sn = sine(tumble);
    const float walk = 9 * sine(clock * 0.45f), step = angry > 0 ? 0 : sine(clock * 6) * fabsf(cosine(clock * 0.45f));
    const float z = (PICTURE_Z0 + PICTURE_Z1) / 2 + (angry > 0 || waving > 0.5f ? 0 : walk);
    const V3 ink = {0.012f, 0.012f, 0.018f};
    auto at = [&](float a, float y) {
      const float dz = a * 1.4f + z - (PICTURE_Z0 + PICTURE_Z1) / 2;  // wide, as he is only ever seen at an angle
      return V3{85.4f, middle + y * cs + dz * sn, (PICTURE_Z0 + PICTURE_Z1) / 2 + dz * cs - y * sn};
    };
    const float bob = fabsf(step) * -0.8f;
    canvas.stroke(at(-13, 27.5f), at(13, 27.5f), 0.5f, {0.25f, 0.2f, 0.15f});  // his ground
    canvas.stroke(at(0, 8 + bob), at(5 * step + 3, 26.5f), 0.75f, ink);
    canvas.stroke(at(0, 8 + bob), at(-5 * step - 3, 26.5f), 0.75f, ink);
    canvas.stroke(at(0, 8 + bob), at(0, -9 + bob), 0.75f, ink);
    // His head, from strokes, as the picture is seen at an angle.
    for (int i = 0; i < 8; i++) {
      const float a = i * 0.7854f, b = a + 0.7854f;
      canvas.stroke(at(6 * cosine(a), -15 + bob + 6 * sine(a)), at(6 * cosine(b), -15 + bob + 6 * sine(b)), 0.6f, ink);
    }
    float lx = -9, ly = 3 + 2 * step, rx = 9, ry = 3 - 2 * step;
    if (angry > 0) rx = 13, ry = -16 + 4 * sine(clock * 22), lx = -8, ly = 4;
    else if (waving > 0.5f) rx = 12.5f + 2.5f * sine(clock * 9), ry = -18;
    canvas.stroke(at(0, -6 + bob), at(lx, ly), 0.7f, ink);
    canvas.stroke(at(0, -6 + bob), at(rx * 0.9f, (ry - 6) / 2 + 3), 0.7f, ink);
    canvas.stroke(at(rx * 0.9f, (ry - 6) / 2 + 3), at(rx, ry), angry > 0 ? 1.5f : 0.7f, ink);
    if (angry > 0) {
      canvas.stroke(at(-3.5f, -18), at(-0.8f, -16.5f), 0.6f, ink);
      canvas.stroke(at(3.5f, -18), at(0.8f, -16.5f), 0.6f, ink);
    }
  }

  void littleDoor() {
    if (door <= 0 || eye.x < -80) return;
    const float open = ease(door), out = ease((door - 0.45f) / 0.55f), middle = (DOOR_Z0 + DOOR_Z1) / 2, r = (DOOR_Z1 - DOOR_Z0) / 2 - 0.4f;
    const float top = DOOR_Y + r;
    const V3 warm = V3{1.3f, 0.75f, 0.28f} * (0.75f + 0.1f * glow);
    canvas.quad({-85.8f, top, middle - r}, {-85.8f, top, middle + r}, {-85.8f, 160, middle + r}, {-85.8f, 160, middle - r}, warm);
    for (int i = 0; i < 6; i++) {
      const float a = i * 0.5236f, b = a + 0.5236f;
      canvas.triangle({-85.8f, top, middle}, {-85.8f, top - r * sine(a), middle + r * cosine(a)}, {-85.8f, top - r * sine(b), middle + r * cosine(b)}, warm);
      // The door itself, on hinges at its far side.
      auto leaf = [&](float z, float y) {
        const float away = middle + r - z;
        return V3{-85.5f + away * sine(open * 1.9f), y, middle + r - away * cosine(open * 1.9f)};
      };
      const V3 red = times({0.45f, 0.05f, 0.035f}, canvas.lightOn({-80, 140, 30}, normal({0.7f, 0, -0.7f})) + V3{0.12f, 0.1f, 0.08f});
      canvas.triangle(leaf(middle, top), leaf(middle + r * cosine(a), top - r * sine(a)), leaf(middle + r * cosine(b), top - r * sine(b)), red);
      if (!i) canvas.quad(leaf(middle - r, top), leaf(middle + r, top), leaf(middle + r, 160), leaf(middle - r, 160), red);
    }
    if (out <= 0.05f) return;
    // A gnome, who waves.
    const float s = 0.35f + 0.65f * out, hop = fabsf(sine(clock * 5)) * 0.8f;
    const V3 g = {-84 + 13 * out, 160 - hop, middle};
    auto up = [&](float x, float y, float z) { return g + V3{x * s, -y * s, z * s}; };
    canvas.shadow({g.x, 160, g.z}, 7 * s, 6 * s, 0.4f);
    canvas.egg(up(0, 7, 0), 5.6f * s, 7 * s, {0.08f, 0.2f, 0.5f});
    canvas.egg(up(-2.4f, 0.8f, -2), 2.6f * s, 1.5f * s, {0.1f, 0.05f, 0.03f});
    canvas.egg(up(2.6f, 0.8f, -2), 2.6f * s, 1.5f * s, {0.1f, 0.05f, 0.03f});
    canvas.ball(up(0, 15, 0), 4.6f * s, {0.9f, 0.55f, 0.4f});
    canvas.egg(up(0.4f, 11.5f, -2.6f), 4.2f * s, 4.6f * s, {0.95f, 0.95f, 0.95f});
    canvas.ball(up(0.6f, 15, -4.8f), 1.5f * s, {1, 0.4f, 0.32f});
    canvas.spot(up(-1.2f, 16.8f, -4.6f), 0.65f * s, 0.65f * s, {0.01f, 0.01f, 0.01f});
    canvas.spot(up(2.4f, 16.8f, -4.4f), 0.65f * s, 0.65f * s, {0.01f, 0.01f, 0.01f});
    const V3 on = canvas.lightOn(g, normal({0.5f, -0.3f, -0.8f})) + V3{0.15f, 0.1f, 0.06f};
    const V3 tip = up(2.5f + sine(clock * 2.5f), 31, 1);
    canvas.triangle(up(-5.6f, 17.5f, -2), up(5.6f, 17.5f, -2), tip, times({0.85f, 0.05f, 0.05f}, on), times({0.55f, 0.03f, 0.03f}, on), times({0.8f, 0.05f, 0.05f}, on));
    canvas.triangle(up(5.6f, 17.5f, -2), up(4.5f, 17.5f, 4), tip, times({0.4f, 0.02f, 0.02f}, on));
    canvas.ball(tip, 1.6f * s, {1, 1, 1});
    const float w = sine(clock * 11) * 2.4f;
    canvas.stroke(up(4, 10, -1), up(8.5f + w * 0.4f, 16.5f, -2), 1.3f * s, times({0.08f, 0.2f, 0.5f}, on));
    canvas.ball(up(8.8f + w * 0.6f, 18.2f, -2), 1.8f * s, {0.9f, 0.55f, 0.4f});
  }

  void drawGhost() {
    const V3 g = {44 * sine(clock * 0.33f), 22 + 26 * sine(clock * 0.56f + 1) - 14 * ghost, 168 + 46 * cosine(clock * 0.26f)};
    const float seen = ease(ghost) * (0.55f + 0.1f * sine(clock * 1.9f)), peek = 2 + 1.5f * limit((eye.x - g.x) / 90, -1, 1);
    canvas.haze(Canvas::GLOW, g + V3{0, 2, 1}, 40, 44, {0.35f, 0.75f, 0.8f}, seen * 0.35f);
    canvas.haze(Canvas::GHOST, g, 15, 19, {0.75f, 1.05f, 1.1f}, seen, clock);
    if (seen < 0.25f) return;
    const V3 black = {0.01f, 0.015f, 0.03f};
    const float ex = peek - 2;
    canvas.haze(Canvas::PUFF, g + V3{ex - 5, -5, -2}, 3.6f, 4.8f, black, seen * 2.2f);
    canvas.haze(Canvas::PUFF, g + V3{ex + 5, -5, -2}, 3.6f, 4.8f, black, seen * 2.2f);
    canvas.haze(Canvas::PUFF, g + V3{ex, 4.5f, -2}, 3.4f, 3 + 1.5f * sine(clock * 2.2f), black, seen * 2);
  }
};

}  // namespace room
