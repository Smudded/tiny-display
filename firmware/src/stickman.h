// A stick figure who would like to stand up straight, and some balls and boxes that will not
// let him. When they do, he takes a walk, or plays: with a magic wand, soap bubbles, a soccer ball or a
// paddle ball. Now and then he chews gum. A small dog is after the soccer ball. All that is outdoors, for a while; then he
// goes home, where he cooks, eats, reads, naps, cleans, watches television and rests. Plain C++, so it also runs on a computer.
//
// Everything is points joined by rods (Verlet integration: a point's speed is the distance to
// where it was before). The figure falls like a rag doll, but his muscles pull his joints towards
// a pose; how hard they pull decides whether he is limp, wobbly or firmly on his feet.
//
// Lengths are in pixels and y points down the screen. Poses are given in the figure's own
// directions instead: x to his side and y up, against gravity.
#pragma once
#include <initializer_list>
#include <math.h>
#include <stdint.h>
#include <string.h>

#include "stickman_house.h"
#include "stickman_scene.h"

namespace stickman {

// What he can be asked to do. The app and tinydisplay.py use the same numbers.
enum Trick : uint8_t {
  NO_TRICK, A_WALK, A_STRETCH, A_FIST, A_GUM_BUBBLE, SOAP_BUBBLES, PLAY_SOCCER, PLAY_PADDLE, CALL_DOG, THROW_SOMETHING, TRIP_HIM,
  A_SPELL = 16,  // and those after it, in the order of Simulation::Spell
  AT_HOME = A_SPELL + 9,
  READ_IN_BED = AT_HOME, WATCH_TV, COOK_MEAL, TAKE_NAP, CLEAN_HOUSE, RELAX_IN_CHAIR, EAT_AT_TABLE, GO_OUT,
  TRICKS
};

constexpr float GRAVITY = 900;  // pixels/s^2 for 1 g

// ---------------------------------------------------------------------------------------------

class Simulation {
 public:
  Simulation() {
    static const Vec START[JOINTS] = {{0, 97}, {0, 78}, {0, 44}, {-10, 64}, {-9, 47}, {10, 64},
                                      {9, 47}, {-5, 23}, {-9, 0}, {5, 23}, {9, 0}};
    for (int j = 0; j < JOINTS; j++) body[j].place({86 + START[j].x, 200 - START[j].y});
  }

  void setThings(int n) { wanted = n < 0 ? 0 : n > MAX_THINGS ? MAX_THINGS : n; }

  // Have him do something, as soon as he can. May be called from another task.
  void ask(uint8_t trick) { asked = trick; }

  // gx, gy: the pull in g, in screen directions.
  void step(float dt, float gx, float gy) {
    time += dt;
    if (time > 62.831853f) time -= 62.831853f;  // everything using it repeats after 20 pi seconds
    sense(dt, {gx, gy});
    live(dt);
    addThings();
    think(dt);
    chew(dt);
    blowAbout(dt);
    runDog(dt);
    runMagic(dt);
    runTools(dt);
    constexpr int PARTS = 2;
    for (int i = 0; i < PARTS; i++) physics(dt / PARTS, {gx * GRAVITY, gy * GRAVITY});
    for (Puff &p : puffs) {
      p.life -= dt;
      p.at += p.speed * dt;
      p.speed = p.speed * (1 - 3 * dt);
      if (p.kind == Puff::EMBER) p.speed += quick * (130 * dt);
      if (p.kind == Puff::CRUMB) p.speed += quick * (620 * dt);
    }
    burst.age += dt;
  }

  void draw(Scene &s) const {
    s.clear();
    home.drawBack(s);
    drawRainbow(s);
    for (int i = 0; i < count; i++) drawThing(s, i);
    if (dog.doing != Dog::AWAY) drawDog(s);
    if (hasBall && doing != SOCCER) drawSoccerBall(s);
    drawBurst(s);
    drawShadow(s);
    drawFigure(s);
    if (home.front) home.drawFront(s);
    drawTools(s);
    if (hasBall && doing == SOCCER) drawSoccerBall(s);
    drawAtHome(s);
    for (const Puff &p : puffs)
      if (p.life > 0) {
        if (p.kind == Puff::CLOUD) s.dot(p.at, 2 + (0.6f - p.life) * 7, DUST, (int)(p.life * 45));
        else if (p.kind == Puff::HEART) drawHeart(s, p.at);
        else if (p.kind == Puff::EMBER) s.line(p.at, p.at - p.speed * 0.045f, 0.5f + p.life * 1.3f, p.color, fminf(32, 8 + p.life * 60));
        else if (p.kind == Puff::CRUMB) s.dot(p.at, fminf(1.9f, p.life * 6), p.color);
        else s.dot(p.at, 0.6f + p.life * 2.6f, p.color);  // a spark
      }
    drawMagic(s);
    for (const Bubble &b : bubbles)
      if (b.r > 0) {
        s.ring(b.at, b.r, 0.6f, THING + 7, 26);
        s.dot(b.at + Vec{-b.r, -b.r} * 0.42f, 0.5f + b.r * 0.12f, WHITE, 26);
      }
    home.drawShade(s);
  }

  const char *mood() const {
    static const char *const NAMES[] = {"tumble", "dazed", "getup", "idle", "look",  "walk", "stretch", "cheer", "wave", "scratch",
                                        "tap",    "wand",  "bubbles", "soccer", "paddle", "chase", "pet", "dust",  "fist",
                                        "go",     "read",  "tv",    "cook",  "eat",   "nap",  "clean", "relax", "flail", "float"};
    return NAMES[doing];
  }

 private:
  enum Joint { HEAD, NECK, HIP, ELBOW_L, HAND_L, ELBOW_R, HAND_R, KNEE_L, FOOT_L, KNEE_R, FOOT_R, JOINTS };
  enum Doing { TUMBLE, DAZED, GET_UP, IDLE, LOOK, WALK, STRETCH, CHEER, WAVE, SCRATCH, TAP, WAND, BUBBLES, SOCCER, PADDLE, CHASE, PET,
               DUST_OFF, SHAKE_FIST, GO, READ, WATCH, COOK, EAT, NAP, CLEAN, RELAX, FLAIL, FLOAT };
  // How he is placed: on his feet, or somewhere in his house
  enum Seat : uint8_t { STANDING, UPRIGHT, RECLINED, AT_TABLE, ON_BED, PROPPED_UP, LYING };

  // What his face shows, unless something happens to him
  enum Face : uint8_t { PLAIN, YAWNS, LAUGHS, BLISS, CHEWS, GASPS };

  // What he can have in a hand
  enum Prop : uint8_t { NOTHING, WAND_, RING, BOTTLE, PADDLE_, BOOK, REMOTE, POPCORN, MUG, CARROT, CHIPS, KNIFE, FORK, DUSTER, BROOM, PLATE };

  static constexpr float HEAD_R = 16, NECK_LEN = 19, TORSO = 34, ARM = 17, LEG = 22, LIMB_R = 2.6f, STANCE = 9;
  static constexpr float LEGS = 2 * LEG * 0.99f;  // almost straight, as when standing
  static constexpr float PACE = 44, STEP = 11;    // pixels/s, and how far a foot lands ahead of him
  static constexpr float HURRY = 60;              // from room to room
  static constexpr float RAINBOW_TIME = 8;
  static constexpr float RUN = 86, LEAP = 15;     // the same when he runs

  struct Point {
    Vec p, was;
    void place(Vec at) { p = was = at; }
    void push(Vec v) { was -= v; }  // changes the speed, by pixels per physics step
  };

  struct Thing {
    bool box;
    float size;       // radius, or half the side
    Point corner[4];  // a ball only uses the first
    float angle, spin;
    int points() const { return box ? 4 : 1; }
    float reach() const { return box ? size * 1.2f : size; }
    Vec center() const {
      return box ? (corner[0].p + corner[1].p + corner[2].p + corner[3].p) * 0.25f : corner[0].p;
    }
    Vec speed() const {
      return center() - (box ? (corner[0].was + corner[1].was + corner[2].was + corner[3].was) * 0.25f : corner[0].was);
    }
    void move(Vec d) {  // without changing its speed
      for (int i = 0; i < points(); i++) {
        corner[i].p += d;
        corner[i].was += d;
      }
    }
    void push(Vec v) {
      for (int i = 0; i < points(); i++) corner[i].push(v);
    }
    void setSpeed(Vec v) {
      for (int i = 0; i < points(); i++) corner[i].was = corner[i].p - v;
    }
  };

  struct Pose {
    float hip;           // how far the legs are stretched, 1 = standing straight
    float lean;          // sideways tilt of the back
    Vec handL, handR;    // from the shoulders
    float nod;           // sideways tilt of the head
    float sway;          // of his hips, sideways
  };

  // A hand takes something out, or puts it away, in a moment. up is where its top points, in the figure's own directions.
  struct Tool {
    Prop prop, wanted;
    float size;
    Vec up, aim;
  };

  // Something that he let go of when he fell
  struct Dropped {
    Prop prop;
    Vec at, speed;
    float angle, spin, life;
  };

  struct Puff {
    Vec at, speed;
    float life;
    uint8_t color;
    enum Kind : uint8_t { CLOUD, SPARK, HEART, EMBER, CRUMB } kind;  // an ember is a spark that falls, and a crumb falls faster
  };

  enum Spell { LIFT, TURN, PAINT, HAT, FIREWORKS, RAINBOW, BUTTERFLIES, NOVA, GLOW, SPELLS };  // the first three need an object

  struct Rocket {
    Vec at, speed;
    float fuse;
    uint8_t color;
  };

  struct Butterfly {
    Vec at, speed;
    float life;
    uint8_t color;
  };

  // It lives along the edge of the screen that is the floor: u is how far along, high how far above.
  struct Dog {
    enum { AWAY, FETCH, TEASE, RETURN, SIT, LEAVE, LIMP } doing;
    Point rump, chest;
    Vec along, off;     // directions of the floor and away from it
    float u, v, high, rise;
    float since, next;  // seconds spent on it, and until something else
    float goal;
    int facing;
    int dodges;         // before it has had enough
    float sit;          // 0 to 1
    float quiet;
    bool carrying;
  };

  struct Bubble {
    Vec at, speed;
    float r, life;  // no radius: there is none
  };

  struct Burst {
    static constexpr float LASTS = 0.4f;
    Vec at, away;  // where he was hit, and the direction it came from
    float age;
  };

  struct Foot {
    Vec at, from;
    float step;  // progress of a step, 1 = on the ground
  };

  Point body[JOINTS];
  Vec target[JOINTS];
  Thing things[MAX_THINGS];
  int count = 0;
  volatile int wanted = 5;  // may be set from another task
  volatile uint8_t asked = NO_TRICK;
  uint8_t wish = NO_TRICK;      // what he was asked, until he can do it
  uint8_t busyWith = NO_TRICK;  // and while he does it, as something may get in the way
  Doing trickAs = IDLE;
  float patience = 0;           // time left until that is forgotten
  Puff puffs[64] = {};
  int nextPuff = 0;
  Burst burst = {{0, 0}, {1, 0}, Burst::LASTS};

  float time = 0;
  Vec quick = {0, 1}, slow = {0, 1};  // the pull, smoothed over a short and a longer time
  Vec down = {0, 1}, up = {0, -1}, right = {1, 0};
  float upset = 0, weightless = 0;

  Doing doing = TUMBLE;
  float since = 0;      // seconds spent on it
  float calm = 0, quiet = 0;
  float strength = 0;   // of the muscles, 0 to 1
  Pose pose = {1, 0, {-9, -31}, {9, -31}, 0, 0};
  Vec center = {86, 160};  // where the hip should be
  Foot foot[2] = {};
  Vec goal = {86, 160};  // where he is walking to
  float walking = 0;     // speed to his right
  float turn = 0;        // which way he faces: 0 is the viewer, 1 is his right, -1 is his left
  float tall = 0;        // of his hip above the ground
  float roomL = 0, roomR = 0;  // to the walls
  bool level = false;    // whether he stands on a wall, not in a corner
  float offended = 0;   // 0: at peace, 1: was bumped, 2: was knocked down
  float bumped = 0;     // time left before another bump counts
  float untilThrow = 6;
  int thrown = -1;      // object about to jump at him
  float windUp = 0;
  int flying = -1;      // object on its way to his head; it misses the rest of him
  float flight = 0;

  // Things to play with
  int side = 1;              // where he holds or aims a toy: 1 is his right, -1 is his left
  Doing played = IDLE;       // the last one, so that he picks another
  Bubble bubbles[13] = {};
  float nextSpark = 0;       // or bubble
  float bounce = 0;          // in his chair
  int sweeping = 1;          // which way: 1 is to his right
  float blown = 5, blowTime = 0.3f;  // the size of the next bubble, and how long he blows it
  int spell = HAT;
  uint8_t hue = 0;           // goes round for whatever takes all the colours in turn
  uint8_t coat[MAX_THINGS] = {0, 1, 2, 3, 4, 5, 6, 7};  // the colours of the objects
  float painting = 0;        // time left until those are final
  Rocket rockets[5] = {};
  Butterfly butterflies[8] = {};
  float rainbow = 0;         // time left
  Vec rainbowAt = {0, 0}, rainbowDown = {0, 1};
  float nova = 9;            // time since it went off
  Vec novaAt = {0, 0};
  float glow = 0;            // time left in which he is all colours himself
  int enchanted = -1;        // object he aims his wand at
  int charmed = -1;          // object in the air by magic
  bool cast = false;
  float hat = 0;             // time left to wear one
  Thing soccer = {};
  bool hasBall = false, wantBall = false;  // wantBall: he is walking to it
  float ballAge = 0, sinceKick = 9;
  int kicks = 0, kickFoot = 0;             // kicks left, and the foot for the next one
  float lift[2] = {0, 0};                  // of the feet, to kick
  Dog dog = {};              // its first state is AWAY
  bool dogWants = false;     // it has heard the ball
  float beat = 0;            // of the paddle ball: it is on the paddle at every whole number
  int beats = 0;             // how many there will be
  bool missed = false;
  Vec paddled = {0, 0};      // where that ball is
  float gum = 0, untilGum = 9, gumBubble = 0, untilBubble = 0, gumSize = 0, splat = 0;

  // At home
  House home;
  Seat seat = STANDING;
  Vec risen[JOINTS];         // where his joints came from, while he sits down or gets up
  float settling = 1;        // how far he is with that
  float facing = 0;          // which way he turns when he stays where he is, as turn
  Doing plan = IDLE, did = IDLE;  // what he is on his way to do, and did last
  House::Room planRoom = House::LIVING;
  int chores = 4;            // left to do before he goes out
  float outing = 0;          // time left outdoors
  bool carrying = false;     // his meal, or just the plate
  float carried = 0, meal = 1;  // how large that has got, and what is on it
  int stage = 0;             // of cooking and cleaning
  float staged = 0;          // seconds spent on that
  bool errand = false;       // he walks to his goal as a part of what he does
  float hop = 0;             // height of a jump
  Face face = PLAIN;
  float glance = 0;          // where he looks when there is nothing to see
  Tool tools[2] = {};        // in his left and right hand
  Dropped dropped[3] = {};

  float blink = 2;
  Vec gaze = {0, 0};
  uint32_t seed = 12345;

  float random(float low, float high) {
    seed = seed * 1664525 + 1013904223;
    return low + (high - low) * (seed >> 8) * (1.0f / 16777216);
  }

  Vec toScreen(Vec v) const { return right * v.x + up * v.y; }

  void puff(Vec at, Vec speed) {
    puffs[nextPuff] = {at, speed, random(0.35f, 0.6f), DUST, Puff::CLOUD};
    nextPuff = (nextPuff + 1) % (sizeof puffs / sizeof *puffs);
  }

  Puff &lastPuff() { return puffs[(nextPuff + sizeof puffs / sizeof *puffs - 1) % (sizeof puffs / sizeof *puffs)]; }

  void sparks(Vec at, int n, float speed, uint8_t color) {
    for (int i = 0; i < n; i++) {
      const float a = random(0, 6.2832f);
      puff(at, Vec{cosf(a), sinf(a)} * random(speed * 0.4f, speed));
      lastPuff().color = color;
      lastPuff().kind = Puff::SPARK;
    }
  }

  // The colours of the objects in the order of the rainbow
  static uint8_t shade(int i) {
    static const uint8_t ORDER[8] = {0, 4, 1, 5, 2, 7, 3, 6};
    return THING + ORDER[i & 7];
  }

  void start(Doing d) {
    if (d < GET_UP || d >= FLAIL) letGo();
    doing = d;
    since = 0;
    quiet = 0;
    if (d != WALK) wantBall = false;
    if (d >= WAND && d <= PADDLE) played = d;
    charmed = -1;
    cast = false;
    nextSpark = 0;
    stage = 0;
    staged = 0;
    if (d < READ || d > RELAX) {
      if (seat == PROPPED_UP || seat == LYING) home.throwOff();  // startled out of his bed
      sit(STANDING);
      home.use = {};
    }
    if (d < GET_UP || d >= FLAIL) carrying = false, settling = 1;  // he does not get to choose
  }

  void nextStage() { stage++, staged = 0, nextSpark = 0; }

  // -------------------------------------------------------------------------------------------
  // What he has in his hands

  // To be called for as long as he holds it
  void hold(int hand, Prop prop, Vec up = {0, 1}) {
    tools[hand].wanted = prop;
    tools[hand].aim = up * (1 / length(up));
  }

  void drop(Prop prop, Vec at) {
    Dropped *d = dropped;
    for (Dropped &other : dropped)
      if (other.life < d->life) d = &other;
    *d = {prop, at, up * random(60, 150) + right * random(-70, 70), 0, random(-9, 9), 2.4f};
  }

