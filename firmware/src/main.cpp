// USB display firmware for the Waveshare ESP32-S3-LCD-1.47B.
//
// Shows either pixels sent by the host over USB serial (see tinydisplay.py) or something of its
// own: a scrolling message, or something that follows the motion sensor, which is a liquid, a stick
// figure trying to stand up straight, a marble maze, a room behind the glass or an iridescent film. The host can have this setup saved in flash,
// and the display then comes back with it whenever it gets power, with or without a host. The
// BOOT button or a quick double twist of the wrist moves on to the next of these screens, and the
// RESET button to the one before.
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

#include <atomic>
#include <new>
#include <utility>

#include "imu.h"
#include "iridescent.h"
#include "liquid.h"
#include "marquee.h"
#include "maze.h"
#include "room.h"
#include "stickman.h"
#include "store.h"
#include "twist.h"

static constexpr int WIDTH = 172, HEIGHT = 320;
static constexpr int BOOT_BUTTON = 0;  // low while pressed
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
  LIQUID = 4,     // payload: red, green, blue, level in percent (*)
  SNAPSHOT = 5,   // reply line is followed by what the board draws at half size, big-endian RGB565
  STICKMAN = 6,   // payload: red, green, blue, number of flying objects (*)
  MARQUEE = 7,    // payload: message, see marquee.h (*)
  SPEED = 8,      // payload: pixels per second the message moves, u16
  SAVE = 9,       // remember all of this except pixels from the host
  SHOW = 10,      // arg: which of its own screens to show, see Show
  MAZE = 11,      // payload: red, green, blue of the marble, size 1 to 5, number of holes (*)
  ROOM = 12,      // payload: red, green, blue of the wallpaper, 1 for a Christmas tree or 0 (*)
  IRIDESCENT = 13,  // payload: red, green, blue of 6 colours, detail 1 to 5, flow 0 to 10 (*)
};
// (*) also shows that screen, unless arg is 1

static Display lcd;
static uint8_t *rx, *pixels;
static tinfl_decompressor *unpacker;  // for what the host sends
static uint8_t *messages[2];  // the marquee's message, and room to receive the next
static int message = 0;       // which of them is in use
static size_t messageLen = 0;
static uint32_t messageCrc = 0;
static bool messageStored = false;  // whether flash holds the same one

enum class Show : uint8_t { HOST, LIQUID, STICKMAN, MARQUEE, MAZE, ROOM, IRIDESCENT };  // stored in flash

// What simulateTask hands over to be drawn. The pixels are made on the way to the display, except
// those of the stick figure: that takes too long when everything lies in a heap. Of the room there is
// only one, see drawRoom().
struct Frame {
  Show kind;
  union {
    liquid::Field field;
    const uint16_t *painted;
    marquee::View view;
    maze::View game;
    const iridescent::View *film;
  };
  Frame() : kind(Show::LIQUID), field() {}
};

static Frame *snapshot;  // the frame that sendSnapshot() is drawing again

static SemaphoreHandle_t lock;  // guards the display, the colours and the front frame
static SemaphoreHandle_t frameReady, frameDrawn;
static volatile Show show = Show::LIQUID;
static volatile bool newMessage = false;  // asks simulateTask to switch to messages[message]
static store::Config config, stored;
static bool isStored = false;  // whether flash holds what stored says
static volatile bool twisted = false, pressed = false;  // ask loop() for the next screen
static uint32_t twists = 0, presses = 0, savePending = 0;
static bool wasReset = false;  // whether the RESET button is why the board started
// Timing of what the board draws; the counters start over whenever the host asks for them.
static volatile uint32_t frames, lateFrames, slowestUs, frameUs, workUs, countedFrom;
static volatile uint32_t drawUs;  // workUs and drawUs are the longest it took to prepare and to draw a frame;
                                  // both must stay below one refresh, 16.9 ms
