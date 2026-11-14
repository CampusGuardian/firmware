#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
extern "C"
{
#include <espnow.h>
#include <user_interface.h>
}
#include <cstring>
#include "cg/config.h"
#include "cg/espnow_protocol.h"
#include "cg/identity_store.h"
#include "cg/node_provisioning.h"
#include "cg/node_enrollment.h"
#include "cg/runtime_frame.h"

namespace
{
    char deviceId[CGProtocol::kDeviceIdLength] = {0};
    uint8_t deviceKey[32] = {0};
    uint32_t deviceKeyVersion = 0;
    uint32_t bootCounter = 0;
    uint8_t bootId[CGRuntimeFrame::kBootIdBytes] = {0};
    bool hasDeviceKey = false;
    uint8_t masterMac[6] = {0};
    uint8_t scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
    uint32_t sequenceNumber = 0, lastChannelSwitchMs = 0, lastSendMs = 0, lastAckMs = 0;
    bool paired = false, transportReady = false, otaReady = false;

    void sendHello()
    {
        CGProtocol::Packet packet{};
        CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
        uint8_t frame[CGProtocol::kFrameSize];
        size_t frameLength = 0;
        if (!CGProtocol::encodePacket(packet, frame, sizeof(frame), frameLength) || frameLength > 250)
        {
            Serial.println("[ERROR]: Could not encode HELLO frame");
            return;
        }
        const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                        frame, static_cast<uint8_t>(frameLength));
        if (result != 0)
            Serial.printf("[WARN]: HELLO send returned %d on channel %u\n", result, scanChannel);
    }
    void setScanChannel(uint8_t channel)
    {
        if (channel < Config::ESPNOW_SCAN_CHANNEL_MIN || channel > Config::ESPNOW_SCAN_CHANNEL_MAX)
            return;
        wifi_set_channel(channel);
        scanChannel = channel;
        sendHello();
        lastChannelSwitchMs = millis();
    }
    void onDataSent(uint8_t *mac, uint8_t status)
    {
        if (status != 0)
        {
            if (mac)
                Serial.printf("[WARN]: ESP-NOW send status FAIL to %02X:%02X:%02X:%02X:%02X:%02X\n",
                              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            else
                Serial.println("[WARN]: ESP-NOW send status FAIL");
        }
    }
    void onDataReceived(uint8_t *mac, uint8_t *data, uint8_t len)
    {
        if (mac == nullptr || data == nullptr)
            return;
        if (static_cast<size_t>(len) == CGEnrollmentFrame::kFrameSize)
        {
            if (!paired || !hasDeviceKey || memcmp(mac, masterMac, sizeof(masterMac)) != 0)
                return;
            uint8_t response[CGEnrollmentFrame::kFrameSize];
            size_t responseLength = 0;
            if (!CGNodeEnrollment::makeProofResponse(data, static_cast<size_t>(len), deviceId,
                                                     deviceKey, deviceKeyVersion, response, sizeof(response), responseLength))
            {
                Serial.println("[WARN]: Enrollment challenge rejected (identity/key/session mismatch)");
                return;
            }
            const int sent = esp_now_send(masterMac, response, static_cast<uint8_t>(responseLength));
            if (sent == 0)
                Serial.println("[INFO]: Enrollment proof response sent to paired Master");
            else
                Serial.printf("[WARN]: Enrollment proof response send failed: %d\n", sent);
            memset(response, 0, sizeof(response));
            return;
        }
        CGProtocol::Packet decoded{};
        if (mac == nullptr || !CGProtocol::decodePacket(data, static_cast<size_t>(len), decoded))
            return;
        const auto *packet = &decoded;
        if (packet->packetType == CGProtocol::kPacketHelloAck)
        {
            memcpy(masterMac, mac, sizeof(masterMac));
            if (esp_now_is_peer_exist(masterMac) == 0 &&
                esp_now_add_peer(masterMac, ESP_NOW_ROLE_COMBO, 0, nullptr, 0) != 0)
            {
                Serial.println("[ERROR]: Could not add discovered Master peer");
                return;
            }
            if (!paired)
                Serial.printf("[INFO]: PAIRED with Master %02X:%02X:%02X:%02X:%02X:%02X (%s) on channel %u\n",
                              masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5],
                              packet->deviceId, scanChannel);
            paired = true;
            lastAckMs = millis();
        }
        else if (packet->packetType == CGProtocol::kPacketAck && packet->sequence == sequenceNumber)
        {
            lastAckMs = millis();
            Serial.printf("[INFO]: Application ACK seq=%lu\n", static_cast<unsigned long>(packet->sequence));
        }
    }
}