  void letGo() {
    for (int i = 0; i < 2; i++) {
      Tool &t = tools[i];
      if (t.prop == POPCORN) popcorn(9);
      if (t.prop && t.size > 0.4f) drop(t.prop, body[i ? HAND_R : HAND_L].p);
      t = {};
    }
    if (carrying) drop(PLATE, tray()), sparks(tray(), meal > 0 ? 6 : 0, 90, WOOD_LIGHT);
    carried = 0;
  }

  void popcorn(int n) {
    const Vec bowl = body[HAND_L].p + up * 6;
    for (int k = 0; k < n; k++) {
      puff(bowl, up * random(70, 170) + right * random(-60, 60));
      lastPuff().color = CREAM;
      lastPuff().kind = Puff::CRUMB;
      lastPuff().life = random(0.7f, 1.1f);
    }
  }

  void runTools(float dt) {
    for (Tool &t : tools) {
      if (t.prop != t.wanted) {
        t.size -= dt * 7;
        if (t.size <= 0) t = {t.wanted, t.wanted, 0, t.aim, t.aim};
      } else {
        t.size = fminf(1, t.size + dt * 6);
        t.up += (t.aim - t.up) * fminf(1, dt * 13);
      }
    }
    approach(carried, carrying, dt * 6);
    for (Dropped &d : dropped) {
      if (d.life <= 0) continue;
      d.life -= dt;
      d.speed += quick * (GRAVITY * dt);
      d.at += d.speed * dt;
      d.angle += d.spin * dt;
      auto bounce = [&](float &p, float &v, float &along, float most) {
        if (p > 4 && p < most - 4) return;
        p = clamp(p, 4, most - 4);
        v *= -0.35f;
        along *= 0.7f;
        d.spin *= 0.6f;
      };
      bounce(d.at.x, d.speed.x, d.speed.y, SCREEN_W);
      bounce(d.at.y, d.speed.y, d.speed.x, SCREEN_H);
    }
  }

  // Where something is from his shoulders, for a hand
  Vec reach(Vec p) const { return {dot(p - target[NECK], right), dot(p - target[NECK], up)}; }

  // In front of his mouth
  Vec mouth() const { return body[HEAD].p + toScreen({turn * 13, -6}); }

  // The middle of the plate he carries
  Vec tray() const { return (doing == COOK ? body[HAND_L].p + right * 4 : held()) + up * 3; }

  // -------------------------------------------------------------------------------------------
  // At home

  void sit(Seat s) {
    if (seat == s) return;
    memcpy(risen, target, sizeof risen);
    settling = 0;
    seat = s;
  }

  // Have him end what he does in a chair or in bed, the way he always does. Returns false until he is on his feet.
  bool rise() {
    if (seat == STANDING) return true;
    switch (doing) {
      case READ: since = fmaxf(since, seat == ON_BED ? 18.1f : 17); break;
      case NAP: since = fmaxf(since, seat == LYING ? 16.2f : 18.1f); break;
      case WATCH: since = fmaxf(since, home.use.tv ? 22.8f : 24.1f); break;
      case RELAX: since = fmaxf(since, 17.5f); break;
      default: since = fmaxf(since, 14.6f);
    }
    patience = fmaxf(patience, 5);
    return false;
  }

  // Set off to do something somewhere. Returns false if he cannot now.
  bool setOff(Doing what, House::Room where) {
    if (!level || !home.fits(up) || home.moving() || home.turning()) return false;
    if (where != home.room) {
      if (dog.doing == Dog::SIT || dog.doing == Dog::RETURN) dropBall({0, 0}), startDog(Dog::LEAVE, 0);
      if (dog.doing != Dog::AWAY && dog.doing != Dog::LEAVE) return false;
      dogWants = false;
      if (hasBall && !dog.carrying) hasBall = false, sparks(soccer.center(), 6, 60, WHITE);
    }
    plan = what;
    planRoom = where;
    if (what == EAT && !carrying) home.dish = (int)random(0, 2.99f), meal = 1;
    carrying = what == EAT;
    start(GO);
    return true;
  }

  bool setOff(Doing what) {
    switch (what) {
      case READ: case NAP: return setOff(what, House::BEDROOM);
      case WATCH: case RELAX: return setOff(what, House::LIVING);
      case COOK: return setOff(what, House::KITCHEN);
      case EAT: return setOff(what, House::DINING);
      case CLEAN: {  // where he is, or else anywhere
        const bool here = home.room != House::OUTSIDE && random(0, 1) < 0.6f;
        return setOff(what, here ? home.room : (House::Room)(int)random(1, 4.99f));
      }
      default: return setOff(IDLE, home.room == House::OUTSIDE ? House::LIVING : House::OUTSIDE);
    }
  }

  // Whether he found something to do, or has set off to do it
  bool keepHouse() {
    static const Doing CHORES[] = {READ, WATCH, COOK, NAP, CLEAN, RELAX};
    if (home.room != House::OUTSIDE && chores <= 0) return setOff(IDLE);
    if (home.room == House::OUTSIDE && outing > 0) return false;
    const Doing what = CHORES[(int)random(0, 5.99f)];
    return what != did && setOff(what);
  }

  // Where in the room he does it
  float place() const {
    switch (plan) {
      case READ: case NAP: return home.bed() + 96;
      case WATCH: case RELAX: return home.chair() + 29;  // before the recliner, so that he can sit back into it
      case COOK: return home.fridge() + 49;
      case EAT: return home.seat();
      case CLEAN: return home.dusty(0).from;
      default: return home.width() / 2;
    }
  }

  void arrive() {
    const Doing what = plan;
    plan = IDLE;
    if (home.room == House::OUTSIDE) outing = random(40, 70), chores = (int)random(4, 7.9f);
    if (what != IDLE) chores--, did = what;
    start(what);
  }

  // The house, and the view of it, which goes with him
  void live(float dt) {
    outing -= dt;
    // Furniture only gets in front of him, or behind him, when he is not where it is.
    if (seat == UPRIGHT || seat == RECLINED || seat == AT_TABLE) home.front = true;
    else if (seat == PROPPED_UP || seat == LYING) home.front |= settling >= 1;
    else if (seat == ON_BED || settling >= 1 || !onFeet()) home.front = false;
    const bool was = home.moving();
    const float d = home.step(dt, up, onFeet() && level && calm > 0.4f && seat == STANDING);
    if (d != 0) moveAll(home.right() * d);
    if (was && !home.moving()) bumped = 2.5f;  // outdoors, things may fall on him at first
  }

  // Everything but the objects, which stay behind
  void moveAll(Vec d) {
    auto move = [&](Point &p) { p.p += d, p.was += d; };
    for (Point &b : body) move(b);
    for (Vec &t : target) t += d;
    for (Vec &t : risen) t += d;
    for (Foot &f : foot) f.at += d, f.from += d;
    for (Puff &p : puffs) p.at += d;
    for (Bubble &b : bubbles) b.at += d;
    for (Butterfly &b : butterflies) b.at += d;
    for (int i = 0; i < count; i++) things[i].move(d);
    center += d;
    goal += d;
    rainbowAt += d;
    burst.at += d;
    for (Dropped &p : dropped) p.at += d;
    move(dog.rump);
    move(dog.chest);
    dog.u += dot(d, dog.along);
  }

  bool asleep() const { return doing == NAP && since > 4.6f && since < 16; }

  // Between his hands, or in one of them
  Vec held() const { return (body[HAND_L].p + body[HAND_R].p) * 0.5f; }

  // How far the food is above the pan, and the pan above the stove
  void toss() {
    home.use.toss = 0;
    home.use.pan = {2 * cosf(staged * 7), 0};
    for (float at : {2.2f, 4.3f}) {
      const float t = (staged - at) / 0.8f;
      if (t > 0 && t < 1) home.use.toss = 4 * t * (1 - t);
      if (t > -0.3f && t < 0) home.use.pan.y = -1.5f * sinf(t * -10.47f);  // swings back first
      else if (t >= 0 && t < 0.4f) home.use.pan.y = 9 * sinf(t * 7.85f);
      else if (t > 0.95f && t < 1.35f) home.use.pan.y = -2 * sinf((t - 0.95f) * 7.85f);  // gives way when it lands
    }
  }

  // Turn down the blanket, get in, and pull it up again. Then the hands follow its hem.
  void intoBed(Pose &want, Vec &look) {
    home.use.fold = since < 2.5f;
    home.use.tucked = seat == LYING || (seat == PROPPED_UP && since > 2.7f && !(since > 17 && home.use.fold));
    if (seat == STANDING) want.lean = 0.28f, want.nod = 0.1f, look = {0.6f, -1};
    if (seat == ON_BED) want.handL = {-9, -30}, want.handR = {13, -27};  // leans on them
    if (seat == PROPPED_UP) want.handL = {8, -24}, want.handR = {18, -22};
    if (since < 0.8f || (since > 2.4f && since < 3.2f)) {
      const Vec hem = home.at(home.hem() + 3, 37);
      want.handL = reach(hem - right * 4), want.handR = reach(hem + right * 3);
    }
  }

  // The place of every joint on a chair or in bed. The pose has the rest.
  void aimSeated() {
    static const struct { float hip, high, footL, highL, footR, highR; } SEATS[] = {
        {0, 0, 0, 0, 0, 0},        {-8, 28, 23, 2, 17, 2},    {-6, 27, 41, 25, 36, 25},
        {2, 26, 15, 2, 9, 2},      {96, 30, 104, 3, 93, 3},   {82, 29, 126, 24, 125, 22},
        {100, 28, 145, 23, 145, 22}};
    const auto &s = SEATS[seat];
    const float u = seat <= RECLINED ? home.chair() : seat == AT_TABLE ? home.seat() : home.bed();
    aimUpperBody(home.at(u + s.hip, s.high + bounce), home.right(), home.up());
    const float wag = seat == RECLINED ? 2.5f * sinf(since * 2.6f) : 0;  // to the music
    target[FOOT_L] = home.at(u + s.footL + wag, s.highL);
    target[FOOT_R] = home.at(u + s.footR - wag, s.highR);
    const float way = seat == ON_BED ? 0.4f : 1;
    target[KNEE_L] = bend(target[HIP], target[FOOT_L], LEG, way);
    target[KNEE_R] = bend(target[HIP], target[FOOT_R], LEG, way);
  }

  void settle(float dt) {
    if (seat != STANDING) aimSeated();
    if (settling >= 1) return;
    settling = fminf(1, settling + dt / 0.85f);
    const float t = smooth(settling);
    for (int j = 0; j < JOINTS; j++) target[j] = mix(risen[j], target[j], t);
    if (seat == RECLINED || seat == PROPPED_UP || seat == LYING) return;
    // Whoever sits down or gets up leans forward.
    const Vec over = toScreen({turn * 11, -3}) * sinf(settling * 3.14159f);
    for (Joint j : {HEAD, NECK, ELBOW_L, HAND_L, ELBOW_R, HAND_R}) target[j] += over * (j == HEAD ? 1.4f : 1);
  }

  // -------------------------------------------------------------------------------------------
  // Senses and behaviour

  void sense(float dt, Vec pull) {
    quick += (pull - quick) * fminf(1, dt / 0.06f);
    slow += (pull - slow) * fminf(1, dt / 0.35f);
    upset = length(quick - slow);
    const float g = length(slow);
    weightless = g < 0.22f ? weightless + dt : 0;
    if (g > 0.15f) {
      down = slow * (1 / g);
      up = down * -1;
      right = {down.y, -down.x};
    }
  }

  bool onFeet() const { return doing >= GET_UP && doing <= FLAIL; }

  // Where something falling from here would land, for a foot.
  static Vec ground(Vec from, Vec dir) {
    constexpr float EDGE = LIMB_R;
    from = {clamp(from.x, EDGE, SCREEN_W - EDGE), clamp(from.y, EDGE, SCREEN_H - EDGE)};
    float t = 1000;
    if (dir.x > 0.001f) t = fminf(t, (SCREEN_W - EDGE - from.x) / dir.x);
    if (dir.x < -0.001f) t = fminf(t, (EDGE - from.x) / dir.x);
    if (dir.y > 0.001f) t = fminf(t, (SCREEN_H - EDGE - from.y) / dir.y);
    if (dir.y < -0.001f) t = fminf(t, (EDGE - from.y) / dir.y);
    return from + dir * t;
  }

