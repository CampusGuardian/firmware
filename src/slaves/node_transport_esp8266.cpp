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
#include "cg/profile_manager.h"
#include "cg/sensor_manager.h"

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
    uint32_t sequenceNumber = 0, lastHelloSequence = 0, lastRuntimeSequence = 0;
    uint32_t lastChannelSwitchMs = 0, lastSendMs = 0;
    uint32_t lastHelloMs = 0, lastMasterResponseMs = 0;
    bool paired = false, transportReady = false, otaReady = false;
    CGSensorManager::Sample sensorSample{};
    bool haveRoomReadings = false;

    bool sendHello()
    {
        CGProtocol::Packet packet{};
        CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
        uint8_t frame[CGProtocol::kFrameSize];
        size_t frameLength = 0;
        if (!CGProtocol::encodePacket(packet, frame, sizeof(frame), frameLength) || frameLength > 250)
        {
            Serial.println("[ERROR]: Could not encode HELLO frame");
            return false;
        }
        lastHelloSequence = 0; // Invalidate any previous HELLO before attempting a new channel transmission.
        const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                        frame, static_cast<uint8_t>(frameLength));
        if (result != 0)
        {
            Serial.printf("[WARN]: Discovery request enqueue failed=%d channel=%u\n", result, scanChannel);
            return false;
        }
        lastHelloSequence = packet.sequence;
        lastHelloMs = millis();
        return true;
    }
    void setScanChannel(uint8_t channel)
    {
        if (channel < Config::ESPNOW_SCAN_CHANNEL_MIN || channel > Config::ESPNOW_SCAN_CHANNEL_MAX)
            return;
        const bool setOk = wifi_set_channel(channel);
        delay(10); // Allow the ESP8266 radio to settle before transmitting on the new channel.
        const uint8_t actualChannel = wifi_get_channel();
        if (!setOk || actualChannel != channel)
        {
            Serial.println("[ERROR]: Radio channel change did not take effect; HELLO suppressed");
            return;
        }
        scanChannel = channel;
        sendHello();
        lastChannelSwitchMs = millis();
    }
    void onDataSent(uint8_t *mac, uint8_t status)
    {
        (void)mac;
        (void)status;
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
            const int sent = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                          response, static_cast<uint8_t>(responseLength));
            if (sent == 0)
                Serial.println("[INFO]: Enrollment proof response broadcast; Master validates source MAC/session");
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
            // Pair only with the configured Master identity and the HELLO currently in flight.
            if (strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0 ||
                packet->sequence != lastHelloSequence || lastHelloSequence == 0)
                return;
            if (paired && memcmp(mac, masterMac, sizeof(masterMac)) != 0)
                return;
            const uint8_t actualChannel = wifi_get_channel();
            if (actualChannel != scanChannel)
            {
                wifi_set_channel(scanChannel);
                delay(10);
            }
            if (wifi_get_channel() != scanChannel)
            {
                Serial.println("[ERROR]: Master peer not registered because radio channel is incorrect");
                return;
            }
            const bool samePairedMaster = paired && memcmp(mac, masterMac, sizeof(masterMac)) == 0 &&
                                          esp_now_is_peer_exist(masterMac);
            memcpy(masterMac, mac, sizeof(masterMac));
            if (!samePairedMaster)
            {
                const int peerExists = esp_now_is_peer_exist(masterMac);
                if (peerExists)
                {
                    const int peerDeleteResult = esp_now_del_peer(masterMac);
                    if (peerDeleteResult != 0 && esp_now_is_peer_exist(masterMac) != 0)
                    {
                        Serial.println("[ERROR]: Could not refresh Master peer");
                        return;
                    }
                }
                const int peerAddResult = esp_now_add_peer(masterMac, ESP_NOW_ROLE_SLAVE, scanChannel, nullptr, 0);
                const int peerExistsAfter = esp_now_is_peer_exist(masterMac);
                const int peerRoleReadback = esp_now_get_peer_role(masterMac);
                const int peerChannelReadback = esp_now_get_peer_channel(masterMac);
                if (peerAddResult != 0 || peerExistsAfter == 0 || peerRoleReadback != ESP_NOW_ROLE_SLAVE ||
                    peerChannelReadback != scanChannel)
                {
                    Serial.println("[ERROR]: Could not register Master peer");
                    return;
                }
            }
            if (!paired)
                Serial.printf("[INFO]: Master connected channel=%u\n", scanChannel);
            paired = true;
            lastMasterResponseMs = millis();
        }
        else if (packet->packetType == CGProtocol::kPacketAck)
        {
            if (!paired || memcmp(mac, masterMac, sizeof(masterMac)) != 0 ||
                strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0)
                return;
            if (lastRuntimeSequence != 0 && packet->sequence == lastRuntimeSequence)
                lastMasterResponseMs = millis();
        }
    }

    bool handleProfileCommand(const char *profileName)
    {
        if (!profileName)
            return false;
        CGProfile::Type requested;
        if (strcmp(profileName, "ROOM") == 0)
            requested = CGProfile::Type::Room;
        else if (strcmp(profileName, "WATER") == 0)
            requested = CGProfile::Type::Water;
        else
            return false;

        // Persist and verify first. Only then activate the new sensor profile.
        if (!CGProfileManager::set(requested))
            return false;
        if (!CGSensorManager::changeProfile(requested))
        {
            Serial.println("[ERROR]: Profile persisted but sensor manager failed to switch; reboot required");
            return false;
        }
        haveRoomReadings = false;
        Serial.printf("[INFO]: ACTIVE_PROFILE=%s (persisted; identity unchanged)\n",
                      CGProfile::name(requested));
        return true;
    }
}