static Imu imu;
static twist::Detector detector;
// Fast memory is scarce, so the liquid and the room use the same. Only simulateTask touches it.
static constexpr int ROOM_ROWS = room::Canvas::STRIP, ROOM_STRIPS = HEIGHT / ROOM_ROWS;
struct RoomMemory {
  room::Canvas::Fast fast;
  alignas(4) uint16_t strips[4][WIDTH * ROOM_ROWS];
};
static union Shared {
  liquid::Simulation water;
  RoomMemory room;
  Shared() : water() {}
} shared;
static_assert(sizeof(RoomMemory) <= sizeof(liquid::Simulation), "the room should not need more than the liquid");
static bool roomHasIt = false;
static std::atomic<bool> roomWanted, roomCopied;  // ask for a copy of the room in pixels; and it is being made
static liquid::Palette palette;
static stickman::Simulation figure;
static stickman::Painter painter;
static uint16_t *paintings[2];  // the iridescent film keeps its views there too
static_assert(sizeof(iridescent::View) <= FRAME_BYTES, "paintings");
static iridescent::Film film;
static marquee::Strip strip;
static maze::Game labyrinth;
static room::Room parlour;
static uint8_t *roomBaked;
static room::Canvas::Lists *roomLists;
static room::Canvas::Slow *roomSlow;
extern const uint8_t ROOM_START[] asm("_binary_src_room_bin_start"), ROOM_END[] asm("_binary_src_room_bin_end");
static Frame buffers[2], *front = &buffers[0], *back = &buffers[1];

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
  char buf[300];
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

