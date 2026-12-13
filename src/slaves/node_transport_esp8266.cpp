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
#include "cg/node_logger.h"
#include "cg/espnow_protocol.h"
#include "cg/identity_store.h"
#include "cg/pairing_gesture.h"
#include "cg/node_provisioning.h"
#include "cg/node_enrollment.h"
#include "cg/provisioning_frame.h"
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
    uint8_t pairedChannel = 0;
    uint32_t rediscoveryHoldStartedMs = 0;
    bool rediscoveryHoldActive = false;
    uint32_t sequenceNumber = 0, lastHelloSequence = 0, lastRuntimeSequence = 0;
    uint32_t lastChannelSwitchMs = 0, lastSendMs = 0;
    uint32_t lastConnectivityPingMs = 0, lastConnectivityPongMs = 0;
    uint32_t lastConnectivityPingSequence = 0;
    bool connectivityPingOutstanding = false;
    bool paired = false, transportReady = false, otaReady = false;
    uint8_t pendingProvisionFrame[CGProvisioningFrame::kFrameSize]{};
    uint8_t pendingProvisionMac[6]{};
    volatile bool pendingProvisionReady = false;
    uint32_t lastSensorLogMs = 0;
    CGSensorManager::Sample sensorSample{};
    bool haveRoomReadings = false;
    bool initialPairingWindow = false;
    uint32_t initialPairingWindowStartedMs = 0;

    bool sendHello()
    {
        CGProtocol::Packet packet{};
        CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
        packet.value1 = 1.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3
        uint8_t frame[CGProtocol::kFrameSize];
        size_t frameLength = 0;
        if (!CGProtocol::encodePacket(packet, frame, sizeof(frame), frameLength) || frameLength > 250)
        {
            CGNodeLogger::println("[ERROR]: Could not encode HELLO frame");
            return false;
        }
        lastHelloSequence = 0; // Invalidate any previous HELLO before attempting a new channel transmission.
        const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                        frame, static_cast<uint8_t>(frameLength));
        if (result != 0)
        {
            CGNodeLogger::printf("[WARN]: HELLO enqueue failed=%d channel=%u seq=%lu\n",
                          result, scanChannel, static_cast<unsigned long>(packet.sequence));
            return false;
        }
        lastHelloSequence = packet.sequence;
        CGNodeLogger::printf("[DEBUG]: HELLO queued channel=%u seq=%lu\n",
                      scanChannel, static_cast<unsigned long>(lastHelloSequence));
        return true;
    }
    bool sendConnectivityPing()
    {
        if (!paired)
            return false;
        CGProtocol::Packet packet{};
        CGProtocol::initializePacket(packet, CGProtocol::kPacketPing, deviceId, ++sequenceNumber, millis());
        uint8_t frame[CGProtocol::kFrameSize];
        size_t frameLength = 0;
        if (!CGProtocol::encodePacket(packet, frame, sizeof(frame), frameLength))
            return false;
        const uint8_t actualChannel = wifi_get_channel();
        CGNodeLogger::printf("[DEBUG]: PING_PRECHECK expectedChannel=%u actualChannel=%u peerExists=%u\n",
                      scanChannel, actualChannel, esp_now_is_peer_exist(masterMac));
        if (actualChannel != scanChannel)
        {
            const bool changed = wifi_set_channel(scanChannel);
            delay(10);
            CGNodeLogger::printf("[WARN]: PING_CHANNEL_CORRECTED setResult=%u actualChannel=%u\n",
                          changed ? 1u : 0u, wifi_get_channel());
        }
        // Hour6G proved broadcast uplink + Master unicast reply works reliably
        // on the hotspot, while ESP8266->Master explicit unicast TX callbacks fail.
        // Use broadcast for node-originated control frames; Master validates source
        // MAC + discovered device ID and replies directly to this node by unicast.
        uint8_t *destination = const_cast<uint8_t *>(CGProtocol::kBroadcastMac);
        const int result = esp_now_send(destination, frame, static_cast<uint8_t>(frameLength));
        if (result != 0)
        {
            lastConnectivityPingMs = millis(); // Throttle immediate enqueue retries.
            CGNodeLogger::printf("[ERROR]: CONNECTIVITY_PING_ENQUEUE_FAIL=%d mode=BROADCAST_UPLINK seq=%lu channel=%u peerExists=%u\n",
                          result, static_cast<unsigned long>(packet.sequence), wifi_get_channel(),
                          esp_now_is_peer_exist(masterMac));
            return false;
        }
        lastConnectivityPingSequence = packet.sequence;
        lastConnectivityPingMs = millis();
        connectivityPingOutstanding = true;
        CGNodeLogger::printf("[DEBUG]: CONNECTIVITY_PING_TX mode=BROADCAST_UPLINK seq=%lu channel=%u\n",
                      static_cast<unsigned long>(packet.sequence), scanChannel);
        return true;
    }

    void setScanChannel(uint8_t channel)
    {
        if (channel < Config::ESPNOW_SCAN_CHANNEL_MIN || channel > Config::ESPNOW_SCAN_CHANNEL_MAX)
            return;
        const bool setOk = wifi_set_channel(channel);
        delay(10); // Allow the ESP8266 radio to settle before transmitting on the new channel.
        const uint8_t actualChannel = wifi_get_channel();
        CGNodeLogger::printf("[DEBUG]: CHANNEL_SET requested=%u result=%u actual=%u\n",
                      channel, setOk ? 1u : 0u, actualChannel);
        if (!setOk || actualChannel != channel)
        {
            CGNodeLogger::println("[ERROR]: Radio channel change did not take effect; HELLO suppressed");
            return;
        }
        scanChannel = channel;
        CGNodeLogger::printf("[DEBUG]: Discovery scan switched to channel %u\n", scanChannel);
        sendHello();
        lastChannelSwitchMs = millis();
    }
    void onDataSent(uint8_t *mac, uint8_t status)
    {
        if (status != 0 && mac)
            CGNodeLogger::printf("[WARN]: ESP-NOW TX failed to %02X:%02X:%02X:%02X:%02X:%02X status=%u\\n",
                          mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], status);
    }
    void onDataReceived(uint8_t *mac, uint8_t *data, uint8_t len)
    {
        if (mac == nullptr || data == nullptr)
            return;
        if (static_cast<size_t>(len) == CGProvisioningFrame::kFrameSize)
        {
            CGProvisioningFrame::Message install{};
            if (!paired || memcmp(mac,masterMac,6)!=0 ||
                !CGProvisioningFrame::decode(data,static_cast<size_t>(len),install) ||
                install.type!=CGProvisioningFrame::kInstall || strcmp(install.deviceId,deviceId)!=0)
                return;
            if (pendingProvisionReady) return;
            memcpy(pendingProvisionFrame,data,CGProvisioningFrame::kFrameSize);
            memcpy(pendingProvisionMac,mac,6);
            pendingProvisionReady=true;
            return;
        }
        if (static_cast<size_t>(len) == CGEnrollmentFrame::kFrameSize)
        {
            if (!paired || !hasDeviceKey || memcmp(mac, masterMac, sizeof(masterMac)) != 0)
                return;
            uint8_t response[CGEnrollmentFrame::kFrameSize];
            size_t responseLength = 0;
            CGNodeEnrollment::FailureReason enrollmentFailure = CGNodeEnrollment::kNoFailure;
            if (!CGNodeEnrollment::makeProofResponse(data, static_cast<size_t>(len), deviceId,
                                                     Config::MASTER_DEVICE_ID, deviceKey, deviceKeyVersion,
                                                     response, sizeof(response), responseLength, &enrollmentFailure))
            {
                CGNodeLogger::printf("[WARN]: ENROLL_CHALLENGE_REJECTED reason=%s device=%s localKeyVersion=%lu\n",
                                     CGNodeEnrollment::failureName(enrollmentFailure), deviceId,
                                     static_cast<unsigned long>(deviceKeyVersion));
                return;
            }
            const int sent = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                          response, static_cast<uint8_t>(responseLength));
            if (sent == 0)
                CGNodeLogger::println("[INFO]: Enrollment proof response broadcast; Master validates source MAC/session");
            else
                CGNodeLogger::printf("[WARN]: Enrollment proof response send failed: %d\n", sent);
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
                CGNodeLogger::println("[WARN]: Ignored HELLO_ACK with unexpected Master ID or stale sequence");
                return;
            }
            if (paired && memcmp(mac, masterMac, sizeof(masterMac)) != 0)
            {
                CGNodeLogger::println("[WARN]: Ignored HELLO_ACK from a different Master MAC while paired");
                return;
            }
            const uint8_t actualChannel = wifi_get_channel();
            CGNodeLogger::printf("[DEBUG]: MASTER_PEER_ADD_BEGIN channel=%u actualChannel=%u role=COMBO\n",
                          scanChannel, actualChannel);
            if (actualChannel != scanChannel)
            {
                const bool changed = wifi_set_channel(scanChannel);
                delay(10);
                CGNodeLogger::printf("[WARN]: MASTER_PEER_CHANNEL_CORRECTED setResult=%u actualChannel=%u\n",
                              changed ? 1u : 0u, wifi_get_channel());
            }
            if (wifi_get_channel() != scanChannel)
            {
                CGNodeLogger::println("[ERROR]: Master peer not registered because radio channel is incorrect");
                return;
            }
            memcpy(masterMac, mac, sizeof(masterMac));
            const int peerExists = esp_now_is_peer_exist(masterMac);
            int peerDeleteResult = 0;
            if (peerExists)
            {
                peerDeleteResult = esp_now_del_peer(masterMac);
                CGNodeLogger::printf("[INFO]: MASTER_PEER_REFRESH_DELETE_RESULT=%d existsAfterDelete=%d\n",
                              peerDeleteResult, esp_now_is_peer_exist(masterMac));
                if (peerDeleteResult != 0 && esp_now_is_peer_exist(masterMac) != 0)
                {
                    CGNodeLogger::println("[ERROR]: Could not remove stale Master peer; refusing to reuse its configuration");
                    return;
                }
            }
            // The local ESP8266 is a station-mode CONTROLLER. The peer-role field
            // describes the remote peer; for this controller->Master diagnostic,
            // register the ESP32 Master as a SLAVE receiver. The ESP32 side does
            // not implement the legacy ESP8266 role API, so this does not change
            // the Master firmware's ability to send PONGs back to this node.
            const int peerAddResult = esp_now_add_peer(masterMac, ESP_NOW_ROLE_SLAVE, scanChannel, nullptr, 0);
            const int peerExistsAfter = esp_now_is_peer_exist(masterMac);
            const int peerRoleReadback = esp_now_get_peer_role(masterMac);
            const int peerChannelReadback = esp_now_get_peer_channel(masterMac);
            CGNodeLogger::printf("[INFO]: MASTER_PEER_REFRESH_RESULT existsBefore=%d deleteResult=%d addResult=%d channel=%u existsAfter=%d peerRole=%d peerChannel=%d selfRole=%d\\n",
                          peerExists, peerDeleteResult, peerAddResult, scanChannel, peerExistsAfter,
                          peerRoleReadback, peerChannelReadback, esp_now_get_self_role());
            if (peerAddResult != 0 || peerExistsAfter == 0 || peerRoleReadback != ESP_NOW_ROLE_SLAVE ||
                peerChannelReadback != scanChannel)
            {
                CGNodeLogger::println("[ERROR]: Could not add/verify refreshed Master peer role/channel");
                return;
            }
            if (!paired)
                CGNodeLogger::printf("[INFO]: PAIRED masterId=%s mac=%02X:%02X:%02X:%02X:%02X:%02X channel=%u helloSeq=%lu\n",
                              packet->deviceId, masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5],
                              scanChannel, static_cast<unsigned long>(packet->sequence));
            paired = true;
            pairedChannel = wifi_get_channel();
            scanChannel = pairedChannel; // Lock normal operation to the channel where the Master ACK was received.
            rediscoveryHoldActive = false;
            CGNodeLogger::printf("[INFO]: CHANNEL_LOCKED channel=%u masterMac=%02X:%02X:%02X:%02X:%02X:%02X\n",
                          pairedChannel, masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5]);
            lastConnectivityPongMs = millis();
            connectivityPingOutstanding = false;
            lastConnectivityPingMs = 0;
        }
        else if (packet->packetType == CGProtocol::kPacketPong)
        {
            if (!paired || memcmp(mac, masterMac, sizeof(masterMac)) != 0 ||
                strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0)
                return;
            if (connectivityPingOutstanding && packet->sequence == lastConnectivityPingSequence)
            {
                const uint32_t rttMs = millis() - lastConnectivityPingMs;
                lastConnectivityPongMs = millis();
                connectivityPingOutstanding = false;
                CGNodeLogger::printf("[DEBUG]: CONNECTIVITY_PONG_RX seq=%lu rttMs=%lu\n",
                              static_cast<unsigned long>(packet->sequence),
                              static_cast<unsigned long>(rttMs));
            }
            else
            {
                CGNodeLogger::printf("[WARN]: CONNECTIVITY_PONG_STALE seq=%lu expected=%lu\n",
                              static_cast<unsigned long>(packet->sequence),
                              static_cast<unsigned long>(lastConnectivityPingSequence));
            }
        }
        else if (packet->packetType == CGProtocol::kPacketAck)
        {
            if (!paired || memcmp(mac, masterMac, sizeof(masterMac)) != 0 ||
                strcmp(packet->deviceId, CGProtocol::kMasterDeviceId) != 0)
                return;
            if (lastRuntimeSequence != 0 && packet->sequence == lastRuntimeSequence)
            {
                CGNodeLogger::printf("[DEBUG]: MASTER_APP_ACK runtimeSeq=%lu\n",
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
            CGNodeLogger::println("[ERROR]: Profile persisted but sensor manager failed to switch; reboot required");
            return false;
        }
        haveRoomReadings = false;
        CGNodeLogger::printf("[INFO]: ACTIVE_PROFILE=%s (persisted; identity unchanged)\n",
                      CGProfile::name(requested));
        return true;
    }
    void processPendingProvisioning()
    {
        if (!pendingProvisionReady) return;
        uint8_t frame[CGProvisioningFrame::kFrameSize]{};
        uint8_t source[6]{};
        noInterrupts();
        memcpy(frame, pendingProvisionFrame, sizeof(frame));
        memcpy(source, pendingProvisionMac, sizeof(source));
        pendingProvisionReady = false;
        interrupts();

        CGProvisioningFrame::Message install{};
        if (!paired || memcmp(source, masterMac, 6) != 0 ||
            !CGProvisioningFrame::decode(frame, sizeof(frame), install) ||
            install.type != CGProvisioningFrame::kInstall ||
            strcmp(install.deviceId, deviceId) != 0) {
            memset(frame, 0, sizeof(frame));
            return;
        }

        const bool identicalCredential =
            hasDeviceKey &&
            deviceKeyVersion == install.keyVersion &&
            memcmp(deviceKey, install.deviceKey, 32) == 0;
        const bool validUpgrade =
            !hasDeviceKey || install.keyVersion > deviceKeyVersion;
        bool stored = identicalCredential;
        if (!identicalCredential && validUpgrade) {
            stored = CGIdentityStore::provision(
                install.deviceId, install.deviceKey, install.keyVersion);
            if (stored) {
                uint32_t newBoot = 0;
                if (!CGIdentityStore::incrementBootCounter(newBoot)) {
                    CGNodeLogger::println("[ERROR]: New key persisted but boot-counter update failed; restarting to reload identity");
                    memset(install.deviceKey, 0, sizeof(install.deviceKey));
                    memset(frame, 0, sizeof(frame));
                    delay(100);
                    ESP.restart();
                    return;
                }
                memcpy(deviceKey, install.deviceKey, 32);
                deviceKeyVersion = install.keyVersion;
                bootCounter = newBoot;
                hasDeviceKey = true;
                CGIdentityStore::fillRandom(bootId, sizeof(bootId));
            }
        }
        if (!stored) {
            CGNodeLogger::println("[ERROR]: Provisioning rejected or EEPROM write/read-back failed");
            memset(install.deviceKey, 0, sizeof(install.deviceKey));
            memset(frame, 0, sizeof(frame));
            return;
        }

        CGProvisioningFrame::Message ack{};
        ack.type = CGProvisioningFrame::kAck;
        strncpy(ack.deviceId, deviceId, sizeof(ack.deviceId) - 1);
        memcpy(ack.transactionId, install.transactionId, sizeof(ack.transactionId));
        ack.keyVersion = deviceKeyVersion;
        uint8_t response[CGProvisioningFrame::kFrameSize]{};
        size_t responseLength = 0;
        const bool encoded = CGProvisioningFrame::encode(
            ack, response, sizeof(response), responseLength);
        const int sent = encoded ? esp_now_send(masterMac, response, static_cast<uint8_t>(responseLength)) : -1;
        CGNodeLogger::printf("[INFO]: PROVISIONING_STORED device=%s keyVersion=%lu ack=%d\\n", deviceId, static_cast<unsigned long>(deviceKeyVersion), static_cast<int>(sent));
        memset(install.deviceKey, 0, sizeof(install.deviceKey));
        memset(response, 0, sizeof(response));
        memset(frame, 0, sizeof(frame));
    }
}

