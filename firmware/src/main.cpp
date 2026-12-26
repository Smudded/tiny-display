// USB display firmware for the Waveshare ESP32-S3-LCD-1.47B.
//
// Shows either pixels sent by the host over USB serial (see tinydisplay.py) or something of its
// own: a scrolling message, or something that follows the motion sensor, which is a liquid, a stick
// figure trying to stand up straight, a marble maze, a room behind the glass, an iridescent film, a
// small world that makes its own history, a pet made of jelly or a tree on a hill. The host can have this
// setup saved in flash, and the display then comes back with it whenever it gets power, with or without a
// host. The BOOT button or a quick double twist of the wrist moves on to the next of these screens, and the
// RESET button to the one before. Only the pet has the BOOT button to himself: there it is a hand that
// strokes him.
//
// The host can also use Bluetooth, see ble.h. The packets are the same.
//
// Packet, little-endian:
//   "TDSP" | cmd u8 | arg u8 | x y w h u16 | payload_len u32 | payload_crc32 u32 | payload
// Every packet gets one reply line: "TDSP OK ..." or "TDSP ERR ...".

#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <esp_freertos_hooks.h>
#include <esp_rom_crc.h>
#include <hal/usb_serial_jtag_ll.h>
#include <rom/miniz.h>

#include <atomic>
#include <new>
#include <utility>

#include "ble.h"
#include "boat.h"
#include "imu.h"
#include "iridescent.h"
#include "knock.h"
#include "liquid.h"
#include "marquee.h"
#include "maze.h"
#include "pet.h"
#include "room.h"
#include "stickman.h"
#include "store.h"
#include "tree_scene.h"
#include "twist.h"
#include "version.h"
#include "world_scene.h"
#include "world_store.h"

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
  WORLD = 14,       // payload: pace 0 to 3, see PACES; 1 to begin a new world or 0 (*)
  CHRONICLE = 15,   // reply line is followed by text, see sendChronicle(); arg: 1 for smaller events too
  TRICK = 16,       // arg: what the stick figure should do now, see stickman::Trick
  PET = 17,         // payload: red, green, blue of the pet (*)
  BOAT = 18,        // payload: what floats in the liquid, see boat::Kind (*)
  TREE = 19,        // payload: pace 0 to 2, see TICK_MS; 1 to begin with a new hill or 0; tree::Weather to see now or 255;
                    // and if there is a fourth byte, years that are to pass at once (*)
};
// (*) also shows that screen, unless arg is 1

static Display lcd;
static uint8_t *rx, *pixels;
static tinfl_decompressor *unpacker;  // for what the host sends
static tinfl_decompressor *spareUnpacker;  // for a new message while shared is in use
static uint8_t *messages[2];  // the marquee's message, and room to receive the next
static int message = 0;       // which of them is in use
static size_t messageLen = 0;
static uint32_t messageCrc = 0;
static bool messageStored = false;  // whether flash holds the same one

enum class Show : uint8_t { HOST, LIQUID, STICKMAN, MARQUEE, MAZE, ROOM, IRIDESCENT, WORLD, PET, TREE };  // stored in flash

// What simulateTask hands over to be drawn. The pixels are made on the way to the display, except
// those of the stick figure, the pet, the world and the tree: that takes too long. Of the room there is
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
  boat::View boat;  // in the liquid
  Frame() : kind(Show::LIQUID), field(), boat() {}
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
static volatile uint32_t allFrames, allLate;  // since the start
static volatile uint32_t frames, lateFrames, slowestUs, frameUs, workUs, countedFrom;
static volatile uint32_t drawUs;  // workUs and drawUs are the longest it took to prepare and to draw a frame;
                                  // both must stay below one refresh, 16.9 ms
static Imu imu;
static twist::Detector detector;
// Fast memory is scarce, so all screens use the same. Only simulateTask touches it.
static constexpr int ROOM_ROWS = room::Canvas::STRIP, ROOM_STRIPS = HEIGHT / ROOM_ROWS, ROOM_BUFFERS = 5;
struct RoomMemory {
  room::Canvas::Fast fast;
  room::Canvas::Lists lists;
  alignas(4) uint16_t strips[ROOM_BUFFERS - 4][WIDTH * ROOM_ROWS];  // it uses those of the other screens too
};
static constexpr int WORK_ROWS = 32;
struct PetMemory {
  alignas(4) uint16_t strips[2][WIDTH * WORK_ROWS];  // one for each processor
  pet::Painter painter;
  pet::Scene scene;
};
struct TreeMemory {
  alignas(4) uint16_t strips[2][WIDTH * WORK_ROWS];  // one for each processor
  tree::Scene scene;
  tree::View view;                                   // only treeTask touches it while treeShown
  uint8_t clouds[tree::Scene::CLOUD_BYTES];
};
static union Shared {
  liquid::Simulation water;
  RoomMemory room;
  alignas(4) uint16_t strip[WIDTH * WORK_ROWS];  // for the world
  alignas(4) uint16_t figure[2][WIDTH * WORK_ROWS];  // for the stick figure, one for each processor
  PetMemory pet;
  TreeMemory tree;
  tinfl_decompressor unpacker;                   // for the marquee
  Shared() : water() {}
} shared;
enum class Owner { LIQUID, ROOM, TREE, OTHER };  // of what is in there; the others keep nothing
static Owner owner = Owner::LIQUID;
static std::atomic<bool> roomWanted, roomCopied;  // ask for a copy of the room in pixels; and it is being made
static liquid::Palette palette;
static boat::Simulation vessel;
static stickman::Simulation figure;
static stickman::Painter painter;
static pet::Simulation *blot;
static uint16_t *paintings[2];  // for the stick figure, the pet, the world and the tree; the iridescent film keeps its views there too
static_assert(sizeof(iridescent::View) <= FRAME_BYTES, "paintings");
static iridescent::Film film;
static marquee::Strip strip;
static maze::Game labyrinth;
static room::Room parlour;
static uint8_t *roomBaked;
static room::Canvas::Slow *roomSlow;
extern const uint8_t ROOM_START[] asm("_binary_src_room_bin_start"), ROOM_END[] asm("_binary_src_room_bin_end");

