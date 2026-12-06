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
    uint32_t lastChannelSwitchMs = 0, lastSendMs = 0, lastAckMs = 0;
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
            Serial.printf("[WARN]: HELLO enqueue failed=%d channel=%u seq=%lu\n",
                          result, scanChannel, static_cast<unsigned long>(packet.sequence));
            return false;
        }
        lastHelloSequence = packet.sequence;
        Serial.printf("[DEBUG]: HELLO queued channel=%u seq=%lu\n",
                      scanChannel, static_cast<unsigned long>(lastHelloSequence));
        return true;
    }
    void setScanChannel(uint8_t channel)
    {
        if (channel < Config::ESPNOW_SCAN_CHANNEL_MIN || channel > Config::ESPNOW_SCAN_CHANNEL_MAX)
            return;
        wifi_set_channel(channel);
        scanChannel = channel;
        delay(10); // Allow the ESP8266 radio to settle before transmitting on the new channel.
        Serial.printf("[INFO]: Discovery scan switched to channel %u\n", scanChannel);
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
            // Pair only with the configured Master identity and the HELLO currently in flight.
            if (strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0 ||
                packet->sequence != lastHelloSequence || lastHelloSequence == 0)
            {
                Serial.println("[WARN]: Ignored HELLO_ACK with unexpected Master ID or stale sequence");
                return;
            }
            if (paired && memcmp(mac, masterMac, sizeof(masterMac)) != 0)
            {
                Serial.println("[WARN]: Ignored HELLO_ACK from a different Master MAC while paired");
                return;
            }
            memcpy(masterMac, mac, sizeof(masterMac));
            if (esp_now_is_peer_exist(masterMac) == 0 &&
                esp_now_add_peer(masterMac, ESP_NOW_ROLE_COMBO, 0, nullptr, 0) != 0)
            {
                Serial.println("[ERROR]: Could not add discovered Master peer");
                return;
            }
            if (!paired)
                Serial.printf("[INFO]: PAIRED masterId=%s mac=%02X:%02X:%02X:%02X:%02X:%02X channel=%u helloSeq=%lu\n",
                              packet->deviceId, masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5],
                              scanChannel, static_cast<unsigned long>(packet->sequence));
            paired = true;
            lastAckMs = millis();
        }
        else if (packet->packetType == CGProtocol::kPacketAck)
        {
            if (!paired || memcmp(mac, masterMac, sizeof(masterMac)) != 0 ||
                strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0)
                return;
            if (lastRuntimeSequence != 0 && packet->sequence == lastRuntimeSequence)
            {
                lastAckMs = millis();
                Serial.printf("[INFO]: MASTER_APP_ACK runtimeSeq=%lu\n",
                              static_cast<unsigned long>(packet->sequence));
            }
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
    wifi_set_sleep_type(NONE_SLEEP_T); // Reduce missed ESP-NOW windows during channel scanning.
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
    Serial.printf("[INFO]: Persistent deviceId=%s identityState=%s keyVersion=%lu bootCounter=%lu\n", deviceId,
                  hasDeviceKey ? "PROVISIONED" : (identityResult == CGIdentityStore::Result::CreatedPending ? "PENDING_NEW" : "UNPROVISIONED"),
                  static_cast<unsigned long>(deviceKeyVersion), static_cast<unsigned long>(bootCounter));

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
    Serial.printf("[INFO]: ACTIVE_PROFILE=%s profileStorage=%s\n",
                  CGProfile::name(CGProfileManager::current()),
                  profileResult == CGNodeConfig::Result::CreatedDefault ? "DEFAULT_PERSISTED" : "LOADED");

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
    Serial.printf("[INFO]: ESP8266 node=%s; discovery scan starting at channel %u (range %u-%u, dwell %lu ms)\n",
                  deviceId, scanChannel, Config::ESPNOW_SCAN_CHANNEL_MIN, Config::ESPNOW_SCAN_CHANNEL_MAX,
                  static_cast<unsigned long>(Config::ESPNOW_SCAN_DWELL_MS));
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
    if (CGSensorManager::readIfDue(sensorSample))
    {
        if (sensorSample.profile == CGProfile::Type::Room && sensorSample.roomUpdated)
        {
            haveRoomReadings = true;
            if (sensorSample.room.dhtValid)
                Serial.printf("[SENSOR] ROOM_SAMPLE tempC=%.1f humidityPct=%.1f mq135RawAdc=%u\n",
                              sensorSample.room.temperatureC, sensorSample.room.humidityPct,
                              static_cast<unsigned>(sensorSample.room.mq135RawAdc));
            else
                Serial.printf("[SENSOR] ROOM_SAMPLE dht=INVALID tempC=-1 humidityPct=-1 mq135RawAdc=%u\n",
                              static_cast<unsigned>(sensorSample.room.mq135RawAdc));
        }
        else if (sensorSample.profile == CGProfile::Type::Water && sensorSample.waterUpdated)
        {
            Serial.printf("[SENSOR] WATER_SAMPLE flowLpm=%.3f totalLitres=%.3f pulses=%lu floatActive=%u lm393Active=%u\n",
                          sensorSample.water.flowLitresPerMinute, sensorSample.water.totalLitres,
                          static_cast<unsigned long>(sensorSample.water.totalPulses),
                          sensorSample.water.floatActive ? 1u : 0u,
                          sensorSample.water.lm393Active ? 1u : 0u);
        }
    }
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
    const int result = esp_now_send(masterMac, frame, static_cast<uint8_t>(frameLength));
    memset(frame, 0, sizeof(frame));
    if (result != 0)
        Serial.printf("[WARN]: Heartbeat enqueue failed=%d seq=%lu\n", result, static_cast<unsigned long>(packet.sequence));
    else if (roomProfile)
        Serial.printf("[INFO]: AUTHENTICATED_ROOM_TELEMETRY_QUEUED seq=%lu tempC=%.1f humidityPct=%.1f mq135RawAdc=%.0f keyVersion=%lu\n",
                      static_cast<unsigned long>(packet.sequence), packet.value1, packet.value2, packet.value3,
                      static_cast<unsigned long>(deviceKeyVersion));
    else
        Serial.printf("[INFO]: AUTHENTICATED_WATER_HEARTBEAT_QUEUED seq=%lu (water readings remain local until typed protocol support)\n",
                      static_cast<unsigned long>(packet.sequence));
}
