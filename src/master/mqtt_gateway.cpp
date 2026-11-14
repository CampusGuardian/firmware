#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <cstdio>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"

static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastWifiAttemptMs = 0;
static uint32_t lastMqttAttemptMs = 0;
static bool otaReady = false;
static bool wifiAttemptStarted = false;

static bool wifiConfigured()
{
    return Config::DEMO_WIFI_SSID[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_SSID, "CHANGE_ME_", 10) != 0 &&
           Config::DEMO_WIFI_PASSWORD[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_PASSWORD, "CHANGE_ME_", 10) != 0;
}

static bool mqttCredentialsConfigured()
{
    return Config::MQTT_USERNAME[0] != '\0' && Config::MQTT_PASSWORD[0] != '\0';
}

static void configureOtaIfNeeded()
{
    static bool warningLogged = false;
    if (otaReady)
        return;
    if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD")
    {
        if (!warningLogged)
            Logger::warn("OTA", "OTA disabled: set a unique strong Config::OTA_PASSWORD first");
        warningLogged = true;
        return;
    }
    ArduinoOTA.setHostname("campus-guardian-master");
    ArduinoOTA.setPassword(Config::OTA_PASSWORD);
    ArduinoOTA.onStart([]()
                       { Logger::warn("OTA", "Firmware update started"); });
    ArduinoOTA.onEnd([]()
                     { Logger::info("OTA", "Firmware update finished; rebooting"); });
    ArduinoOTA.onError([](ota_error_t error)
                       { Logger::errorf("OTA", "Update failed with error %u", static_cast<unsigned>(error)); });
    ArduinoOTA.begin();
    otaReady = true;
    Logger::info("OTA", "Master ArduinoOTA enabled");
}

