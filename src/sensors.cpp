#include "sensors.h"

#include <Arduino.h>
#include <OneWire.h>

#include "board.h"
#include "config.h"

static OneWire bus(PIN_ONEWIRE);

std::vector<std::string> sensorsFind() {
  std::vector<std::string> ids;
  uint8_t rom[8];
  bus.reset_search();
  while (ids.size() < MAX_SENSORS && bus.search(rom)) {
    if (rom[0] != 0x28 || OneWire::crc8(rom, 7) != rom[7]) continue;
    char s[17];
    for (int i = 0; i < 8; i++) snprintf(s + 2 * i, 3, "%02x", rom[i]);
    ids.push_back(s);
  }
  return ids;
}

void sensorsConvert() {
  if (!bus.reset()) return;
  bus.skip();
  bus.write(0x44);
}

static float readOne(const std::string& id) {
  uint8_t rom[8], d[9];
  if (id.size() != 16) return NAN;
  for (int i = 0; i < 8; i++) rom[i] = strtoul(id.substr(2 * i, 2).c_str(), nullptr, 16);
  for (int attempt = 0; attempt < 3; attempt++) {
    if (!bus.reset()) continue;
    bus.select(rom);
    bus.write(0xBE);
    bus.read_bytes(d, sizeof d);
    // Kortsluten buss ger bara nollor, och det har giltig checksumma. d[4] är aldrig 0 på riktigt.
    if (d[4] != 0 && OneWire::crc8(d, 8) == d[8]) return (int16_t)(d[1] << 8 | d[0]) / 16.0f;
  }
  return NAN;
}

std::vector<float> sensorsRead(const std::vector<std::string>& ids) {
  std::vector<float> t;
  for (auto& id : ids) t.push_back(readOne(id));
  return t;
}

bool looksLikePowerOn(const std::vector<float>& temps) {
  for (float t : temps)
    if (t == 85.0f) return true;
  return false;
}