void nodeTransportBegin()
{
    WiFi.mode(WIFI_STA);
    const CGIdentityStore::Result identityResult = CGIdentityStore::begin(
        deviceId, sizeof(deviceId), deviceKey, deviceKeyVersion, bootCounter);
    hasDeviceKey = identityResult == CGIdentityStore::Result::Loaded;
    if (hasDeviceKey)
        CGIdentityStore::fillRandom(bootId, sizeof(bootId));
    if (identityResult == CGIdentityStore::Result::Corrupt || identityResult == CGIdentityStore::Result::StorageFailure)
    {
        Serial.println("[ERROR]: Persistent device identity is corrupt/unavailable; transport disabled (no automatic identity replacement)");
        return;
    }
    Serial.printf("[INFO]: Persistent deviceId=%s identityState=%s keyVersion=%lu\n", deviceId,
                  hasDeviceKey ? "PROVISIONED" : (identityResult == CGIdentityStore::Result::CreatedPending ? "PENDING_NEW" : "UNPROVISIONED"),
                  static_cast<unsigned long>(deviceKeyVersion));
    if (Config::NODE_OTA_MODE)
    {
        if (strncmp(Config::DEMO_WIFI_SSID, "CHANGE_ME_", 10) == 0 ||
            strncmp(Config::DEMO_WIFI_PASSWORD, "CHANGE_ME_", 10) == 0)
        {
            Serial.println("[ERROR]: Configure Windows hotspot SSID/password before OTA maintenance mode");
            return;
        }
        WiFi.begin(Config::DEMO_WIFI_SSID, Config::DEMO_WIFI_PASSWORD);
        const uint32_t wifiStarted = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - wifiStarted < Config::WIFI_CONNECT_TIMEOUT_MS)
            delay(250);
        if (WiFi.status() != WL_CONNECTED)
        {
            Serial.println("[ERROR]: Could not join Windows hotspot in OTA maintenance mode");
            return;
        }
        if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD")
        {
            Serial.println("[ERROR]: Set a unique strong OTA_PASSWORD before enabling OTA mode");
            return;
        }
        ArduinoOTA.setHostname(deviceId);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.begin();
        otaReady = true;
        scanChannel = WiFi.channel();
        Serial.printf("[INFO]: OTA maintenance mode IP=%s channel=%u\n", WiFi.localIP().toString().c_str(), scanChannel);
    }
    else
    {
        WiFi.disconnect(false);
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        wifi_set_channel(scanChannel);
        Serial.println("[INFO]: Normal mode: Wi-Fi association disabled; scanning 2.4 GHz channels for Master");
    }
    if (esp_now_init() != 0)
    {
        Serial.println("[ERROR]: ESP-NOW init failed");
        return;
    }
    esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(onDataReceived);
    if (esp_now_add_peer(const_cast<uint8_t *>(CGProtocol::kBroadcastMac), ESP_NOW_ROLE_COMBO, 0, nullptr, 0) != 0)
    {
        Serial.println("[ERROR]: Failed to add broadcast peer");
        return;
    }
    transportReady = true;
    Serial.printf("[INFO]: ESP8266 node=%s; discovery scan starting at channel %u\n", deviceId, scanChannel);
    sendHello();
    lastChannelSwitchMs = millis();
}

void nodeTransportLoop()
{
    if (otaReady)
        ArduinoOTA.handle();
    if (CGNodeProvisioning::pollSerial(deviceId, sizeof(deviceId), deviceKey, deviceKeyVersion, bootCounter, hasDeviceKey))
    {
        paired = false;
        memset(masterMac, 0, sizeof(masterMac));
        if (hasDeviceKey)
            CGIdentityStore::fillRandom(bootId, sizeof(bootId));
        if (transportReady)
            sendHello();
    }
    if (!transportReady)
        return;
    const uint32_t now = millis();
    if (paired && now - lastAckMs > 20000)
    {
        Serial.println("[WARN]: Master ACK timeout; restarting channel discovery");
        paired = false;
        if (!otaReady)
            setScanChannel(Config::ESPNOW_SCAN_CHANNEL_MIN);
    }
    if (!paired)
    {
        if (otaReady)
        {
            if (now - lastChannelSwitchMs >= Config::ESPNOW_SCAN_DWELL_MS)
            {
                sendHello();
                lastChannelSwitchMs = now;
            }
        }
        else if (now - lastChannelSwitchMs >= Config::ESPNOW_SCAN_DWELL_MS)
        {
            const uint8_t next = scanChannel >= Config::ESPNOW_SCAN_CHANNEL_MAX
                                     ? Config::ESPNOW_SCAN_CHANNEL_MIN
                                     : static_cast<uint8_t>(scanChannel + 1);
            setScanChannel(next);
        }
        return;
    }
    if (!hasDeviceKey || bootCounter == 0)
        return;
    if (now - lastSendMs < Config::ESPNOW_SEND_INTERVAL_MS)
        return;
    lastSendMs = now;
    CGProtocol::Packet packet{};
    CGProtocol::initializePacket(packet, CGProtocol::kPacketHeartbeat, deviceId, ++sequenceNumber, now);
    uint8_t frame[CGRuntimeFrame::kMaxFrameSize];
    size_t frameLength = 0;
    if (!CGRuntimeFrame::encode(packet, bootId, bootCounter, deviceKeyVersion, deviceKey,
                                frame, sizeof(frame), frameLength))
    {
        Serial.println("[ERROR]: Could not authenticate runtime frame");
        return;
    }
    const int result = esp_now_send(masterMac, frame, static_cast<uint8_t>(frameLength));
    memset(frame, 0, sizeof(frame));
    if (result != 0)
        Serial.printf("[WARN]: Heartbeat send returned %d\n", result);
}
