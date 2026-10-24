#pragma once
#include <Arduino.h>

namespace Config
{
    constexpr char DEVICE_ROLE[] = "master";
    constexpr char DEVICE_TYPE[] = "esp32";
    constexpr uint16_t SCHEMA_VERSION = 1;
    constexpr char FIRMWARE_VERSION[] = "0.3.0";

    // DEMONSTRATION NETWORK: connect the MASTER to the Windows Mobile Hotspot
    // created by the laptop. Do not put the phone-hotspot credentials here unless
    // the phone itself is the network the Master must join.
    // Replace both values with the exact Windows hotspot name/password.
    constexpr char DEMO_WIFI_SSID[] = "LAPTOP-Chinnu0";
    constexpr char DEMO_WIFI_PASSWORD[] = "Chinnu@1818";

    // On a typical Windows Mobile Hotspot, the laptop-side adapter is 192.168.137.1.
    // Verify with ipconfig and change this if your adapter uses another address.
    constexpr char MQTT_HOST[] = "192.168.137.1";
    constexpr uint16_t MQTT_PORT = 1883;
    constexpr char MQTT_USERNAME[] = ""; // leave empty for a local broker without auth
    constexpr char MQTT_PASSWORD[] = "";
    constexpr char MQTT_CLIENT_ID[] = "CG-MASTER-00001";
    constexpr char MQTT_TELEMETRY_TOPIC[] = "cg/test/espnow/telemetry";

    // Change to a unique strong password before enabling OTA on real hardware.
    constexpr char OTA_PASSWORD[] = "18181818";
    // Normal node operation must not associate with Wi-Fi. Set true only for a dedicated OTA maintenance build.
    constexpr bool NODE_OTA_MODE = false;
    // Nodes scan 2.4 GHz channels and pair when they hear the Master. Master uses
    // the actual channel assigned to the Windows hotspot; do not hard-code it here.
    constexpr uint8_t ESPNOW_SCAN_CHANNEL_MIN = 1;
    constexpr uint8_t ESPNOW_SCAN_CHANNEL_MAX = 13;
    constexpr uint32_t ESPNOW_SCAN_DWELL_MS = 450;
    constexpr uint32_t WIFI_CONNECT_TIMEOUT_MS = 30000;
    constexpr uint32_t WIFI_RETRY_INTERVAL_MS = 10000;
    constexpr uint32_t MQTT_RECONNECT_INTERVAL_MS = 5000;
    constexpr uint32_t ESPNOW_SEND_INTERVAL_MS = 5000;
    constexpr uint32_t SERIAL_BAUD_RATE = 115200;
    constexpr uint32_t SERIAL_STARTUP_WAIT_MS = 1500;
    // ERROR=0, WARN=1, INFO=2, DEBUG=3, TRACE=4.
    constexpr uint8_t LOG_LEVEL = 2;
    constexpr size_t LOG_MESSAGE_MAX_LENGTH = 192;
} // namespace Config
