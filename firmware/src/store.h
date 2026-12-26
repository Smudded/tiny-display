// Keeps the setup in flash, so the display comes back with it after losing power.
#pragma once
#include <Preferences.h>
#include <esp_partition.h>
#include <esp_rom_crc.h>

namespace store {

struct Config {
  uint8_t version = 1;
  uint8_t show;
  uint8_t brightness;
  uint8_t liquid[4], stickman[4];  // as in their commands
  uint8_t unused = 0;
  uint16_t speed;  // of the marquee
  // Add new things at the end: load() then still takes what an older version saved.
  uint8_t maze[5];
  uint8_t unused2 = 0;
  uint8_t room[4];
  uint8_t iridescent[20];
  uint8_t unused4[2] = {1, 0};  // was for a small world
  uint8_t pet[3];
  uint8_t boat = 0;  // was unused, and 0, before there were boats
  uint8_t tree = 0;  // pace: 0 normal, 1 slow, 2 fast
  uint8_t unused3 = 0;

  bool operator==(const Config &o) const { return memcmp(this, &o, sizeof o) == 0; }
};
static_assert(sizeof(Config) == 52, "no padding, as it is compared byte by byte");

// Leaves config alone if nothing usable is stored, and those parts of it that are not.
inline bool load(Config &config) {
  Preferences p;
  Config c = config;
  if (!p.begin("display", true)) return false;
  const size_t len = p.getBytesLength("config");
  const bool ok = len >= 14 && len <= sizeof c && p.getBytes("config", &c, sizeof c) == len;
  p.end();
  if (!ok || c.version != config.version) return false;
  config = c;
  return true;
}

inline bool save(const Config &config) {
  Preferences p;
  if (!p.begin("display", false)) return false;
  const bool ok = p.putBytes("config", &config, sizeof config) == sizeof config;
  p.end();
  return ok;
}

// The marquee's message has a flash partition to itself: this header, then the message. The
// header is written last, so a message that was cut short by a power loss is not taken for whole.
struct Header {
  uint32_t magic, len, crc;
};
constexpr uint32_t MAGIC = 0x314D4454;  // "TDM1"

inline const esp_partition_t *partition() {
  static const esp_partition_t *p =
      esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  return p;
}

// Returns the length of the message, or 0 if there is none.
inline size_t loadMessage(uint8_t *out, size_t room) {
  Header h;
  if (!partition() || esp_partition_read(partition(), 0, &h, sizeof h) != ESP_OK) return 0;
  if (h.magic != MAGIC || h.len > room || sizeof h + h.len > partition()->size) return 0;
  if (esp_partition_read(partition(), sizeof h, out, h.len) != ESP_OK) return 0;
  return esp_rom_crc32_le(0, out, h.len) == h.crc ? h.len : 0;
}

inline bool holdsMessage(size_t len, uint32_t crc) {
  Header h;
  return partition() && esp_partition_read(partition(), 0, &h, sizeof h) == ESP_OK && h.magic == MAGIC &&
         h.len == len && h.crc == crc;
}

// Both processors stand still while flash is being changed, so between() is called now and then
// to let the others have a turn.
template <typename F>
bool saveMessage(const uint8_t *data, size_t len, uint32_t crc, F between) {
  constexpr size_t PIECE = 65536;  // flash erases this much at a time nearly as fast as 4 KB
  const esp_partition_t *p = partition();
  const size_t total = sizeof(Header) + len;
  if (!p || total > p->size) return false;
  for (size_t at = 0; at < total; at += PIECE, between()) {
    const size_t left = (total - at + 4095) / 4096 * 4096;
    if (esp_partition_erase_range(p, at, left < PIECE ? left : PIECE) != ESP_OK) return false;
  }
  for (size_t at = 0; at < len; at += PIECE, between())
    if (esp_partition_write(p, sizeof(Header) + at, data + at, len - at < PIECE ? len - at : PIECE) != ESP_OK)
      return false;
  const Header h = {MAGIC, (uint32_t)len, crc};
  return esp_partition_write(p, 0, &h, sizeof h) == ESP_OK;
}

}  // namespace store
