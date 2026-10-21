#pragma once
#include <Arduino.h>

#ifndef CG_SCHEMA_VERSION
#define CG_SCHEMA_VERSION 1
#endif
#ifndef CG_FIRMWARE_VERSION
#define CG_FIRMWARE_VERSION "0.1.0"
#endif

namespace Config {
constexpr char DEVICE_ROLE[] = "master";
constexpr char DEVICE_TYPE[] = "esp32";
constexpr uint16_t SCHEMA_VERSION = CG_SCHEMA_VERSION;
constexpr char FIRMWARE_VERSION[] = CG_FIRMWARE_VERSION;
constexpr uint32_t SERIAL_BAUD_RATE = 115200;
constexpr uint32_t SERIAL_STARTUP_WAIT_MS = 1500;
// ERROR=0, WARN=1, INFO=2, DEBUG=3, TRACE=4.
constexpr uint8_t LOG_LEVEL = 2;
constexpr size_t LOG_MESSAGE_MAX_LENGTH = 192;
} // namespace Config