static tinfl_status inflate(tinfl_decompressor &state, const uint8_t *in, size_t inLen, uint8_t *out, size_t &outLen) {
  tinfl_init(&state);
  return tinfl_decompress(&state, in, &inLen, out, out, &outLen,
                          TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
}

bool marquee::unpack(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen) {
  static tinfl_decompressor state;  // only simulateTask gets here, and setup() before it exists
  size_t got = outLen;
  return inflate(state, in, inLen, out, got) == TINFL_STATUS_DONE && got == outLen;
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
    size_t outLen = want;
    const tinfl_status st = inflate(*unpacker, rx, h.len, pixels, outLen);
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
  show = Show::HOST;
  xSemaphoreTake(lock, portMAX_DELAY);
  lcd.pushImage(h.x, h.y, h.w, h.h, reinterpret_cast<const lgfx::rgb565_t *>(src));
  xSemaphoreGive(lock);
  reply("TDSP OK\n");
}

// Pass the config on to whatever uses it.
static void applyConfig() {
  const uint8_t *l = config.liquid, *s = config.stickman, *m = config.maze, *r = config.room, *i = config.iridescent;
  xSemaphoreTake(lock, portMAX_DELAY);
  palette.set(l[0], l[1], l[2], true);
  painter.set(s[0], s[1], s[2], true);
  figure.setThings(s[3]);
  strip.setSpeed(config.speed);
  labyrinth.setColor(m[0], m[1], m[2]);
  labyrinth.setLayout(m[3], m[4]);
  parlour.set(r[0], r[1], r[2], r[3]);
  film.set(i, i[18], i[19]);
  xSemaphoreGive(lock);
}

// Returns false if there is nothing to show there.
static bool showScreen(Show screen) {
  if (screen == Show::HOST || screen > Show::IRIDESCENT || (screen == Show::MARQUEE && !messageLen)) return false;
  config.show = (uint8_t)screen;
  show = screen;
  return true;
}

// by: 1 for the next screen, -1 for the one before.
static void changeScreen(int by) {
  static const Show ORDER[] = {Show::MARQUEE, Show::LIQUID, Show::STICKMAN, Show::MAZE, Show::ROOM, Show::IRIDESCENT};
  constexpr int COUNT = sizeof ORDER / sizeof *ORDER;
  int at = 0;
  while (ORDER[at] != (Show)config.show) at++;
  do at = (at + by + COUNT) % COUNT;
  while (!showScreen(ORDER[at]));
  savePending = millis() | 1;
}

static void startMarquee(const Header &h) {
  if (!marquee::Strip::valid(messages[!message], h.len)) {
    reply("TDSP ERR message\n");
    return;
  }
  message = !message;
  messageLen = h.len;
  messageCrc = h.crc;
  messageStored = store::holdsMessage(messageLen, messageCrc);
  newMessage = true;
  while (newMessage) delay(1);  // the old message is in use until then
  if (h.arg != 1) showScreen(Show::MARQUEE);
  reply("TDSP OK\n");
}

static bool isSaved() {
  return isStored && config == stored && (messageStored || !messageLen);
}

static bool save() {
  savePending = 0;
  if (isSaved()) return true;
  bool ok = true;
  // Everything stops while flash is written, so do it between two frames.
  xSemaphoreTake(lock, portMAX_DELAY);
  if (messageLen && !messageStored)
    ok = messageStored = store::saveMessage(messages[message], messageLen, messageCrc, [] {
      xSemaphoreGive(lock);
      delay(20);
      xSemaphoreTake(lock, portMAX_DELAY);
    });
  if (ok && !(isStored && config == stored)) ok = isStored = store::save(config);
  if (ok) stored = config;
  xSemaphoreGive(lock);
  return ok;
}

// Read the saved setup. Runs before the tasks exist.
static void restore() {
  config.show = (uint8_t)Show::LIQUID;
  config.brightness = 200;
  const uint8_t liquid[] = {0x1e, 0x90, 0xff, 40}, stickman[] = {0xf4, 0xf1, 0xe8, 5},
                maze[] = {0x3d, 0x8b, 0xff, 2, 4}, room[] = {0x4f, 0x7f, 0x78, 0},
                iridescent[] = {0xff, 0x5f, 0xa2, 0xff, 0xd3, 0x6e, 0x6e, 0xf3, 0xc5, 0x3f,
                                0xa9, 0xff, 0x8a, 0x5c, 0xff, 0xff, 0x8b, 0xe0, 3,    4};
  memcpy(config.liquid, liquid, 4);
  memcpy(config.stickman, stickman, 4);
  memcpy(config.maze, maze, 5);
  memcpy(config.room, room, 4);
  memcpy(config.iridescent, iridescent, 20);
  config.speed = 90;
  isStored = store::load(config);
  stored = config;
  messageLen = store::loadMessage(messages[message], marquee::MAX_BYTES);
  if (marquee::Strip::valid(messages[message], messageLen)) {
    messageCrc = esp_rom_crc32_le(0, messages[message], messageLen);
    messageStored = true;
    strip.setSpeed(config.speed);
    strip.open(messages[message]);
  } else {
    messageLen = 0;
  }
  applyConfig();
  if (!showScreen((Show)config.show)) showScreen(Show::LIQUID);

  // The RESET button cannot be read, as it restarts the processor. To that this looks like power-on,
  // but the sensor's note tells the difference, and also what was showing.
  const int before = imu.note();
  wasReset = before >= 0 && esp_reset_reason() == ESP_RST_POWERON;
  if (wasReset) {
    showScreen((Show)before);  // may not have been saved yet
    changeScreen(-1);
  }
}

static void copyRows(const uint16_t *from, int y0, int y1, int step, uint16_t *out) {
  if (step == 1) {
    memcpy(out, from + y0 * WIDTH, (y1 - y0) * WIDTH * 2);
    return;
  }
  for (int y = y0; y < y1; y += step)
    for (int x = 0; x < WIDTH; x += step) *out++ = from[y * WIDTH + x];
}

static void render(const Frame &f, int y0, int y1, int step, uint16_t *out) {
  if (f.kind == Show::MARQUEE) strip.render(f.view, y0, y1, step, out);
  else if (f.kind == Show::STICKMAN) copyRows(f.painted, y0, y1, step, out);
  else if (f.kind == Show::MAZE) labyrinth.render(f.game, y0, y1, step, out);
  else if (f.kind == Show::IRIDESCENT) film.render(*f.film, y0, y1, step, out);
  else palette.render(f.field, y0, y1, step, out);
}

static void sendSnapshot() {
  constexpr size_t bytes = (WIDTH / 2) * (HEIGHT / 2) * 2;
  Frame &copy = *snapshot;
  copy.kind = Show::ROOM;
  while (show != Show::ROOM && copy.kind == Show::ROOM) {
    xSemaphoreTake(lock, portMAX_DELAY);
    copy = *front;
    xSemaphoreGive(lock);
    if (copy.kind != Show::ROOM) render(copy, 0, HEIGHT, 2, (uint16_t *)pixels);
    else if (show == Show::HOST) break;  // the room is gone
    else delay(2);                       // something else is about to take its place
  }
  if (show == Show::ROOM) {
    roomWanted = true;
    while (roomWanted) delay(1);
  } else if (copy.kind == Show::ROOM) {
    memset(pixels, 0, bytes);
  }
  // Chromium's serial port on macOS loses bytes that are 0xFF. Make red or blue one step darker
  // where that avoids them.
  for (size_t i = 0; i < bytes; i += 2) {
    if (pixels[i] == 0xFF) pixels[i] = 0xF7;
    if (pixels[i + 1] == 0xFF) pixels[i + 1] = 0xFE;
  }
  reply("TDSP OK %u\n", (unsigned)bytes);
  send(pixels, bytes);
}

// The panel redraws itself from its memory 59.2 times a second, taking LINE_US for each of
// LINES lines, a few of which are off screen.
// Filling that memory takes about 11 ms, less than one refresh. If filling starts once the
// refresh is past SAFE_LINE, it can neither overtake that refresh nor be caught by the next, so
// the panel never shows parts of two frames.
static constexpr int SAFE_LINE = 110, LINE_US = 49, LINES = 343;

// One strip is drawn while the other is on its way to the display.
static constexpr int ROWS = 64;
DMA_ATTR static uint16_t strips[2][WIDTH * ROWS];

// If this is the right moment, in the first refresh that has not had a frame yet, returns 0 and holds
// the lock. Or else returns for how many microseconds to wait.
static int tryRefresh() {
  static uint32_t lastRefresh;
  xSemaphoreTake(lock, portMAX_DELAY);
  const int line = lcd.scanLine();
  const uint32_t refresh = micros() - line * LINE_US;  // when this refresh began
  const uint32_t gap = refresh - lastRefresh;  // wraps to a huge number if a hair below zero
  const bool fresh = gap > 8000 && gap < UINT32_MAX - 8000;
  if (fresh && line >= SAFE_LINE) {
    frameUs = gap;  // one refresh normally, two if a frame came too late
    lastRefresh = refresh;
    return 0;
  }
  xSemaphoreGive(lock);
  return ((fresh ? SAFE_LINE : SAFE_LINE + LINES) - line) * LINE_US + 10;
}

// Sleeps for a more exact time than vTaskDelay, which goes by the millisecond.
static void pauseUntil(uint32_t time) {
  static esp_timer_handle_t alarm;
  if (!alarm) {
    esp_timer_create_args_t args = {};
    args.callback = [](void *task) { xTaskNotifyGive((TaskHandle_t)task); };
    args.arg = xTaskGetCurrentTaskHandle();  // only drawTask gets here
    ESP_ERROR_CHECK(esp_timer_create(&args, &alarm));
  }
  for (int left; (left = time - micros()) > 0;) {
    if (left < 60) {
      delayMicroseconds(left);
    } else if (esp_timer_start_once(alarm, left - 20) == ESP_OK) {  // it takes a moment to wake up
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      esp_timer_stop(alarm);  // if something else woke it
    }
  }
}

// Returns holding the lock, which is free during the waits so that loop() gets its turn.
static void lockForRefresh() {
  while (const int wait = tryRefresh()) pauseUntil(micros() + wait);
}

// The room takes both processors to paint, and there is no time to spare for keeping the pixels
// somewhere. So they do it while the picture is already on its way to the display. Each takes the next
// strip, as long as there are any left and there is a free buffer to paint it in. drawTask sends them.
static constexpr int ROOM_BUFFERS = 8;
static uint16_t *roomBuffers[ROOM_BUFFERS];
static std::atomic<int> stripsTaken, stripsPainted, stripsSent;
static std::atomic<bool> stripReady[ROOM_STRIPS];
static SemaphoreHandle_t roomPainted;  // when all of them are
static TaskHandle_t simulator, helper, drawer;

static void beginRoom() {
  stripsTaken = stripsPainted = stripsSent = 0;
  for (auto &r : stripReady) r = false;
  roomCopied = roomWanted.load();
}

static bool paintStrip(int painter) {
  int strip = stripsTaken;
  do
    if (strip >= ROOM_STRIPS || strip - stripsSent >= ROOM_BUFFERS) return false;
  while (!stripsTaken.compare_exchange_weak(strip, strip + 1));
  uint16_t *const buffer = roomBuffers[strip % ROOM_BUFFERS];
  parlour.paint(strip * ROOM_ROWS, buffer, painter);
  if (roomCopied) copyRows(buffer, 0, ROOM_ROWS, 2, (uint16_t *)pixels + strip * (ROOM_ROWS / 2) * (WIDTH / 2));
  stripReady[strip] = true;
  xTaskNotifyGive(drawer);
  if (stripsPainted.fetch_add(1) == ROOM_STRIPS - 1) {
    if (roomCopied) roomCopied = roomWanted = false;
    xSemaphoreGive(roomPainted);
  }
  return true;
}

static void paintRoom(int painter) {
  while (stripsTaken < ROOM_STRIPS)
    if (!paintStrip(painter)) ulTaskNotifyTake(pdTRUE, 1);
}

static void helpTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    paintRoom(1);
  }
}

