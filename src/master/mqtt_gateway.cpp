#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <cstdio>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"

static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastWifiAttemptMs = 0;
static uint32_t lastMqttAttemptMs = 0;
static bool otaReady = false;
static bool wifiAttemptStarted = false;

static bool wifiConfigured() {
    return Config::DEMO_WIFI_SSID[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_SSID, "CHANGE_ME_", 10) != 0 &&
           Config::DEMO_WIFI_PASSWORD[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_PASSWORD, "CHANGE_ME_", 10) != 0;
}

static bool mqttCredentialsConfigured() {
    return Config::MQTT_USERNAME[0] != '\0';
}

static void configureOtaIfNeeded() {
    static bool warningLogged = false;
    if (otaReady) return;
    if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD") {
        if (!warningLogged) Logger::warn("OTA", "OTA disabled: set a unique strong Config::OTA_PASSWORD first");
        warningLogged = true;
        return;
    }
    ArduinoOTA.setHostname("campus-guardian-master");
    ArduinoOTA.setPassword(Config::OTA_PASSWORD);
    ArduinoOTA.onStart([]() { Logger::warn("OTA", "Firmware update started"); });
    ArduinoOTA.onEnd([]() { Logger::info("OTA", "Firmware update finished; rebooting"); });
    ArduinoOTA.onError([](ota_error_t error) {
        Logger::errorf("OTA", "Update failed with error %u", static_cast<unsigned>(error));
    });
    ArduinoOTA.begin();
    otaReady = true;
    Logger::info("OTA", "Master ArduinoOTA enabled");
}

static void startWifiConnection() {
    if (!wifiConfigured()) {
        Logger::error("WIFI", "Set DEMO_WIFI_SSID and DEMO_WIFI_PASSWORD in include/cg/config.h to the Windows laptop hotspot credentials");
        return;
    }
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    WiFi.begin(Config::DEMO_WIFI_SSID, Config::DEMO_WIFI_PASSWORD);
    wifiAttemptStarted = true;
    lastWifiAttemptMs = millis();
    Logger::infof("WIFI", "Joining Windows laptop hotspot SSID='%s'", Config::DEMO_WIFI_SSID);
}

void masterMqttBegin() {
    mqttClient.setServer(Config::MQTT_HOST, Config::MQTT_PORT);
    mqttClient.setSocketTimeout(3);
    mqttClient.setKeepAlive(30);
    mqttClient.setBufferSize(512);
    Logger::infof("MQTT", "Broker configured at %s:%u topic=%s",
                  Config::MQTT_HOST, static_cast<unsigned>(Config::MQTT_PORT),
                  Config::MQTT_TELEMETRY_TOPIC);
    if (wifiConfigured()) startWifiConnection();
    else Logger::error("WIFI", "Master Wi-Fi is not configured; edit Config::DEMO_WIFI_SSID/PASSWORD");

    const uint32_t started = millis();
    while (WiFi.status() != WL_CONNECTED && wifiConfigured() &&
           millis() - started < Config::WIFI_CONNECT_TIMEOUT_MS) {
        delay(250);
    }
    if (WiFi.status() == WL_CONNECTED) {
        Logger::infof("WIFI", "Connected to laptop hotspot; IP=%s gateway=%s channel=%u",
                      WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(),
                      static_cast<unsigned>(WiFi.channel()));
        configureOtaIfNeeded();
    } else {
        Logger::warn("WIFI", "Hotspot connection not established yet; reconnect will be retried");
    }
}

bool masterMqttIsConnected() {
    return mqttClient.connected();
}

bool masterMqttPublishPacket(const CGProtocol::Packet &packet) {
    if (!mqttClient.connected()) return false;
    char payload[360];
    const char *packetType = packet.packetType == CGProtocol::kPacketTelemetry ? "telemetry" : "heartbeat";
    const int n = snprintf(payload, sizeof(payload),
        "{\"type\":\"%s\",\"deviceId\":\"%s\",\"sequence\":%lu,\"uptimeMs\":%lu,\"value1\":%.3f,\"value2\":%.3f,\"value3\":%.3f}",
        packetType,
        packet.deviceId,
        static_cast<unsigned long>(packet.sequence),
        static_cast<unsigned long>(packet.uptimeMs),
        static_cast<double>(packet.value1),
        static_cast<double>(packet.value2),
        static_cast<double>(packet.value3));
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(payload)) {
        Logger::error("MQTT", "Telemetry JSON payload overflow");
        return false;
    }
    const bool ok = mqttClient.publish(Config::MQTT_TELEMETRY_TOPIC, payload, false);
    if (ok) Logger::infof("MQTT", "Published node=%s seq=%lu",
                          packet.deviceId, static_cast<unsigned long>(packet.sequence));
    else Logger::warnf("MQTT", "Publish failed; PubSubClient state=%d", mqttClient.state());
    return ok;
}

void masterMqttLoop() {
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED) {
        if (otaReady) otaReady = false;
        if (wifiConfigured() && (!wifiAttemptStarted || now - lastWifiAttemptMs >= Config::WIFI_RETRY_INTERVAL_MS)) {
            Logger::warn("WIFI", "Disconnected; retrying laptop hotspot connection");
            startWifiConnection();
        }
        return;
    }
    configureOtaIfNeeded();
    if (otaReady) ArduinoOTA.handle();

    if (!mqttClient.connected() && now - lastMqttAttemptMs >= Config::MQTT_RECONNECT_INTERVAL_MS) {
        lastMqttAttemptMs = now;
        Logger::infof("MQTT", "Connecting to %s:%u", Config::MQTT_HOST,
                      static_cast<unsigned>(Config::MQTT_PORT));
        bool connected = false;
        if (mqttCredentialsConfigured()) {
            connected = mqttClient.connect(Config::MQTT_CLIENT_ID,
                                           Config::MQTT_USERNAME,
                                           Config::MQTT_PASSWORD);
        } else {
            connected = mqttClient.connect(Config::MQTT_CLIENT_ID);
        }
        if (connected) Logger::info("MQTT", "Broker connection successful");
        else Logger::errorf("MQTT", "Broker connection failed; PubSubClient state=%d", mqttClient.state());
    }
    if (mqttClient.connected()) mqttClient.loop();
}
