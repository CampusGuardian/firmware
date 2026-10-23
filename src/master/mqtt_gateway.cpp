#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include "cg/espnow_protocol.h"
#include "cg/config.h"
#include "cg/logger.h"

// MQTT is intentionally disabled until the real broker and credentials are configured.
static const char *kMqttHost = "192.168.1.100";
static constexpr uint16_t kMqttPort = 1883;
static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastMqttAttemptMs = 0;
static bool networkReady = false;
static bool otaReady = false;

static bool mqttTestPublished = false;

static bool mqttConfigured()
{
    return kMqttHost[0] != '\0' && String(kMqttHost) != "SET_MQTT_HOST";
}

void masterMqttBegin()
{
    WiFi.mode(WIFI_STA);
    WiFiManager wm;
    wm.setConnectTimeout(20);
    wm.setConfigPortalTimeout(Config::WIFI_PORTAL_TIMEOUT_SECONDS);
    Logger::info("WIFI", "Starting WiFiManager; configure campus Wi-Fi in the setup portal if needed");

    wm.setTitle("Campus Guardian - Master");

    if (!wm.autoConnect(Config::WIFI_PORTAL_MASTER, Config::WIFI_PASSWORD))
    {
        Logger::error("WIFI", "Wi-Fi provisioning/connection failed; restarting in 5 seconds");
        delay(5000);
        ESP.restart();
        return;
    }
    networkReady = true;
    Logger::infof("WIFI", "Connected; IP=%s channel=%u", WiFi.localIP().toString().c_str(), WiFi.channel());

    if (String(Config::OTA_PASSWORD) != "CHANGE_ME_CG_OTA_PASSWORD")
    {
        ArduinoOTA.setHostname(Config::OTA_MASTER_NAME);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.onStart([]()
                           { Logger::warn("OTA", "Firmware update started"); });
        ArduinoOTA.onEnd([]()
                         { Logger::info("OTA", "Firmware update finished; rebooting"); });
        ArduinoOTA.onError([](ota_error_t error)
                           { Logger::errorf("OTA", "Update failed with error %u", static_cast<unsigned>(error)); });
        ArduinoOTA.begin();
        otaReady = true;
        Logger::info("OTA", "ArduinoOTA enabled with configured password");
    }
    else
    {
        Logger::warn("OTA", "OTA disabled: change Config::OTA_PASSWORD to a unique strong password first");
    }

    if (mqttConfigured())
    {
        mqttClient.setServer(kMqttHost, kMqttPort);
    }
    else
    {
        Logger::warn("MQTT", "Broker host is still a placeholder; telemetry publishing remains disabled");
    }
}

void masterMqttLoop()
{
    if (!networkReady)
        return;

    if (otaReady)
        ArduinoOTA.handle();

    if (!mqttConfigured())
        return;

    if (!mqttClient.connected() &&
        millis() - lastMqttAttemptMs >= 5000)
    {
        lastMqttAttemptMs = millis();

        Logger::info("MQTT", "Attempting broker connection");

        // Temporary test only: use an identifiable client ID.
        // Do not publish telemetry in this test.
        const char *clientId = "CG-Master-Test";

        if (mqttClient.connect(clientId))
        {
            Logger::info("MQTT", "Broker connection successful");
        }
        else
        {
            Logger::errorf(
                "MQTT",
                "Broker connection failed; PubSubClient state=%d",
                mqttClient.state());
        }
    }

    if (mqttClient.connected())
        mqttClient.loop();
}

bool masterMqttIsConnected()
{
    return networkReady && mqttClient.connected();
}

bool masterMqttPublishTelemetry(const CGProtocol::Packet &packet)
{
    if (!mqttClient.connected())
    {
        Logger::warn("MQTT", "Publish skipped: broker disconnected");
        return false;
    }

    JsonDocument doc;

    doc["schemaVersion"] = Config::SCHEMA_VERSION;
    doc["deviceId"] = packet.deviceId;
    doc["masterId"] = "CG-MASTER-TEST";
    doc["nodeType"] = "unknown";
    doc["firmwareVersion"] = Config::FIRMWARE_VERSION;
    doc["sequence"] = packet.sequence;
    doc["uptimeMs"] = packet.uptimeMs;
    doc["packetType"] = packet.packetType;

    JsonObject readings = doc["readings"].to<JsonObject>();
    readings["value1"] = packet.value1;
    readings["value2"] = packet.value2;
    readings["value3"] = packet.value3;

    char payload[384];
    const size_t length = serializeJson(doc, payload, sizeof(payload));

    if (length == 0 || length >= sizeof(payload))
    {
        Logger::error("MQTT", "Telemetry JSON serialization failed");
        return false;
    }

    // Temporary topic for the first ESP-NOW-to-MQTT test.
    const char *topic = "cg/test/espnow/telemetry";

    if (!mqttClient.publish(topic, payload, false))
    {
        Logger::warn("MQTT", "Telemetry publish failed");
        return false;
    }

    Logger::infof(
        "MQTT",
        "Telemetry published: node=%s seq=%lu",
        packet.deviceId,
        static_cast<unsigned long>(packet.sequence));

    return true;
}