static void drawRoom() {
  constexpr int SEND_US = WIDTH * ROOM_ROWS * 16 / 80;  // at 80 MHz
  const uint32_t start = micros();
  uint32_t busyUntil = 0;
  bool dropped = false;  // if the host has just taken over
  for (int strip = 0; strip < ROOM_STRIPS; strip++) {
    while (!stripReady[strip]) ulTaskNotifyTake(pdTRUE, 1);
    if (!strip) {
      lockForRefresh();
      dropped = show == Show::HOST;
      lcd.startWrite();
    } else if (!dropped) {
      pauseUntil(busyUntil);
      while (lcd.dmaBusy()) {}
    }
    stripsSent = strip;  // so there is a free buffer
    xTaskNotifyGive(simulator);
    xTaskNotifyGive(helper);
    if (dropped) continue;
    lcd.pushImageDMA(0, strip * ROOM_ROWS, WIDTH, ROOM_ROWS, reinterpret_cast<const lgfx::swap565_t *>(roomBuffers[strip % ROOM_BUFFERS]));
    busyUntil = micros() + SEND_US;
  }
  if (!dropped) pauseUntil(busyUntil);
  while (lcd.dmaBusy()) {}
  lcd.endWrite();
  xSemaphoreGive(lock);
  const uint32_t took = micros() - start;
  if (took > drawUs) drawUs = took;
}

