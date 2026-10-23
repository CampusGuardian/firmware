#pragma once
#include <Arduino.h>

namespace Config
{
    constexpr char DEVICE_ROLE[] = "master";
    constexpr char DEVICE_TYPE[] = "esp32";
    constexpr uint16_t SCHEMA_VERSION = 1;
    constexpr char FIRMWARE_VERSION[] = "0.2.0";
    constexpr char OTA_MASTER_NAME[] = "CG-OTA-MASTER";
    constexpr char OTA_NODE_NAME[] = "CG-OTA-NODE";
    constexpr char OTA_PASSWORD[] = "18181818";
    constexpr char WIFI_PORTAL_MASTER[] = "CG-Master-Setup";
    constexpr char WIFI_PORTAL_NODE[] = "CG-Node-Setup";
    constexpr char WIFI_PASSWORD[] = "18181818";
    constexpr bool NODE_OTA_MODE = false;
    // Must match the 2.4 GHz Wi-Fi channel used by the Master/AP during normal ESP-NOW operation.
    constexpr uint8_t ESPNOW_CHANNEL = 7;
    constexpr uint32_t WIFI_PORTAL_TIMEOUT_SECONDS = 180;
    constexpr uint32_t ESPNOW_SEND_INTERVAL_MS = 5000;
    constexpr uint32_t SERIAL_BAUD_RATE = 115200;
    constexpr uint32_t SERIAL_STARTUP_WAIT_MS = 1500;
    // ERROR=0, WARN=1, INFO=2, DEBUG=3, TRACE=4.
    constexpr uint8_t LOG_LEVEL = 2;
    constexpr size_t LOG_MESSAGE_MAX_LENGTH = 192;
} // namespace Config