  void think(float dt) {
    if (asked) wish = asked, asked = busyWith = NO_TRICK, patience = 15;
    patience -= dt;
    if (busyWith) {
      if (doing == FLAIL || doing == TUMBLE) wish = busyWith, busyWith = NO_TRICK;  // once more
      else if (doing != trickAs || cast) busyWith = NO_TRICK;
    }
    if (wish && patience < 0) wish = NO_TRICK;
    if (wish && grant(wish)) {
      if (wish != THROW_SOMETHING && wish != TRIP_HIM) busyWith = wish, trickAs = doing;
      wish = NO_TRICK;
    }
    since += dt;
    staged += dt;
    bumped -= dt;
    blink -= dt;
    if (blink < -0.12f) {
      blink = random(1.5f, 4);
      glance = random(0, 1) < 0.5f ? 0 : random(-0.8f, 0.8f);
    }
    const float speed = length(body[HIP].p - body[HIP].was) * 118;
    calm = upset < 0.16f && speed < 45 ? calm + dt : 0;

    if (weightless > 0.6f && doing != FLOAT) start(FLOAT);
    if (onFeet() && upset > 0.62f) fall();
    if (seat != STANDING && !home.fits(up)) fall();  // out of his bed
    facing = 0;
    errand = false;
    hop = bounce = 0;
    face = PLAIN;
    tools[0].wanted = tools[1].wanted = NOTHING;

    Pose want = {0.985f, 0, {-10, -31}, {10, -31}, 0, 0};
    float muscle = 1;
    Vec look = {0, 0};
    // Each arm goes with the leg on the other side.
    auto stride = [&](float way, float swing, float lean) {
      swing *= clamp(dot(foot[1].at - foot[0].at, right) / (2 * STEP), -1, 1) * fabsf(turn);
      const float side = 9 * (1 - fabsf(turn)), high = -31 + 0.22f * fabsf(swing);
      want.hip = 1;
      want.lean = lean * way;
      want.nod = -0.5f * lean * way + 0.03f * sinf(swing * 0.2f);
      want.handL = {-side + swing + 2 * way, high + 0.15f * swing * way};
      want.handR = {side - swing + 2 * way, high - 0.15f * swing * way};
      look = {way, 0};
    };

    switch (doing) {
      case TUMBLE:
        muscle = 0;
        quiet = upset < 0.16f ? quiet + dt : 0;
        if (calm > 0.45f || quiet > 3) start(DAZED);  // enough, even if things still roll over him
        break;

      case DAZED:
        muscle = 0;
        if (upset > 0.3f) start(TUMBLE);
        else if (since > (offended > 1 ? 1.3f : 0.5f)) {
          start(GET_UP);
          center = body[HIP].p;
          walking = turn = 0;
          tall = 14;
          foot[0] = {body[FOOT_L].p, body[FOOT_L].p, 1};
          foot[1] = {body[FOOT_R].p, body[FOOT_R].p, 1};
        }
        break;

      case GET_UP:  // on his hands first, then a wobbly rise
        if (since < 0.9f) {
          want = {0.4f, 0.75f, {2, -33}, {18, -31}, 0.2f + 0.22f * sinf(since * 21) * clamp(2 - since * 3, 0, 1), 0};  // shakes his head
          muscle = 0.12f + since * 0.5f;
        } else {
          const float t = (since - 0.9f) / 1.1f;
          want.hip = 0.45f + 0.5f * t;
          want.lean = 0.5f * (1 - t) + 0.12f * sinf(since * 13);
          want.handL = {-20, -14 + 9 * sinf(since * 13)};
          want.handR = {20, -14 - 9 * sinf(since * 13)};
          muscle = 0.55f + 0.45f * t;
          if (t >= 1) start(offended > 1 ? DUST_OFF : IDLE);
        }
        look = {0, -1};
        break;

      case DUST_OFF: {  // chest first, then the trousers
        const float s = sinf(since * 15);
        if (since < 1.1f) {
          want.handL = {5 + 3 * s, -13 + 7 * s};
          want.handR = {-5 + 3 * s, -17 - 7 * s};
          want.nod = 0.12f;
        } else {
          want.hip = 0.86f;
          want.lean = 0.42f;
          want.handL = {-7, -33 + 5 * s};
          want.handR = {7, -33 - 5 * s};
          want.nod = 0.25f;
        }
        look = {0.3f, -1};
        if (fabsf(s) > 0.93f)
          puff(body[s > 0 ? HAND_L : HAND_R].p, toScreen({random(-35, 35), random(0, 30)}));
        if (since > 2.3f) start(SHAKE_FIST);
        break;
      }

      case SHAKE_FIST:  // at whoever is watching
        want.handR = {25 + 2 * sinf(since * 21), 11 + 8 * sinf(since * 21)};
        want.handL = {-12, -23};
        want.lean = 0.05f * sinf(since * 10);
        want.sway = 2 * sinf(since * 10);
        want.hip = 0.985f - 0.03f * fabsf(sinf(since * 10));
        if (since > 2.6f) {
          offended = 0;
          start(IDLE);
        }
        break;

      case IDLE:
        want.hip = 0.985f + 0.008f * sinf(time * 2.4f);
        want.sway = 2.4f * sinf(time * 0.7f);  // from one leg to the other
        want.lean = want.sway * -0.013f;
        want.nod = want.sway * 0.016f + 0.05f * glance;
        want.handL.y += sinf(time * 2.4f);
        want.handR.y += sinf(time * 2.4f);
        look = {glance, 0};
        if (since > 1.6f) {
          const float r = random(0, 1);
          if (offended > 0) start(SHAKE_FIST);
          else if ((home.room != House::OUTSIDE || outing < 0) && random(0, 1) < 0.75f && keepHouse()) break;
          else if (r < (home.room == House::OUTSIDE ? 0.5f : 0.15f) && play()) break;
          else if (r < 0.7f && level && walkTo(random(36 - roomL, roomR - 36))) break;
          else start(r < 0.79f ? LOOK : r < 0.86f ? WAVE : r < 0.92f ? SCRATCH : r < 0.96f ? TAP : STRETCH);
        }
        break;

      case WALK: {
        const float left = dot(goal - center, right);
        stride(left > 0 ? 1 : -1, 15, 0.05f);
        if (fabsf(left) < 2 || !level || (left > 0 ? roomR : roomL) < 28) start(wantBall && hasBall ? SOCCER : IDLE);
        break;
      }

      case LOOK:  // is something about to hit me?
        look = {since < 0.9f ? -1.0f : since < 1.9f ? 1.0f : 0.0f, 0};
        want.nod = 0.1f * look.x;
        want.lean = 0.06f * look.x;
        if (since > 2.4f) start(IDLE);
        break;

      case STRETCH: {  // slowly up on his toes, with a yawn, and down again
        const float t = smooth(since / 0.8f) * smooth((2.7f - since) / 0.6f), bow = 0.15f * sinf(since * 2.6f);
        want.handL = mix({-10, -31}, {-20 + 50 * bow, 26}, t);
        want.handR = mix({10, -31}, {20 + 50 * bow, 26}, t);
        want.hip = 0.985f + 0.015f * t;
        want.lean = bow * t;
        want.nod = -0.5f * bow * t;
        look = {0, 0.8f * t};
        if (since > 0.4f && since < 2.1f) face = YAWNS;
        if (since > 2.8f) start(IDLE);
        break;
      }

      case CHEER: {  // three jumps for joy
        const float t = since - 0.6f * floorf(since / 0.6f), air = (t - 0.18f) / 0.34f;
        face = LAUGHS;
        look = {0, 0.5f};
        if (since > 1.8f) {
          want.handL = {-22, 22}, want.handR = {22, 22};
          if (since > 2.3f) start(IDLE);
        } else if (air < 0) {  // down first, to get up
          want.hip = 0.84f;
          want.handL = {-17, -18}, want.handR = {17, -18};
        } else if (air < 1) {
          hop = 15 * 4 * air * (1 - air);
          want.hip = 1;
          want.handL = {-21, 25}, want.handR = {21, 25};
        } else {
          want.hip = 0.88f;
          want.handL = {-24, 12}, want.handR = {24, 12};
        }
        break;
      }

      case WAVE:  // to whoever is watching
        want.handR = {21 + 7 * sinf(since * 13), 21 - 2 * fabsf(sinf(since * 13))};
        want.sway = -2;
        want.lean = 0.05f;
        want.nod = 0.12f + 0.05f * sinf(since * 6.5f);
        face = LAUGHS;
        if (since > 1.9f) start(IDLE);
        break;

      case SCRATCH:  // now what was it?
        want.handR = {8 + 3 * sinf(since * 19), 32};
        want.handL = {-12, -23};
        want.nod = -0.14f;
        want.sway = 2;
        look = {-0.7f, 0.8f};
        if (since > 2.1f) start(IDLE);
        break;

      case TAP:  // hands on his hips, waiting
        want.handL = {-12, -23};
        want.handR = {12, -23};
        want.sway = -2.5f;
        want.lean = 0.03f;
        want.nod = -0.06f + 0.05f * sinf(since * 8);
        look = {glance, 0.3f};
        if (since > 2.5f) start(IDLE);
        break;

      case WAND: {
        const Vec tip = wandTip();
        Vec &hand = side > 0 ? want.handR : want.handL, &other = side > 0 ? want.handL : want.handR;
        const float done = spell == FIREWORKS ? 5.2f : spell == BUTTERFLIES ? 4.4f : 3.9f;
        look = {side * 0.7f, 0.6f};
        Vec point = {side * 0.5f, 0.87f};
        if (since < 0.3f) {  // out of his sleeve
          hand = {side * 8.0f, -24};
        } else if (since < 1.7f) {  // round and round, while he sways along
          const float a = since * 9;
          hand = {side * (19 + 6 * cosf(a)), 14 + 7 * sinf(a)};
          point = {side * (0.5f + 0.35f * cosf(a - 0.8f)), 0.87f + 0.3f * sinf(a - 0.8f)};
          want.sway = side * 2 * cosf(a);
          want.lean = side * 0.03f * sinf(a);
          other = {side * -17.0f, -20};
        } else if (since < 1.95f) {  // winds up
          hand = {side * 6.0f, 25};
          point = {side * -0.5f, 0.87f};
          want.lean = -0.13f * side;
          want.hip = 0.94f;
          other = {side * -20.0f, -12};
        } else if (since < done) {
          hand = aims() ? Vec{side * 31.0f, 2} : Vec{side * 17.0f, 26};
          point = aims() ? Vec{side * 0.95f, 0.3f} : Vec{side * 0.2f, 0.98f};
          want.lean = (aims() ? 0.1f : -0.05f) * side;
          want.sway = aims() ? side * 3 : 0;
          other = {side * -22.0f, -14};
          if (!aims()) look = {side * 0.4f, 1};
        } else if (since < done + 0.7f) {  // ta-da
          hand = {side * 24.0f, 21};
          other = {side * -24.0f, 21};
          face = LAUGHS;
        } else {  // and a bow
          want.lean = 0.55f * side;
          want.nod = 0.3f * side;
          want.hip = 0.95f;
          hand = {side * 7.0f, -17};
          other = {side * -27.0f, 6};
          look = {0, -1};
        }
        if (since < done + 0.6f) hold(side > 0, WAND_, point);
        nextSpark -= dt;
        if (since > 0.4f && since < 2.2f && nextSpark < 0) sparks(tip, 1, 26, shade(hue++)), nextSpark = 0.045f;
        if (since > 2.05f && !cast) conjure(tip);
        if (cast && since < done && nextSpark < 0) keepConjuring(tip);
        if (charmed >= 0) {
          look = watch(things[charmed].center());
          if (since > done) charmed = -1;
        }
        if (since > done + 1.5f) start(IDLE);
        break;
      }

      case BUBBLES: {  // dip, blow, and once more
        Vec &hand = side > 0 ? want.handR : want.handL, &other = side > 0 ? want.handL : want.handR;
        const float t = since < 3 ? since : since - 3;
        other = {side * 7.0f, -20};  // the bottle
        look = {(float)side, 0};
        Vec point = {side * 0.1f, 1};
        if (t < 0.75f) {  // the ring goes in
          point = {side * 0.25f, -1};
          hand = {side * 10.0f, -1 - 5 * sinf(clamp(t - 0.25f, 0, 0.5f) * 6.2832f)};
          look.y = -1;
          want.nod = 0.12f * side;
        } else {
          hand = {side * 23.0f, 2};
          if (t < 1.05f) want.lean = -0.1f * side, want.nod = -0.1f * side, want.hip = 1;  // a deep breath
          else if (t < 2.5f) want.lean = 0.09f * side, want.nod = 0.06f * side;
          else face = LAUGHS, look.y = 0.7f;
        }
        if (since < 6.1f) hold(side > 0, RING, point), hold(side < 0, BOTTLE);
        nextSpark -= dt;
        if (blowing() && nextSpark < 0) {
          for (Bubble &b : bubbles)
            if (b.r <= 0) {
              b = {wandTip(), toScreen({side * random(35, 130), random(-25, 45)}), blown, random(4, 9)};
              break;
            }
          nextSpark = blowTime = random(0.18f, 0.36f);
          blown = random(2.5f, 8);
        }
        if (since > 6.3f) start(IDLE);
        break;
      }

      case SOCCER:
        if (!hasBall || dog.carrying) {
          start(hasBall ? CHASE : IDLE);
          break;
        }
        // His weight is on the other leg, and his arms keep him in balance.
        want.sway = (lift[0] - lift[1]) * 3.5f;
        want.lean = (lift[0] - lift[1]) * 0.07f;
        want.hip = 0.985f - 0.03f * fmaxf(0, 1 - sinceKick * 5);
        want.handL = {-18 - 6 * lift[1], -23 + 13 * lift[1]};
        want.handR = {18 + 6 * lift[0], -23 + 13 * lift[0]};
        look = watch(soccer.center());
        juggle(dt);
        break;

      case PADDLE: {
        Vec &hand = side > 0 ? want.handR : want.handL;
        const float was = beat;
        if (beat < beats) beat += dt / fmaxf(0.36f, 0.62f - 0.02f * beat);  // faster and faster
        else beat += dt / 0.6f;
        const float part = beat - (int)beat, out = sinf(part * 3.14159f);
        hand = {side * (20 + 7 * cosf(part * 6.2832f)), -11 + 2 * sinf(part * 6.2832f)};
        (side > 0 ? want.handL : want.handR) = {side * -15.0f, -22 - 3 * out};
        want.hip = 0.975f - 0.03f * cosf(part * 6.2832f);  // with a spring in his knees
        want.sway = side * 1.5f * cosf(part * 6.2832f);
        want.nod = side * 0.05f * cosf(part * 6.2832f);
        if (beat < beats + 1) hold(side > 0, PADDLE_, {side * 0.18f * cosf(part * 6.2832f), 1});
        const Vec from = paddle();
        if (beat < beats) {
          paddled = from + toScreen({side * (4 + 36 * out), 8 * out});
          if ((int)beat != (int)was) sparks(from, 2, 40, WHITE);
        } else if (missed && beat < beats + 1) {  // it comes back too high
          const Vec far = from + toScreen({side * 40.0f, 14});
          paddled = part < 0.5f ? mix(from, far, sinf(part * 3.14159f))
                                : mix(far, body[HEAD].p + toScreen({side * HEAD_R, 3}), part * 2 - 1);
        } else if (missed) {
          missed = false;
          body[HEAD].push(right * (side * -2.2f));
          sparks(paddled, 5, 70, THING + 1);
          offended = fmaxf(offended, 1);
          start(FLAIL);
        } else {
          paddled = from + toScreen({side * 2.0f, -14});
          if (beat > beats + 1) start(CHEER);
        }
        look = {(float)side, -0.3f};
        break;
      }

      case CHASE: {  // give it back!
        const float left = dot(goal - center, right), way = left > 0 ? 1 : -1;
        const bool waits = dog.doing == Dog::RETURN || dog.doing == Dog::LEAVE;
        goal = waits ? center : center + right * clamp(dot(dog.chest.p - center, right), 30 - roomL, roomR - 30);
        want.hip = 1;
        want.lean = waits ? 0 : 0.13f * way;
        if (waits) want.handL = {-13, -23}, want.handR = {13, -23};
        else want.handL = {way * 31, -4 + 7 * sinf(since * 15)}, want.handR = {way * 31, -4 - 7 * sinf(since * 15)};
        look = watch(dog.chest.p);
        if (!dog.carrying || !level || since > 20) start(IDLE);
        break;
      }

      case PET: {  // down to its head
        const Vec to = dogHead() + dog.off * 5 - target[NECK];
        want.hip = 0.72f;
        want.lean = 0.72f * side;
        want.nod = 0.1f * side;
        (side > 0 ? want.handR : want.handL) = {dot(to, right) + 3 * sinf(since * 9), dot(to, up)};
        (side > 0 ? want.handL : want.handR) = {side * 3.0f, -29};
        look = {side * 0.6f, -1};
        nextSpark -= dt;
        if (since > 0.7f && nextSpark < 0) {
          puff(dogHead() + up * 10, up * 34 + right * random(-14, 14));
          lastPuff().kind = Puff::HEART;
          nextSpark = 0.38f;
        }
        if (since > 0.5f) face = BLISS;
        if (since > 3.6f || dog.doing != Dog::SIT) start(IDLE);
        break;
      }

      case GO: {  // through as many doors as it takes
        const bool there = home.room == planRoom;
        const float by = there ? place() - home.along(center) : planRoom > home.room ? 60 : -60, way = by > 0 ? 1 : -1;
        goal = center + right * by;
        stride(way, 17, 0.07f);
        if (carrying) want.handL = {way * 21, -14}, want.handR = {way * 27, -14}, want.lean = 0, look.y = -0.4f;
        if (home.moving()) break;
        if (!level || !home.fits(up) || since > 60) start(IDLE);
        else if (there && fabsf(by) < 3) arrive();
        else if (!there && (way > 0 ? roomR : roomL) < 34) home.go(way);
        break;
      }

      case READ: {  // until the lamp goes out
        facing = 1;
        constexpr float OUT = 17;  // when he puts the book away
        intoBed(want, look);
        if (since > 17.6f) home.use.fold = true;  // out again
        sit(since < 0.75f ? STANDING : since < 1.6f || (since > 18 && home.turnedDown()) ? ON_BED : PROPPED_UP);
        const bool reading = since > 3.4f && since < OUT;
        const Vec lamp = home.at(home.bed() + 20, 46);
        home.use.lamp = since > 2.7f && since < OUT + 0.45f;
        home.use.dim = home.use.lamp ? 0.75f : 0;
        home.use.recline = seat == PROPPED_UP;
        if (seat == PROPPED_UP) {
          want.lean = -0.72f;
          want.nod = 0.42f;
          if (fabsf(since - 2.65f) < 0.3f || fabsf(since - OUT - 0.35f) < 0.3f) want.handL = reach(lamp), look = {-0.9f, 0};  // the switch
        }
        if (reading) {
          const float breath = sinf(since * 1.6f), page = pageTurn();
          want.handL = {11, -5 + 0.7f * breath};
          want.handR = {31, -5 + 0.7f * breath};
          hold(0, BOOK, {0.02f * breath, 1});
          if (page > 0) want.handR = {21 + 10 * cosf(page * 3.14159f), -3 + 9 * sinf(page * 3.14159f)};
          const float line = since * 0.9f - floorf(since * 0.9f);
          look = {0.55f + 0.45f * line, -0.6f - 0.15f * sinf(since * 0.45f)};  // along the lines
          if (since > 8.3f && since < 10) face = LAUGHS, want.nod += 0.06f * sinf(since * 24), want.lean += 0.015f * sinf(since * 24);
          if (since > 13.6f && since < 15.4f) {  // it gets late
            face = YAWNS;
            want.nod = 0.15f;
            if (page <= 0) want.handR = {19, 9};
          }
        }
        if (since > 16.4f && since < 16.5f && random(0, 1) < 0.05f) {  // too tired to get up
          did = NAP;
          start(NAP);
          since = 2.6f;
        }
        if (seat == ON_BED && since > 18 && settling >= 1) start(IDLE);
        break;
      }

      case NAP: {
        facing = 1;
        intoBed(want, look);
        if (since > 18) home.use.fold = true;
        sit(since < 0.75f ? STANDING : since < 1.6f || (since > 18 && home.turnedDown()) ? ON_BED : since < 2.75f || since > 16.2f ? PROPPED_UP : LYING);
        home.use.dim = since > 3 && since < 16 ? 0.65f : 0;
        if (seat == LYING) {
          const bool turned = since > 10 && since < 13;  // in his sleep
          want.lean = -1.5f;
          want.nod = turned ? 0.08f : 0.3f;
          want.handL = {30, 3};
          want.handR = {turned ? 18.0f : 27.0f, 5 + 0.9f * sinf(since * 1.9f)};
          look = {0, asleep() ? 0.0f : 0.4f};
          if (since < 4.6f) face = since < 3.8f ? YAWNS : BLISS;
        } else if (seat == PROPPED_UP) {
          want.lean = -0.6f;
          want.nod = 0.35f;
          if (since > 16.2f) {  // wide awake, almost
            const float t = smooth((since - 16.5f) / 0.5f) * smooth((18 - since) / 0.4f);
            want.handL = mix({12, -20}, {-22, 24}, t);
            want.handR = mix({20, -18}, {21, 26}, t);
            face = t > 0.3f ? YAWNS : PLAIN;
          }
        }
        if (seat == ON_BED && since > 18 && settling >= 1) start(IDLE);
        break;
      }

      case WATCH: {
        facing = 1;
        sit(since < 0.3f || since > 24 ? STANDING : UPRIGHT);
        if (since > 24 && settling >= 1) start(IDLE);
        home.use.tv = since > 1.7f && since < 23.4f;
        home.use.dim = home.use.tv ? 0.55f : 0;
        if (seat == STANDING) break;
        const float t = home.shown();
        want.lean = -0.1f;
        look = {1, -0.15f};
        want.handL = {13, -25};
        want.handR = {16, -22};
        const bool remote = since > 0.9f && since < 2.2f;
        const bool off = since > 22.8f;
        if (remote || off) {
          want.handR = {27, -5 + (fabsf(since - (off ? 23.4f : 1.7f)) < 0.12f ? -2.5f : 0)};  // click
          hold(1, REMOTE, {0.35f, 1});
        }
        if (since < 2.2f || off) break;
        const Vec lap = reach(home.at(home.chair() + 9, 37));
        want.handL = lap;
        hold(0, POPCORN);
        if (!home.exciting()) {  // a handful, up it goes, and chew
          const float bite = since * 0.62f - floorf(since * 0.62f), up = smooth(bite * 5) * smooth((0.45f - bite) * 7);
          want.handR = mix(lap + Vec{1, 8}, reach(mouth()), up);
          face = bite > 0.36f && bite < 0.95f ? CHEWS : PLAIN;
          if (home.programme() == House::DANCE) want.nod = 0.09f * sinf(t * 6), want.lean += 0.03f * sinf(t * 6);
          if (home.programme() == House::STORM && t > 2.8f) want.lean = 0.12f, look.y = 0.1f;  // on the edge of his seat
          nextSpark = 0;
        } else if (home.programme() == House::SOCCER_MATCH) {  // it's in!
          const float jump = fabsf(sinf(t * 9));
          want.handL = {-15, 27 + 2 * jump};
          want.handR = {21, 25 + 3 * jump};
          want.lean = 0.03f;
          home.use.recline = 0;
          bounce = 5 * jump;
          face = LAUGHS;
          hold(0, POPCORN, {-0.25f * jump, 1});
          if (nextSpark <= 0) popcorn(8), nextSpark = 9;
        } else if (home.programme() == House::STORM) {  // he can hardly watch
          want.lean = -0.24f + 0.012f * sinf(since * 40);
          want.handR = reach(mouth()) + Vec{2, -2};
          face = GASPS;
          if (nextSpark <= 0) popcorn(3), nextSpark = 9;
        } else {  // he dances along
          const float beat = sinf(t * 6);
          want.lean = 0.09f * beat;
          want.nod = -0.12f * beat;
          want.handR = {20 + 4 * beat, 12 + 8 * beat};
          want.handL = lap + Vec{0, 3 + 3 * beat};
          face = LAUGHS;
        }
        break;
      }

      case RELAX: {
        facing = 1;
        const bool back = since > 1.5f && since < 17.5f;
        sit(since < 0.3f || since > 18.7f ? STANDING : back ? RECLINED : UPRIGHT);
        if (since > 18.7f && settling >= 1) start(IDLE);
        home.use.recline = back;
        if (seat == STANDING) break;
        const float beat = sinf(since * 2.6f), cycle = since / 5.2f - floorf(since / 5.2f);
        want.lean = back ? -0.62f : -0.1f;
        want.nod = (back ? 0.25f : 0) + 0.05f * beat;  // to the music
        want.handL = back && since > 10 ? Vec{-13, 14} : Vec{10, -27};  // later on behind his head
        // A sip now and then, and how good that is
        const float sip = back ? smooth(cycle * 7) * smooth((0.36f - cycle) * 7) : 0;
        want.handR = mix({24, -15 + 0.8f * beat}, reach(mouth()) + Vec{3, -5}, sip);
        if (since > 1 && since < 18.2f) hold(1, MUG, {-0.6f * sip, 1});
        look = {0.5f, 0.3f - 0.8f * sip};
        if (back && cycle > 0.4f) face = BLISS;
        break;
      }

      case COOK: {
        const float st = home.stove(), at = home.board();
        nextSpark -= dt;
        if (!level) {
          start(IDLE);
          break;
        }
        if (stage == 0) {  // what is there?
          facing = -1;
          if (since < 0.05f) home.dish = (int)random(0, 2.99f);
          home.use.fridge = staged > 0.6f && staged < 2.2f;
          const Vec handle = home.at(home.fridge() + 27 - 22 * (staged > 0.6f && staged < 1 ? (staged - 0.6f) * 2.5f : 0), 56);
          if (staged < 1) want.handL = reach(handle), want.lean = -0.08f;
          else if (staged < 1.7f) want.handL = reach(home.at(home.fridge() + 24, 48)), want.lean = -0.16f, want.nod = -0.1f;
          else want.handL = {-17, -14};
          if (staged > 1.45f) hold(0, CARROT, {-0.5f, 0.9f});
          look = {-0.9f, staged < 1.7f ? -0.5f : 0};
          if (staged > 1.9f) face = LAUGHS;
          if (staged > 2.5f) nextStage();
        } else if (stage == 1) {  // to the worktop with it
          const float by = st - 34 - home.along(center);
          errand = true;
          goal = center + right * by;
          stride(by > 0 ? 1 : -1, 17, 0.07f);
          want.handL = {15, -13};
          hold(0, CARROT, {0.5f, 0.9f});
          if (fabsf(by) < 3 || staged > 8) nextStage();
        } else if (stage == 2) {  // chop, chop
          facing = -1;
          look = {-0.9f, -0.9f};
          const float t = staged - 1.1f, cut = clamp(t / 2.6f, 0, 1);
          want.lean = -0.1f;
          want.handR = reach(home.at(at + 13, 53));
          if (staged < 0.6f) {
            want.handL = reach(home.at(at, 54));
            if (staged < 0.45f) hold(0, CARROT, {-1, 0.1f});
          } else {
            const float chop = fabsf(sinf(staged * 13));
            want.handL = reach(home.at(at + 1 - 5 * cut, 53 + 7 * chop));
            hold(0, KNIFE, {-0.97f, 0.12f + 0.25f * chop});
            want.nod = -0.02f * chop;
            if (t > 0 && cut < 1 && nextSpark < 0) sparks(home.at(at - 3, 51), 1, 45, random(0, 1) < 0.35f ? LEAF : THING + 4), nextSpark = 0.16f;
          }
          home.use.carrot = staged < 0.45f ? 0 : 1 - cut;
          home.use.chips = cut;
          if (staged > 3.9f) nextStage();
        } else if (stage == 3) {  // into the pan, and up in the air
          const Vec pan = home.at(st, 60);
          home.use.burner = true;
          home.use.food = smooth((staged - 0.7f) * 3);
          home.use.chips = staged < 0.2f ? 1 : 0;
          facing = staged < 0.25f ? -1 : 1;
          if (staged < 0.75f) {
            want.handL = staged < 0.25f ? reach(home.at(at, 54)) : reach(pan);
            if (staged > 0.12f && staged < 0.65f) hold(0, CHIPS);
          } else {
            want.handL = {-10, -24};
          }
          toss();
          want.handR = reach(home.at(st - 21 + home.use.pan.x, 54 + home.use.pan.y));
          want.hip = 0.985f - 0.02f * clamp(-home.use.pan.y, 0, 2);
          look = {0.9f, home.use.toss > 0 ? 0.6f * home.use.toss : -0.8f};
          want.nod = home.use.toss > 0 ? -0.08f : 0.03f;
          if (home.use.toss > 0) face = LAUGHS;
          if (nextSpark < 0) puff(pan + right * random(-6, 6), up * random(25, 45)), nextSpark = staged < 1.2f ? 0.08f : 0.26f;
          if (staged > 5.8f) nextStage();
        } else {  // onto a plate from the cupboard
          facing = 1;
          const Vec shelf = home.at(st - 60, 108);
          carrying = staged > 0.5f;
          if (staged < 0.05f) meal = 0;
          want.handL = staged < 0.55f ? reach(shelf) : Vec{17, -10};
          want.handR = staged < 1.9f ? reach(home.at(st - 21, 54 + home.use.pan.y)) : Vec{27, -14};
          const float fly = (staged - 1.1f) / 0.6f;
          home.use.food = fly < 0;
          home.use.pan = {0, fly > -0.4f && fly < 0 ? -2.0f : fly >= 0 && fly < 0.6f ? 10 * sinf(fly * 5.236f) : 0};
          if (fly >= 1 && meal == 0) meal = 1, sparks(tray(), 4, 40, WHITE);
          look = staged < 0.55f ? Vec{-0.5f, 0.9f} : Vec{0.8f, fly > 0 && fly < 1 ? 0.4f : -0.4f};
          if (staged > 1.8f) face = LAUGHS;
          if (staged > 2.5f && !setOff(EAT)) carrying = false, start(IDLE);
        }
        break;
      }

      case EAT: {
        facing = 1;
        sit(since < 0.35f ? STANDING : AT_TABLE);
        home.use.chair = true;
        const Vec plate = home.at(home.table() - 22, 48);
        const float bites = clamp((since - 1.9f) / 1.7f, 0, 6), part = bites - floorf(bites);
        want.lean = 0.06f;
        if (carrying) {  // it goes on the table when he sits
          want.handL = seat == AT_TABLE ? reach(plate - right * 3) : Vec{21, -14};
          want.handR = seat == AT_TABLE ? reach(plate + right * 3) : Vec{27, -14};
          look = {0.8f, -0.6f};
          if (since > 1.35f) carrying = false, home.served = 1;
          break;
        }
        home.served = bites < 6 ? 1 - floorf(bites) / 6.5f : 0.01f;
        want.handL = reach(home.at(home.table() - 34, 46));
        if (since < 1.9f) {
          want.handR = {20, -4};
          look = {0.8f, -0.7f};
          hold(1, FORK, {0.6f, -0.8f});
          face = LAUGHS;
        } else if (bites < 6) {  // down to the plate, up to his mouth, and chew
          const float up = smooth((part - 0.24f) * 5) * smooth((0.72f - part) * 6), dig = part < 0.24f ? sinf(part * 13.09f) : 0;
          want.handR = mix(reach(plate) + Vec{-3, 9 - 4 * dig}, reach(mouth()) + Vec{7, -2}, up);
          want.lean += 0.05f * (1 - up);
          hold(1, FORK, mix({0.45f, -0.9f}, {-0.95f, 0.3f}, up));
          look = {0.7f, -0.7f + 0.4f * up};
          face = part > 0.56f || (part < 0.2f && bites >= 1) ? CHEWS : PLAIN;
        } else {  // that was good
          want.lean = -0.12f;
          want.handL = {7, -27};
          want.handR = {11 + 2.5f * sinf(since * 8), -23 + 3 * cosf(since * 8)};
          look = {0.4f, 0.4f};
          face = since < 13 ? CHEWS : BLISS;
        }
        if (since > 14.6f) start(IDLE);
        break;
      }

      case CLEAN: {  // here and there with the feather duster, then along the floor with a broom
        nextSpark -= dt;
        if (!level) {
          start(IDLE);
          break;
        }
        const House::Spot spot = home.dusty(stage >= 2);
        const float here = home.along(center);
        const int way = spot.u > spot.from ? 1 : -1;
        Vec &hand = way > 0 ? want.handR : want.handL, &other = way > 0 ? want.handL : want.handR;
        if (stage == 0 || stage == 2) {  // over there
          const float by = spot.from - here;
          errand = true;
          goal = center + right * by;
          stride(by > 0 ? 1 : -1, 15, 0.06f);
          if (stage == 2) hold(way > 0, DUSTER, {0.3f * way, 0.95f});
          if (fabsf(by) < 3 || staged > 8) nextStage();
        } else if (stage == 1 || stage == 3) {
          side = way;
          facing = 0.6f * way;
          const Vec at = home.at(spot.u + 6 * sinf(staged * 11), spot.v + 2.5f * cosf(staged * 22));
          Vec to = reach(at);
          to = to * (1 / (length(to) + 0.01f));
          hold(way > 0, DUSTER, to + Vec{0.35f * cosf(staged * 11), 0});
          hand = reach(at) - to * 15;
          other = {way * -12.0f, -23};
          want.lean = 0.09f * way;
          want.hip = spot.v > 100 ? 1 : 0.97f;
          want.nod = 0.04f * sinf(staged * 11);
          look = watch(at);
          if (staged > 0.35f && staged < 2 && nextSpark < 0) puff(at, up * random(-26, 8) + right * random(-26, 26)), nextSpark = 0.13f;
          if (staged > 2.3f) {
            for (int k = 0; k < 4; k++) sparks(home.at(spot.u + random(-9, 9), spot.v + random(-5, 5)), 1, 16, WHITE);  // it shines
            nextStage();
            sweeping = here > home.width() / 2 ? -1 : 1;
          }
        } else if (stage == 4) {  // to the nearest corner
          const float by = home.width() / 2 - sweeping * (home.width() / 2 - 40) - here;
          errand = true;
          goal = center + right * by;
          stride(by > 0 ? 1 : -1, 15, 0.06f);
          if (fabsf(by) < 3 || staged > 8) nextStage();
        } else {
          const float left = sweeping * (home.width() / 2 - here) + home.width() / 2 - 44, s = sinf(staged * 7);
          facing = sweeping;
          errand = staged > 0.5f;
          goal = center + right * (left * sweeping);
          // The hands follow the broom, which has its brush on the floor.
          const Vec brush = home.at(here + sweeping * (27 + 9 * s), 7), n = home.right() * (sweeping * (-0.3f - 0.08f * s)) + home.up() * 0.95f;
          (sweeping > 0 ? want.handR : want.handL) = reach(brush + n * 45);
          (sweeping > 0 ? want.handL : want.handR) = reach(brush + n * 60);
          hold(sweeping > 0, BROOM, {sweeping * (-0.3f - 0.08f * s), 0.95f});
          want.lean = (0.14f + 0.03f * s) * sweeping;
          want.nod = 0.1f * sweeping;
          look = {0.7f * sweeping, -1};
          if (errand && nextSpark < 0 && s > 0.3f) puff(brush + right * (sweeping * 6), up * random(8, 26) + right * (sweeping * random(20, 50))), nextSpark = 0.1f;
          if (left < 4 || staged > 20) {
            for (int k = 0; k < 9; k++) sparks(home.at(random(20, home.width() - 20), random(8, 110)), 1, 14, k & 1 ? WHITE : SKY);
            start(TAP);  // and he is proud of it
          }
        }
        break;
      }

      case FLAIL:
        want.hip = 0.9f;
        want.lean = 0.22f * sinf(since * 11);
        want.handL = {-22 + 9 * cosf(since * 19), 6 + 17 * sinf(since * 19)};
        want.handR = {22 + 9 * cosf(since * 19 + 2), 6 + 17 * sinf(since * 19 + 2)};
        muscle = 0.6f;
        if (since > 0.7f && upset < 0.2f) start(IDLE);
        break;

      case FLOAT:
        muscle = 0.16f;
        if (weightless == 0 && length(slow) > 0.3f) start(TUMBLE);
        break;
    }

    if (onFeet() && doing != GET_UP && doing != FLAIL && upset > 0.24f) start(FLAIL);
    if (thrown >= 0) look = watch(things[thrown].center());
    else if (flying >= 0) look = watch(things[flying].center());

    const float ease = fminf(1, dt * 14);
    pose.hip += (want.hip - pose.hip) * ease;
    pose.lean += (want.lean - pose.lean) * ease;
    pose.nod += (want.nod - pose.nod) * ease;
    pose.sway += (want.sway - pose.sway) * ease * 0.6f;
    pose.handL += (want.handL - pose.handL) * (ease * 1.6f);
    pose.handR += (want.handR - pose.handR) * (ease * 1.6f);
    gaze += (look - gaze) * ease;
    strength += (muscle - strength) * fminf(1, dt * (muscle < strength ? 40 : 8));

    if (doing == FLOAT) aimFloating();
    else if (onFeet()) aimStanding(dt), settle(dt);
    pester(dt);
  }