void nodeTransportBegin()
{
    WiFi.mode(WIFI_STA);
    wifi_set_sleep_type(NONE_SLEEP_T); // Keep ESP8266 radio awake for ESP-NOW.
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

    const CGNodeConfig::Result profileResult = CGProfileManager::begin();
    if (profileResult != CGNodeConfig::Result::Loaded &&
        profileResult != CGNodeConfig::Result::CreatedDefault)
    {
        Serial.println("[ERROR]: Profile storage corrupt/unavailable; sensing transport disabled");
        return;
    }
    if (!CGSensorManager::begin(CGProfileManager::current()))
    {
        Serial.println("[ERROR]: Could not initialize selected sensor profile");
        return;
    }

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
        Serial.println("[INFO]: OTA maintenance mode ready");
    }
    else
    {
        WiFi.mode(WIFI_STA);
        WiFi.disconnect(false);
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        const bool channelSet = wifi_set_channel(scanChannel);
        delay(10);
        if (!channelSet || wifi_get_channel() != scanChannel)
        {
            Serial.println("[ERROR]: Initial radio channel setup failed");
            return;
        }
    }
    if (esp_now_init() != 0)
    {
        Serial.println("[ERROR]: ESP-NOW init failed");
        return;
    }
    // This node runs in WIFI_STA only (SoftAP is disabled). ESP8266 Non-OS SDK
    // guidance maps Station-mode devices to CONTROLLER role; COMBO is intended
    // for SoftAP/SoftAP+Station operation and can select the wrong radio interface.
    const int selfRoleResult = esp_now_set_self_role(ESP_NOW_ROLE_CONTROLLER);
    if (selfRoleResult != 0 || esp_now_get_self_role() != ESP_NOW_ROLE_CONTROLLER)
    {
        Serial.println("[ERROR]: ESP-NOW controller role could not be configured");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(onDataReceived);
    const int broadcastPeerResult = esp_now_add_peer(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                                     ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
    if (broadcastPeerResult != 0 &&
        esp_now_is_peer_exist(const_cast<uint8_t *>(CGProtocol::kBroadcastMac)) == 0)
    {
        Serial.println("[ERROR]: Failed to add broadcast peer");
        return;
    }
    transportReady = true;
    sendHello();
    lastChannelSwitchMs = millis();
}

void nodeTransportLoop()
{
    if (otaReady)
        ArduinoOTA.handle();
    if (CGNodeProvisioning::pollSerial(deviceId, sizeof(deviceId), deviceKey, deviceKeyVersion,
                                       bootCounter, hasDeviceKey, handleProfileCommand))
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
    (void)CGSensorManager::readIfDue(sensorSample);
    if (paired && lastMasterResponseMs != 0 &&
        now - lastMasterResponseMs > Config::ESPNOW_MASTER_RESPONSE_TIMEOUT_MS)
    {
        paired = false;
        lastMasterResponseMs = 0;
        lastHelloSequence = 0;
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
    // Low-rate HELLO refresh rebuilds the Master peer table after a reboot.
    // Runtime acknowledgements provide the normal link-health signal.
    if (now - lastHelloMs >= Config::ESPNOW_HELLO_REFRESH_INTERVAL_MS)
        sendHello();
    if (!hasDeviceKey || bootCounter == 0)
        return;
    if (now - lastSendMs < Config::ESPNOW_SEND_INTERVAL_MS)
        return;
    lastSendMs = now;
    CGProtocol::Packet packet{};
    const bool roomProfile = CGProfileManager::current() == CGProfile::Type::Room;
    // Runtime frame v1 has only three untyped float slots. Room keeps its existing
    // mapping. Water nodes send an authenticated heartbeat only until a typed
    // profile-aware runtime payload is agreed with the Master/backend.
    CGProtocol::initializePacket(packet, roomProfile ? CGProtocol::kPacketTelemetry : CGProtocol::kPacketHeartbeat,
                                 deviceId, ++sequenceNumber, now);
    if (roomProfile && haveRoomReadings)
    {
        packet.value1 = sensorSample.room.temperatureC;
        packet.value2 = sensorSample.room.humidityPct;
        packet.value3 = static_cast<float>(sensorSample.room.mq135RawAdc);
    }
    uint8_t frame[CGRuntimeFrame::kMaxFrameSize];
    size_t frameLength = 0;
    if (!CGRuntimeFrame::encode(packet, bootId, bootCounter, deviceKeyVersion, deviceKey,
                                frame, sizeof(frame), frameLength))
    {
        Serial.println("[ERROR]: Could not authenticate runtime frame");
        return;
    }
    lastRuntimeSequence = packet.sequence;
    const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                    frame, static_cast<uint8_t>(frameLength));
    memset(frame, 0, sizeof(frame));
    if (result != 0)
        Serial.printf("[WARN]: Runtime frame enqueue failed=%d\n", result);
}
