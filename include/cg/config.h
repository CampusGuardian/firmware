#pragma once
#include <Arduino.h>

// Local credentials are intentionally excluded from version control.
// Copy secrets.example.h to secrets.h and fill in local values.
#if __has_include("cg/secrets.h")
#include "cg/secrets.h"
#else
namespace CGSecrets
{
    constexpr char WIFI_SSID[] = "CHANGE_ME_WIFI_SSID";
    constexpr char WIFI_PASSWORD[] = "CHANGE_ME_WIFI_PASSWORD";
    constexpr char MQTT_USERNAME[] = "";
    constexpr char MQTT_PASSWORD[] = "";
    constexpr char OTA_PASSWORD[] = "CHANGE_ME_CG_OTA_PASSWORD";
}
#endif

namespace Config
{
    constexpr char DEVICE_ROLE[] = "master";
    constexpr char DEVICE_TYPE[] = "esp32";
    constexpr uint16_t SCHEMA_VERSION = 1;
    constexpr char FIRMWARE_VERSION[] = "0.3.0";

    // Local-only demo network credentials are supplied by cg/secrets.h.
    constexpr const char *DEMO_WIFI_SSID = CGSecrets::WIFI_SSID;
    constexpr const char *DEMO_WIFI_PASSWORD = CGSecrets::WIFI_PASSWORD;

    // On a typical Windows Mobile Hotspot, the laptop-side adapter is 192.168.137.1.
    // Verify with ipconfig and change this if your adapter uses another address.
    constexpr char MQTT_HOST[] = "192.168.137.1";
    constexpr uint16_t MQTT_PORT = 1883;
    // PROTOTYPE ONLY: use plain MQTT without broker authentication on the isolated
    // laptop hotspot. Set false before any campus/public-network deployment.
    constexpr bool DEMO_MQTT_INSECURE = true;
    // Leave empty until a trusted broker CA certificate is configured.
    // The Master intentionally refuses an insecure plaintext MQTT fallback.
    constexpr char MQTT_CA_CERT[] = "";
    constexpr char NTP_SERVER[] = "pool.ntp.org";
    constexpr uint32_t NTP_SYNC_TIMEOUT_MS = 15000;
    constexpr const char *MQTT_USERNAME = CGSecrets::MQTT_USERNAME;
    constexpr const char *MQTT_PASSWORD = CGSecrets::MQTT_PASSWORD;
    constexpr char MASTER_DEVICE_ID[] = "CG-MASTER-00001";
    constexpr char MQTT_CLIENT_ID[] = "CG-MASTER-00001";
    // Replace both routing placeholders with the Master’s approved registry assignment.
    constexpr char MQTT_SITE_ID[] = "EXPO_SITE";
    constexpr char MQTT_FLOOR_ID[] = "FLOOR_1";

    // OTA remains unavailable until a local strong password is configured.
    constexpr const char *OTA_PASSWORD = CGSecrets::OTA_PASSWORD;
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
    // Keepalive is deliberately low-rate; application telemetry ACKs remain the primary signal.
    constexpr uint32_t ESPNOW_PING_INTERVAL_MS = 10000;
    constexpr uint32_t ESPNOW_PING_RESPONSE_TIMEOUT_MS = 4000;
    // Allow transient PONG loss without prematurely unpairing and hopping channels.
    constexpr uint32_t ESPNOW_LINK_LOSS_TIMEOUT_MS = 90000;
    // On link loss, retry HELLO on the last paired channel before scanning 1-13.
    constexpr uint32_t ESPNOW_REDISCOVERY_HOLD_MS = 10000;
    constexpr uint32_t SENSOR_SERIAL_LOG_INTERVAL_MS = 30000;
    constexpr uint32_t SERIAL_BAUD_RATE = 115200;
    constexpr uint32_t SERIAL_STARTUP_WAIT_MS = 1500;
    // ERROR=0, WARN=1, INFO=2, DEBUG=3, TRACE=4.
    constexpr uint8_t LOG_LEVEL = 2;
    constexpr size_t LOG_MESSAGE_MAX_LENGTH = 192;
} // namespace Config
