#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>
#include "cg/logger.h"

// Development placeholders only. Replace with proper provisioning before use.
static const char *kWifiSsid = "SET_WIFI_SSID";
static const char *kWifiPassword = "SET_WIFI_PASSWORD";
static const char *kMqttHost = "SET_MQTT_HOST";
static constexpr uint16_t kMqttPort = 1883;

static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastAttemptMs = 0;

static bool configurationReady()
{
    return kWifiSsid[0] != '\0' &&
           kMqttHost[0] != '\0' &&
           String(kWifiSsid) != "SET_WIFI_SSID" &&
           String(kMqttHost) != "SET_MQTT_HOST";
}

void masterMqttBegin()
{
    if (!configurationReady()) {
        Logger::warn("MQTT", "Placeholder credentials detected; Wi-Fi/MQTT connection disabled");
        return;
    }
    mqttClient.setServer(kMqttHost, kMqttPort);
    Logger::info("MQTT", "Gateway initialized");
}

void masterMqttLoop()
{
    if (!configurationReady()) return;

    if (WiFi.status() != WL_CONNECTED && millis() - lastAttemptMs >= 10000) {
        lastAttemptMs = millis();
        Logger::infof("WIFI", "Attempting connection to configured SSID '%s'", kWifiSsid);
        WiFi.begin(kWifiSsid, kWifiPassword);
    }

    if (WiFi.status() == WL_CONNECTED && !mqttClient.connected() &&
        millis() - lastAttemptMs >= 5000) {
        lastAttemptMs = millis();
        Logger::warn("MQTT", "Broker authentication and stable client identity are not implemented yet");
    }

    if (mqttClient.connected()) mqttClient.loop();
}