  // -------------------------------------------------------------------------------------------
  // Toys

  // Take out a toy. Returns false if there is no room for it.
  bool play() {
    static const Doing TOYS[5] = {WAND, BUBBLES, SOCCER, PADDLE, WAND};  // magic is the most fun
    Doing toy = TOYS[(int)random(0, 4.99f)];
    if (toy == played) toy = toy == PADDLE ? WAND : (Doing)(toy + 1);
    if (hasBall && random(0, 1) < 0.4f) toy = SOCCER;  // it is still lying there
    return takeOut(toy);
  }

  bool takeOut(Doing toy) {
    side = roomR > roomL ? 1 : -1;
    if (toy == SOCCER) {
      if (!level || dog.carrying) return false;
      kicks = (int)random(4, 9.9f);
      if (hasBall) {
        const float by = dot(soccer.center() - center, right);
        if (fabsf(by) > 20) {
          if (!walkTo(by - (by > 0 ? 8 : -8))) goal = center + right * by, start(WALK);
          wantBall = true;
          callDog();
          return true;
        }
      } else {
        soccer = {};
        soccer.size = 7;
        soccer.corner[0].place(center + toScreen({side * 13.0f, 30}));
        hasBall = true;
        sparks(soccer.center(), 5, 50, WHITE);
      }
      kickFoot = side > 0;
    } else if (toy == PADDLE) {
      beat = 0;
      beats = (int)random(7, 13.9f);
      missed = random(0, 1) < 0.45f;
    }
    if (toy == SOCCER) callDog();
    start(toy);
    paddled = paddle();
    if (toy == WAND) {
      const int first = count > 0 ? LIFT : HAT, last = spell;
      spell = first + (int)random(0, SPELLS - first - 0.01f);
      if (spell == last && ++spell == SPELLS) spell = first;  // never the same one twice in a row
    }
    if (toy == WAND && count > 0) {  // towards whatever he is going to enchant
      cast = false;
      enchanted = (int)random(0, count - 0.01f);
      side = dot(things[enchanted].center() - center, right) > 0 ? 1 : -1;
    }
    return true;
  }

  Vec hand() const { return body[side > 0 ? HAND_R : HAND_L].p; }
  Vec paddle() const { return hand() + toScreen({side * 3.0f, 10}); }

  // The magic wand's, or the ring for blowing bubbles
  Vec wandTip() const { return hand() + toScreen(tools[side > 0].up) * (doing == BUBBLES ? 13 : 17); }

  bool blowing() const {
    const float t = since < 3 ? since : since - 3;
    return doing == BUBBLES && t > 1.05f && t < 2.5f;
  }

  // Whether he points the wand at something for this spell, instead of up
  bool aims() const { return spell <= PAINT || spell == HAT; }