static void startWifiConnection()
{
    if (!wifiConfigured())
    {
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

void masterMqttBegin()
{
    mqttClient.setServer(Config::MQTT_HOST, Config::MQTT_PORT);
    mqttClient.setSocketTimeout(3);
    mqttClient.setKeepAlive(30);
    mqttClient.setBufferSize(768);
    Logger::infof("MQTT", "Broker configured at %s:%u runtimeTopic=cg/v1/%s/%s/masters/%s/runtime/event",
                  Config::MQTT_HOST, static_cast<unsigned>(Config::MQTT_PORT),
                  Config::MQTT_SITE_ID, Config::MQTT_FLOOR_ID, Config::MASTER_DEVICE_ID);
    if (wifiConfigured())
        startWifiConnection();
    else
        Logger::error("WIFI", "Master Wi-Fi is not configured; edit Config::DEMO_WIFI_SSID/PASSWORD");

    const uint32_t started = millis();
    while (WiFi.status() != WL_CONNECTED && wifiConfigured() &&
           millis() - started < Config::WIFI_CONNECT_TIMEOUT_MS)
    {
        delay(250);
    }
    if (WiFi.status() == WL_CONNECTED)
    {
        Logger::infof("WIFI", "Connected to laptop hotspot; IP=%s gateway=%s channel=%u",
                      WiFi.localIP().toString().c_str(), WiFi.gatewayIP().toString().c_str(),
                      static_cast<unsigned>(WiFi.channel()));
        configureOtaIfNeeded();
    }
    else
    {
        Logger::warn("WIFI", "Hotspot connection not established yet; reconnect will be retried");
    }
}

bool masterMqttIsConnected()
{
    return mqttClient.connected();
}

static const char *kBase64Url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static bool validTopicComponent(const char *value)
{
    if (!value || !value[0] || strlen(value) > 128)
        return false;
    for (const char *p = value; *p; ++p)
    {
        const char c = *p;
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-'))
            return false;
    }
    return true;
}
static size_t encodeBase64Url(const uint8_t *input, size_t length, char *out, size_t capacity)
{
    size_t needed = (length / 3) * 4 + (length % 3 ? length % 3 + 1 : 0);
    if (!input || !out || capacity <= needed)
        return 0;
    size_t i = 0, o = 0;
    while (i + 3 <= length)
    {
        uint32_t v = (uint32_t(input[i]) << 16) | (uint32_t(input[i + 1]) << 8) | input[i + 2];
        out[o++] = kBase64Url[(v >> 18) & 63];
        out[o++] = kBase64Url[(v >> 12) & 63];
        out[o++] = kBase64Url[(v >> 6) & 63];
        out[o++] = kBase64Url[v & 63];
        i += 3;
    }
    if (length - i == 1)
    {
        uint32_t v = uint32_t(input[i]) << 16;
        out[o++] = kBase64Url[(v >> 18) & 63];
        out[o++] = kBase64Url[(v >> 12) & 63];
    }
    else if (length - i == 2)
    {
        uint32_t v = (uint32_t(input[i]) << 16) | (uint32_t(input[i + 1]) << 8);
        out[o++] = kBase64Url[(v >> 18) & 63];
        out[o++] = kBase64Url[(v >> 12) & 63];
        out[o++] = kBase64Url[(v >> 6) & 63];
    }
    out[o] = '\0';
    return o;
}

bool masterMqttPublishRuntimeFrame(const uint8_t *frame, size_t frameLength)
{
    if (!mqttClient.connected() || !frame)
        return false;
    CGRuntimeFrame::View view{};
    if (!CGRuntimeFrame::parse(frame, frameLength, view))
    {
        Logger::warn("MQTT", "Malformed runtime frame not published");
        return false;
    }
    if (!validTopicComponent(Config::MQTT_SITE_ID) || !validTopicComponent(Config::MQTT_FLOOR_ID) || !validTopicComponent(Config::MASTER_DEVICE_ID))
    {
        Logger::error("MQTT", "Set valid approved MQTT site, floor and Master IDs before forwarding runtime frames");
        return false;
    }
    char encoded[256];
    if (!encodeBase64Url(frame, frameLength, encoded, sizeof(encoded)))
        return false;
    char topic[256];
    const int topicLength = snprintf(topic, sizeof(topic), "cg/v1/%s/%s/masters/%s/runtime/event", Config::MQTT_SITE_ID, Config::MQTT_FLOOR_ID, Config::MASTER_DEVICE_ID);
    if (topicLength <= 0 || static_cast<size_t>(topicLength) >= sizeof(topic))
        return false;
    char messageId[128];
    const int idLength = snprintf(messageId, sizeof(messageId), "%s-%lu-%lu", view.deviceId,
                                  static_cast<unsigned long>(view.bootCounter), static_cast<unsigned long>(view.sequence));
    if (idLength <= 0 || static_cast<size_t>(idLength) >= sizeof(messageId))
        return false;
    char payload[640];
    const int n = snprintf(payload, sizeof(payload),
                           "{\"schemaVersion\":1,\"messageType\":\"runtime.frame\",\"messageId\":\"%s\",\"deviceId\":\"%s\",\"masterId\":\"%s\",\"keyVersion\":%lu,\"frame\":\"%s\"}",
                           messageId, view.deviceId, Config::MASTER_DEVICE_ID, static_cast<unsigned long>(view.keyVersion), encoded);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(payload))
    {
        Logger::error("MQTT", "Runtime frame envelope overflow");
        return false;
    }
    const bool ok = mqttClient.publish(topic, payload, false);
    if (ok)
        Logger::infof("MQTT", "Relayed authenticated frame device=%s boot=%lu seq=%lu (backend verifies HMAC)", view.deviceId, static_cast<unsigned long>(view.bootCounter), static_cast<unsigned long>(view.sequence));
    else
        Logger::warnf("MQTT", "Runtime frame publish failed; state=%d", mqttClient.state());
    return ok;
}

void masterMqttLoop()
{
    const uint32_t now = millis();
    if (WiFi.status() != WL_CONNECTED)
    {
        if (otaReady)
            otaReady = false;
        if (wifiConfigured() && (!wifiAttemptStarted || now - lastWifiAttemptMs >= Config::WIFI_RETRY_INTERVAL_MS))
        {
            Logger::warn("WIFI", "Disconnected; retrying laptop hotspot connection");
            startWifiConnection();
        }
        return;
    }
    configureOtaIfNeeded();
    if (otaReady)
        ArduinoOTA.handle();

    if (!mqttClient.connected() && now - lastMqttAttemptMs >= Config::MQTT_RECONNECT_INTERVAL_MS)
    {
        lastMqttAttemptMs = now;
        Logger::infof("MQTT", "Connecting to %s:%u", Config::MQTT_HOST,
                      static_cast<unsigned>(Config::MQTT_PORT));
        if (!mqttCredentialsConfigured())
        {
            Logger::error("MQTT", "Anonymous broker connections are disabled; configure unique Master credentials");
            return;
        }
        const bool connected = mqttClient.connect(Config::MQTT_CLIENT_ID,
                                                  Config::MQTT_USERNAME,
                                                  Config::MQTT_PASSWORD);
        if (connected)
            Logger::info("MQTT", "Broker connection successful");
        else
            Logger::errorf("MQTT", "Broker connection failed; PubSubClient state=%d", mqttClient.state());
    }
    if (mqttClient.connected())
        mqttClient.loop();
}
