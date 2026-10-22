#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include "cg/config.h"
#include "cg/logger.h"

// MQTT is intentionally disabled until the real broker and credentials are configured.
static const char *kMqttHost = "192.168.1.10";
static constexpr uint16_t kMqttPort = 1883;
static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastMqttAttemptMs = 0;
static bool networkReady = false;
static bool otaReady = false;

static bool mqttConfigured() {
    return kMqttHost[0] != '\0' && String(kMqttHost) != "SET_MQTT_HOST";
}

void masterMqttBegin() {
    WiFi.mode(WIFI_STA);
    WiFiManager manager;
    manager.setConfigPortalTimeout(Config::WIFI_PORTAL_TIMEOUT_SECONDS);
    manager.setConnectTimeout(20);
    Logger::info("WIFI", "Starting WiFiManager; configure campus Wi-Fi in the setup portal if needed");
    if (!manager.autoConnect(Config::WIFI_PORTAL_MASTER, Config::WIFI_PASSWORD)) {
        Logger::error("WIFI", "Wi-Fi provisioning/connection failed; restarting in 5 seconds");
        delay(5000);
        ESP.restart();
        return;
    }
    networkReady = true;
    Logger::infof("WIFI", "Connected; IP=%s channel=%u", WiFi.localIP().toString().c_str(), WiFi.channel());

    if (String(Config::OTA_PASSWORD) != "CHANGE_ME_CG_OTA_PASSWORD") {
        ArduinoOTA.setHostname(Config::OTA_MASTER_NAME);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.onStart([]() { Logger::warn("OTA", "Firmware update started"); });
        ArduinoOTA.onEnd([]() { Logger::info("OTA", "Firmware update finished; rebooting"); });
        ArduinoOTA.onError([](ota_error_t error) {
            Logger::errorf("OTA", "Update failed with error %u", static_cast<unsigned>(error));
        });
        ArduinoOTA.begin();
        otaReady = true;
        Logger::info("OTA", "ArduinoOTA enabled with configured password");
    } else {
        Logger::warn("OTA", "OTA disabled: change Config::OTA_PASSWORD to a unique strong password first");
    }

    if (mqttConfigured()) {
        mqttClient.setServer(kMqttHost, kMqttPort);
    } else {
        Logger::warn("MQTT", "Broker host is still a placeholder; telemetry publishing remains disabled");
    }
}

void masterMqttLoop() {
    if (!networkReady) return;
    if (otaReady) ArduinoOTA.handle();
    if (!mqttConfigured()) return;

    if (!mqttClient.connected() && millis() - lastMqttAttemptMs >= 5000) {
        lastMqttAttemptMs = millis();
        Logger::warn("MQTT", "Broker connection/authentication still needs configuration");
        // Intentionally no unauthenticated connect/publish until device identity and broker credentials are defined.
    }
    if (mqttClient.connected()) mqttClient.loop();
}