  void conjure(Vec tip) {
    cast = true;
    nextSpark = 0;
    bumped = 1.5f;  // whatever happens next does not surprise him
    const int i = enchanted;
    if (spell <= TURN && (i < 0 || i >= count || i == flying || i == thrown)) spell = HAT;
    for (int k = 0; k < 6; k++) sparks(tip, 1, 70, shade(k));
    switch (spell) {
      case LIFT:
        charmed = i;
        break;
      case TURN: {  // into something else, of another size
        Thing &t = things[i];
        const Vec c = t.center();
        for (int k = 0; k < 14; k++) sparks(c, 1, 110, shade(k));
        t.box = !t.box;
        t.size = t.box ? random(8, 12.5f) : random(7, 13);
        placeThing(t, c);
        t.setSpeed(up * 1.6f);
        break;
      }
      case PAINT:
        painting = 6;
        break;
      case RAINBOW:
        rainbow = RAINBOW_TIME;
        rainbowDown = down;
        rainbowAt = ground(center + right * ((roomR - roomL) / 2), down);  // the middle of the floor
        break;
      case NOVA:
        nova = 0;
        novaAt = tip;
        for (int k = 0; k < count; k++) {
          const Vec away = things[k].center() - center;
          things[k].push(up * random(2.4f, 3.7f) + right * ((dot(away, right) > 0 ? 1 : -1) * random(0.6f, 2)));
          things[k].spin = random(-0.2f, 0.2f);
        }
        break;
      case GLOW:
        glow = random(12, 20);
        for (int k = 0; k < 16; k++) sparks(body[k % JOINTS].p, 1, 80, shade(k));
        break;
      case HAT:
        hat = random(14, 25);  // out of thin air
        for (int k = 0; k < 12; k++) sparks(body[HEAD].p + up * 20, 1, 95, shade(k));
        break;
    }
  }

  // Goes on for as long as he holds up the wand
  void keepConjuring(Vec tip) {
    nextSpark = 0.09f;
    if (spell == FIREWORKS) {
      const float room = length(ground(tip, up) - tip);
      for (Rocket &r : rockets)
        if (r.fuse <= 0) {
          const float t = random(0.4f, 0.6f), far = fminf(random(50, 150), room - 14);
          r = {tip, (up * fmaxf(far, 12) + right * clamp(random(-55, 55), 14 - roomL, roomR - 14)) * (1 / t), t, shade(hue += 3)};
          break;
        }
      nextSpark = random(0.22f, 0.42f);
    } else if (spell == BUTTERFLIES) {
      for (Butterfly &b : butterflies)
        if (b.life <= 0) {
          b = {tip, up * random(20, 60) + right * random(-60, 60), random(7, 13), shade(hue += 3)};
          break;
        }
      nextSpark = 0.24f;
    } else if (charmed >= 0) {
      sparks(things[charmed].center(), 2, 60, shade(hue++));
    } else {
      sparks(tip, 1, 40, shade(hue++));
    }
  }

  void runMagic(float dt) {
    nova += dt;
    glow = onFeet() ? glow - dt : 0;  // a fall breaks the spell
    if (rainbow > 0) {
      rainbow -= dt;
      if (upset > 0.4f || dot(down, rainbowDown) < 0.94f) rainbow = fminf(rainbow, 0.7f);  // it stays where it is
    }
    if (painting > 0) {
      painting -= dt;
      for (int i = 0; i < count; i++) coat[i] = shade(i * 3 + (int)(painting * 7)) - THING;
    }
    for (Rocket &r : rockets) {
      if (r.fuse <= 0) continue;
      r.at += r.speed * dt;
      r.fuse -= dt;
      if (random(0, 1) < 0.4f) sparks(r.at, 1, 12, DUST);
      if (r.fuse > 0) continue;
      const float shift = random(0, 1), size = random(75, 125);
      for (int k = 0; k < 15; k++) {
        const float a = (k + shift) * 0.41888f;
        puff(r.at, Vec{cosf(a), sinf(a)} * (size * (k % 3 ? 1 : 0.55f)));
        lastPuff().color = k % 3 ? r.color : (uint8_t)WHITE;
        lastPuff().kind = Puff::EMBER;
        lastPuff().life = random(0.7f, 1.15f);
      }
    }
    int n = 0;
    for (Butterfly &b : butterflies) {
      n++;
      if (b.life <= 0) continue;
      b.life -= dt;
      // They wander about, away from the edges, and a shake throws them around.
      Vec to = {sinf(time * (0.7f + n * 0.13f) + n * 2) * 45, cosf(time * (0.9f + n * 0.11f) + n) * 38};
      if (b.at.x < 16) to.x = 50;
      if (b.at.x > SCREEN_W - 16) to.x = -50;
      if (b.at.y < 16) to.y = 50;
      if (b.at.y > SCREEN_H - 16) to.y = -50;
      b.speed += (to + up * (14 * sinf(time * 9 + n)) - b.speed) * fminf(1, dt * 2.2f) + (quick - slow) * (-500 * dt);
      b.at += b.speed * dt;
      b.at = {clamp(b.at.x, 3, SCREEN_W - 3), clamp(b.at.y, 3, SCREEN_H - 3)};
      if (b.life <= 0) sparks(b.at, 5, 45, b.color);
    }
  }

  void juggle(float dt) {
    constexpr float MEET = 16;  // above the ground, where foot and ball meet
    const float floor = fminf(dot(foot[0].at, up), dot(foot[1].at, up));
    const Vec at = soccer.center();
    const float high = dot(at, up) - floor, beside = dot(at - center, right);
    const float rising = dot(soccer.speed(), up) * 118.4f;
    sinceKick += dt;

    // Raise the foot in time, and lower it again after the kick.
    const float under = rising * rising + 2 * GRAVITY * fmaxf(0, high - MEET);
    const float left = (rising + sqrtf(under)) / GRAVITY;
    lift[kickFoot] = clamp(1 - left / 0.17f, 0, 1);
    lift[1 - kickFoot] = clamp(1 - sinceKick / 0.16f, 0, 1);

    if (fabsf(beside) > 27 || since > 12) {
      start(LOOK);  // there it goes
      return;
    }
    if (rising > 0 || high > MEET || sinceKick < 0.2f) return;
    sinceKick = 0;
    soccer.spin = random(-0.12f, 0.12f);
    if (--kicks > 0) {
      const int next = 1 - kickFoot;
      const float t = random(0.6f, 0.82f);
      const Vec to = center + right * (next ? 15.0f : -15.0f) + up * (floor + MEET - dot(center, up)) - at;
      soccer.setSpeed((to * (1 / t) - quick * (GRAVITY * t / 2)) * (1 / 118.4f));
      kickFoot = next;
    } else {  // and away with it
      const int to = roomR > roomL ? 1 : -1;
      soccer.setSpeed(toScreen({to * random(170, 330), random(240, 400)}) * (1 / 118.4f));
      ballAge = 0;
      start(CHEER);
    }
  }

  // -------------------------------------------------------------------------------------------
  // The dog

  void startDog(int d, float next) {
    dog.doing = (decltype(dog.doing))d;
    dog.since = 0;
    dog.next = next;
  }

  // It hears the ball, sooner or later.
  void callDog() {
    if (random(0, 1) > 0.65f) return;
    if (dog.doing == Dog::AWAY || dog.doing == Dog::SIT) dog.next = random(1.5f, 4.5f);
    dogWants = true;
  }

  float floorLength() const { return fabsf(dog.along.x) > 0.5f ? SCREEN_W : SCREEN_H; }
  Vec floorStart() const {
    const Vec to = dog.along + dog.off;  // into the screen from that corner
    return {to.x > 0 ? 0.0f : SCREEN_W, to.y > 0 ? 0.0f : SCREEN_H};
  }
  float dogsPlace(Vec p) const { return dot(p - floorStart(), dog.along); }
  Vec dogAt(float forward, float above) const {
    return floorStart() + dog.along * (dog.u + forward * dog.facing) + dog.off * above;
  }
  Vec dogAxis() const {
    const Vec d = dog.chest.p - dog.rump.p;
    return d * (1 / (length(d) + 0.01f));
  }
  Vec dogHead() const {
    const Vec x = dogAxis();
    return dog.chest.p + x * 5 + Vec{x.y, -x.x} * (dog.facing * 7.0f);
  }
  Vec dogMouth() const {
    const Vec x = dogAxis(), ahead = dog.doing == Dog::LIMP ? x : dog.along * dog.facing;
    return dogHead() + ahead * 11 - Vec{x.y, -x.x} * (dog.facing * 3.0f);
  }

  void dropBall(Vec speed) {
    if (!dog.carrying) return;
    dog.carrying = false;
    ballAge = 0;
    sinceKick = 0;
    const Vec at = soccer.center();
    soccer.corner[0].place({clamp(at.x, soccer.size, SCREEN_W - soccer.size), clamp(at.y, soccer.size, SCREEN_H - soccer.size)});
    soccer.setSpeed(speed * (1 / 118.4f));
  }

  void dogFalls() {
    dropBall(dog.off * 60);
    startDog(Dog::LIMP, 0);
    dog.quiet = 0;
    dog.sit = dog.v = dog.high = dog.rise = 0;
  }

  void runDog(float dt) {
    dog.since += dt;
    if (dog.doing == Dog::AWAY || dog.doing == Dog::LIMP) {
      // The edge of the screen that is the floor now
      const Vec n = fabsf(down.x) > fabsf(down.y) ? Vec{down.x > 0 ? -1.0f : 1.0f, 0} : Vec{0, down.y > 0 ? -1.0f : 1.0f};
      dog.off = n;
      dog.along = {-n.y, n.x};
    }
    if (dog.doing == Dog::AWAY) {
      if (!dogWants) return;
      dog.next -= dt;
      if (dog.next > 0 || !hasBall || !level || upset > 0.2f) {
        if (!hasBall && doing != SOCCER && !wantBall) dogWants = false;
        return;
      }
      dogWants = false;
      const float w = floorLength();
      dog.facing = dogsPlace(center) > w / 2 ? 1 : -1;  // from where there is more room
      dog.u = dog.facing > 0 ? -24 : w + 24;
      dog.v = dog.high = dog.rise = dog.sit = 0;
      dog.rump.place(dogAt(-8, 12));
      dog.chest.place(dogAt(8, 12));
      startDog(Dog::FETCH, 0);
    }
    if (dog.doing == Dog::LIMP) {
      const float speed = length(dog.chest.p - dog.chest.was) * 118;
      dog.quiet = upset < 0.16f && speed < 40 && level && weightless == 0 ? dog.quiet + dt : 0;
      if (dog.quiet < 0.6f) return;
      dog.u = clamp(dogsPlace((dog.rump.p + dog.chest.p) * 0.5f), 18, floorLength() - 18);
      dog.facing = dot(dog.chest.p - dog.rump.p, dog.along) > 0 ? 1 : -1;
      startDog(Dog::SIT, random(5, 10));
    } else if (upset > 0.62f || dot(down, dog.off) > -0.8f || weightless > 0.6f) {
      return dogFalls();
    }

    const float w = floorLength(), him = dogsPlace(center);
    const float away = dog.u > him ? 1 : -1;  // which side of him it is on
    float speed = 0, look = -away;
    auto runTo = [&](float to, float most) {
      const float left = to - dog.u;
      speed = clamp(left * 7, -most, most);
      return fabsf(left) < 4;
    };
    switch (dog.doing) {
      case Dog::FETCH: {
        if (!hasBall || dog.since > 9) {
          startDog(Dog::SIT, random(4, 9));
          break;
        }
        const Vec ball = soccer.center();
        const float by = dogsPlace(ball) - dog.u, above = dot(ball - floorStart(), dog.off);
        look = by > 0 ? 1 : -1;
        runTo(dog.u + by - look * 14, 135);
        const float falling = -dot(soccer.speed(), dog.off);
        if (above > 26 && above < 75 && fabsf(by) < 30 && falling > 0 && dog.high <= 0) dog.rise = 60 + above * 3;
        if (length(ball - dogMouth()) > 13 && length(ball - dogHead()) > 13) break;
        dog.carrying = true;
        dog.dodges = (int)random(3, 6.9f);
        dog.goal = dog.u;
        startDog(Dog::TEASE, 0);
        if (doing == SOCCER || (doing >= IDLE && doing <= TAP)) start(CHASE);
        break;
      }

      case Dog::TEASE: {  // wait until he is close, then run past him
        if (fabsf(dog.u - him) < 46 && fabsf(dog.goal - dog.u) < 8) {
          if (dog.dodges-- <= 0) {
            startDog(random(0, 1) < 0.62f ? Dog::RETURN : Dog::LEAVE, 0);
            break;
          }
          dog.goal = away > 0 ? 24 : w - 24;
        }
        runTo(dog.goal, 165);
        dog.next = doing == CHASE ? 0 : dog.next + dt;  // is he not coming?
        if (dog.next > 2.5f) startDog(Dog::RETURN, 0);
        break;
      }

      case Dog::RETURN: {  // far enough from him to sit and be petted
        float to = him + away * 36;
        if (to < 20 || to > w - 20) to = him - away * 36;
        if (!runTo(clamp(to, 18, w - 18), 90) || fabsf(dog.v) > 12 || dog.facing != look) break;
        dropBall(dog.along * (-away * 12));
        startDog(Dog::SIT, random(8, 18));
        side = dot(dog.chest.p - center, right) > 0 ? 1 : -1;
        if (doing == CHASE || (doing >= IDLE && doing <= TAP)) start(PET);
        break;
      }

      case Dog::SIT:
        dog.next -= dt;
        if (dog.next > 0 || doing == PET) break;
        if (dogWants && hasBall) startDog(Dog::FETCH, 0);
        else startDog(Dog::LEAVE, 0);
        dogWants = false;
        break;

      default:  // LEAVE
        look = dog.u > w / 2 ? 1 : -1;
        if (dog.carrying) look = away;
        speed = look * 150;
        if (dog.u > -26 && dog.u < w + 26) break;
        if (dog.carrying) {
          dog.carrying = hasBall = false;
          if (doing == CHASE) {
            offended = 1;
            start(SHAKE_FIST);
          }
        }
        startDog(Dog::AWAY, 0);
        return;
    }

    dog.v += clamp(speed - dog.v, -900 * dt, 900 * dt);
    if (fabsf(dog.v) > 14) dog.facing = dog.v > 0 ? 1 : -1;
    else dog.facing = look > 0 ? 1 : -1;
    dog.u += dog.v * dt;
    dog.sit += ((dog.doing == Dog::SIT && dog.since > 0.2f ? 1 : 0) - dog.sit) * fminf(1, dt * 9);

    // Over whatever lies in the way
    for (int i = 0; i < count; i++) {
      const Vec c = things[i].center();
      const float ahead = (dogsPlace(c) - dog.u) * dog.facing, above = dot(c - floorStart(), dog.off);
      if (dog.high <= 0 && fabsf(dog.v) > 70 && ahead > 8 && ahead < 30 && above < 22) dog.rise = 235;
      const Vec d = c - (dog.rump.p + dog.chest.p) * 0.5f, v = things[i].speed();
      const float l = length(d);
      if (l > things[i].reach() + 7 || l < 0.01f || i == charmed || length(v) * 118 < 190 || dot(v, d) >= 0) continue;
      things[i].setSpeed(v - d * (1.6f * dot(v, d) / (l * l)));  // knocked over
      dogFalls();
      dog.chest.push(v * 0.5f);
      return;
    }
    if (dog.rise != 0 || dog.high > 0) {
      dog.high += dog.rise * dt;
      dog.rise -= GRAVITY * dt;
      if (dog.high <= 0) dog.high = dog.rise = 0;
    }

    // It pulls itself together after a fall. Otherwise it is exactly where it should be.
    const float bob = dog.high > 0 ? 0 : fabsf(sinf(dog.u * 0.19f)) * fminf(1.5f, fabsf(dog.v) * 0.02f);
    const float steep = clamp(dog.rise * 0.02f, -4, 4), firm = dog.doing == Dog::SIT ? fminf(1, dt * 14) : 1;
    const Vec rump = dogAt(-8 + 2 * dog.sit, 12 - 6 * dog.sit + dog.high + bob - steep);
    const Vec chest = dogAt(8 - 2 * dog.sit, 12.5f + dog.sit + dog.high + bob + steep);
    for (Point *b : {&dog.rump, &dog.chest}) {
      const Vec before = b->p;
      b->p = mix(b->p, b == &dog.rump ? rump : chest, firm);
      b->was = b->p + (before - b->p) * 0.5f;  // physics takes two steps for each of these
    }
    if (dog.carrying) soccer.corner[0].place(dogMouth()), soccer.angle += dog.v * dt * 0.02f;
  }

  void chew(float dt) {
    const bool may = (doing >= IDLE && doing <= TAP) || doing == SOCCER;
    splat -= dt;
    if (gum <= 0) {
      if (may) untilGum -= dt;
      if (untilGum > 0) return;
      gum = random(14, 24);
      untilGum = random(14, 35);
      untilBubble = random(3, 6);
    }
    gum -= dt;
    if (gumBubble > 0) {
      gumBubble += dt / 2.2f;
      const bool burst = !may || thrown >= 0 || flying >= 0;
      if (gumBubble < 1 && !burst) return;
      sparks(gumAt(), 7, 75, THING + 6);
      if (gumSize > 8.5f && !burst) splat = 1.1f;  // all over his face
      gumBubble = 0;
      untilBubble = random(5, 9);
    } else if (may && thrown < 0 && flying < 0 && (untilBubble -= dt) < 0) {
      gumBubble = 0.01f;
      gumSize = random(6.5f, 11);
      gum = fmaxf(gum, 4);
    }
  }