static void drawFrame() {
  uint32_t start = micros();
  render(*front, 0, ROWS, 1, strips[0]);
  const uint32_t first = micros() - start;
  lockForRefresh();
  start = micros();
  if (show == Show::HOST) {  // it has just taken over
    xSemaphoreGive(lock);
    return;
  }
  int which = 0;
  lcd.startWrite();
  for (int y = 0; y < HEIGHT; y += ROWS, which ^= 1) {
    if (y) render(*front, y, y + ROWS, 1, strips[which]);
    while (lcd.dmaBusy()) {}
    lcd.pushImageDMA(0, y, WIDTH, ROWS, reinterpret_cast<const lgfx::swap565_t *>(strips[which]));
  }
  while (lcd.dmaBusy()) vTaskDelay(1);
  lcd.endWrite();
  xSemaphoreGive(lock);
  const uint32_t took = first + micros() - start;
  if (took > drawUs) drawUs = took;
}

// Draws each finished frame while simulateTask is already working on the next one.
static void drawTask(void *) {
  for (;;) {
    xSemaphoreTake(frameReady, portMAX_DELAY);
    if (front->kind == Show::ROOM) drawRoom();
    else drawFrame();
    if (frameUs > slowestUs) slowestUs = frameUs;
    if (frameUs > 25000) lateFrames++;
    frames++;
    xSemaphoreGive(frameDrawn);
  }
}

