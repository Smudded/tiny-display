// USB display firmware for the Waveshare ESP32-S3-LCD-1.47B.
//
// Shows either pixels sent by the host over USB serial (see tinydisplay.py) or a liquid that
// follows the motion sensor. It starts with the liquid, so it also works without a host.
//
// Packet, little-endian:
//   "TDSP" | cmd u8 | arg u8 | x y w h u16 | payload_len u32 | payload_crc32 u32 | payload
// Every packet gets one reply line: "TDSP OK ..." or "TDSP ERR ...".

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <esp_rom_crc.h>
#include <hal/usb_serial_jtag_ll.h>
#include <rom/miniz.h>

#include <utility>

#include "imu.h"
#include "liquid.h"

static constexpr int WIDTH = 172, HEIGHT = 320;
static constexpr size_t FRAME_BYTES = WIDTH * HEIGHT * 2;

class Display : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 panel;
  lgfx::Bus_SPI bus;
  lgfx::Light_PWM light;

 public:
  Display() {
    auto b = bus.config();
    b.spi_host = SPI2_HOST;
    b.spi_mode = 0;
    b.freq_write = 80000000;  // checked by reading pixels back: no errors
    b.freq_read = 4000000;    // at 8 MHz some reads go wrong
    b.spi_3wire = true;
    b.use_lock = true;
    b.dma_channel = SPI_DMA_CH_AUTO;
    b.pin_sclk = 40;
    b.pin_mosi = 45;
    b.pin_miso = -1;
    b.pin_dc = 41;
    bus.config(b);
    panel.setBus(&bus);

    auto p = panel.config();
    p.pin_cs = 42;
    p.pin_rst = 39;
    p.pin_busy = -1;
    // The 172-pixel glass is centred on the controller's 240-pixel-wide memory.
    p.memory_width = 240;
    p.memory_height = 320;
    p.panel_width = WIDTH;
    p.panel_height = HEIGHT;
    p.offset_x = 34;
    p.offset_y = 0;
    p.readable = true;
    p.invert = true;
    p.rgb_order = false;
    p.bus_shared = false;
    panel.config(p);

    auto l = light.config();
    l.pin_bl = 46;
    l.invert = false;
    l.freq = 12000;
    l.pwm_channel = 7;
    light.config(l);
    panel.setLight(&light);
    setPanel(&panel);
  }

  // The line the panel is refreshing right now. The panel answers with the line it was on when
  // last asked, so ask twice.
  int scanLine() {
    startWrite();
    panel.readCommand(0x45, 0, 4);
    const uint32_t r = panel.readCommand(0x45, 0, 4);
    endWrite();
    return (r & 0xFF) << 8 | (r >> 8 & 0xFF);
  }
};

struct __attribute__((packed)) Header {
  char magic[4];
  uint8_t cmd, arg;
  uint16_t x, y, w, h;
  uint32_t len, crc;
};
static_assert(sizeof(Header) == 22, "header layout");

enum Cmd : uint8_t {
  INFO = 0,
  RAW = 1,        // rectangle of pixels
  ZLIB = 2,       // the same, compressed
  BACKLIGHT = 3,  // arg: brightness
  LIQUID = 4,     // payload: red, green, blue, level in percent
  SNAPSHOT = 5,   // reply line is followed by the liquid at half size, big-endian RGB565
};

static Display lcd;
static uint8_t *rx, *pixels;
static tinfl_decompressor inflator;

static SemaphoreHandle_t lock;  // guards the display, the palette and the front field
static SemaphoreHandle_t fieldReady, fieldDrawn;
static volatile bool showLiquid = true;
// Timing of the liquid; the counters start over whenever the host asks for them.
static volatile uint32_t frames, lateFrames, slowestUs, frameUs, workUs, countedFrom;
static Imu imu;
static liquid::Simulation simulation;
static liquid::Field fields[2], *front = &fields[0], *back = &fields[1];
static liquid::Palette palette;

// The USB FIFO is polled directly. Unread data makes the hardware hold off the
// host, whereas the interrupt-driven drivers drop bytes when their queue fills.
static bool readExact(void *dst, size_t len, uint32_t timeoutMs) {
  auto *p = static_cast<uint8_t *>(dst);
  uint32_t last = millis();
  while (len) {
    int n = usb_serial_jtag_ll_read_rxfifo(p, len > 64 ? 64 : len);
    if (n > 0) {
      p += n;
      len -= n;
      last = millis();
    } else if (millis() - last > timeoutMs) {
      return false;
    }
  }
  return true;
}