void nodeTransportBegin()
{
    WiFi.mode(WIFI_STA);
    wifi_set_sleep_type(NONE_SLEEP_T); // Keep ESP8266 radio awake for ESP-NOW.
    CGNodeLogger::printf("[DEBUG]: WIFI_SLEEP_TYPE=NONE resultReadback=%u\n",
                  static_cast<unsigned>(wifi_get_sleep_type()));
    const CGIdentityStore::Result identityResult = CGIdentityStore::begin(
        deviceId, sizeof(deviceId), deviceKey, deviceKeyVersion, bootCounter);
    hasDeviceKey = identityResult == CGIdentityStore::Result::Loaded;
    if (hasDeviceKey)
        CGIdentityStore::fillRandom(bootId, sizeof(bootId));
    if (identityResult == CGIdentityStore::Result::Corrupt || identityResult == CGIdentityStore::Result::StorageFailure)
    {
        CGNodeLogger::println("[ERROR]: Persistent device identity is corrupt/unavailable; transport disabled (no automatic identity replacement)");
        return;
    }
    // Initial enrollment gesture: three RST-triggered boots within approximately 10 seconds.
    // This is an intent signal only; it does NOT authenticate a provisioning sender.
    initialPairingWindow = CGPairingGesture::begin(identityResult == CGIdentityStore::Result::Unprovisioned ||
                                                   identityResult == CGIdentityStore::Result::CreatedPending);
    if (initialPairingWindow)
    {
        initialPairingWindowStartedMs = millis();
        CGNodeLogger::println("[PAIRING]: RST_GESTURE_ACCEPTED window=60s state=UNPROVISIONED");
        CGNodeLogger::println("[PAIRING]: Provisioning transport is not enabled by this gesture-only firmware patch");
    }
    CGNodeLogger::printf("[INFO]: Persistent deviceId=%s identityState=%s keyVersion=%lu bootCounter=%lu\n", deviceId,
                  hasDeviceKey ? "PROVISIONED" : (identityResult == CGIdentityStore::Result::CreatedPending ? "PENDING_NEW" : "UNPROVISIONED"),
                  static_cast<unsigned long>(deviceKeyVersion), static_cast<unsigned long>(bootCounter));

    const CGNodeConfig::Result profileResult = CGProfileManager::begin();
    if (profileResult != CGNodeConfig::Result::Loaded &&
        profileResult != CGNodeConfig::Result::CreatedDefault)
    {
        CGNodeLogger::println("[ERROR]: Profile storage corrupt/unavailable; sensing transport disabled");
        return;
    }
    if (!CGSensorManager::begin(CGProfileManager::current()))
    {
        CGNodeLogger::println("[ERROR]: Could not initialize selected sensor profile");
        return;
    }
    CGNodeLogger::printf("[INFO]: ACTIVE_PROFILE=%s profileStorage=%s\n",
                  CGProfile::name(CGProfileManager::current()),
                  profileResult == CGNodeConfig::Result::CreatedDefault ? "DEFAULT_PERSISTED" : "LOADED");

    if (Config::NODE_OTA_MODE)
    {
        if (strncmp(Config::DEMO_WIFI_SSID, "CHANGE_ME_", 10) == 0 ||
            strncmp(Config::DEMO_WIFI_PASSWORD, "CHANGE_ME_", 10) == 0)
        {
            CGNodeLogger::println("[ERROR]: Configure Windows hotspot SSID/password before OTA maintenance mode");
            return;
        }
        WiFi.begin(Config::DEMO_WIFI_SSID, Config::DEMO_WIFI_PASSWORD);
        const uint32_t wifiStarted = millis();
        while (WiFi.status() != WL_CONNECTED && millis() - wifiStarted < Config::WIFI_CONNECT_TIMEOUT_MS)
            delay(250);
        if (WiFi.status() != WL_CONNECTED)
        {
            CGNodeLogger::println("[ERROR]: Could not join Windows hotspot in OTA maintenance mode");
            return;
        }
        if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD")
        {
            CGNodeLogger::println("[ERROR]: Set a unique strong OTA_PASSWORD before enabling OTA mode");
            return;
        }
        ArduinoOTA.setHostname(deviceId);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.begin();
        otaReady = true;
        scanChannel = WiFi.channel();
        CGNodeLogger::printf("[INFO]: OTA maintenance mode IP=%s channel=%u\n", WiFi.localIP().toString().c_str(), scanChannel);
    }
    else
    {
        WiFi.mode(WIFI_STA);
        WiFi.disconnect(false);
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        const bool channelSet = wifi_set_channel(scanChannel);
        delay(10);
        CGNodeLogger::printf("[INFO]: Node radio initialized mode=STA channelSetResult=%u requestedChannel=%u actualChannel=%u\n",
                      channelSet ? 1u : 0u, scanChannel, wifi_get_channel());
        CGNodeLogger::println("[INFO]: Normal mode: Wi-Fi association disabled; scanning 2.4 GHz channels for Master");
    }
    if (esp_now_init() != 0)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW init failed");
        return;
    }
    // This node runs in WIFI_STA only (SoftAP is disabled). ESP8266 Non-OS SDK
    // guidance maps Station-mode devices to CONTROLLER role; COMBO is intended
    // for SoftAP/SoftAP+Station operation and can select the wrong radio interface.
    const int selfRoleResult = esp_now_set_self_role(ESP_NOW_ROLE_CONTROLLER);
    CGNodeLogger::printf("[INFO]: ESPNOW_SELF_ROLE_SET role=CONTROLLER result=%d readback=%d wifiMode=STA\\n",
                  selfRoleResult, esp_now_get_self_role());
    if (selfRoleResult != 0 || esp_now_get_self_role() != ESP_NOW_ROLE_CONTROLLER)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW controller role could not be configured");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    esp_now_register_recv_cb(onDataReceived);
    const int broadcastPeerResult = esp_now_add_peer(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                                     ESP_NOW_ROLE_COMBO, 0, nullptr, 0);
    CGNodeLogger::printf("[INFO]: BROADCAST_PEER_ADD_RESULT=%d existsAfter=%d\n",
                  broadcastPeerResult, esp_now_is_peer_exist(const_cast<uint8_t *>(CGProtocol::kBroadcastMac)));
    if (broadcastPeerResult != 0 &&
        esp_now_is_peer_exist(const_cast<uint8_t *>(CGProtocol::kBroadcastMac)) == 0)
    {
        CGNodeLogger::println("[ERROR]: Failed to add broadcast peer");
        return;
    }
    transportReady = true;
    CGNodeLogger::printf("[INFO]: ESP8266 node=%s; discovery scan starting at channel %u (range %u-%u, dwell %lu ms)\n",
                  deviceId, scanChannel, Config::ESPNOW_SCAN_CHANNEL_MIN, Config::ESPNOW_SCAN_CHANNEL_MAX,
                  static_cast<unsigned long>(Config::ESPNOW_SCAN_DWELL_MS));
    sendHello();
    lastChannelSwitchMs = millis();
}