// Kept apart from each other: merged into one function, the compiler makes the liquid 10% slower.
static __attribute__((noinline)) void stepLiquid(float dt, float gx, float gy) {
  liquid::Simulation &water = shared.water;
  if (roomHasIt) {
    new (&water) liquid::Simulation();
    roomHasIt = false;
  }
  water.setLevel(config.liquid[3]);
  water.step(dt, gx, gy);
  water.draw(back->field);
}

static __attribute__((noinline)) void stepStickman(float dt, float gx, float gy) {
  static stickman::Scene scene;
  uint16_t *const pixels = paintings[back - buffers];
  figure.step(dt, gx, gy);
  figure.draw(scene);
  // Painting goes back and forth over the pixels, so do it in fast memory, a strip at a time.
  constexpr int ROWS = 32;
  static uint16_t strip[WIDTH * ROWS] __attribute__((aligned(4)));
  for (int y = 0; y < HEIGHT; y += ROWS) {
    painter.render(scene, y, y + ROWS, 1, strip);
    memcpy(pixels + y * WIDTH, strip, sizeof strip);
  }
  back->painted = pixels;
}

static __attribute__((noinline)) void stepMarquee(float dt) {
  back->view = strip.step(dt);
}

static __attribute__((noinline)) void stepMaze(float dt, float gx, float gy, bool entering) {
  if (entering) labyrinth.enter();
  labyrinth.step(dt, gx, gy, back->game);
}

static __attribute__((noinline)) void stepRoom(float dt, bool entering) {
  if (!roomHasIt) {
    roomHasIt = true;
    parlour.begin(roomBaked, ROOM_END - ROOM_START, &shared.room.fast, roomLists, roomSlow, esp_random());
  }
  if (entering) parlour.enter();
  // From the sensor's directions to the room's: x right, y down, z away from the viewer.
  constexpr float RADIANS = 0.0174533f;
  parlour.step(dt, {{imu.x, -imu.y, imu.z}, {-imu.turnX * RADIANS, imu.turnY * RADIANS, -imu.turnZ * RADIANS}});
}

static __attribute__((noinline)) void stepIridescent(float dt, float gx, float gy) {
  auto *const view = reinterpret_cast<iridescent::View *>(paintings[back - buffers]);
  film.step(dt, gx, gy, imu.ok() ? imu.z : 0, *view);
  back->film = view;
}

// Called for every frame, which is often enough to notice a quick tap.
static void watchButton() {
  static int released = 0;  // for how long; when let go, the contacts can bounce
  if (digitalRead(BOOT_BUTTON)) {
    released++;
  } else {
    if (released >= 3) pressed = true;
    released = 0;
  }
}

static void simulateTask(void *) {
  Show before = Show::HOST;
  for (;;) {
    watchButton();
    if (newMessage) {
      xSemaphoreTake(frameDrawn, portMAX_DELAY);  // the old message may still be being drawn
      strip.open(messages[message]);
      xSemaphoreGive(frameDrawn);
      newMessage = false;
    }
    const Show now = show;
    const bool entering = now != before;
    before = now;
    if (now == Show::HOST) {
      vTaskDelay(20);
      continue;
    }
    const uint32_t start = micros();
    if (entering) imu.keepNote((uint8_t)now);
    float gx = 0, gy = 1;
    if (imu.ok()) imu.pull(gx, gy);
    // Every frame is on screen for a whole number of refreshes, so step by exactly that.
    // Following the clock instead would make the motion jitter.
    const float dt = (frameUs > 25000 ? 2 : 1) / 59.2f;
    if (detector.step(dt, imu.turnX, imu.turnY, imu.turnZ)) twisted = true;
    back->kind = now;
    if (now == Show::MARQUEE) stepMarquee(dt);
    else if (now == Show::STICKMAN) stepStickman(dt, gx, gy);
    else if (now == Show::MAZE) stepMaze(dt, gx, gy, entering);
    else if (now == Show::ROOM) stepRoom(dt, entering);
    else if (now == Show::IRIDESCENT) stepIridescent(dt, gx, gy);
    else stepLiquid(dt, gx, gy);
    const uint32_t took = micros() - start;
    if (took > workUs) workUs = took;

    xSemaphoreTake(frameDrawn, portMAX_DELAY);  // this wait also lets the idle task run
    xSemaphoreTake(lock, portMAX_DELAY);
    std::swap(front, back);
    xSemaphoreGive(lock);
    if (now == Show::ROOM) beginRoom();
    xSemaphoreGive(frameReady);
    if (now == Show::ROOM) {
      xTaskNotifyGive(helper);
      paintRoom(0);
      xSemaphoreTake(roomPainted, portMAX_DELAY);  // what is in the room can move again
    }
  }
}