static void send(const void *data, size_t len) {
  auto *p = static_cast<const uint8_t *>(data);
  uint32_t last = millis();
  while (millis() - last < 200) {  // give up if nobody is listening
    if (!usb_serial_jtag_ll_txfifo_writable()) continue;
    int n = len ? usb_serial_jtag_ll_write_txfifo(p, len > 64 ? 64 : len) : 0;
    usb_serial_jtag_ll_txfifo_flush();  // the last, empty one ends the transfer
    if (!len) return;
    p += n;
    len -= n;
    last = millis();
  }
}

static void reply(const char *fmt, ...) {
  char buf[200];
  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  send(buf, len < (int)sizeof buf ? len : sizeof buf - 1);
}

// Slide a 4-byte window until it holds the magic, so any garbage is skipped.
static bool findMagic(char *magic) {
  uint8_t c;
  if (!usb_serial_jtag_ll_rxfifo_data_available()) {
    delay(1);
    return false;
  }
  usb_serial_jtag_ll_read_rxfifo(&c, 1);
  memmove(magic, magic + 1, 3);
  magic[3] = c;
  return memcmp(magic, "TDSP", 4) == 0;
}

static void draw(const Header &h) {
  const size_t want = (size_t)h.w * h.h * 2;
  if (!h.w || !h.h || h.x + h.w > WIDTH || h.y + h.h > HEIGHT) {
    reply("TDSP ERR rect\n");
    return;
  }
  const uint8_t *src = rx;
  size_t got = h.len;
  if (h.cmd == ZLIB) {
    size_t inLen = h.len, outLen = want;
    tinfl_init(&inflator);
    tinfl_status st = tinfl_decompress(&inflator, rx, &inLen, pixels, pixels, &outLen,
                                       TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
    if (st != TINFL_STATUS_DONE) {
      reply("TDSP ERR inflate %d\n", (int)st);
      return;
    }
    src = pixels;
    got = outLen;
  }
  if (got != want) {
    reply("TDSP ERR size\n");
    return;
  }
  showLiquid = false;
  xSemaphoreTake(lock, portMAX_DELAY);
  lcd.pushImage(h.x, h.y, h.w, h.h, reinterpret_cast<const lgfx::rgb565_t *>(src));
  xSemaphoreGive(lock);
  reply("TDSP OK\n");
}

static void startLiquid(const uint8_t *settings) {
  xSemaphoreTake(lock, portMAX_DELAY);
  palette.set(settings[0], settings[1], settings[2], true);
  simulation.setLevel(settings[3]);
  xSemaphoreGive(lock);
  showLiquid = true;
}

static void sendSnapshot() {
  constexpr size_t bytes = (WIDTH / 2) * (HEIGHT / 2) * 2;
  static liquid::Field copy;
  xSemaphoreTake(lock, portMAX_DELAY);
  copy = *front;
  xSemaphoreGive(lock);
  palette.render(copy, 0, HEIGHT, 2, (uint16_t *)pixels);
  reply("TDSP OK %u\n", (unsigned)bytes);
  send(pixels, bytes);
}

// The panel redraws itself from its memory 59.2 times a second, taking LINE_US for each of
// LINES lines, a few of which are off screen.
// Filling that memory takes about 11 ms, less than one refresh. If filling starts once the
// refresh is past SAFE_LINE, it can neither overtake that refresh nor be caught by the next, so
// the panel never shows parts of two frames.
static constexpr int SAFE_LINE = 110, LINE_US = 49, LINES = 343;

// Wait for the right moment in the first refresh that has not had a frame yet. Returns holding
// the lock, which is free during the waits so that loop() gets its turn.
static void lockForRefresh() {
  static uint32_t lastRefresh;
  for (;;) {
    xSemaphoreTake(lock, portMAX_DELAY);
    const int line = lcd.scanLine();
    const uint32_t refresh = micros() - line * LINE_US;  // when this refresh began
    const uint32_t gap = refresh - lastRefresh;  // wraps to a huge number if a hair below zero
    const bool fresh = gap > 8000 && gap < UINT32_MAX - 8000;
    if (fresh && line >= SAFE_LINE) {
      frameUs = gap;  // one refresh normally, two if a frame came too late
      lastRefresh = refresh;
      return;
    }
    xSemaphoreGive(lock);
    const int wait = ((fresh ? SAFE_LINE : SAFE_LINE + LINES) - line) * LINE_US;
    if (wait > 2000) vTaskDelay(wait / 1000 - 1);
    else delayMicroseconds(wait + 10);
  }
}

static void drawLiquid() {
  constexpr int ROWS = 64;  // one strip is drawn while the other is on its way to the display
  DMA_ATTR static uint16_t strips[2][WIDTH * ROWS];
  palette.render(*front, 0, ROWS, 1, strips[0]);
  lockForRefresh();
  if (!showLiquid) {  // the host has just taken over
    xSemaphoreGive(lock);
    return;
  }
  int which = 0;
  lcd.startWrite();
  for (int y = 0; y < HEIGHT; y += ROWS, which ^= 1) {
    if (y) palette.render(*front, y, y + ROWS, 1, strips[which]);
    while (lcd.dmaBusy()) {}
    lcd.pushImageDMA(0, y, WIDTH, ROWS, reinterpret_cast<const lgfx::swap565_t *>(strips[which]));
  }
  while (lcd.dmaBusy()) vTaskDelay(1);
  lcd.endWrite();
  xSemaphoreGive(lock);
}

// Draws each finished field while simulateTask is already working on the next one.
static void drawTask(void *) {
  for (;;) {
    xSemaphoreTake(fieldReady, portMAX_DELAY);
    drawLiquid();
    if (frameUs > slowestUs) slowestUs = frameUs;
    if (frameUs > 25000) lateFrames++;
    frames++;
    xSemaphoreGive(fieldDrawn);
  }
}

static void simulateTask(void *) {
  for (;;) {
    if (!showLiquid) {
      vTaskDelay(20);
      continue;
    }
    const uint32_t start = micros();
    float gx = 0, gy = 1;
    if (imu.ok()) imu.pull(gx, gy);
    // Every frame is on screen for a whole number of refreshes, so step by exactly that.
    // Following the clock instead would make the motion jitter.
    simulation.step((frameUs > 25000 ? 2 : 1) / 59.2f, gx, gy);
    simulation.draw(*back);
    workUs = micros() - start;

    xSemaphoreTake(fieldDrawn, portMAX_DELAY);  // this wait also lets the idle task run
    xSemaphoreTake(lock, portMAX_DELAY);
    std::swap(front, back);
    xSemaphoreGive(lock);
    xSemaphoreGive(fieldReady);
  }
}

void setup() {
  rx = (uint8_t *)ps_malloc(FRAME_BYTES);
  pixels = (uint8_t *)ps_malloc(FRAME_BYTES);
  usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);

  lcd.init();
  lcd.setBrightness(200);
  lcd.fillScreen(TFT_BLACK);
  if (!rx || !pixels) lcd.drawString("no PSRAM", 10, 10);

  imu.begin();
  lock = xSemaphoreCreateMutex();
  const uint8_t settings[] = {0x1e, 0x90, 0xff, 40};
  startLiquid(settings);
  fieldReady = xSemaphoreCreateBinary();
  fieldDrawn = xSemaphoreCreateBinary();
  xSemaphoreGive(fieldDrawn);
  xTaskCreatePinnedToCore(simulateTask, "simulate", 8192, nullptr, 1, nullptr, 0);
  // Shares core 1 with loop() and goes first, as a late strip would tear. It leaves loop()
  // the time it spends waiting for the refresh.
  xTaskCreatePinnedToCore(drawTask, "draw", 4096, nullptr, 2, nullptr, 1);
}

