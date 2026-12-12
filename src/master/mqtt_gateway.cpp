#include <Arduino.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <ArduinoOTA.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <cstdio>
#include <ctime>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"
#include "cg/enrollment_frame.h"
#include "cg/master_discovery.h"

bool masterEspNowSendEnrollmentChallenge(const CGEnrollmentFrame::Message &challenge, uint32_t ttlMs);
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
static WiFiClient mqttPlainClient;
static PubSubClient mqttClient(mqttPlainClient);
#else
static WiFiClientSecure mqttTlsClient;
static PubSubClient mqttClient(mqttTlsClient);
#endif
static uint32_t lastWifiAttemptMs = 0;
static uint32_t lastMqttAttemptMs = 0;
static uint32_t lastExpoStatusPublishMs = 0;
static bool otaReady = false;
static bool wifiAttemptStarted = false;
static bool clockReady = false;
static uint32_t lastClockSyncAttemptMs = 0;
static char quarantinedDeviceIds[64][40] = {{0}};
static char nextQuarantineDeviceIds[64][40] = {{0}};
static size_t quarantinedDeviceCount = 0;

static bool buildMasterCommandTopic(char *out, size_t capacity);
static bool validTopicComponent(const char *value);

static bool validDeviceIdText(const char *id)
{
    if (!id || !id[0] || strlen(id) >= 40)
        return false;
    for (const char *p = id; *p; ++p)
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-'))
            return false;
    return true;
}

static bool isDeviceQuarantined(const char *deviceId)
{
    for (size_t i = 0; i < quarantinedDeviceCount; ++i)
        if (strcmp(quarantinedDeviceIds[i], deviceId) == 0)
            return true;
    return false;
}