void setup() {
  rx = (uint8_t *)ps_malloc(FRAME_BYTES);
  pixels = (uint8_t *)ps_malloc(FRAME_BYTES);
  unpacker = (tinfl_decompressor *)ps_malloc(sizeof(tinfl_decompressor));
  if (void *const p = ps_malloc(sizeof(Frame))) snapshot = new (p) Frame();
  for (uint8_t *&m : messages) m = (uint8_t *)ps_malloc(marquee::MAX_BYTES);
  for (uint16_t *&p : paintings) p = (uint16_t *)ps_malloc(FRAME_BYTES);
  auto *board = (uint16_t *)ps_malloc(FRAME_BYTES);
  roomBaked = (uint8_t *)ps_malloc(ROOM_END - ROOM_START);  // twice as fast there as in flash
  roomLists = (room::Canvas::Lists *)heap_caps_malloc(sizeof(room::Canvas::Lists), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  roomSlow = (room::Canvas::Slow *)ps_malloc(sizeof(room::Canvas::Slow));
  auto *slots = (uint8_t *)ps_malloc(marquee::Strip::SLOTS * marquee::Strip::SLOT_BYTES);
  usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);

  lcd.init();
  lcd.fillScreen(TFT_BLACK);
  if (!rx || !pixels || !unpacker || !snapshot || !messages[0] || !messages[1] || !paintings[0] || !paintings[1] || !board || !slots ||
      !roomBaked || !roomLists || !roomSlow) {
    lcd.setBrightness(200);
    lcd.drawString("no PSRAM", 10, 10);
    for (;;) delay(1000);
  }

  memcpy(roomBaked, ROOM_START, ROOM_END - ROOM_START);
  pinMode(BOOT_BUTTON, INPUT_PULLUP);
  imu.begin();
  lock = xSemaphoreCreateMutex();
  strip.begin(slots);
  labyrinth.begin(board, esp_random());
  film.begin();
  restore();
  lcd.setBrightness(config.brightness);
  frameReady = xSemaphoreCreateBinary();
  frameDrawn = xSemaphoreCreateBinary();
  roomPainted = xSemaphoreCreateBinary();
  for (int i = 0; i < ROOM_BUFFERS; i++) roomBuffers[i] = i < 4 ? strips[i / 2] + i % 2 * WIDTH * ROOM_ROWS : shared.room.strips[i - 4];
  xSemaphoreGive(frameDrawn);
  xTaskCreatePinnedToCore(helpTask, "help", 4096, nullptr, 2, &helper, 1);
  xTaskCreatePinnedToCore(simulateTask, "simulate", 8192, nullptr, 1, &simulator, 0);
  // Shares core 1 with helpTask and loop() and goes first, as a late strip would tear. It leaves
  // them the time it spends waiting for the refresh, of which loop() gets what helpTask does not need.
  xTaskCreatePinnedToCore(drawTask, "draw", 4096, nullptr, 3, &drawer, 1);
}