// The world goes on whichever screen is showing: historyTask works out its years and paints its map,
// in the time that nothing else needs.
struct WorldMemory {
  world::World world;
  world::World::Scratch scratch;
  uint16_t map[WIDTH * HEIGHT], next[WIDTH * HEIGHT];  // as it is seen, and to be taken over
  world::View view;                                    // paints next
  world::Life life;                                    // that goes with next
  uint8_t clouds[world::Scene::CLOUD_BYTES];
  uint8_t letters[WIDTH * world::CAPTION_H];
  uint8_t sector[world_store::SECTOR];
};
static WorldMemory *globe;
static world::Scene scene;           // only simulateTask touches it
static SemaphoreHandle_t worldLock;  // held while a year passes
static constexpr uint32_t PACES[] = {60000, 10000, 2000, 200};  // ms per year
static std::atomic<bool> nextReady, lettersReady;  // set by historyTask, cleared by simulateTask when it is done with them
static int lettersHeight;
static std::atomic<bool> newWorld, quakeWanted, windWanted, rumble;
static float windToX, windToY;
static uint32_t worldSaved;  // count of the last save, 0 if there is none
static volatile uint32_t yearUs, mapUs, eraseUs;  // the longest each took

// The hill also goes on whichever screen is showing: treeTask makes its time pass, and paints the tree
// as the wind bends it, in the time that nothing else needs.
struct Grove {
  tree::Hill hill;
  uint16_t layers[2][WIDTH * HEIGHT];  // as it is seen, and to be taken over
  uint16_t ground[tree::View::GROUND_ROOM];
  tree::Look looks[2];                 // that go with the layers
  uint8_t sector[world_store::SECTOR];
};
static Grove *grove;
static SemaphoreHandle_t hillLock;  // held while time passes there
static constexpr uint32_t TICK_MS[] = {1250, 2500, 156};  // a day takes 2 minutes, 4 minutes or 15 seconds
static std::atomic<bool> treeShown, treeBusy;  // set by simulateTask, and by treeTask while it uses shared
static std::atomic<bool> layerReady;           // set by treeTask, cleared by simulateTask when it has taken it over
static std::atomic<int> layerSeen;             // which one is
static std::atomic<bool> newHill;
static std::atomic<int> weatherWanted{255};
static std::atomic<int> ticksWanted;  // time that is to pass as fast as it can
static TaskHandle_t gardener, treeHelper;
static constexpr int TREE_PIECES = tree::View::BANDS + 1;  // the last one is what the animals have to know about it
static std::atomic<int> bandsTaken{TREE_PIECES}, bandsLeft;  // the next one to paint, and those not finished
static volatile uint32_t tickedAt;             // ms
static uint32_t treeSaved;                     // count of the last save, 0 if there is none
static volatile uint32_t tickUs, layerUs, layersPainted, stepUs;  // the longest each took

static Frame buffers[2], *front = &buffers[0], *back = &buffers[1];

static bool overBluetooth = false;  // where the packet that is being answered came from

