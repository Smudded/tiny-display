// The board's QMI8658 motion sensor: an accelerometer and a gyroscope.
#pragma once
#include <Wire.h>

class Imu {
 public:
  // Last reading, in the sensor's own directions.
  float x = 0, y = 0, z = 0;              // g
  float turnX = 0, turnY = 0, turnZ = 0;  // degrees/s

  bool begin() {
    Wire.begin(48, 47, 400000);
    for (uint8_t candidate : {0x6B, 0x6A}) {
      address = candidate;
      uint8_t id = 0;
      if (read(0x00, &id, 1) && id == 0x05) {
        write(0x02, 0x40);  // CTRL1: auto-increment addresses, little-endian
        write(0x03, 0x24);  // CTRL2: +-8 g, 448 Hz
        write(0x04, 0x74);  // CTRL3: +-2048 degrees/s, 448 Hz
        write(0x06, 0x77);  // CTRL5: low-pass for both at about 60 Hz
        write(0x08, 0x03);  // CTRL7: both on
        return found = true;
      }
    }
    return false;
  }

  bool ok() const { return found; }

  // The sensor keeps a note of 4 bits for as long as it has power, which is also while the processor
  // is being reset. It goes in a register that is otherwise only used for calibrating.
  void keepNote(uint8_t note) {
    if (found) write(NOTE, 0xA0 | note);
  }

  // Returns -1 if there is none, as after power-on.
  int note() {
    uint8_t value = 0;
    return found && read(NOTE, &value, 1) && (value & 0xF0) == 0xA0 ? value & 0x0F : -1;
  }

  // Which way things are pulled, in g and in screen directions (x right, y down).
  // At rest the sensor reads +1 g upwards, so the pull is the opposite of the reading. Measured on
  // the board: the sensor's x points to the left of the screen, its y down and its z at the viewer.
  void pull(float &gx, float &gy) {
    int16_t raw[6];
    if (read(0x35, (uint8_t *)raw, sizeof raw)) {
      x = raw[0] / 4096.0f;
      y = raw[1] / 4096.0f;
      z = raw[2] / 4096.0f;
      turnX = raw[3] / 16.0f;
      turnY = raw[4] / 16.0f;
      turnZ = raw[5] / 16.0f;
    }
    gx = x;
    gy = -y;
  }

 private:
  static constexpr uint8_t NOTE = 0x0B;  // CAL1_L
  uint8_t address = 0;
  bool found = false;

  void write(uint8_t reg, uint8_t value) {
    Wire.beginTransmission(address);
    Wire.write(reg);
    Wire.write(value);
    Wire.endTransmission();
  }

  bool read(uint8_t reg, uint8_t *to, size_t len) {
    Wire.beginTransmission(address);
    Wire.write(reg);
    if (Wire.endTransmission(false) != 0 || Wire.requestFrom(address, len) != len) return false;
    for (size_t i = 0; i < len; i++) to[i] = Wire.read();
    return true;
  }
};