void loop() {
  static Header h;
  if (twisted) {
    twisted = false;
    if (show != Show::HOST) {
      twists++;
      changeScreen(1);
    }
  }
  if (pressed) {
    pressed = false;
    presses++;
    if (show == Show::HOST) showScreen((Show)config.show);  // back from the host's picture
    else changeScreen(1);
  }
  if (savePending && (int32_t)(millis() - savePending) > 3000) save();  // may be 1 ms ahead
  if (!findMagic(h.magic)) return;
  if (!readExact(&h.cmd, sizeof h - 4, 500)) return;
  memset(h.magic, 0, 4);

  uint8_t *const payload = h.cmd == MARQUEE ? messages[!message] : rx;
  if (h.len > (h.cmd == MARQUEE ? marquee::MAX_BYTES : FRAME_BYTES)) {
    reply("TDSP ERR length\n");
    return;
  }
  if (!readExact(payload, h.len, 500)) {
    reply("TDSP ERR timeout\n");
    return;
  }
  if (esp_rom_crc32_le(0, payload, h.len) != h.crc) {
    reply("TDSP ERR crc\n");
    return;
  }

  switch (h.cmd) {
    case INFO: {
      if (show == Show::HOST && imu.ok()) {  // otherwise simulateTask keeps the reading fresh
        float gx, gy;
        imu.pull(gx, gy);
      }
      static const char *const NAMES[] = {"host", "liquid", "stickman", "marquee", "maze", "room", "iridescent"};
      reply("TDSP OK %d %d uptime_ms=%lu showing=%s fps=%.1f late=%u slowest_ms=%.1f work_ms=%.1f draw_ms=%.1f "
            "imu=%.2f,%.2f,%.2f turn=%.0f,%.0f,%.0f twists=%u presses=%u knocks=%u reset=%d saved=%d\n",
            WIDTH, HEIGHT, (unsigned long)millis(), NAMES[(int)show],
            frames * 1e6f / (micros() - countedFrom), (unsigned)lateFrames, slowestUs / 1000.0f, workUs / 1000.0f,
            drawUs / 1000.0f, imu.x, imu.y, imu.z, imu.turnX, imu.turnY, imu.turnZ,
            (unsigned)twists, (unsigned)presses, (unsigned)parlour.knocks(), wasReset, isSaved());
      frames = lateFrames = slowestUs = workUs = drawUs = 0;
      countedFrom = micros();
      break;
    }
    case RAW:
    case ZLIB:
      draw(h);
      break;
    case BACKLIGHT:
      config.brightness = h.arg;
      lcd.setBrightness(h.arg);
      reply("TDSP OK\n");
      break;
    case LIQUID:
    case STICKMAN:
      if (h.len != 4) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(h.cmd == LIQUID ? config.liquid : config.stickman, rx, 4);
      applyConfig();
      if (h.arg != 1) showScreen(h.cmd == LIQUID ? Show::LIQUID : Show::STICKMAN);
      reply("TDSP OK\n");
      break;
    case MAZE:
      if (h.len != 5) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(config.maze, rx, 5);
      applyConfig();
      if (h.arg != 1) showScreen(Show::MAZE);
      reply("TDSP OK\n");
      break;
    case ROOM:
      if (h.len != 4) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(config.room, rx, 4);
      applyConfig();
      if (h.arg != 1) showScreen(Show::ROOM);
      reply("TDSP OK\n");
      break;
    case IRIDESCENT:
      if (h.len != 20) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(config.iridescent, rx, 20);
      applyConfig();
      if (h.arg != 1) showScreen(Show::IRIDESCENT);
      reply("TDSP OK\n");
      break;
    case MARQUEE:
      startMarquee(h);
      break;
    case SPEED:
      if (h.len != 2) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(&config.speed, rx, 2);
      strip.setSpeed(config.speed);
      if (!config.speed && messageLen) {  // open it again, so that it rests at its beginning
        newMessage = true;
        while (newMessage) delay(1);
      }
      reply("TDSP OK\n");
      break;
    case SAVE:
      reply(save() ? "TDSP OK\n" : "TDSP ERR flash\n");
      break;
    case SHOW:
      reply(showScreen((Show)h.arg) ? "TDSP OK\n" : "TDSP ERR screen\n");
      break;
    case SNAPSHOT:
      sendSnapshot();
      break;
    default:
      reply("TDSP ERR command\n");
  }
}