// The USB FIFO is polled directly. Unread data makes the hardware hold off the
// host, whereas the interrupt-driven drivers drop bytes when their queue fills.
static bool readExact(void *dst, size_t len, uint32_t timeoutMs) {
  auto *p = static_cast<uint8_t *>(dst);
  uint32_t last = millis();
  if (overBluetooth) timeoutMs *= 6;  // it can stall when others use the air
  while (len) {
    int n;
    if (overBluetooth) {
      n = ble::read(p, len);
      if (!n) delay(1);
    } else {
      n = usb_serial_jtag_ll_read_rxfifo(p, len > 64 ? 64 : len);
    }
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
  if (overBluetooth) {
    ble::gently = show == Show::ROOM && len > 1000 ? 30 : 0;
    return ble::send(p, len);
  }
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
  char buf[1000];
  va_list ap;
  va_start(ap, fmt);
  int len = vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  send(buf, len < (int)sizeof buf ? len : sizeof buf - 1);
}

// How warm it is inside the chip, in degrees Celsius. The app asks for INFO all the time, so do not measure each time.
static float temperature() {
  static float celsius = NAN;
  static uint32_t measuredAt = 0;
  if (isnan(celsius) || millis() - measuredAt > 2000) {
    celsius = temperatureRead();
    measuredAt = millis();
  }
  return celsius;
}

// Slide a 4-byte window until it holds the magic, so any garbage is skipped.
static bool findMagic() {
  static char windows[2][4];
  if (ble::changed()) memset(windows[1], 0, 4);
  uint8_t c;
  if (usb_serial_jtag_ll_rxfifo_data_available()) {
    overBluetooth = false;
    usb_serial_jtag_ll_read_rxfifo(&c, 1);
  } else if (ble::available()) {
    overBluetooth = true;
    ble::read(&c, 1);
  } else {
    delay(1);
    return false;
  }
  char *const magic = windows[overBluetooth];
  memmove(magic, magic + 1, 3);
  magic[3] = c;
  if (memcmp(magic, "TDSP", 4)) return false;
  memset(magic, 0, 4);
  return true;
}

static tinfl_status inflate(tinfl_decompressor &state, const uint8_t *in, size_t inLen, uint8_t *out, size_t &outLen) {
  tinfl_init(&state);
  return tinfl_decompress(&state, in, &inLen, out, out, &outLen,
                          TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
}

bool marquee::unpack(const uint8_t *in, size_t inLen, uint8_t *out, size_t outLen) {
  // Only simulateTask gets here, and setup() before it exists.
  tinfl_decompressor &state = owner == Owner::OTHER ? shared.unpacker : *spareUnpacker;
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
  if (config.world[0] > 3) config.world[0] = 1;
  if (config.boat >= boat::KINDS) config.boat = boat::NONE;
  if (config.tree > 2) config.tree = 0;
  xSemaphoreGive(lock);
}

// Returns false if there is nothing to show there.
static bool showScreen(Show screen) {
  if (screen == Show::HOST || screen > Show::TREE || (screen == Show::MARQUEE && !messageLen)) return false;
  config.show = (uint8_t)screen;
  show = screen;
  return true;
}

// by: 1 for the next screen, -1 for the one before.
static void changeScreen(int by) {
  static const Show ORDER[] = {Show::MARQUEE, Show::LIQUID, Show::STICKMAN, Show::MAZE, Show::ROOM, Show::IRIDESCENT, Show::WORLD, Show::PET, Show::TREE};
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
                                0xa9, 0xff, 0x8a, 0x5c, 0xff, 0xff, 0x8b, 0xe0, 3,    4},
                pet[] = {0x5a, 0xdc, 0xbe};
  memcpy(config.liquid, liquid, 4);
  memcpy(config.stickman, stickman, 4);
  memcpy(config.maze, maze, 5);
  memcpy(config.room, room, 4);
  memcpy(config.iridescent, iridescent, 20);
  config.speed = 90;
  config.world[0] = 1, config.world[1] = 0;
  memcpy(config.pet, pet, 3);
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
  else if (f.kind == Show::STICKMAN || f.kind == Show::WORLD || f.kind == Show::PET || f.kind == Show::TREE) copyRows(f.painted, y0, y1, step, out);
  else if (f.kind == Show::MAZE) labyrinth.render(f.game, y0, y1, step, out);
  else if (f.kind == Show::IRIDESCENT) film.render(*f.film, y0, y1, step, out);
  else {
    palette.render(f.field, y0, y1, step, out);
    boat::Painter(f.boat, y0, y1, step, out).paint(f.field, palette);
  }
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

// The tree gets a frame for every other refresh. The rest of the time goes to painting its branches, and
// at twice the rate they would move only once a second.
// If this is the right moment, in the first refresh that has not had a frame yet, returns 0 and holds
// the lock. Or else returns for how many microseconds to wait.
static int tryRefresh() {
  static uint32_t lastRefresh;
  xSemaphoreTake(lock, portMAX_DELAY);
  const int line = lcd.scanLine();
  const uint32_t refresh = micros() - line * LINE_US;  // when this refresh began
  const uint32_t gap = refresh - lastRefresh;  // wraps to a huge number if a hair below zero
  const bool fresh = gap > (front->kind == Show::TREE ? 25000 : 8000) && gap < UINT32_MAX - 8000;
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
static uint16_t *roomBuffers[ROOM_BUFFERS];
static std::atomic<int> stripsTaken{ROOM_STRIPS}, stripsPainted, stripsSent;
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

// The stick figure takes both processors too, when he is casting spells, and so do the pet and the tree.
// Painting goes back and forth over the pixels, so it is done in fast memory, a strip at a time.
static stickman::Scene *figureScene;
static uint16_t *figurePixels;
static Show figureKind;  // which of them it is; only changes while nothing is being painted
static std::atomic<int> figureTaken{HEIGHT}, figureLeft;  // the next row to paint, and strips that are not finished
static SemaphoreHandle_t figurePainted;                   // when they all are

// Copies pixels with their two bytes swapped, as the display takes them.
static void copySwapped(const uint16_t *from, int count, uint16_t *to) {
  const uint32_t *in = (const uint32_t *)from, *const end = in + count / 2;
  for (uint32_t *out = (uint32_t *)to; in < end; in++, out++) *out = (*in & 0x00FF00FF) << 8 | (*in >> 8 & 0x00FF00FF);
}

static void paintFigure(uint16_t *strip) {
  while (figureTaken < HEIGHT) {
    const int y = figureTaken.fetch_add(WORK_ROWS);
    if (y >= HEIGHT) return;
    if (figureKind == Show::PET) shared.pet.painter.render(shared.pet.scene, y, y + WORK_ROWS, 1, strip);
    else if (figureKind == Show::TREE) shared.tree.scene.render(y, y + WORK_ROWS, strip);
    else painter.render(*figureScene, y, y + WORK_ROWS, 1, strip);
    if (figureKind == Show::TREE) copySwapped(strip, WIDTH * WORK_ROWS, figurePixels + y * WIDTH);
    else memcpy(figurePixels + y * WIDTH, strip, WIDTH * WORK_ROWS * 2);
    if (figureLeft.fetch_sub(1) == 1) xSemaphoreGive(figurePainted);
  }
}

static void helpTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    paintRoom(1);
    paintFigure(shared.figure[1]);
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
  constexpr int SEND_US = WIDTH * ROWS * 16 / 80;  // at 80 MHz
  uint32_t busyUntil = 0;
  int which = 0;
  lcd.startWrite();
  for (int y = 0; y < HEIGHT; y += ROWS, which ^= 1) {
    if (y) render(*front, y, y + ROWS, 1, strips[which]);
    if (y) pauseUntil(busyUntil);  // leaves the processor to helpTask, or else lets it cool
    while (lcd.dmaBusy()) {}
    lcd.pushImageDMA(0, y, WIDTH, ROWS, reinterpret_cast<const lgfx::swap565_t *>(strips[which]));
    busyUntil = micros() + SEND_US;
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
    if (frameUs > (front->kind == Show::TREE ? 42000 : 25000)) lateFrames++, allLate++;
    frames++, allFrames++;
    xSemaphoreGive(frameDrawn);
  }
}

// Returns whether shared was someone else's.
static bool claim(Owner now) {
  if (owner == now) return false;
  if (owner == Owner::ROOM) {  // its last frame may still be on its way to the display
    xSemaphoreTake(frameDrawn, portMAX_DELAY);
    xSemaphoreGive(frameDrawn);
  }
  if (owner == Owner::TREE)
    while (treeBusy) vTaskDelay(1);
  owner = now;
  return true;
}

// Kept apart from each other: merged into one function, the compiler makes the liquid 10% slower.
static __attribute__((noinline)) void stepLiquid(float dt, float gx, float gy) {
  liquid::Simulation &water = shared.water;
  if (claim(Owner::LIQUID)) new (&water) liquid::Simulation();
  water.setLevel(config.liquid[3]);
  water.step(dt, gx, gy);
  water.draw(back->field);
  vessel.step(dt, (boat::Kind)config.boat, gx, gy, water, back->field);
  vessel.draw(back->boat);
}

static_assert(WORK_ROWS == world::Scene::STRIP, "they share it");

static_assert(offsetof(PetMemory, strips) == 0, "the same strips as the stick figure's");  // and those of the tree

// Have both processors paint what paintFigure() is set up for.
static void paintTogether() {
  back->painted = figurePixels = paintings[back - buffers];
  figureLeft = HEIGHT / WORK_ROWS;
  figureTaken = 0;
  xTaskNotifyGive(helper);
  paintFigure(shared.figure[0]);
  xSemaphoreTake(figurePainted, portMAX_DELAY);
}

static __attribute__((noinline)) void stepStickman(float dt, float gx, float gy) {
  claim(Owner::OTHER);
  figure.step(dt, gx, gy);
  figure.draw(*figureScene);
  figureKind = Show::STICKMAN;
  paintTogether();
}

// down: whether the BOOT button is.
static __attribute__((noinline)) void stepPet(float dt, float gx, float gy, bool entering, bool down) {
  static bool stillDown;  // since before he was showing, so that is not meant for him
  static uint8_t color[3];
  claim(Owner::OTHER);
  PetMemory &m = shared.pet;
  if (entering) {
    new (&m.painter) pet::Painter;
    new (&m.scene) pet::Scene;
    blot->enter();
    stillDown = true;
  }
  if (entering || memcmp(color, config.pet, 3)) {
    memcpy(color, config.pet, 3);
    m.painter.set(color[0], color[1], color[2], true);
  }
  stillDown &= down;
  const float turning = sqrtf(imu.turnX * imu.turnX + imu.turnY * imu.turnY + imu.turnZ * imu.turnZ) * 0.0174533f;
  blot->step(dt, gx, gy, imu.ok() ? imu.z : 0, turning, down && !stillDown);
  blot->draw(m.scene);
  m.painter.prepare(m.scene);
  figureKind = Show::PET;
  paintTogether();
}

static __attribute__((noinline)) void stepTree(float dt, float gx, float gy, bool entering) {
  static Touch touch;
  static float rest = 0;  // how it usually leans
  TreeMemory &m = shared.tree;
  tree::Hill &hill = grove->hill;
  if (claim(Owner::TREE) || entering) {
    while (treeBusy) vTaskDelay(1);  // it may still be at what was there before
    new (&m.scene) tree::Scene;
    new (&m.view) tree::View;
    m.scene.begin(m.clouds, esp_random());
    m.scene.skipped(hill);
    touch.ignore();
    rest = gx;
    layerReady = false;
    treeShown = true;
    while (!layerReady) vTaskDelay(1);
  }
  if (layerReady) {
    layerSeen = !layerSeen;
    m.scene.show(grove->layers[layerSeen], grove->looks[layerSeen]);
    layerReady = false;
  }
  const uint32_t tickMs = TICK_MS[config.tree];
  // Something may be growing just now, which takes longer than there is. Then nothing moves for one frame.
  if (xSemaphoreTake(hillLock, pdMS_TO_TICKS(2))) {
    if (imu.ok()) {
      const float turning = sqrtf(imu.turnX * imu.turnX + imu.turnY * imu.turnY + imu.turnZ * imu.turnZ) * 0.0174533f;
      touch.step(dt, gx, gy, imu.z, turning);
      if (touch.knocked) hill.knock();
      if (touch.shaken) hill.shake();
      // Tilting it from how it usually rests sends the wind that way.
      rest += (gx - rest) * dt / 15;
      const float tilt = gx - rest;
      if (fabsf(tilt) > 0.08f) hill.blow(2 * tilt);
    }
    const float part = (millis() - tickedAt) / (float)tickMs;
    const uint32_t start = micros();
    m.scene.step(dt, hill, part < 1 ? part : 1, 1000.0f / (tickMs * tree::TICKS));
    m.scene.finish();
    const uint32_t took = micros() - start;
    if (took > stepUs) stepUs = took;
    xSemaphoreGive(hillLock);
  }
  figureKind = Show::TREE;
  paintTogether();
}

static __attribute__((noinline)) void stepMarquee(float dt) {
  claim(Owner::OTHER);
  back->view = strip.step(dt);
}

static __attribute__((noinline)) void stepMaze(float dt, float gx, float gy, bool entering) {
  if (entering) labyrinth.enter();
  labyrinth.step(dt, gx, gy, back->game);
}

static __attribute__((noinline)) void stepRoom(float dt, bool entering) {
  if (claim(Owner::ROOM))
    parlour.begin(roomBaked, ROOM_END - ROOM_START, &shared.room.fast, &shared.room.lists, roomSlow, esp_random());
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

static __attribute__((noinline)) void stepWorld(float dt, float gx, float gy) {
  static float restX = 0, restY = 1, shaken = 0, sinceQuake = 99, sinceWind = 99;
  static bool taking = false, talking = false;
  if (imu.ok()) {
    // Tilting it from how it usually rests sends the wind that way, and shaking it shakes the earth.
    const float x = gx - restX, y = gy - restY;
    restX += x * dt / 15, restY += y * dt / 15;
    sinceWind += dt, sinceQuake += dt;
    const float tilt = sqrtf(x * x + y * y);
    if (tilt > 0.3f && sinceWind > 1 && !windWanted) {
      windToX = x / tilt, windToY = y / tilt;
      scene.blow(windToX, windToY);
      windWanted = true;
      sinceWind = 0;
    }
    const float force = fabsf(sqrtf(imu.x * imu.x + imu.y * imu.y + imu.z * imu.z) - 1);
    shaken = fmaxf(0, shaken + (force > 0.6f ? force - 0.6f : 0) * dt - 0.15f * dt);
    if (shaken > 0.5f && sinceQuake > 20) {
      shaken = sinceQuake = 0;
      quakeWanted = true;
      scene.shake();
    }
  }
  if (rumble.exchange(false)) scene.shake();
  if (nextReady && !taking) scene.show(globe->next, globe->life), taking = true;
  if (lettersReady && !talking) scene.caption(globe->letters, lettersHeight), talking = true;
  uint16_t *const out = paintings[back - buffers];
  claim(Owner::OTHER);
  scene.draw(dt, globe->map, out, shared.strip);
  if (taking && scene.taken()) taking = false, nextReady = false;
  if (talking && !scene.talking()) talking = false, lettersReady = false;
  back->painted = out;
}

// Puts a few lines of text where the scene can fade them in.
static void writeCaption(uint32_t year, const char *text) {
  static LGFX_Sprite page;
  constexpr int LINE = 15, LINES = world::CAPTION_H / LINE;
  if (!page.getBuffer()) {
    page.setPsram(true);
    page.setColorDepth(8);
    if (!page.createSprite(WIDTH, world::CAPTION_H)) return;
    page.setFont(&fonts::DejaVu12);
    page.setTextColor(0xFFFFFFu);
  }
  page.fillSprite(0);
  char line[48];
  snprintf(line, sizeof line, "Year %u", (unsigned)year);
  page.drawString(line, 6, 0);
  int row = 1;
  for (const char *p = text; *p && row < LINES; row++) {
    size_t fits = 0;
    for (size_t n = 1; n < sizeof line; n++) {  // the most words that fit
      if (p[n] && p[n] != ' ') continue;
      memcpy(line, p, n);
      line[n] = 0;
      if (fits && page.textWidth(line) > WIDTH - 10) break;
      fits = n;
      if (!p[n]) break;
    }
    if (!fits) break;
    memcpy(line, p, fits);
    line[fits] = 0;
    page.drawString(line, 6, row * LINE);
    p += fits;
    while (*p == ' ') p++;
  }
  memcpy(globe->letters, page.getBuffer(), sizeof globe->letters);
  lettersHeight = row * LINE + 3;
  lettersReady = true;
}

static void describeWorld(const world::World &w, char *out, size_t room) {
  const int n = w.leader();
  if (n < 0) {
    snprintf(out, room, "No one lives here");
    return;
  }
  int nations = 0;
  float people = 0;
  for (const world::Nation &m : w.s.nations)
    if (m.alive) nations++, people += m.pop;
  char name[12];
  spell(w.s.nations[n].name, name);
  snprintf(out, room, nations > 1 ? "%d00 people in %d nations. The %s are the largest" : "%d00 people in %d nation, the %s",
           (int)(people + 0.5f), nations, name);
}

static void beginWorld() {
  globe->world.begin(esp_random(), &globe->scratch);
}

static TaskHandle_t historian;
static void historyTask(void *) {
  world::World &w = globe->world;
  world::View &view = globe->view;
  static world_store::Saver saver(world_store::WORLD);
  bool saveSoon = false;  // so that it does not come back as another one
  xSemaphoreTake(worldLock, portMAX_DELAY);
  worldSaved = world_store::load(world_store::WORLD, &w.s, sizeof w.s, globe->sector);
  w.w = &globe->scratch;
  if (!worldSaved) beginWorld(), saveSoon = true;
  xSemaphoreGive(worldLock);
  uint32_t due = millis(), savedAt = millis(), wroteAt = 0;
  bool changed = true, visible = false;
  char text[160];
  for (;; vTaskDelay(5)) {
    const bool wasVisible = visible;
    visible = show == Show::WORLD;
    if (visible && !wasVisible) {
      changed = true;
      if (!lettersReady) {
        describeWorld(w, text, sizeof text);
        writeCaption(w.s.year, text);
      }
    }

    // A piece of the world at a time, and no years go by meanwhile.
    if (saver.busy()) {
      if (millis() - wroteAt < 250) continue;
      xSemaphoreTake(lock, portMAX_DELAY);  // everything stops, so do it between two frames
      const uint32_t start = micros();
      const bool ok = saver.step();
      const uint32_t took = micros() - start;
      xSemaphoreGive(lock);
      if (took > eraseUs) eraseUs = took;
      wroteAt = millis();
      if (!saver.busy() && ok) worldSaved++;
      continue;
    }

    const uint32_t pace = PACES[config.world[0]];
    if (due - millis() > pace && (int32_t)(due - millis()) > 0) due = millis() + pace;  // it was slower before
    if (newWorld) {
      xSemaphoreTake(worldLock, portMAX_DELAY);
      beginWorld();
      xSemaphoreGive(worldLock);
      newWorld = false;
      due = millis() + pace;
      changed = true;
      saveSoon = true;
    } else if ((int32_t)(millis() - due) >= 0 || quakeWanted) {
      due += pace;
      if ((int32_t)(millis() - due) > 0) due = millis();  // it cannot keep up
      const uint32_t told = w.s.greatCount;
      const uint32_t start = micros();
      xSemaphoreTake(worldLock, portMAX_DELAY);
      if (windWanted) w.blowFrom(windToX, windToY), windWanted = false;
      if (quakeWanted) w.shake(), quakeWanted = false;
      w.step();
      xSemaphoreGive(worldLock);
      const uint32_t took = micros() - start;
      if (took > yearUs) yearUs = took;
      changed = true;
      const world::Event *news = nullptr;
      for (uint32_t i = told; i < w.s.greatCount; i++) {
        const world::Event &e = w.s.great[i % world::GREAT];
        if (!news || world::EVENT_WEIGHT[e.kind] > world::EVENT_WEIGHT[news->kind]) news = &e;
        if (e.kind == world::ERUPTION || e.kind == world::BURIED || e.kind == world::METEOR || e.kind == world::BURNING) rumble = visible;
      }
      if (news && visible && !lettersReady) {
        world::World::tell(*news, text);
        writeCaption(news->year, text);
      }
    }

    if (visible && changed && !nextReady) {
      const uint32_t start = micros();
      for (int y = 0; y < HEIGHT; y++) view.paintRow(w, y, globe->next);
      view.paintPlaces(w, globe->next);
      globe->life.take(w);
      const uint32_t took = micros() - start;
      if (took > mapUs) mapUs = took;
      changed = false;
      nextReady = true;
    }

    // Saving makes other screens stutter, so do it less often there. But not too seldom, as the RESET button,
    // which also changes screens, takes the world back to when it was last saved.
    if (saveSoon || millis() - savedAt > (visible ? 300000 : 600000)) {
      saveSoon = false;
      savedAt = millis();
      saver.start(&w.s, sizeof w.s, worldSaved + 1, globe->sector);
    }
  }
}

// Two processors paint the tree, a band at a time.
static void paintBands() {
  const int next = !layerSeen;
  for (int band; (band = bandsTaken.fetch_add(1)) < TREE_PIECES;) {
    if (band < tree::View::BANDS) shared.tree.view.paintBand(band, grove->ground, grove->layers[next]);
    else shared.tree.view.describe(grove->looks[next]);
    if (bandsLeft.fetch_sub(1) == 1) xTaskNotifyGive(gardener);
  }
}

static void treeHelpTask(void *) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    paintBands();
  }
}

static void treeTask(void *) {
  tree::Hill &hill = grove->hill;
  static world_store::Saver saver(world_store::TREE);
  xSemaphoreTake(hillLock, portMAX_DELAY);
  treeSaved = world_store::load(world_store::TREE, &hill.s, sizeof hill.s, grove->sector);
  bool saveSoon = !treeSaved;
  if (treeSaved) hill.resume();
  else hill.begin(esp_random());
  xSemaphoreGive(hillLock);
  uint32_t savedAt = millis(), wroteAt = 0, movedAt = 0;
  int rest = 1;  // ms, for historyTask and the idle task, without which the watchdog would restart everything
  tickedAt = millis();
  for (;; vTaskDelay(rest)) {
    rest = 1;
    const uint32_t tickMs = TICK_MS[config.tree];
    if (saver.busy()) {  // a piece at a time, and no time passes meanwhile
      if (millis() - wroteAt >= 250) {
        xSemaphoreTake(lock, portMAX_DELAY);  // everything stops, so do it between two frames
        const bool ok = saver.step();
        xSemaphoreGive(lock);
        wroteAt = millis();
        if (!saver.busy() && ok) treeSaved++;
      }
    } else if (newHill || weatherWanted != 255 || ticksWanted || millis() - tickedAt >= tickMs) {
      const uint32_t start = micros();
      xSemaphoreTake(hillLock, portMAX_DELAY);
      if (newHill) hill.begin(esp_random()), newHill = false, saveSoon = true;
      if (weatherWanted != 255) hill.ask(weatherWanted.exchange(255));
      if (millis() - tickedAt >= tickMs) {
        tickedAt = millis() - tickedAt < 2 * tickMs ? tickedAt + tickMs : millis();
        hill.step();
      }
      xSemaphoreGive(hillLock);
      const uint32_t took = micros() - start;
      if (took > tickUs) tickUs = took;
      for (; ticksWanted && micros() - start < 100000; ticksWanted--) {  // and the tree is seen to grow meanwhile
        xSemaphoreTake(hillLock, portMAX_DELAY);
        hill.step();
        xSemaphoreGive(hillLock);
        saveSoon = ticksWanted == 1;
        rest = 5;
      }
    } else if (saveSoon || millis() - savedAt > 600000) {
      saveSoon = false;
      savedAt = millis();
      saver.start(&hill.s, sizeof hill.s, treeSaved + 1, grove->sector);
    }

    treeBusy = true;
    if (treeShown && !layerReady) {
      const uint32_t start = micros(), now = millis();
      TreeMemory &m = shared.tree;
      float passed = (now - movedAt) / 1000.0f;
      movedAt = now;
      if (passed > 0.5f) passed = 0.02f;
      for (; passed > 0.001f; passed -= 0.02f) m.view.move(passed < 0.02f ? passed : 0.02f, hill, m.scene.air());
      m.view.begin(hill, grove->ground);
      bandsLeft = TREE_PIECES;
      bandsTaken = 0;
      xTaskNotifyGive(treeHelper);
      paintBands();
      while (bandsLeft) ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      layerReady = true;
      layersPainted++;
      const uint32_t took = micros() - start;
      if (took > layerUs) layerUs = took;
      rest = std::max(2, (int)(took / 8000));
    }
    treeBusy = false;
  }
}

// The reply line is followed by text. Its first line has the year, hundreds of people, number of nations,
// age and largest nation, and then there is one for each event, oldest first: year, how much it matters
// (1 to 5) and what happened. There are tabs between all of these.
static void sendChronicle(bool all) {
  char *const out = (char *)pixels;
  const size_t room = FRAME_BYTES - 200;
  char name[12] = "", line[160];
  xSemaphoreTake(worldLock, portMAX_DELAY);
  const world::World &w = globe->world;
  const world::State &s = w.s;
  int nations = 0;
  float people = 0;
  for (const world::Nation &n : s.nations)
    if (n.alive) nations++, people += n.pop;
  const int first = w.leader();
  if (first >= 0) spell(s.nations[first].name, name);
  size_t at = sprintf(out, "%u\t%d\t%d\t%d\t%s\n", (unsigned)s.year, (int)(people + 0.5f), nations,
                      first >= 0 ? world::World::ageOf(s.nations[first].tech) : 0, name);
  auto add = [&](const world::Event &e) {
    world::World::tell(e, line);
    if (at < room) at += sprintf(out + at, "%u\t%d\t%s\n", (unsigned)e.year, world::EVENT_WEIGHT[e.kind], line);
  };
  // What matters is remembered for longer than the rest.
  constexpr uint32_t MOST = 400;
  const uint32_t from = s.eventCount > world::EVENTS ? s.eventCount - world::EVENTS : 0;
  const uint32_t since = !all || !s.eventCount ? UINT32_MAX : from ? s.events[from % world::EVENTS].year : 0;
  for (uint32_t i = s.greatCount > MOST ? s.greatCount - MOST : 0; i < s.greatCount; i++)
    if (s.great[i % world::GREAT].year < since) add(s.great[i % world::GREAT]);
  if (all)
    for (uint32_t i = from; i < s.eventCount; i++)
      if (world::EVENT_WEIGHT[s.events[i % world::EVENTS].kind] > 1) add(s.events[i % world::EVENTS]);
  xSemaphoreGive(worldLock);
  reply("TDSP OK %u\n", (unsigned)at);
  send(out, at);
}

// Called for every frame, which is often enough to notice a quick tap. Returns whether it is down.
static bool watchButton(Show now) {
  static int released = 0;  // for how long; when let go, the contacts can bounce
  if (digitalRead(BOOT_BUTTON)) {
    released++;
  } else {
    if (released >= 3 && now != Show::PET) pressed = true;
    released = 0;
  }
  return released < 3;
}

static std::atomic<uint32_t> idleAt;  // when processor 0 last had nothing to do

static void simulateTask(void *) {
  Show before = Show::HOST;
  for (;;) {
    // If that never happens for 5 seconds, the watchdog restarts everything. Painting the room while pictures are
    // sent over Bluetooth can keep it that busy.
    if ((int32_t)(millis() - idleAt) > 1000) vTaskDelay(2);
    if (newMessage) {
      xSemaphoreTake(frameDrawn, portMAX_DELAY);  // the old message may still be being drawn
      strip.open(messages[message]);
      xSemaphoreGive(frameDrawn);
      newMessage = false;
    }
    const Show now = show;
    const bool entering = now != before;
    before = now;
    if (now != Show::TREE) treeShown = false;
    const bool down = watchButton(now);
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
    else if (now == Show::WORLD) stepWorld(dt, gx, gy);
    else if (now == Show::PET) stepPet(dt, gx, gy, entering, down);
    else if (now == Show::TREE) stepTree(dt, gx, gy, entering);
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
  spareUnpacker = (tinfl_decompressor *)ps_malloc(sizeof(tinfl_decompressor));
  if (void *const p = ps_malloc(sizeof(Frame))) snapshot = new (p) Frame();
  for (uint8_t *&m : messages) m = (uint8_t *)ps_malloc(marquee::MAX_BYTES);
  for (uint16_t *&p : paintings) p = (uint16_t *)ps_malloc(FRAME_BYTES);
  auto *board = (uint16_t *)ps_malloc(FRAME_BYTES);
  roomBaked = (uint8_t *)ps_malloc(ROOM_END - ROOM_START);  // twice as fast there as in flash
  roomSlow = (room::Canvas::Slow *)ps_malloc(sizeof(room::Canvas::Slow));
  globe = (WorldMemory *)ps_calloc(1, sizeof(WorldMemory));
  if (void *const p = ps_malloc(sizeof(pet::Simulation))) blot = new (p) pet::Simulation(esp_random());
  if (void *const p = ps_malloc(sizeof(Grove))) grove = new (p) Grove;
  auto *slots = (uint8_t *)ps_malloc(marquee::Strip::SLOTS * marquee::Strip::SLOT_BYTES);
  usb_serial_jtag_ll_disable_intr_mask(USB_SERIAL_JTAG_LL_INTR_MASK);

  lcd.init();
  lcd.fillScreen(TFT_BLACK);
  if (!rx || !pixels || !unpacker || !spareUnpacker || !snapshot || !messages[0] || !messages[1] || !paintings[0] || !paintings[1] || !board || !slots ||
      !roomBaked || !roomSlow || !globe || !blot || !grove) {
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
  scene.begin(globe->clouds, esp_random());
  worldLock = xSemaphoreCreateMutex();
  hillLock = xSemaphoreCreateMutex();
  restore();
  lcd.setBrightness(config.brightness);
  frameReady = xSemaphoreCreateBinary();
  frameDrawn = xSemaphoreCreateBinary();
  roomPainted = xSemaphoreCreateBinary();
  figurePainted = xSemaphoreCreateBinary();
  figureScene = new (ps_malloc(sizeof(stickman::Scene))) stickman::Scene;  // it can do without fast memory
  for (int i = 0; i < ROOM_BUFFERS; i++) roomBuffers[i] = i < 4 ? strips[i / 2] + i % 2 * WIDTH * ROOM_ROWS : shared.room.strips[i - 4];
  xSemaphoreGive(frameDrawn);
  xTaskCreatePinnedToCore(helpTask, "help", 4096, nullptr, 2, &helper, 1);
  esp_register_freertos_idle_hook_for_cpu([] { return idleAt = millis(), true; }, 0);
  xTaskCreatePinnedToCore(simulateTask, "simulate", 8192, nullptr, 2, &simulator, 0);
  xTaskCreatePinnedToCore(historyTask, "history", 8192, nullptr, 0, &historian, 0);
  // Not 0, where the idle task takes half of the time.
  xTaskCreatePinnedToCore(treeHelpTask, "branches", 2560, nullptr, 1, &treeHelper, 1);
  xTaskCreatePinnedToCore(treeTask, "tree", 3584, nullptr, 1, &gardener, 0);
  // Shares core 1 with helpTask and loop() and goes first, as a late strip would tear. It leaves
  // them the time it spends waiting for the refresh, of which loop() gets what helpTask does not need.
  xTaskCreatePinnedToCore(drawTask, "draw", 4096, nullptr, 3, &drawer, 1);
  ble::begin();
}

// Someone wants to use the display over Bluetooth, and has to type what it says here.
static void showCode() {
  static uint32_t shown = 0;
  const uint32_t code = ble::code;
  if (code == shown) return;
  shown = code;
  if (!code) {
    if (show == Show::HOST) showScreen((Show)config.show);
    return;
  }
  show = Show::HOST;
  char digits[8];
  snprintf(digits, sizeof digits, "%06u", (unsigned)(code - 1));
  xSemaphoreTake(lock, portMAX_DELAY);
  lcd.fillScreen(0x101413u);
  lcd.setTextDatum(textdatum_t::middle_center);
  lcd.setTextColor(0x9AA5A0u);
  lcd.setFont(&fonts::DejaVu18);
  lcd.drawString("Bluetooth", WIDTH / 2, 60);
  lcd.drawString("code", WIDTH / 2, 84);
  lcd.setTextColor(0xFFFFFFu);
  lcd.setFont(&fonts::DejaVu56);
  lcd.drawString(digits + 3, WIDTH / 2, 226);
  digits[3] = 0;
  lcd.drawString(digits, WIDTH / 2, 160);
  xSemaphoreGive(lock);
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
  ble::look();
  showCode();
  if (!findMagic()) return;
  if (!readExact(&h.cmd, sizeof h - 4, 500)) return;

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
      static const char *const NAMES[] = {"host", "liquid", "stickman", "marquee", "maze", "room", "iridescent", "world", "pet", "tree"};
      reply("TDSP OK %d %d version=%d temperature=%.1f uptime_ms=%lu showing=%s fps=%.1f late=%u slowest_ms=%.1f work_ms=%.1f draw_ms=%.1f "
            "imu=%.2f,%.2f,%.2f turn=%.0f,%.0f,%.0f twists=%u presses=%u knocks=%u reset=%d reason=%d saved=%d year=%u year_ms=%.0f map_ms=%.0f erase_ms=%.0f world_saves=%u "
            "heap=%u largest=%u lowest=%u psram=%u stack=%u bluetooth=%s all_frames=%u all_late=%u pet=%s pet_knocks=%u pet_answers=%u "
            "tree_tick=%u tick_ms=%.1f step_ms=%.1f layer_ms=%.1f layers=%.1f tree_saves=%u tree_stack=%u/%u tree_nodes=%d tree_knocks=%u\n",
            WIDTH, HEIGHT, VERSION, temperature(), (unsigned long)millis(), NAMES[(int)show],
            frames * 1e6f / (micros() - countedFrom), (unsigned)lateFrames, slowestUs / 1000.0f, workUs / 1000.0f,
            drawUs / 1000.0f, imu.x, imu.y, imu.z, imu.turnX, imu.turnY, imu.turnZ,
            (unsigned)twists, (unsigned)presses, (unsigned)parlour.knocks(), wasReset, (int)esp_reset_reason(), isSaved(),
            (unsigned)globe->world.s.year, yearUs / 1000.0f, mapUs / 1000.0f, eraseUs / 1000.0f, (unsigned)worldSaved,
            (unsigned)ESP.getFreeHeap(), (unsigned)ESP.getMaxAllocHeap(), (unsigned)ESP.getMinFreeHeap(), (unsigned)ESP.getFreePsram(),
            (unsigned)uxTaskGetStackHighWaterMark(historian),
            ble::failure ? ble::failure : ble::connected ? ble::trusted ? "paired" : "connected" : "waiting",
            (unsigned)allFrames, (unsigned)allLate, blot->mood(), (unsigned)blot->knocks(), (unsigned)blot->answers(),
            (unsigned)grove->hill.s.tick, tickUs / 1000.0f, stepUs / 1000.0f, layerUs / 1000.0f, layersPainted * 1e6f / (micros() - countedFrom), (unsigned)treeSaved,
            (unsigned)uxTaskGetStackHighWaterMark(gardener), (unsigned)uxTaskGetStackHighWaterMark(treeHelper), (int)grove->hill.s.count, (unsigned)grove->hill.knocked);
      tickUs = stepUs = layerUs = layersPainted = 0;
      frames = lateFrames = slowestUs = workUs = drawUs = yearUs = mapUs = eraseUs = 0;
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
    case BOAT:
      if (h.len != 1 || rx[0] >= boat::KINDS) {
        reply("TDSP ERR size\n");
        break;
      }
      config.boat = rx[0];  // stepLiquid() takes it from there
      if (h.arg != 1) showScreen(Show::LIQUID);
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
    case WORLD:
      if (h.len != 2 || rx[0] > 3) {
        reply("TDSP ERR size\n");
        break;
      }
      config.world[0] = rx[0];
      if (rx[1]) newWorld = true;
      if (h.arg != 1) showScreen(Show::WORLD);
      reply("TDSP OK\n");
      break;
    case PET:
      if (h.len != 3) {
        reply("TDSP ERR size\n");
        break;
      }
      memcpy(config.pet, rx, 3);  // stepPet() takes it from there
      if (h.arg != 1) showScreen(Show::PET);
      reply("TDSP OK\n");
      break;
    case TREE:
      if (h.len < 3 || h.len > 4 || rx[0] > 2) {
        reply("TDSP ERR size\n");
        break;
      }
      config.tree = rx[0];
      if (rx[1]) newHill = true;
      if (h.len == 4) ticksWanted = rx[3] * tree::YEAR;
      if (rx[2] < tree::WEATHERS) weatherWanted = rx[2];
      if (h.arg != 1) showScreen(Show::TREE);
      reply("TDSP OK\n");
      break;
    case TRICK:
      if (!h.arg || h.arg >= stickman::TRICKS) {
        reply("TDSP ERR trick\n");
        break;
      }
      figure.ask(h.arg);
      reply("TDSP OK\n");
      break;
    case CHRONICLE:
      sendChronicle(h.arg == 1);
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
