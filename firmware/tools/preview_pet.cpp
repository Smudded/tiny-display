// The pet for a web page, see preview_pet.sh.
#include "../src/pet.h"

static pet::Simulation *blot;
static pet::Scene scene;
static pet::Painter painter;
static uint16_t rows[pet::SCREEN_W * pet::SCREEN_H];
static uint8_t image[pet::SCREEN_W * pet::SCREEN_H * 4];  // red, green, blue, opaque

// There is no library here to do these.
inline void *operator new(__SIZE_TYPE__, void *at) { return at; }
extern "C" void *memset(void *to, int value, __SIZE_TYPE__ n) {
  for (__SIZE_TYPE__ i = 0; i < n; i++) ((volatile uint8_t *)to)[i] = value;
  return to;
}
extern "C" void *memcpy(void *to, const void *from, __SIZE_TYPE__ n) {
  for (__SIZE_TYPE__ i = 0; i < n; i++) ((volatile uint8_t *)to)[i] = ((const uint8_t *)from)[i];
  return to;
}

extern "C" {
__attribute__((export_name("begin"))) void begin(uint32_t seed) {
  alignas(pet::Simulation) static uint8_t place[sizeof(pet::Simulation)];
  blot = new (place) pet::Simulation(seed);
  painter.set(90, 220, 190);
}

// As Simulation::step(), for one refresh of the display.
__attribute__((export_name("step"))) void step(float gx, float gy, float gz, float turning, int button) {
  blot->step(1 / 59.2f, gx, gy, gz, turning, button);
}

__attribute__((export_name("draw"))) const uint8_t *draw() {
  blot->draw(scene);
  painter.prepare(scene);
  painter.render(scene, 0, pet::SCREEN_H, 1, rows);
  uint8_t *to = image;
  for (uint16_t c : rows) {
    *to++ = (c >> 11) * 255 / 31;
    *to++ = (c >> 5 & 63) * 255 / 63;
    *to++ = (c & 31) * 255 / 31;
    *to++ = 255;
  }
  return image;
}

__attribute__((export_name("mood"))) const char *mood() { return blot->mood(); }
}