static const char *kB64Url = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static bool decodeBase64Url32(const char *text, uint8_t out[32])
{
    if (!text || strlen(text) != 43)
        return false;
    uint32_t accumulator = 0;
    unsigned bits = 0;
    size_t outLen = 0;
    for (const char *p = text; *p; ++p)
    {
        const char *found = strchr(kB64Url, *p);
        if (!found)
            return false;
        accumulator = (accumulator << 6) | static_cast<uint32_t>(found - kB64Url);
        bits += 6;
        if (bits >= 8)
        {
            bits -= 8;
            if (outLen >= 32)
                return false;
            out[outLen++] = static_cast<uint8_t>((accumulator >> bits) & 0xff);
        }
    }
    return outLen == 32 && bits == 2 && (accumulator & 0x03) == 0;
}
static size_t encodeBase64Url32(const uint8_t input[32], char out[44])
{
    size_t i = 0, o = 0;
    while (i + 3 <= 32)
    {
        uint32_t v = (uint32_t(input[i]) << 16) | (uint32_t(input[i + 1]) << 8) | input[i + 2];
        out[o++] = kB64Url[(v >> 18) & 63];
        out[o++] = kB64Url[(v >> 12) & 63];
        out[o++] = kB64Url[(v >> 6) & 63];
        out[o++] = kB64Url[v & 63];
        i += 3;
    }
    if (32 - i == 2)
    {
        uint32_t v = (uint32_t(input[i]) << 16) | (uint32_t(input[i + 1]) << 8);
        out[o++] = kB64Url[(v >> 18) & 63];
        out[o++] = kB64Url[(v >> 12) & 63];
        out[o++] = kB64Url[(v >> 6) & 63];
    }
    out[o] = '\0';
    return o;
}
static bool buildEnrollmentCommandTopic(char *out, size_t capacity)
{
    int n = snprintf(out, capacity, "cg/v1/%s/%s/masters/%s/enrollment/command", Config::MQTT_SITE_ID, Config::MQTT_FLOOR_ID, Config::MASTER_DEVICE_ID);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

static int64_t daysFromCivil(int year, unsigned month, unsigned day)
{
    year -= month <= 2;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned adjustedMonth = month > 2 ? month - 3 : month + 9;
    const unsigned doy = (153 * adjustedMonth + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<int64_t>(era) * 146097 + static_cast<int64_t>(doe) - 719468;
}

static bool parseIssuedAtUnixMs(const char *text, uint64_t &outMs)
{
    if (!text || strlen(text) < 20)
        return false;
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    if (sscanf(text, "%4d-%2d-%2dT%2d:%2d:%2d",
               &year, &month, &day, &hour, &minute, &second) != 6)
        return false;
    if (year < 2024 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hour > 23 || minute > 59 || second > 59)
        return false;
    const int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    const int64_t seconds = days * 86400LL + hour * 3600LL + minute * 60LL + second;
    if (seconds <= 0)
        return false;
    outMs = static_cast<uint64_t>(seconds) * 1000ULL;
    return true;
}

static bool handleEnrollmentChallenge(const char *topic, JsonDocument &doc)
{
    char expectedTopic[256];
    if (!buildEnrollmentCommandTopic(expectedTopic, sizeof(expectedTopic)) || strcmp(topic, expectedTopic) != 0)
        return false;
    const char *messageType = doc["messageType"] | "";
    const char *messageId = doc["messageId"] | "";
    const char *issuedAt = doc["issuedAt"] | "";
    const char *masterId = doc["masterId"] | "";
    const char *deviceId = doc["deviceId"] | "";
    const char *sessionId = doc["sessionId"] | "";
    const char *protocol = doc["protocolVersion"] | "";
    const char *challengeText = doc["challenge"] | "";
    const uint32_t keyVersion = doc["keyVersion"] | 0;
    const uint64_t expiryMs = doc["expiresAtUnixMs"].as<uint64_t>();
    if ((doc["schemaVersion"] | 0) != 1 || strcmp(messageType, "enrollment.challenge") != 0 ||
        !messageId || strlen(messageId) != 36 || messageId[8] != '-' || messageId[13] != '-' || messageId[18] != '-' || messageId[23] != '-' ||
        !issuedAt || strlen(issuedAt) < 20 ||
        strcmp(masterId, Config::MASTER_DEVICE_ID) != 0 || !validDeviceIdText(deviceId) ||
        !sessionId || strlen(sessionId) != 36 || sessionId[8] != '-' || sessionId[13] != '-' || sessionId[18] != '-' || sessionId[23] != '-' || !protocol ||
        strcmp(protocol, CGEnrollmentCrypto::kProtocolVersion) != 0 || keyVersion == 0)
    {
        Logger::warn("MQTT", "Invalid or expired enrollment challenge rejected");
        return true;
    }
    // Backend owns absolute expiry. The isolated demo Master may have no internet
    // time, so validate the backend-issued lifetime and enforce it with millis().
    uint64_t issuedAtMs = 0;
    if (!parseIssuedAtUnixMs(issuedAt, issuedAtMs) || expiryMs <= issuedAtMs ||
        expiryMs - issuedAtMs > 600000ULL)
    {
        Logger::warn("MQTT", "Enrollment challenge has an invalid issuedAt/expiry window");
        return true;
    }
    const uint32_t ttlMs = static_cast<uint32_t>(expiryMs - issuedAtMs);

    CGEnrollmentFrame::Message challenge{};
    challenge.type = CGEnrollmentFrame::kChallenge;
    challenge.keyVersion = keyVersion;
    strncpy(challenge.deviceId, deviceId, sizeof(challenge.deviceId) - 1);
    strncpy(challenge.sessionId, sessionId, sizeof(challenge.sessionId) - 1);
    strncpy(challenge.masterId, masterId, sizeof(challenge.masterId) - 1);
    strncpy(challenge.protocolVersion, protocol, sizeof(challenge.protocolVersion) - 1);
    if (!decodeBase64Url32(challengeText, challenge.challenge))
    {
        Logger::warn("MQTT", "Enrollment challenge encoding rejected");
        return true;
    }
    if (!masterEspNowSendEnrollmentChallenge(challenge, ttlMs))
        Logger::warnf("MQTT", "Could not relay enrollment challenge to discovered node=%s", deviceId);
    return true;
}
static void makeUuidV4(char out[37])
{
    uint8_t b[16];
    esp_fill_random(b, sizeof(b));
    b[6] = (b[6] & 0x0f) | 0x40;
    b[8] = (b[8] & 0x3f) | 0x80;
    snprintf(out, 37, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7], b[8], b[9], b[10], b[11], b[12], b[13], b[14], b[15]);
    memset(b, 0, sizeof(b));
}
bool masterMqttPublishEnrollmentProof(const CGEnrollmentFrame::Message &proof)
{
    if (!mqttClient.connected() || proof.type != CGEnrollmentFrame::kProof)
        return false;
    if (!validTopicComponent(Config::MQTT_SITE_ID) || !validTopicComponent(Config::MQTT_FLOOR_ID) || !validTopicComponent(Config::MASTER_DEVICE_ID))
        return false;
    char topic[256];
    int tn = snprintf(topic, sizeof(topic), "cg/v1/%s/%s/masters/%s/enrollment/event", Config::MQTT_SITE_ID, Config::MQTT_FLOOR_ID, Config::MASTER_DEVICE_ID);
    if (tn <= 0 || static_cast<size_t>(tn) >= sizeof(topic))
        return false;
    char challenge[44], proofText[44], messageId[37];
    encodeBase64Url32(proof.challenge, challenge);
    encodeBase64Url32(proof.proof, proofText);
    makeUuidV4(messageId);
    char payload[768];
    int n = snprintf(payload, sizeof(payload),
                     "{\"schemaVersion\":1,\"messageType\":\"enrollment.proof\",\"messageId\":\"%s\",\"sessionId\":\"%s\",\"deviceId\":\"%s\",\"protocolVersion\":\"%s\",\"challenge\":\"%s\",\"proof\":\"%s\",\"keyVersion\":%lu}",
                     messageId, proof.sessionId, proof.deviceId, proof.protocolVersion, challenge, proofText, static_cast<unsigned long>(proof.keyVersion));
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(payload))
        return false;
    const bool ok = mqttClient.publish(topic, payload, false);
    if (ok)
        Logger::infof("MQTT", "Enrollment proof published for node=%s session=%s", proof.deviceId, proof.sessionId);
    else
        Logger::warn("MQTT", "Enrollment proof publish failed; proof remains queued for retry");
    return ok;
}
static void handleMasterCommand(char *topic, uint8_t *payload, unsigned int length)
{
    if (!topic || !payload || length == 0 || length > 4096)
        return;
    JsonDocument doc;
    if (deserializeJson(doc, payload, length) != DeserializationError::Ok)
    {
        Logger::warn("MQTT", "Malformed backend command ignored");
        return;
    }
    if (handleEnrollmentChallenge(topic, doc))
        return;
    char expectedCommandTopic[256];
    if (!buildMasterCommandTopic(expectedCommandTopic, sizeof(expectedCommandTopic)) || strcmp(topic, expectedCommandTopic) != 0)
    {
        Logger::warn("MQTT", "Command received on an unassigned topic; ignored");
        return;
    }
    const char *commandType = doc["commandType"] | "";
    if ((doc["schemaVersion"] | 0) != 1 || strcmp(commandType, "device.quarantine.snapshot") != 0 || !doc["deviceIds"].is<JsonArray>())
    {
        Logger::warn("MQTT", "Unsupported backend command ignored");
        return;
    }
    JsonArrayConst ids = doc["deviceIds"].as<JsonArrayConst>();
    if (ids.size() > 64)
    {
        Logger::error("MQTT", "Quarantine snapshot exceeds local capacity; refusing partial update");
        return;
    }
    memset(nextQuarantineDeviceIds, 0, sizeof(nextQuarantineDeviceIds));
    size_t count = 0;
    for (JsonVariantConst item : ids)
    {
        const char *id = item.as<const char *>();
        if (!validDeviceIdText(id))
        {
            Logger::error("MQTT", "Invalid device ID in quarantine snapshot; refusing update");
            return;
        }
        for (size_t j = 0; j < count; ++j)
            if (strcmp(nextQuarantineDeviceIds[j], id) == 0)
            {
                Logger::error("MQTT", "Duplicate device ID in quarantine snapshot; refusing update");
                return;
            }
        strncpy(nextQuarantineDeviceIds[count++], id, sizeof(nextQuarantineDeviceIds[0]) - 1);
    }
    memcpy(quarantinedDeviceIds, nextQuarantineDeviceIds, sizeof(quarantinedDeviceIds));
    quarantinedDeviceCount = count;
    Logger::warnf("MQTT", "Applied backend quarantine snapshot; blocked node count=%u", static_cast<unsigned>(count));
}