  float gumRadius() const { return gumSize * sqrtf(clamp(gumBubble * 1.25f, 0, 1)); }
  Vec gumAt() const {
    Vec y = body[HEAD].p - body[NECK].p;
    y = y * (1 / (length(y) + 0.01f));
    return body[HEAD].p + Vec{-y.y, y.x} * (gaze.x * 3.5f + turn * (3 + gumRadius())) - y * (6 + gumRadius() * 0.35f);
  }

  // Soap bubbles, the hat and the age of the ball
  void blowAbout(float dt) {
    if (doing != SOCCER) {
      lift[0] = lift[1] = 0;
      sinceKick += dt;
      if (hasBall && !dog.carrying && (ballAge += dt) > 40 && !wantBall) {
        hasBall = false;
        sparks(soccer.center(), 6, 60, WHITE);
      }
    }
    if (hat > 0 && ((hat -= dt) <= 0 || !onFeet())) {
      hat = 0;
      sparks(body[HEAD].p + up * 20, 6, 60, THING + 3);
    }
    int n = 0;
    for (Bubble &b : bubbles) {
      n++;
      if (b.r <= 0) continue;
      b.life -= dt;
      const Vec drift = toScreen({16 * sinf(time * 0.6f + n * 2.4f), 9 + 5 * sinf(time * 2 + n) + n % 3 * 4});
      b.speed += (drift - b.speed) * fminf(1, dt * 1.6f) + (quick - slow) * (-260 * dt);
      b.at += b.speed * dt;
      bool pop = b.life < 0 || b.at.x < b.r || b.at.y < b.r || b.at.x > SCREEN_W - b.r || b.at.y > SCREEN_H - b.r;
      for (int i = 0; i < count && !pop; i++) pop = length(things[i].center() - b.at) < things[i].reach() + b.r - 1;
      if (hasBall && length(soccer.center() - b.at) < soccer.size + b.r) pop = true;
      if (!pop) continue;
      sparks(b.at, 3, 40, THING + 7);
      b.r = 0;
    }
  }

  // Returns false if that is not worth the trouble. by: how far, to his right.
  bool walkTo(float by) {
    if (fabsf(by) < 22) return false;
    goal = center + right * by;
    start(WALK);
    return true;
  }

  void fall() {
    start(TUMBLE);
    strength = 0;
    calm = 0;
    if (offended < 1) offended = 2;
  }

  Vec watch(Vec at) const {
    const Vec d = at - body[HEAD].p;
    const float l = length(d) + 0.01f;
    return {dot(d, right) / l, dot(d, up) / l};
  }

  // Returns false if he cannot do it yet.
  bool grant(uint8_t trick) {
    if (!onFeet()) return false;
    if (trick == TRIP_HIM) {
      const float way = random(0, 1) < 0.5f ? 1 : -1;
      fall();
      body[HEAD].push(right * (5 * way));
      body[NECK].push(right * (3 * way));
      body[FOOT_L].push(right * (-5 * way) + up * 2);
      body[FOOT_R].push(right * (-5 * way) + up * 2);
      return true;
    }
    if (doing == GET_UP || doing == FLAIL || thrown >= 0 || flying >= 0) return false;
    if (trick == THROW_SOMETHING) {
      if (count > 0) {
        chooseThrow();
      } else if (!dog.carrying) {  // then it is the ball
        const int from = roomR > roomL ? 1 : -1;
        soccer = {};
        soccer.size = 7;
        soccer.corner[0].place(ground(center, right * from) + right * (-10.0f * from) + up * 20);
        const Vec to = body[HEAD].p - soccer.center();
        soccer.setSpeed((to * (1 / 0.3f) - quick * (GRAVITY * 0.15f)) * (1 / 118.4f));
        hasBall = true;
        ballAge = 0;
        sinceKick = 1;
        if (doing == SOCCER) start(LOOK);
      }
      return true;
    }
    if (doing == GET_UP) return false;
    if (home.moving() || home.turning()) return patience = fmaxf(patience, 3), false;
    if (!rise()) return false;
    offended = 0;
    if (trick >= A_SPELL && trick <= A_SPELL + PAINT && wanted > 0 && home.room != House::OUTSIDE) {  // his objects are outdoors
      if (doing != GO || planRoom != House::OUTSIDE) setOff(IDLE, House::OUTSIDE);
      patience = fmaxf(patience, 3);
      return false;
    }
    if (trick >= AT_HOME) {
      static const Doing WHAT[] = {READ, WATCH, COOK, NAP, CLEAN, RELAX, EAT};
      if (trick == GO_OUT && home.room == House::OUTSIDE) return outing = fmaxf(outing, 30), true;
      const bool can = trick == GO_OUT ? setOff(IDLE, House::OUTSIDE) : setOff(WHAT[trick - AT_HOME]);
      if (can) patience = 15;
      return can;
    }
    switch (trick) {
      case A_WALK: {
        if (!level) return false;
        const float by = random(36 - roomL, roomR - 36), most = fmaxf(roomL, roomR) - 36;
        if (!walkTo(by)) walkTo((roomR > roomL ? 1 : -1) * fmaxf(23, random(most * 0.5f, most)));
        return true;
      }
      case A_STRETCH:
        start(STRETCH);
        return true;
      case A_FIST:
        start(SHAKE_FIST);
        return true;
      case A_GUM_BUBBLE:
        if (gumBubble > 0) return true;
        start(TAP);
        gum = fmaxf(gum, 9);
        untilBubble = 0.5f;
        return true;
      case SOAP_BUBBLES:
        return takeOut(BUBBLES);
      case PLAY_SOCCER:
        return takeOut(SOCCER);
      case PLAY_PADDLE:
        return takeOut(PADDLE);
      case CALL_DOG:
        if (dog.carrying || dog.doing == Dog::FETCH) return true;  // it is busy already
        if (!level || (doing != SOCCER && !wantBall && !takeOut(SOCCER))) return false;
        kicks = 9;
        dogWants = true;
        dog.next = 0.6f;
        return true;
    }
    if (trick >= A_SPELL && trick < AT_HOME) {
      takeOut(WAND);
      spell = trick - A_SPELL;
      if (count == 0 && spell <= PAINT) spell = HAT;
    }
    return true;
  }

  // Every so often, when all is quiet, something jumps at him.
  void pester(float dt) {
    flight -= dt;
    if (flight < -0.1f) flying = -1;
    if (thrown >= 0) {
      Thing &t = things[thrown];
      windUp -= dt;
      if (windUp > 0) return;
      flight = random(0.24f, 0.42f);  // the quicker, the harder it hits
      const Vec to = body[HEAD].p - t.center();
      t.setSpeed((to * (1 / flight) - quick * (GRAVITY * flight / 2)) * (1 / 118.4f));
      t.spin = random(-0.2f, 0.2f);
      flying = thrown;
      thrown = -1;
      untilThrow = random(5, 11);
      return;
    }
    const bool relaxed = doing >= IDLE && doing <= TAP && offended == 0;
    if (!relaxed || count == 0) return;
    untilThrow -= dt;
    if (untilThrow <= 0) chooseThrow();
  }

  void chooseThrow() {
    // Take the farther of two, so that he can usually see it coming.
    thrown = (int)random(0, count - 0.01f);
    const int other = (int)random(0, count - 0.01f);
    const Vec me = body[HEAD].p;
    if (length(things[other].center() - me) > length(things[thrown].center() - me)) thrown = other;
    windUp = 0.5f;
    things[thrown].setSpeed(up * 1.1f);  // a little hop first
  }

  // -------------------------------------------------------------------------------------------
  // Turning a pose into a place for every joint

  // The joint between a and b when both bones have length bone. side is which way it bends: with b below a,
  // 1 is to the right and -1 to the left. In between, it bends towards or away from the viewer.
  static Vec bend(Vec a, Vec &b, float bone, float side) {
    Vec d = b - a;
    float l = length(d);
    if (l < 0.01f) return a;
    if (l > bone * 1.99f) {
      b = a + d * (bone * 1.99f / l);
      d = b - a;
      l = bone * 1.99f;
    }
    const float h = sqrtf(bone * bone - l * l / 4) * side / l;
    return a + d * 0.5f + Vec{d.y, -d.x} * h;
  }

  // Elbows point away from the body, or down if the hand is up, and back when he walks. out: -1 for the left one.
  float elbow(Vec hand, float out) const {
    const float free = clamp((-hand.y - hand.x * out) * 0.15f, -1, 1) * out;
    return free + (-turn - free) * fabsf(turn) * clamp(1.5f - hand.y * 0.08f, 0, 1);  // also when he walks, if his hand is high
  }
  // Knees point a little outwards, and forward when he walks.
  float knee(float out) const { return out + (turn - out) * fabsf(turn); }

  void aimUpperBody(Vec hip, Vec x, Vec y) {
    auto at = [&](Vec v) { return x * v.x + y * v.y; };
    target[HIP] = hip;
    target[NECK] = hip + at({sinf(pose.lean) * TORSO, cosf(pose.lean) * TORSO});
    target[HEAD] = target[NECK] + at({sinf(pose.lean + pose.nod) * NECK_LEN, cosf(pose.lean + pose.nod) * NECK_LEN});
    target[HAND_L] = target[NECK] + at(pose.handL);
    target[HAND_R] = target[NECK] + at(pose.handR);
    target[ELBOW_L] = bend(target[NECK], target[HAND_L], ARM, elbow(pose.handL, -1));
    target[ELBOW_R] = bend(target[NECK], target[HAND_R], ARM, elbow(pose.handR, 1));
  }

  void aimStanding(float dt) {
    // Keep some distance from the walls, unless he is in a corner, where that is impossible.
    level = fmaxf(fabsf(down.x), fabsf(down.y)) > 0.93f;
    roomL = length(ground(center, right * -1) - center);
    roomR = length(ground(center, right) - center);
    const float away = !level ? 0 : roomL < 32 && roomR > roomL + 4 ? 1 : roomR < 32 && roomL > roomR + 4 ? -1 : 0;
    if (away && doing >= IDLE && doing <= TAP && doing != WALK) walkTo(away * 30);
    else if (away && doing != WALK && doing != CHASE && doing != GO && seat == STANDING) center += right * (away * 38 * dt);  // he is busy, so sideways

    const bool sweeps = doing == CLEAN && stage == 5;
    const bool moving = (doing == WALK || doing == CHASE || doing == GO || errand) && settling >= 1;
    const float pace = doing == CHASE ? RUN : sweeps ? 28 : doing == GO || errand ? HURRY : PACE, stride = doing == CHASE ? LEAP : STEP;
    // He turns first, then walks, and slows down before he is there.
    const float left = moving ? dot(goal - center, right) : 0, way = left > 0 ? 1 : left < 0 ? -1 : 0;
    turn += ((moving ? way : facing) - turn) * fminf(1, dt * 9);
    const float speed = clamp(left * 4, -pace, pace) * clamp(turn * way * 1.5f - 0.5f, 0, 1);
    walking += clamp(speed - walking, -pace * 4.5f * dt, pace * 4.5f * dt);
    center += right * (walking * dt);
    const bool strolling = moving && fabsf(walking) > 8;

    const Vec landL = ground(center - right * STANCE, down), landR = ground(center + right * STANCE, down);
    // Slide down slopes that are too steep to stand on.
    const float rise = dot(landR - landL, up);
    Vec slide = {0, 0};
    if (fabsf(rise) > 2 * STANCE * 0.62f) {
      slide = right * ((rise > 0 ? -110 : 110) * dt);
      if (doing != FLAIL && doing != GET_UP) start(FLAIL);
    }

    // Feet stay where they are until they are too far off, then take a step. When he walks, that is
    // when they are as far behind him as they were ahead of him when they landed.
    const Vec land[2] = {landL, landR};
    float reach = LEGS * pose.hip;
    for (int i = 0; i < 2; i++) {
      Foot &f = foot[i];
      const Vec to = strolling ? ground(center + right * (way * stride), down) : land[i];
      if (f.step >= 1) {
        const float off = strolling ? dot(center - f.at, right) * way - stride + 5 : length(to - f.at);
        if (off > 5 && foot[1 - i].step >= 1) {
          f.from = f.at;
          f.step = 0;
        } else if (!strolling && off < 1.5f) {
          f.at = to;
        }
      }
      if (f.step < 1) {
        f.step += dt / (strolling ? (pace > HURRY ? 0.19f : pace == HURRY ? 0.23f : 0.3f) : 0.17f);
        if (f.step > 1) f.step = 1;
        const float s = f.step * f.step * (3 - 2 * f.step);
        f.at = mix(f.from, to, s) + up * (sinf(powf(f.step, 0.8f) * 3.14159f) * (pace >= HURRY && strolling ? 7.5f : 6));  // lifted at first
      } else {
        // The leg he stands on is as long as it is, so he comes down a little when it is not under him.
        const float beside = dot(f.at - center, right);
        reach = fminf(reach, sqrtf(fmaxf(0, LEGS * LEGS - beside * beside)));
      }
      target[i ? FOOT_R : FOOT_L] = f.at;
    }
    for (int i = 0; i < 2; i++) target[i ? FOOT_R : FOOT_L] += toScreen({(i ? 6 : -6) * lift[i], 9 * lift[i]});
    if (doing == TAP) target[FOOT_R] += up * (fmaxf(0, sinf(since * 16)) * 5);
    if (doing == SHAKE_FIST) target[FOOT_L] += up * (fmaxf(0, sinf(since * 10)) * 8);  // stamps on the ground
    if (hop > 0)
      for (Joint j : {FOOT_L, FOOT_R}) target[j] += up * hop;

    reach = fminf(reach, 2 * LEG - fabsf(rise) / 2);
    tall += clamp(reach - tall, -190 * dt, 190 * dt);  // not with a jerk when he stops
    reach = tall;
    center = (landL + landR) * 0.5f + up * reach + slide;
    aimUpperBody(center + right * pose.sway + up * hop, right, up);
    target[KNEE_L] = bend(target[HIP], target[FOOT_L], LEG, knee(-1));
    target[KNEE_R] = bend(target[HIP], target[FOOT_R], LEG, knee(1));
  }

  // With no down to stand on, he swims.
  void aimFloating() {
    Vec y = body[NECK].p - body[HIP].p;
    y = y * (1 / (length(y) + 0.01f));
    const Vec x = {-y.y, y.x};
    const float s = sinf(time * 5), c = cosf(time * 5);
    pose.lean = pose.nod = 0;
    walking = turn = 0;
    pose.handL = {-22 - 6 * c, 6 + 18 * s};
    pose.handR = {22 + 6 * c, 6 - 18 * s};
    aimUpperBody(body[HIP].p, x, y);
    target[FOOT_L] = body[HIP].p + x * (-9 + 7 * c) - y * 37.0f;
    target[FOOT_R] = body[HIP].p + x * (9 + 7 * c) - y * 37.0f;
    target[KNEE_L] = bend(target[HIP], target[FOOT_L], LEG, knee(-1));
    target[KNEE_R] = bend(target[HIP], target[FOOT_R], LEG, knee(1));
  }

  // -------------------------------------------------------------------------------------------
  // Physics

  static void placeThing(Thing &t, Vec at) {
    static const Vec CORNER[4] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    for (int i = 0; i < t.points(); i++) t.corner[i].place(t.box ? at + CORNER[i] * t.size : at);
  }

  void addThings() {
    if (home.moving()) return;
    const int wanted = home.room == House::OUTSIDE ? this->wanted : 0;
    if (count > wanted) {
      count = wanted;
      if (thrown >= count) thrown = -1;
      if (flying >= count) flying = -1;
      if (charmed >= count) charmed = -1;
    }
    for (; count < wanted; count++) {
      Thing &t = things[count];
      t.box = count & 1;
      t.size = t.box ? random(9, 11.5f) : random(8, 12);
      t.angle = 0;
      t.spin = random(-0.1f, 0.1f);
      const Vec at = {random(20, SCREEN_W - 20), random(20, SCREEN_H - 20)};
      placeThing(t, at);
      t.setSpeed({random(-2, 2), random(-2, 2)});
    }
  }

  static void rod(Point &a, Point &b, float want, float stiff = 1) {
    const Vec d = b.p - a.p;
    const float l = length(d);
    if (l < 0.001f) return;
    const Vec fix = d * ((l - want) / l * 0.5f * stiff);
    a.p += fix;
    b.p -= fix;
  }

  // Keep a point on the screen. Returns how hard it hit, and how fast it slides along the wall.
  static float wall(Point &c, float r, float bounce, float grip, float *slide = nullptr) {
    Vec v = c.p - c.was;
    float hit = 0;
    auto side = [&](float &p, float &vn, float &vt, float low, float high, float sign) {
      if (p >= low && p <= high) return;
      const bool atLow = p < low;
      p = atLow ? low : high;
      if (atLow ? vn < 0 : vn > 0) {
        hit = fmaxf(hit, fabsf(vn));
        vn *= fabsf(vn) > 0.6f ? -bounce : 0;
      }
      vt *= 1 - grip;
      if (slide) *slide = vt * (atLow ? sign : -sign);
    };
    side(c.p.x, v.x, v.y, r, SCREEN_W - r, 1);
    side(c.p.y, v.y, v.x, r, SCREEN_H - r, -1);
    if (hit > 0 || c.p.x == r || c.p.y == r || c.p.x == SCREEN_W - r || c.p.y == SCREEN_H - r) c.was = c.p - v;
    return hit;
  }

