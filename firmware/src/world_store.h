// Keeps the world of world.h in flash, in the half of it that is meant for updates over the air,
// which this firmware does not have. Each save goes to the next of SLOTS places, so the one before
// stays whole until the new one is, and the flash wears evenly.
//
// Both processors stand still while flash is erased, for some 40 ms per 4 KB. So the world is saved
// 4 KB at a time, for the caller to spread out.
#pragma once
#include <esp_partition.h>
#include <esp_rom_crc.h>

#include "pack.h"

namespace world_store {

constexpr size_t SECTOR = 4096, SLOT = 64 * SECTOR;
constexpr int SLOTS = 25;
constexpr uint32_t MAGIC = 0x31575454;  // "TTW1"; change it when what is saved changes but not its size

// In front of each save, and written last, so that one cut short by a power loss is not taken for whole.
struct Header {
  uint32_t magic, size, count, packed, crc;  // size: once unpacked; count: goes up with each save
};

inline const esp_partition_t *partition() {
  static const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_APP_OTA_1, nullptr);
  return p && p->size >= SLOT * SLOTS ? p : nullptr;
}

class Saver {
 public:
  bool busy() const { return active; }
  // What is being saved must not change until busy() says false. buffer: SECTOR bytes.
  void start(const void *what, size_t bytes, uint32_t count, uint8_t *room) {
    if (!partition()) return;
    active = true;
    buffer = room;
    packer.begin(what, bytes);
    header = {MAGIC, (uint32_t)bytes, count, 0, 0};
    at = 0;
  }
  // Returns false if it could not be saved.
  bool step() {
    const size_t start = header.count % SLOTS * SLOT, skip = at ? 0 : sizeof(Header);
    if (at == SLOT) return active = false;
    if (skip) memset(buffer, 0xFF, skip);
    const size_t n = packer.next(buffer + skip, SECTOR - skip);
    if (n) {
      header.crc = esp_rom_crc32_le(header.crc, buffer + skip, n);
      header.packed += n;
      if (esp_partition_erase_range(partition(), start + at, SECTOR) != ESP_OK ||
          esp_partition_write(partition(), start + at, buffer, skip + n) != ESP_OK)
        return active = false;
      at += SECTOR;
    }
    if (n == SECTOR - skip) return true;
    active = false;
    return esp_partition_write(partition(), start, &header, sizeof header) == ESP_OK;
  }

 private:
  bool active = false;
  uint8_t *buffer = nullptr;
  pack::Packer packer;
  Header header = {};
  size_t at = 0;
};

// Returns the count of what it loaded, the newest that is whole, or 0 if there is none; then what is
// in there now is of no use. buffer: SECTOR bytes.
inline uint32_t load(void *where, size_t bytes, uint8_t *buffer) {
  if (!partition()) return 0;
  for (uint32_t below = UINT32_MAX;;) {
    Header h, best = {};
    for (int i = 0; i < SLOTS; i++)
      if (esp_partition_read(partition(), i * SLOT, &h, sizeof h) == ESP_OK && h.magic == MAGIC && h.size == bytes &&
          h.packed <= SLOT - sizeof h && h.count < below && h.count > best.count && (int)(h.count % SLOTS) == i)
        best = h;
    if (!best.count) return 0;
    pack::Unpacker unpacker;
    unpacker.begin(where, bytes);
    uint32_t crc = 0;
    bool ok = true;
    for (size_t at = 0; ok && at < best.packed; at += SECTOR) {
      const size_t n = best.packed - at < SECTOR ? best.packed - at : SECTOR;
      ok = esp_partition_read(partition(), best.count % SLOTS * SLOT + sizeof h + at, buffer, n) == ESP_OK && unpacker.take(buffer, n);
      crc = esp_rom_crc32_le(crc, buffer, n);
    }
    if (ok && unpacker.done() && crc == best.crc) return best.count;
    below = best.count;
  }
}

}  // namespace world_store