static bool buildMasterCommandTopic(char *out, size_t capacity)
{
    const int n = snprintf(out, capacity, "cg/v1/%s/%s/masters/%s/command", Config::MQTT_SITE_ID, Config::MQTT_FLOOR_ID, Config::MASTER_DEVICE_ID);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

static bool wifiConfigured()
{
    return Config::DEMO_WIFI_SSID[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_SSID, "CHANGE_ME_", 10) != 0 &&
           Config::DEMO_WIFI_PASSWORD[0] != '\0' &&
           strncmp(Config::DEMO_WIFI_PASSWORD, "CHANGE_ME_", 10) != 0;
}

static bool mqttCredentialsConfigured()
{
    return Config::MQTT_USERNAME[0] != '\0' &&
           strncmp(Config::MQTT_USERNAME, "CHANGE_ME_", 10) != 0 &&
           Config::MQTT_PASSWORD[0] != '\0' &&
           strncmp(Config::MQTT_PASSWORD, "CHANGE_ME_", 10) != 0;
}

static bool mqttCaConfigured()
{
    return Config::MQTT_CA_CERT[0] != '\0' &&
           strstr(Config::MQTT_CA_CERT, "-----BEGIN CERTIFICATE-----") != nullptr &&
           strstr(Config::MQTT_CA_CERT, "CHANGE_ME_") == nullptr;
}

static bool synchronizeClock()
{
    const uint32_t now = millis();
    if (lastClockSyncAttemptMs && now - lastClockSyncAttemptMs < Config::MQTT_RECONNECT_INTERVAL_MS)
        return clockReady;
    lastClockSyncAttemptMs = now;
    configTime(0, 0, Config::NTP_SERVER);
    const uint32_t started = millis();
    while (millis() - started < Config::NTP_SYNC_TIMEOUT_MS)
    {
        // Certificate validity checks require a plausible wall clock.
        if (time(nullptr) >= 1704067200)
        {
            clockReady = true;
            Logger::info("TIME", "System clock synchronized; TLS certificate date validation can proceed");
            return true;
        }
        delay(250);
    }
    clockReady = false;
    Logger::error("TIME", "NTP time unavailable; refusing TLS connection until certificate time can be validated");
    return false;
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
    // ESP32 Wi-Fi/Bluetooth coexistence requires modem power-save to be enabled.
    // NimBLE is active for commissioning, so do not disable Wi-Fi sleep here.
    WiFi.setSleep(true); // maps to WIFI_PS_MIN_MODEM
    WiFi.begin(Config::DEMO_WIFI_SSID, Config::DEMO_WIFI_PASSWORD);
    wifiAttemptStarted = true;
    lastWifiAttemptMs = millis();
    Logger::infof("WIFI", "Joining Windows laptop hotspot SSID='%s'", Config::DEMO_WIFI_SSID);
}

void masterMqttBegin()
{
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
    Logger::warn("MQTT", "DEMO MODE: using plaintext MQTT without broker authentication; isolated prototype network only");
#else
    if (!mqttCaConfigured())
    {
        Logger::error("MQTT", "TLS CA certificate is missing; plaintext or insecure MQTT fallback is disabled");
    }
    else
    {
        mqttTlsClient.setCACert(Config::MQTT_CA_CERT);
        mqttTlsClient.setTimeout(10000);
    }
#endif
    mqttClient.setServer(Config::MQTT_HOST, Config::MQTT_PORT);
    mqttClient.setSocketTimeout(3);
    mqttClient.setKeepAlive(30);
    mqttClient.setBufferSize(4096);
    mqttClient.setCallback(handleMasterCommand);
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
    Logger::warnf("MQTT", "Prototype broker configured at %s:%u (plaintext, anonymous)", Config::MQTT_HOST,
                  static_cast<unsigned>(Config::MQTT_PORT));
#else
    Logger::infof("MQTT", "TLS broker configured at %s:%u", Config::MQTT_HOST,
                  static_cast<unsigned>(Config::MQTT_PORT));
#endif
    Logger::debugf("MQTT", "Runtime topic=cg/v1/%s/%s/masters/%s/runtime/event",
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
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
        clockReady = true; // Plain local MQTT does not require certificate-time validation.
#else
        clockReady = synchronizeClock();
#endif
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

static bool buildExpoTopic(char *out, size_t capacity, const char *channel)
{
    if (!validTopicComponent(Config::MQTT_SITE_ID) ||
        !validTopicComponent(Config::MASTER_DEVICE_ID) ||
        !validTopicComponent(channel))
        return false;
    const int n = snprintf(out, capacity, "cg/v1/%s/masters/%s/%s",
                           Config::MQTT_SITE_ID, Config::MASTER_DEVICE_ID, channel);
    return n > 0 && static_cast<size_t>(n) < capacity;
}

bool masterMqttPublishDiscovery(const CGMasterDiscovery::Event &event)
{
    if (!mqttClient.connected() || !validDeviceIdText(event.deviceId))
        return false;
    char topic[192];
    if (!buildExpoTopic(topic, sizeof(topic), "discovery"))
        return false;
    char mac[18];
    snprintf(mac, sizeof(mac), "%02X:%02X:%02X:%02X:%02X:%02X",
             event.macAddress[0], event.macAddress[1], event.macAddress[2],
             event.macAddress[3], event.macAddress[4], event.macAddress[5]);
    const char *hardware = event.hardware == 3 ? "ESP32_C3" :
                           event.hardware == 2 ? "ESP32" : "ESP8266";
    char payload[320];
    const int n = snprintf(payload, sizeof(payload),
        "{\"type\":\"node.discovered\",\"schemaVersion\":1,\"masterId\":\"%s\",\"deviceId\":\"%s\",\"macAddress\":\"%s\",\"hardware\":\"%s\"}",
        Config::MASTER_DEVICE_ID, event.deviceId, mac, hardware);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(payload))
        return false;
    const bool ok = mqttClient.publish(topic, payload, false);
    if (ok)
        Logger::infof("MQTT", "Expo discovery published device=%s mac=%s", event.deviceId, mac);
    else
        Logger::warnf("MQTT", "Expo discovery publish failed device=%s state=%d", event.deviceId, mqttClient.state());
    return ok;
}

bool masterMqttPublishStatus()
{
    if (!mqttClient.connected())
        return false;
    char topic[192];
    if (!buildExpoTopic(topic, sizeof(topic), "status"))
        return false;
    char payload[192];
    const int n = snprintf(payload, sizeof(payload),
        "{\"type\":\"master.status\",\"schemaVersion\":1,\"masterId\":\"%s\",\"status\":\"ONLINE\"}",
        Config::MASTER_DEVICE_ID);
    if (n <= 0 || static_cast<size_t>(n) >= sizeof(payload))
        return false;
    const bool ok = mqttClient.publish(topic, payload, false);
    if (ok)
        Logger::debug("MQTT", "Expo Master status published");
    return ok;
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
    if (isDeviceQuarantined(view.deviceId))
    {
        Logger::warnf("MQTT", "Runtime frame suppressed for quarantined device=%s", view.deviceId);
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
        Logger::infof("MQTT", "Relayed authenticated frame device=%s boot=%lu seq=%lu topic=%s (backend verifies HMAC)", view.deviceId, static_cast<unsigned long>(view.bootCounter), static_cast<unsigned long>(view.sequence), topic);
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
#if !defined(CG_DEMO_MQTT_INSECURE) || !CG_DEMO_MQTT_INSECURE
    if (!clockReady && !synchronizeClock())
        return;
#endif

    if (!mqttClient.connected() && now - lastMqttAttemptMs >= Config::MQTT_RECONNECT_INTERVAL_MS)
    {
        lastMqttAttemptMs = now;
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
        Logger::infof("MQTT", "Connecting to DEMO plaintext broker %s:%u", Config::MQTT_HOST,
                      static_cast<unsigned>(Config::MQTT_PORT));
        const bool connected = mqttClient.connect(Config::MQTT_CLIENT_ID);
#else
        Logger::infof("MQTT", "Connecting to TLS broker %s:%u", Config::MQTT_HOST,
                      static_cast<unsigned>(Config::MQTT_PORT));
        if (!mqttCredentialsConfigured())
        {
            Logger::error("MQTT", "Anonymous broker connections are disabled; configure this Master's unique broker credentials");
            return;
        }
        if (!mqttCaConfigured())
        {
            Logger::error("MQTT", "Broker TLS CA is not configured; refusing connection");
            return;
        }
        const bool connected = mqttClient.connect(Config::MQTT_CLIENT_ID,
                                                  Config::MQTT_USERNAME,
                                                  Config::MQTT_PASSWORD);
#endif
        if (connected)
        {
#if defined(CG_DEMO_MQTT_INSECURE) && CG_DEMO_MQTT_INSECURE
            Logger::info("MQTT", "Demo broker connection established (anonymous plaintext)");
#else
            Logger::info("MQTT", "TLS broker connection authenticated successfully");
#endif
            char commandTopic[256];
            char enrollmentTopic[256];
            if (!buildMasterCommandTopic(commandTopic, sizeof(commandTopic)) ||
                !buildEnrollmentCommandTopic(enrollmentTopic, sizeof(enrollmentTopic)) ||
                !mqttClient.subscribe(commandTopic, 1) || !mqttClient.subscribe(enrollmentTopic, 1))
            {
                Logger::error("MQTT", "Could not subscribe to assigned Master command/enrollment topics; disconnecting");
                mqttClient.disconnect();
            }
            else
            {
                Logger::info("MQTT", "Subscribed to assigned Master command and enrollment challenge topics");
            }
        }
        else
            Logger::errorf("MQTT", "Broker connection failed; PubSubClient state=%d", mqttClient.state());
    }
    if (mqttClient.connected())
    {
        mqttClient.loop();
        if (lastExpoStatusPublishMs == 0 ||
            now - lastExpoStatusPublishMs >= 30000)
        {
            if (masterMqttPublishStatus())
                lastExpoStatusPublishMs = now;
        }
    }
}