  void physics(float dt, Vec pull) {
    const Vec fallBy = pull * (dt * dt);
    const float drag = doing == FLOAT ? 0.99f : 0.998f;
    for (Point &b : body) {
      const Vec v = (b.p - b.was) * drag;
      b.was = b.p;
      b.p += v + fallBy * (onFeet() ? 1 - strength : 1);
    }
    if (strength > 0.01f) {
      // A damped spring from every joint to its place in the pose.
      const float spring = 0.07f * strength, damping = 0.34f * strength;
      for (int j = 0; j < JOINTS; j++) {
        Point &b = body[j];
        b.was += (b.p - b.was) * damping;
        b.p += (target[j] - b.p) * spring;
      }
    }
    auto fly = [&](Thing &t) {
      for (int k = 0; k < t.points(); k++) {
        Point &c = t.corner[k];
        const Vec v = (c.p - c.was) * 0.999f;
        c.was = c.p;
        c.p += v + fallBy;
      }
      t.angle += t.spin;
    };
    const int count = home.moving() ? 0 : this->count;  // when they are out of sight, they can wait
    for (int i = 0; i < count; i++) fly(things[i]);
    if (hasBall && !dog.carrying) fly(soccer);
    if (dog.doing == Dog::LIMP)
      for (Point *b : {&dog.rump, &dog.chest}) {
        const Vec v = (b->p - b->was) * 0.997f;
        b->was = b->p;
        b->p += v + fallBy;
      }
    if (charmed >= 0) {  // it hovers beside his head
      Thing &t = things[charmed];
      const Vec to = center + toScreen({side * 42.0f, 58 + 6 * sinf(since * 5)}) - t.center();
      const float far = length(to), speed = fminf(far * 5, 190) * dt;
      t.push(fallBy * -1 + (to * (speed / (far + 0.01f)) - t.speed()) * 0.1f);
    }

    for (int pass = 0; pass < 6; pass++) {
      rod(body[HEAD], body[NECK], NECK_LEN);
      rod(body[NECK], body[HIP], TORSO);
      rod(body[HEAD], body[HIP], NECK_LEN + TORSO, 0.25f);  // a neck is not a hinge
      rod(body[NECK], body[ELBOW_L], ARM);
      rod(body[ELBOW_L], body[HAND_L], ARM);
      rod(body[NECK], body[ELBOW_R], ARM);
      rod(body[ELBOW_R], body[HAND_R], ARM);
      rod(body[HIP], body[KNEE_L], LEG);
      rod(body[KNEE_L], body[FOOT_L], LEG);
      rod(body[HIP], body[KNEE_R], LEG);
      rod(body[KNEE_R], body[FOOT_R], LEG);
      for (int i = 0; i < count; i++) {
        Thing &t = things[i];
        if (!t.box) continue;
        const float s = t.size * 2;
        for (int k = 0; k < 4; k++) rod(t.corner[k], t.corner[(k + 1) & 3], s);
        rod(t.corner[0], t.corner[2], s * 1.41421f);
        rod(t.corner[1], t.corner[3], s * 1.41421f);
      }
    }

    for (int i = 0; i < count; i++) {
      for (int j = i + 1; j < count; j++) bump(things[i], things[j]);
      hitFigure(things[i], dt, i == flying);
    }
    if (dog.doing == Dog::LIMP)
      for (int pass = 0; pass < 2; pass++) {
        rod(dog.rump, dog.chest, 16);
        wall(dog.rump, 5, 0.3f, 0.06f);
        wall(dog.chest, 6, 0.3f, 0.06f);
      }
    if (hasBall && !dog.carrying && doing != SOCCER && sinceKick > 0.35f) {
      for (int i = 0; i < count; i++) bump(things[i], soccer);
      hitFigure(soccer, dt, false);
    }

    for (int j = 0; j < JOINTS; j++) {
      const float hit = wall(body[j], j == HEAD ? HEAD_R : LIMB_R, 0.25f, onFeet() ? 0.02f : 0.07f);
      if (hit > 3.2f && random(0, 1) < 0.5f) puff(body[j].p, {random(-40, 40), random(-40, 40)});
    }
    auto keepIn = [](Thing &t) {
      for (int k = 0; k < t.points(); k++) {
        float slide = 1000;
        wall(t.corner[k], t.box ? 1 : t.size, t.box ? 0.4f : 0.68f, t.box ? 0.08f : 0.004f, &slide);
        if (!t.box && slide < 1000) t.spin = slide / t.size;
      }
    };
    for (int i = 0; i < count; i++) keepIn(things[i]);
    if (hasBall && !dog.carrying) keepIn(soccer);
  }

  static void bump(Thing &a, Thing &b) {
    const Vec d = b.center() - a.center();
    const float l = length(d), overlap = a.reach() + b.reach() - l;
    if (overlap <= 0 || l < 0.01f) return;
    const Vec n = d * (1 / l);
    a.move(n * (overlap * -0.3f));
    b.move(n * (overlap * 0.3f));
    const float closing = dot(a.speed() - b.speed(), n);
    if (closing <= 0) return;
    const float bounce = closing > 0.6f ? 0.7f : 0.5f;  // a lazy bounce, or none when resting
    a.push(n * (-closing * bounce));
    b.push(n * (closing * bounce));
  }

  void hitFigure(Thing &t, float dt, bool headOnly) {
    static const struct { Joint a, b; float r; bool light; } PARTS[] = {
        {HEAD, HEAD, HEAD_R, false},      {NECK, HIP, 4, false},          {HIP, KNEE_L, LIMB_R, true},
        {KNEE_L, FOOT_L, LIMB_R, true},   {HIP, KNEE_R, LIMB_R, true},    {KNEE_R, FOOT_R, LIMB_R, true},
        {ELBOW_L, HAND_L, LIMB_R, true},  {ELBOW_R, HAND_R, LIMB_R, true}};
    for (const auto &part : PARTS) {
      if (headOnly && part.a != HEAD) break;
      Point &a = body[part.a], &b = body[part.b];
      const Vec c = t.center(), d = b.p - a.p;
      const float squared = dot(d, d);
      const float k = squared > 0.01f ? clamp(dot(c - a.p, d) / squared, 0, 1) : 0;
      const Vec away = c - (a.p + d * k);
      const float l = length(away), overlap = t.reach() + part.r - l;
      if (overlap <= 0 || l < 0.01f) continue;
      const Vec n = away * (1 / l);
      const float closing = -dot(t.speed() - mix(a.p - a.was, b.p - b.was, k), n), speed = closing / dt;
      // On his feet he steps over whatever lies about.
      if (part.light && onFeet() && (speed < 170 || doing == CHASE)) continue;

      t.move(n * (overlap * 0.6f));
      if (closing <= 0) continue;
      const Vec v = t.speed();
      t.setSpeed(v + n * (closing * 1.35f));
      const Vec shove = n * (closing * -0.55f);
      a.push(shove * (1 - k));
      if (part.b != part.a) b.push(shove * k);

      if (headOnly) flying = -1;
      // Batting something away with his own arms is not being hit.
      if (bumped > 0 || !onFeet() || part.a == ELBOW_L || part.a == ELBOW_R) continue;
      if (&t == &soccer && part.light) continue;  // nor is his own ball at his feet
      if (dot(v, n) > -45 * dt) continue;  // nor is bumping into something that just lies there
      if (speed > 300 && !part.light) {
        offended = 2;
        fall();
        bumped = 1;
        burst = {a.p + d * k + n * part.r, n, 0};
        for (int i = 0; i < 4; i++) puff(a.p + d * k + n * part.r, {random(-70, 70), random(-70, 70)});
      } else if (speed > 110) {
        offended = fmaxf(offended, 1);
        if (doing != GET_UP) start(FLAIL);
        bumped = 0.6f;
      }
    }
  }

  // -------------------------------------------------------------------------------------------
  // Drawing

  void drawThing(Scene &s, int i) const {
    const Thing &t = things[i];
    const Vec c = t.center();
    if (t.box) {
      const Vec half = (t.corner[1].p - t.corner[0].p) * 0.5f, across = {-half.y, half.x};
      s.box(c, half * ((t.size + 1) / t.size), 2, THING + coat[i]);
      s.line(c - across * 0.9f, c + across * 0.9f, 1.3f, SHADE, 13);  // packing tape
    } else {
      const Vec d = Vec{cosf(t.angle), sinf(t.angle)} * t.size;
      s.dot(c, t.size, THING + coat[i]);
      s.line(c - d * 0.8f, c + d * 0.8f, 1.3f, SHADE, 13);
      s.dot(c + Vec{-t.size, -t.size} * 0.38f, t.size * 0.2f, INK, 20);
    }
  }

  void drawRainbow(Scene &s) const {
    if (rainbow <= 0) return;
    const float grown = fminf(1, (RAINBOW_TIME - rainbow) / 1.1f), g = grown * (2 - grown);
    const int alpha = 25 * fminf(1, fminf(rainbow, RAINBOW_TIME - rainbow) * 1.3f);
    for (int k = 0; k < 7; k++) s.ring(rainbowAt, (147 - k * 5) * g, 2.6f, shade(k), alpha);
  }

  void drawMagic(Scene &s) const {
    for (int k = 0; k < 6; k++) {  // the shock wave
      const float t = nova - k * 0.07f;
      if (t > 0 && t < 0.9f) s.ring(novaAt, 4 + 210 * t, 2.6f - 1.6f * t, shade(k + 1), (0.9f - t) * 35);
    }
    if (doing == WAND && spell == PAINT && cast && since < 2.9f) {  // beams of light
      const Vec tip = wandTip();
      for (int i = 0; i < count; i++) {
        const Vec to = things[i].center() - tip;
        const float l = length(to) + 0.01f, reach = fminf(1, (since - 2.05f) * 5);
        const Vec n = Vec{-to.y, to.x} * (2 / l);
        for (int k = -1; k <= 1; k++) s.line(tip, tip + to * reach + n * k, 0.8f, shade(i * 3 + k + (int)(since * 18)), 24);
      }
    }
    for (const Rocket &r : rockets)
      if (r.fuse > 0) s.line(r.at, r.at - r.speed * 0.035f, 1.4f, r.color);
    int n = 0;
    for (const Butterfly &b : butterflies) {
      n++;
      if (b.life <= 0) continue;
      const float flap = 1 + 3.6f * fabsf(sinf(time * 15 + n));
      for (int k = -1; k <= 1; k += 2) {
        s.line(b.at, b.at + toScreen({k * flap, 3}), 1.9f, b.color);
        s.line(b.at, b.at + toScreen({k * flap * 0.7f, -2.4f}), 1.3f, b.color);
      }
      s.line(b.at + up * 2.5f, b.at - up * 2.5f, 0.6f, WHITE);
    }
  }

  void drawHeart(Scene &s, Vec at) const {
    for (int k = -1; k <= 1; k += 2) s.line(at + toScreen({k * 1.5f, 1}), at + toScreen({0, -1.8f}), 1.3f, THING);
  }

  void drawDog(Scene &s) const {
    const Vec x = dogAxis(), y = Vec{x.y, -x.x} * dog.facing;
    const Vec ahead = dog.doing == Dog::LIMP ? x : dog.along * dog.facing;
    const float speed = fabsf(dog.v), hurry = fminf(1, speed / 60);
    const bool limp = dog.doing == Dog::LIMP;
    auto leg = [&](bool front, int k, uint8_t color) {
      const Vec top = (front ? dog.chest.p - x * 1 : dog.rump.p + x * 1) - y * 1.5f;
      Vec paw;
      if (limp) {
        paw = top - y * 10 + x * (4 * sinf(time * 16 + k * 2 + front));
      } else {
        const float a = dog.u * 0.19f * dog.facing + k * 0.9f + (front ? 0 : 2.6f);
        const float reach = dog.high > 1 ? (front ? 6 : -6) : 6.5f * hurry * cosf(a);
        const float lifted = dog.high > 1 ? dog.high + 2 : fmaxf(0, -sinf(a)) * 4 * hurry;
        const float at = (front ? 8 : -8 + 7 * dog.sit) + (k ? 1.5f : -1.5f) + reach;
        paw = dogAt(at, lifted + 1.5f);
      }
      s.line(top, paw, 1.5f, color);
    };
    const float wag = sinf(time * (dog.sit > 0.5f || dog.doing == Dog::TEASE ? 24 : 14));
    leg(true, 1, EAR);
    leg(false, 1, EAR);
    s.line(dog.rump.p - x * 2 + y * 1, dog.rump.p - x * (8 + wag) + y * (7 + 2 * wag), 1.3f, FUR);
    s.line(dog.rump.p, dog.chest.p, 4, FUR);
    leg(true, 0, FUR);
    leg(false, 0, FUR);
    const Vec head = dogHead(), nose = head + ahead * 6.5f - y * 1.5f;
    s.line(dog.chest.p + x * 1 + y * 1, head, 2.8f, FUR);
    s.line(dog.chest.p + x * 1.5f + y * 5 - ahead * 2, dog.chest.p + x * 4 + y * 2.5f, 1, THING);  // collar
    s.dot(head, 4.8f, FUR);
    if (!dog.carrying && !limp && speed < 20) s.line(nose - y * 2 - ahead * 1.5f, nose - y * 5 - ahead * 1, 1.1f, THING + 6);  // tongue
    s.line(head + ahead * 2, nose, 2.3f, FUR);
    s.dot(nose + ahead * 1.8f + y * 0.8f, 1.3f, SHADE);
    s.dot(head + ahead * 1.8f + y * 1.4f, 1, SHADE);
    s.line(head - ahead * 1.5f + y * 3, head - ahead * (4 + 2 * hurry) - y * (2.5f - 4 * hurry), 1.8f, EAR);
  }

  void drawSoccerBall(Scene &s) const {
    const Vec c = soccer.center();
    const float r = soccer.size;
    s.dot(c, r, WHITE);
    s.dot(c, r * 0.32f, SHADE);
    for (int k = 0; k < 4; k++) {
      const float a = soccer.angle + k * 1.5708f;
      s.dot(c + Vec{cosf(a), sinf(a)} * (r * 0.78f), r * 0.2f, SHADE);
    }
  }

  // x and y are to its side and to its top, at is where he holds it, and k is how far it is out.
  void drawProp(Scene &s, Prop prop, Vec at, Vec x, Vec y, float k) const {
    auto p = [&](float a, float b) { return at + (x * a + y * b) * k; };
    auto line = [&](float a, float b, float c, float d, float r, uint8_t color, int alpha = 32) { s.line(p(a, b), p(c, d), r * k, color, alpha); };
    auto dot = [&](float a, float b, float r, uint8_t color) { s.dot(p(a, b), r * k, color); };
    switch (prop) {
      case NOTHING: break;
      case WAND_:
        line(0, -3.4f, 0, 17, 1.5f, THING + 3);
        for (int i = 0; i < 3; i++) {  // a star
          const float a = time * 2 + i * 1.0472f;
          const Vec d = Vec{cosf(a), sinf(a)} * (5 * k);
          s.line(p(0, 17) - d, p(0, 17) + d, 0.9f, THING + 1);
        }
        break;
      case RING:
        line(0, 0, 0, 8, 1.1f, THING + 1);
        s.ring(p(0, 13), 4.6f * k, 1, THING + 1);
        break;
      case BOTTLE:
        s.box(p(0, 1), x * (4.5f * k), 1.5f, THING + 6);
        line(-2, 7, 2, 7, 1.2f, WHITE);
        break;
      case PADDLE_:
        line(0, 0, 3, 10, 1.8f, DUST);
        line(3, 11, 3, 18, 4, THING);  // seen from its edge, almost
        break;
      case BOOK: {
        for (int i = -1; i <= 1; i += 2)
          for (int j = -1; j <= 1; j += 2) s.box(p(9.5f + i * 5.6f, 4 + j * 3), x * (5.6f * k), 1, THING);
        line(0, 13, 19, 13, 0.9f, WHITE);
        line(9.5f, -4, 9.5f, 12, 0.6f, LEATHER_DARK);
        line(12.5f, 7, 17, 7, 0.8f, THING + 1);
        line(12.5f, 4, 15.5f, 4, 0.6f, THING + 1);
        const float page = pageTurn();
        if (page > 0) line(9.5f, 12, 9.5f + 9.5f * cosf(page * 3.14159f), 12 + 8 * sinf(page * 3.14159f), 1.1f, WHITE);
        break;
      }
      case REMOTE:
        line(2, 0.5f, 8.5f, 1.5f, 1.9f, METAL);
        dot(7, 1.6f, 0.9f, THING);
        break;
      case POPCORN:
        line(-6, 4, 6, 4, 2.2f, WHITE);
        for (int i = -1; i <= 1; i++) dot(i * 4.0f, 7, 2.2f, CREAM);
        dot(-2, 8.6f, 2, CREAM);
        dot(2, 8.6f, 2, CREAM);
        line(-6, 2, 6, 2, 2.4f, THING);
        break;
      case MUG:
        s.ring(p(6.5f, 3), 2.6f * k, 0.9f, THING + 2);
        s.box(p(2, 3), x * (4.2f * k), 1, THING + 2);
        if (doing != RELAX || k < 1) break;
        for (int i = 0; i < 2; i++) {  // it steams
          const float t = time * 0.5f + i * 0.5f, up = t - floorf(t);
          s.dot(p(2, 9) + this->up * (11 * up) + right * (1.5f * sinf(t * 9)), 1.3f, WHITE, (int)(13 * (1 - up)));
        }
        break;
      case CARROT:
        line(0, -4, 0, 3, 1.9f, THING + 4);
        line(0, -8, 0, -4, 1.1f, THING + 4);
        line(0, 5, -2.5f, 10, 1, LEAF);
        line(0, 5, 2.5f, 10, 1, LEAF);
        break;
      case CHIPS:
        for (int i = -1; i <= 1; i++) dot(i * 3.0f, 4 - (i & 1), 1.6f, i ? THING + 4 : LEAF);
        break;
      case KNIFE:
        line(0, -3, 0, 2, 1.6f, WOOD_DARK);
        line(-0.8f, 4, -0.8f, 12, 1.4f, WHITE);
        break;
      case FORK:
        line(0, -4, 0, 6, 0.8f, METAL);
        line(-1.5f, 6.5f, -1.5f, 9, 0.5f, METAL);
        line(1.5f, 6.5f, 1.5f, 9, 0.5f, METAL);
        line(-1.5f, 6.5f, 1.5f, 6.5f, 0.6f, METAL);
        if (doing == EAT && face == PLAIN && since > 2.2f) dot(0, 9, 1.7f, WOOD_LIGHT);  // a bite
        break;
      case DUSTER:
        line(0, -4, 0, 15, 1.1f, WOOD_LIGHT);
        for (int i = 0; i < 5; i++) {
          const float a = i * 1.2566f + 0.5f * sinf(time * 12);
          s.dot(p(3.6f * cosf(a), 15 + 3.6f * sinf(a)), 3.3f * k, i & 1 ? THING + 6 : THING + 3);
        }
        break;
      case BROOM: {
        line(0, -44, 0, 29, 1.2f, WOOD_LIGHT);
        const float bend = -3 * sinf(staged * 7);
        for (int i = -2; i <= 2; i++) line(i * 1.2f, -41, i * 3.0f + bend, -50, 1.5f, THING + 1);
        line(-3, -40, 3, -40, 1.5f, THING);
        break;
      }
      case PLATE:
        line(-9, 0, 9, 0, 1.3f, WHITE);
        break;
    }
  }