void loop() {
  static Header h;
  if (!findMagic(h.magic)) return;
  if (!readExact(&h.cmd, sizeof h - 4, 500)) return;
  memset(h.magic, 0, 4);

  if (h.len > FRAME_BYTES || !rx || !pixels) {
    reply("TDSP ERR length\n");
    return;
  }
  if (!readExact(rx, h.len, 500)) {
    reply("TDSP ERR timeout\n");
    return;
  }
  if (esp_rom_crc32_le(0, rx, h.len) != h.crc) {
    reply("TDSP ERR crc\n");
    return;
  }

  switch (h.cmd) {
    case INFO:
      if (!showLiquid && imu.ok()) {  // otherwise simulateTask keeps the reading fresh
        float gx, gy;
        imu.pull(gx, gy);
      }
      reply("TDSP OK %d %d uptime_ms=%lu showing=%s liquid_fps=%.1f late=%u slowest_ms=%.1f work_ms=%.1f "
            "imu=%.2f,%.2f,%.2f\n",
            WIDTH, HEIGHT, (unsigned long)millis(), showLiquid ? "liquid" : "host",
            frames * 1e6f / (micros() - countedFrom), (unsigned)lateFrames, slowestUs / 1000.0f, workUs / 1000.0f,
            imu.x, imu.y, imu.z);
      frames = lateFrames = slowestUs = 0;
      countedFrom = micros();
      break;
    case RAW:
    case ZLIB:
      draw(h);
      break;
    case BACKLIGHT:
      lcd.setBrightness(h.arg);
      reply("TDSP OK\n");
      break;
    case LIQUID:
      if (h.len != 4) {
        reply("TDSP ERR size\n");
        break;
      }
      startLiquid(rx);
      reply("TDSP OK\n");
      break;
    case SNAPSHOT:
      sendSnapshot();
      break;
    default:
      reply("TDSP ERR command\n");
  }
}
