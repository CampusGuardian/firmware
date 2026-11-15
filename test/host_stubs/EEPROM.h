#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
class FakeEEPROM {
public:
  uint8_t data[256];
  uint8_t working[256];
  bool initialized = false;
  bool failCommit = false;
  bool begin(size_t n) {
    if (!initialized) { memset(data, 0xff, sizeof(data)); memcpy(working, data, sizeof(data)); initialized = true; }
    return n <= sizeof(data);
  }
  uint8_t read(size_t i) { return working[i]; }
  void write(size_t i, uint8_t v) { working[i] = v; }
  bool commit() { if (failCommit) return false; memcpy(data, working, sizeof(data)); return true; }
  void reboot() { memcpy(working, data, sizeof(data)); failCommit = false; }
};
extern FakeEEPROM EEPROM;