  // 0 to 1 while he turns a page
  float pageTurn() const {
    const float t = since - 3.7f * floorf(since / 3.7f);
    return doing == READ && since > 4 && t < 0.6f ? smooth(t / 0.6f) : 0;
  }

  // What he has in his hands, and what goes with it
  void drawTools(Scene &s) const {
    const Vec x = right, y = up;
    for (const Dropped &d : dropped)
      if (d.life > 0) {
        const Vec a = {cosf(d.angle), sinf(d.angle)};
        drawProp(s, d.prop, d.at, x * a.x + y * a.y, y * a.x - x * a.y, fminf(1, d.life * 3));
      }
    const Tool &bat = tools[side > 0];
    const bool plays = doing == PADDLE && bat.prop == PADDLE_ && bat.size > 0.5f;
    if (plays) s.line(paddle(), paddled, 0.4f, DUST, 24);
    for (int i = 0; i < 2; i++) {
      const Tool &t = tools[i];
      if (t.prop == NOTHING || t.size <= 0) continue;
      const Vec top = toScreen(t.up) * (1 / (length(t.up) + 0.01f));
      const Vec at = body[i ? HAND_R : HAND_L].p;
      // Its side is to his right, or to the other side for what he aims to the left.
      drawProp(s, t.prop, at, {-top.y, top.x}, top, smooth(t.size));
      if (t.prop == RING && blowing()) s.ring(wandTip() + right * (side * 2.0f), blown * (1 - clamp(nextSpark / blowTime, 0, 1)), 0.6f, THING + 7, 26);
      s.dot(at, 3.4f, ink(4, i));
      if (t.prop == BOOK || t.prop == BROOM) s.dot(body[i ? HAND_L : HAND_R].p, 3.4f, ink(4, !i));  // it takes two
    }
    if (plays) s.dot(paddled, 3.4f, THING + 1);
    if (carried > 0 && carrying) {
      home.drawMeal(s, tray(), meal, carried);
      s.dot(body[HAND_L].p, 3.4f, ink(4, 0));
      s.dot(body[HAND_R].p, 3.4f, ink(4, 1));
    }
  }

  bool glasses() const { return doing == READ && seat == PROPPED_UP && since > 3.2f && since < 17.3f; }

  // What is in the air at home
  void drawAtHome(Scene &s) const {
    const Vec x = home.right(), y = home.up();
    if (doing == RELAX && since > 1.5f) {  // a tune
      for (int k = 0; k < 2; k++) {
        const float t = since * 0.35f + k * 0.5f, p = t - floorf(t);
        const Vec at = body[HEAD].p + x * (22 + 7 * sinf(t * 9)) + y * (14 + 38 * p);
        const int alpha = (int)(32 * fminf(1, 3 * fminf(p * 2, 1 - p)) * smooth(17.6f - since));
        const uint8_t color = k ? THING + 1 : THING + 7;
        s.dot(at, 2.1f, color, alpha);
        s.line(at + x * 1.7f, at + x * 1.7f + y * 8, 0.6f, color, alpha);
        s.line(at + x * 1.7f + y * 8, at + x * 4.5f + y * 6, 0.8f, color, alpha);
      }
    } else if (asleep()) {
      for (int k = 0; k < 3; k++) {
        const float t = since * 0.33f + k * 0.333f, p = t - floorf(t), z = 2 + 3.5f * p;
        const Vec at = body[HEAD].p + x * (14 + 22 * p + 3 * sinf(t * 7)) + y * (18 + 42 * p);
        const int alpha = (int)(32 * fminf(1, 2.5f * fminf(p * 3, 1 - p)));
        s.line(at - x * z + y * z, at + x * z + y * z, 0.8f, WHITE, alpha);
        s.line(at + x * z + y * z, at - x * z - y * z, 0.8f, WHITE, alpha);
        s.line(at - x * z - y * z, at + x * z - y * z, 0.8f, WHITE, alpha);
      }
    } else if (doing == COOK && stage == 4) {  // from the pan to his plate
      const float t = (staged - 1.1f) / 0.6f;
      if (t > 0 && t < 1) home.drawFood(s, mix(home.at(home.stove(), 54), tray() + y * 3.4f, t) + y * (120 * t * (1 - t)), 1);
    } else if (doing == CLEAN && stage == 5) {  // what he has swept together
      const float more = fminf(1, staged / 4), u = home.along(center) + sweeping * 47;
      for (int k = -1; k <= 1; k++) s.dot(home.at(u + k * 4 * more, 5 + (k ? 0 : 1.5f * more)), 0.6f + 2.4f * more, DUST, 24);
    } else if (doing == SCRATCH) {  // ?
      const Vec at = body[HEAD].p + toScreen({-20, 20 + 2 * sinf(since * 5)});
      auto p = [&](float a, float b) { return at + toScreen({a, b}); };
      const int alpha = (int)(32 * smooth(since * 4) * smooth((2.1f - since) * 5));
      s.line(p(-3, 7), p(-1, 10), 1, THING + 1, alpha);
      s.line(p(-1, 10), p(2.5f, 9), 1, THING + 1, alpha);
      s.line(p(2.5f, 9), p(3, 6), 1, THING + 1, alpha);
      s.line(p(3, 6), p(0, 3), 1, THING + 1, alpha);
      s.line(p(0, 3), p(0, 1), 1, THING + 1, alpha);
      s.dot(p(0, -2.5f), 1.2f, THING + 1, alpha);
    }
  }

  // The jagged star of a comic book, where something knocked him down. It jumps out, and fades
  // while sparks fly on.
  void drawBurst(Scene &s) const {
    const float t = burst.age / Burst::LASTS;
    if (t >= 1) return;
    constexpr int SPIKES = 9;
    const float grown = 1 - (1 - t) * (1 - t) * (1 - t), size = 14 + 20 * grown;
    const int alpha = (int)(32 * fminf(1, 2 * (1 - t)));
    const Vec x = burst.away, y = {-x.y, x.x};
    // Every other corner is a tip, and every other tip a shorter one. The first points away from him.
    auto corner = [&](int i, float r) {
      const float a = i * (3.14159f / SPIKES);
      return burst.at + (x * cosf(a) + y * sinf(a)) * r;
    };
    auto edge = [&](int i) { return corner(i, size * (i & 1 ? 0.55f : i & 2 ? 0.8f : 1)); };
    if (t < 0.25f) s.dot(burst.at, size * 0.5f, INK, (int)(32 * (1 - 4 * t)));  // a flash
    for (int i = 0; i < 2 * SPIKES; i++) s.line(edge(i), edge((i + 1) % (2 * SPIKES)), 1.5f, THING + 1, alpha);
    for (int i = 1; i < 2 * SPIKES; i += 2)
      s.line(corner(i, size * (0.8f + 0.4f * t)), corner(i, size * (1 + 0.4f * t)), 1, INK, alpha);
  }

  // His own colour, or under his own spell another one for every part of him, which run down along him.
  // An arm or a leg on his far side is darker. arm: 0 for the left ones and 1 for the right ones.
  uint8_t ink(int part, int arm = -1) const {
    if (glow > 0) return shade(part + 64 - (int)(time * 7) % 8);
    const int depth = clamp(fabsf(turn) * 3.6f, 0, 3);
    return depth && arm == far() ? INK_FAR + depth - 1 : INK;
  }
  int far() const { return turn < -0.2f ? 1 : 0; }

  // On the ground, smaller when he is up in the air
  void drawShadow(Scene &s) const {
    if (!onFeet() || !level || seat != STANDING || doing == GET_UP) return;
    const float wide = (13 - hop * 0.35f) * smooth(settling);
    const Vec at = ground(center + right * pose.sway, down);
    if (wide > 1) s.line(at - right * wide, at + right * wide, 1.8f, SHADE, 12);
  }

  void drawFigure(Scene &s) const {
    const int far = this->far();
    auto limb = [&](Joint a, Joint b, int part, int arm = -1) { s.line(body[a].p, body[b].p, LIMB_R, ink(part, arm)); };
    auto leg = [&](int i) {
      limb(HIP, i ? KNEE_R : KNEE_L, 4, i);
      limb(i ? KNEE_R : KNEE_L, i ? FOOT_R : FOOT_L, 5, i);
    };
    auto arm = [&](int i) {
      limb(NECK, i ? ELBOW_R : ELBOW_L, 2, i);
      limb(i ? ELBOW_R : ELBOW_L, i ? HAND_R : HAND_L, 3, i);
      s.dot(body[i ? HAND_R : HAND_L].p, 3.6f, ink(4, i));
    };
    arm(far);
    leg(far);
    leg(1 - far);
    limb(NECK, HIP, 2);

    const Vec head = body[HEAD].p;
    s.dot(head, HEAD_R, ink(0));
    s.dot(head, HEAD_R - 2.8f, BACKGROUND);
    Vec y = head - body[NECK].p;
    y = y * (1 / (length(y) + 0.01f));
    drawFace(s, head, {-y.y, y.x}, y);

    arm(1 - far);
    if (doing == SHAKE_FIST) {
      // The fist grows as he shakes it out of the screen.
      const float r = (8.5f + 2.5f * sinf(since * 21)) * smooth(since * 5);
      const Vec f = body[HAND_R].p;
      s.dot(f, r + 1.6f, BACKGROUND);
      s.dot(f, fmaxf(r, 3.6f), ink(4));
      for (int k = -1; k <= 1; k++)
        s.line(f + toScreen({k * r * 0.45f, r * 0.75f}), f + toScreen({k * r * 0.45f, r * 0.1f}), 0.7f, BACKGROUND);
      drawCurse(s, head);
    }
  }

  void drawFace(Scene &s, Vec c, Vec x, Vec y) const {
    auto at = [&](float a, float b) { return c + x * a + y * b; };
    const float gx = gaze.x * 3.5f + turn * 3, gy = gaze.y * 2.5f;
    if (hat > 0) {
      s.box(at(0, 23), x * 8, 1.5f, THING + 3);
      s.line(at(-7, 17.5f), at(7, 17.5f), 1.4f, THING + 1);
      s.line(at(-13, 14.5f), at(13, 14.5f), 1.7f, THING + 3);
    }

    if (doing == DAZED && offended > 1) {
      for (int e = -1; e <= 1; e += 2) {  // crossed-out eyes
        s.line(at(e * 5 - 2, 0), at(e * 5 + 2, 4), 0.9f, INK);
        s.line(at(e * 5 - 2, 4), at(e * 5 + 2, 0), 0.9f, INK);
      }
      s.line(at(-4, -6), at(0, -5), 0.9f, INK);
      s.line(at(0, -5), at(4, -7), 0.9f, INK);
      for (int k = 0; k < 3; k++) {  // stars
        const float a = time * 5 + k * 2.094f;
        s.dot(c + toScreen({cosf(a) * 19, 15 + sinf(a) * 5}), 2, THING + 1);
      }
      return;
    }

    const bool scared = doing == TUMBLE || doing == FLAIL || doing == FLOAT || thrown >= 0 || flying >= 0;
    const bool angry = doing == SHAKE_FIST;
    if (asleep()) {
      for (int e = -1; e <= 1; e += 2) s.line(at(e * 5 + gx - 2, 2), at(e * 5 + gx + 2, 2), 0.9f, INK);
      s.ring(at(gx, -6), 1.4f + 0.8f * sinf(since * 1.9f), 0.7f, INK);  // he snores
      const float r = 3 + 2.2f * sinf(since * 1.9f + 0.6f);
      s.dot(at(gx + 4, -3 + r * 0.6f), r, SKY, 18);
      s.dot(at(gx + 4 - r * 0.35f, -3 + r), r * 0.2f, WHITE, 26);
      return;
    }
    const float ex = glasses() ? 0.8f : 1;  // his eyes, behind them
    for (int e = -1; e <= 1; e += 2) {
      if (glasses()) s.ring(at(e * 5 + gx, 2 + gy), 4, 0.6f, THING + 1);
      if (!scared && !angry && (face == BLISS || face == YAWNS || face == LAUGHS)) {  // shut, and curved up or down
        const float bow = face == YAWNS ? -0.9f : 1.1f;
        s.line(at(e * 5 + gx - 2.2f, 2 + gy - bow), at(e * 5 + gx, 2 + gy + bow), 0.8f, INK);
        s.line(at(e * 5 + gx, 2 + gy + bow), at(e * 5 + gx + 2.2f, 2 + gy - bow), 0.8f, INK);
      } else if (blink < 0 && !scared) s.line(at(e * 5 + gx - 1.5f, 2 + gy), at(e * 5 + gx + 1.5f, 2 + gy), 0.8f, INK);
      else s.dot(at(e * 5 + gx, 2 + gy), scared || face == GASPS ? 2.6f : 1.8f * ex, INK);
      if (angry) s.line(at(e * 2, 4.5f), at(e * 8, 8), 1.2f, INK);
    }
    if (angry) {
      s.line(at(-3, -6), at(3, -6), 1.6f + 1.4f * fabsf(sinf(since * 15)), INK);  // shouting
    } else if (scared || face == GASPS) {
      s.dot(at(gx, -6), 3, INK);
      s.dot(at(gx, -6), 1.5f, BACKGROUND);
    } else if (face == YAWNS) {
      const float wide = 2.4f + 1.4f * fabsf(sinf(since * 1.8f));
      s.line(at(gx, -6.6f), at(gx, -5), wide, INK);
      s.line(at(gx, -6.6f), at(gx, -5), wide - 1.2f, BACKGROUND);
    } else if (splat > 0) {
      for (int k = 0; k < 5; k++) s.dot(at(gx + 5 * cosf(k * 1.257f), -5 + 3.5f * sinf(k * 1.257f)), 3.2f, THING + 6);
    } else if (gumBubble > 0) {
      const float r = gumRadius();
      s.dot(gumAt(), r, THING + 6, 29);
      s.dot(gumAt() + Vec{-r, -r} * 0.38f, r * 0.18f, WHITE, 26);
    } else if (blowing()) {
      s.ring(at(gx, -6), 1.8f, 0.8f, INK);
    } else if (face == LAUGHS) {
      s.line(at(gx - 4, -4.3f), at(gx + 4, -4.3f), 0.9f, INK);
      s.line(at(gx - 2, -6), at(gx + 2, -6), 1.8f, INK);
    } else if (face == CHEWS || (gum > 0 && offended == 0)) {  // chewing
      const float jaw = sinf(time * 9);
      s.line(at(gx - 2.5f + jaw, -6 + 0.8f * jaw), at(gx + 2.5f + jaw, -6 - 0.6f * jaw), 1.1f + 0.5f * fabsf(jaw), INK);
    } else if (offended > 0 || doing == GET_UP || doing == DUST_OFF) {
      s.line(at(gx - 3, -7), at(gx, -5.5f), 0.9f, INK);
      s.line(at(gx, -5.5f), at(gx + 3, -7), 0.9f, INK);
    } else {
      s.line(at(gx - 3.5f, -5), at(gx, -6.5f), 0.9f, INK);
      s.line(at(gx, -6.5f), at(gx + 3.5f, -5), 0.9f, INK);
    }
  }

  // What he says cannot be printed.
  void drawCurse(Scene &s, Vec head) const {
    const float hop = 2 * sinf(since * 12);
    auto at = [&](float a, float b) { return head + toScreen({a, b + 27 + hop}); };
    const uint8_t c = THING;
    s.line(at(-17, 4), at(-17, 11), 1.4f, c);  // !
    s.dot(at(-17, -1), 1.6f, c);
    s.line(at(-10, 2), at(-1, 2), 1, c);  // #
    s.line(at(-9, 7), at(0, 7), 1, c);
    s.line(at(-8, -2), at(-6, 11), 1, c);
    s.line(at(-4, -2), at(-2, 11), 1, c);
    s.line(at(7, 0), at(7, 9), 1, c);  // *
    s.line(at(3, 2), at(11, 7), 1, c);
    s.line(at(3, 7), at(11, 2), 1, c);
  }
};

}  // namespace stickman