void nodeTransportLoop()
{
    processPendingProvisioning();
    if (otaReady)
        ArduinoOTA.handle();
    if (CGNodeProvisioning::pollSerial(deviceId, sizeof(deviceId), deviceKey, deviceKeyVersion,
                                       bootCounter, hasDeviceKey, handleProfileCommand))
    {
        paired = false;
        pairedChannel = 0;
        rediscoveryHoldActive = false;
        memset(masterMac, 0, sizeof(masterMac));
        if (hasDeviceKey)
            CGIdentityStore::fillRandom(bootId, sizeof(bootId));
        if (transportReady)
            sendHello();
    }
    const uint32_t now = millis();
    if (initialPairingWindow && now - initialPairingWindowStartedMs >= CGPairingGesture::kPairingWindowMs)
    {
        initialPairingWindow = false;
        CGNodeLogger::println("[PAIRING]: Initial RST intent window expired; no provisioning was performed");
    }
    if (!transportReady)
        return;
    if (CGSensorManager::readIfDue(sensorSample))
    {
        const bool sensorLogDue = lastSensorLogMs == 0 ||
                                  now - lastSensorLogMs >= Config::SENSOR_SERIAL_LOG_INTERVAL_MS;
        if (sensorLogDue && sensorSample.profile == CGProfile::Type::Room && sensorSample.roomUpdated)
        {
            haveRoomReadings = true;
            if (sensorSample.room.dhtValid)
                CGNodeLogger::printf("[SENSOR] ROOM_SAMPLE tempC=%.1f humidityPct=%.1f mq135RawAdc=%u\n",
                              sensorSample.room.temperatureC, sensorSample.room.humidityPct,
                              static_cast<unsigned>(sensorSample.room.mq135RawAdc));
            else
                CGNodeLogger::printf("[SENSOR] ROOM_SAMPLE dht=INVALID tempC=-1 humidityPct=-1 mq135RawAdc=%u\n",
                              static_cast<unsigned>(sensorSample.room.mq135RawAdc));
        }
        else if (sensorLogDue && sensorSample.profile == CGProfile::Type::Water && sensorSample.waterUpdated)
        {
            CGNodeLogger::printf("[SENSOR] WATER_SAMPLE flowLpm=%.3f totalLitres=%.3f pulses=%lu floatActive=%u lm393Active=%u\n",
                          sensorSample.water.flowLitresPerMinute, sensorSample.water.totalLitres,
                          static_cast<unsigned long>(sensorSample.water.totalPulses),
                          sensorSample.water.floatActive ? 1u : 0u,
                          sensorSample.water.lm393Active ? 1u : 0u);
        }
        if (sensorLogDue && ((sensorSample.profile == CGProfile::Type::Room && sensorSample.roomUpdated) ||
                             (sensorSample.profile == CGProfile::Type::Water && sensorSample.waterUpdated)))
            lastSensorLogMs = now;
    }
    if (paired && now - lastConnectivityPongMs > Config::ESPNOW_LINK_LOSS_TIMEOUT_MS)
    {
        // Treat a brief run of missed PONGs as packet loss, not immediate channel loss.
        // Re-announce on the last known Master channel before scanning elsewhere.
        paired = false;
        connectivityPingOutstanding = false;
        lastConnectivityPingMs = 0;
        scanChannel = pairedChannel != 0 ? pairedChannel : Config::ESPNOW_SCAN_CHANNEL_MIN;
        if (!otaReady)
        {
            if (wifi_get_channel() != scanChannel)
            {
                const bool setOk = wifi_set_channel(scanChannel);
                delay(10);
                CGNodeLogger::printf("[WARN]: LINK_RECOVERY_CHANNEL_SET requested=%u result=%u actual=%u\n",
                              scanChannel, setOk ? 1u : 0u, wifi_get_channel());
            }
            rediscoveryHoldActive = true;
            rediscoveryHoldStartedMs = now;
            CGNodeLogger::printf("[WARN]: LINK_LOSS_RECOVERY_START channel=%u holdMs=%lu; scanning paused\n",
                          scanChannel, static_cast<unsigned long>(Config::ESPNOW_REDISCOVERY_HOLD_MS));
            sendHello();
            lastChannelSwitchMs = now;
        }
        else
        {
            CGNodeLogger::println("[WARN]: OTA link lost; retaining maintenance channel for rediscovery");
        }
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
        else if (rediscoveryHoldActive && now - rediscoveryHoldStartedMs < Config::ESPNOW_REDISCOVERY_HOLD_MS)
        {
            // Stay on the last known channel and retry HELLO before broad scanning.
            if (now - lastChannelSwitchMs >= Config::ESPNOW_SCAN_DWELL_MS)
            {
                sendHello();
                lastChannelSwitchMs = now;
            }
        }
        else
        {
            rediscoveryHoldActive = false;
            if (now - lastChannelSwitchMs >= Config::ESPNOW_SCAN_DWELL_MS)
            {
                const uint8_t next = scanChannel >= Config::ESPNOW_SCAN_CHANNEL_MAX
                                         ? Config::ESPNOW_SCAN_CHANNEL_MIN
                                         : static_cast<uint8_t>(scanChannel + 1);
                setScanChannel(next);
            }
        }
        return;
    }
    // Radio-link health is independent of provisioning and authenticated telemetry.
    // One outstanding PING at a time keeps PONG sequence matching deterministic.
    if (!connectivityPingOutstanding && (lastConnectivityPingMs == 0 ||
        now - lastConnectivityPingMs >= Config::ESPNOW_PING_INTERVAL_MS))
        sendConnectivityPing();
    else if (connectivityPingOutstanding &&
             now - lastConnectivityPingMs >= Config::ESPNOW_PING_RESPONSE_TIMEOUT_MS)
    {
        CGNodeLogger::printf("[WARN]: CONNECTIVITY_PONG_TIMEOUT seq=%lu\n",
                      static_cast<unsigned long>(lastConnectivityPingSequence));
        connectivityPingOutstanding = false;
        lastConnectivityPingMs = now;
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
        CGNodeLogger::println("[ERROR]: Could not authenticate runtime frame");
        return;
    }
    lastRuntimeSequence = packet.sequence;
    const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                    frame, static_cast<uint8_t>(frameLength));
    memset(frame, 0, sizeof(frame));
    if (result != 0)
        CGNodeLogger::printf("[WARN]: Heartbeat enqueue failed=%d seq=%lu\n", result, static_cast<unsigned long>(packet.sequence));
    else if (roomProfile)
        CGNodeLogger::printf("[INFO]: AUTHENTICATED_ROOM_TELEMETRY_QUEUED seq=%lu tempC=%.1f humidityPct=%.1f mq135RawAdc=%.0f keyVersion=%lu\n",
                      static_cast<unsigned long>(packet.sequence), packet.value1, packet.value2, packet.value3,
                      static_cast<unsigned long>(deviceKeyVersion));
    else
        CGNodeLogger::printf("[INFO]: AUTHENTICATED_WATER_HEARTBEAT_QUEUED seq=%lu (water readings remain local until typed protocol support)\n",
                      static_cast<unsigned long>(packet.sequence));
}
