#include <Arduino.h>
#include <WiFi.h>
#include <ArduinoOTA.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#include <cstring>
#include "cg/config.h"
#include "cg/node_logger.h"
#include "cg/espnow_protocol.h"
#include "cg/identity_store.h"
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
    uint32_t sequenceNumber = 0;
    uint32_t lastChannelSwitchMs = 0;
    uint32_t lastSendMs = 0;
    uint32_t lastAckMs = 0;
    bool paired = false;
    bool transportReady = false;
    bool otaReady = false;
    uint8_t pendingProvisionFrame[CGProvisioningFrame::kFrameSize]{};
    uint8_t pendingProvisionMac[6]{};
    volatile bool pendingProvisionReady = false;
    CGSensorManager::Sample sensorSample{};
    bool haveRoomReadings = false;

    bool addPeer(const uint8_t *mac)
    {
        if (esp_now_is_peer_exist(mac))
            return true;
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = 0; // current channel; node stays on the channel where Master answered
        peer.ifidx = WIFI_IF_STA;
        peer.encrypt = false;
        return esp_now_add_peer(&peer) == ESP_OK;
    }

    void handleDataSent(const uint8_t *mac, esp_now_send_status_t status)
    {
        if (status != ESP_NOW_SEND_SUCCESS)
        {
            if (mac)
                CGNodeLogger::printf("[WARN]: ESP-NOW send status FAIL to %02X:%02X:%02X:%02X:%02X:%02X\n",
                              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
            else
                CGNodeLogger::println("[WARN]: ESP-NOW send status FAIL");
        }
    }

    void handleDataReceived(const uint8_t *mac, const uint8_t *data, int len)
    {
        if (mac == nullptr || data == nullptr || len < 0)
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
            const esp_err_t sent = esp_now_send(masterMac, response, responseLength);
            if (sent == ESP_OK)
                CGNodeLogger::println("[INFO]: Enrollment proof response sent to paired Master");
            else
                CGNodeLogger::printf("[WARN]: Enrollment proof response send failed: %d\n", static_cast<int>(sent));
            memset(response, 0, sizeof(response));
            return;
        }
        CGProtocol::Packet decoded{};
        if (mac == nullptr || len < 0 ||
            !CGProtocol::decodePacket(data, static_cast<size_t>(len), decoded))
            return;
        const auto *packet = &decoded;
        if (packet->packetType == CGProtocol::kPacketHelloAck)
        {
            memcpy(masterMac, mac, sizeof(masterMac));
            if (!addPeer(masterMac))
            {
                CGNodeLogger::println("[ERROR]: Could not add discovered Master as peer");
                return;
            }
            uint8_t primary = 0;
            wifi_second_chan_t secondary;
            if (esp_wifi_get_channel(&primary, &secondary) == ESP_OK)
                scanChannel = primary;
            if (!paired)
                CGNodeLogger::printf("[INFO]: PAIRED with Master %02X:%02X:%02X:%02X:%02X:%02X (%s) on channel %u\n",
                              masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5],
                              packet->deviceId, static_cast<unsigned>(scanChannel));
            paired = true;
            lastAckMs = millis();
        }
        else if (packet->packetType == CGProtocol::kPacketAck && packet->sequence == sequenceNumber)
        {
            lastAckMs = millis();
            CGNodeLogger::printf("[INFO]: Application ACK seq=%lu\n", static_cast<unsigned long>(packet->sequence));
        }
    }

#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
    void onDataSent(const wifi_tx_info_t *txInfo, esp_now_send_status_t status)
    {
        handleDataSent(txInfo ? txInfo->des_addr : nullptr, status);
    }
#else
    void onDataSent(const uint8_t *mac, esp_now_send_status_t status)
    {
        handleDataSent(mac, status);
    }
#endif

#if ESP_IDF_VERSION_MAJOR >= 5
    void onDataReceived(const esp_now_recv_info_t *recvInfo, const uint8_t *data, int len)
    {
        handleDataReceived(recvInfo ? recvInfo->src_addr : nullptr, data, len);
    }
#else
    void onDataReceived(const uint8_t *mac, const uint8_t *data, int len)
    {
        handleDataReceived(mac, data, len);
    }
#endif

    void sendHello()
    {
        CGProtocol::Packet packet{};
        CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
        packet.value1 = 3.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3
        uint8_t frame[CGProtocol::kFrameSize];
        size_t frameLength = 0;
        if (!CGProtocol::encodePacket(packet, frame, sizeof(frame), frameLength))
        {
            CGNodeLogger::println("[ERROR]: Could not encode HELLO frame");
            return;
        }
        const esp_err_t result = esp_now_send(CGProtocol::kBroadcastMac, frame, frameLength);
        if (result != ESP_OK)
            CGNodeLogger::printf("[WARN]: HELLO send returned %d on channel %u\n",
                          static_cast<int>(result), static_cast<unsigned>(scanChannel));
    }

    void setScanChannel(uint8_t channel)
    {
        if (channel < Config::ESPNOW_SCAN_CHANNEL_MIN || channel > Config::ESPNOW_SCAN_CHANNEL_MAX)
            return;
        const esp_err_t result = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
        if (result == ESP_OK)
        {
            scanChannel = channel;
            sendHello();
        }
        else
        {
            CGNodeLogger::printf("[WARN]: Could not scan channel %u (err=%d)\n", channel, static_cast<int>(result));
        }
        lastChannelSwitchMs = millis();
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
                    Serial.println("[ERROR]: New key persisted but boot-counter update failed; restarting to reload identity");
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
            Serial.println("[ERROR]: Provisioning rejected or EEPROM write/read-back failed");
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
        const int sent = encoded ? esp_now_send(masterMac, response, responseLength) : ESP_FAIL;
        Serial.printf("[INFO]: PROVISIONING_STORED device=%s keyVersion=%lu ack=%d\\n", deviceId, static_cast<unsigned long>(deviceKeyVersion), static_cast<int>(sent));
        memset(install.deviceKey, 0, sizeof(install.deviceKey));
        memset(response, 0, sizeof(response));
        memset(frame, 0, sizeof(frame));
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
        CGNodeLogger::println("[ERROR]: Persistent device identity is corrupt/unavailable; transport disabled (no automatic identity replacement)");
        return;
    }
    CGNodeLogger::printf("[INFO]: Persistent deviceId=%s identityState=%s keyVersion=%lu\n", deviceId,
                  hasDeviceKey ? "PROVISIONED" : (identityResult == CGIdentityStore::Result::CreatedPending ? "PENDING_NEW" : "UNPROVISIONED"),
                  static_cast<unsigned long>(deviceKeyVersion));
    WiFi.setSleep(false);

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
        scanChannel = WiFi.channel();
        if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD")
        {
            CGNodeLogger::println("[ERROR]: Set a unique strong OTA_PASSWORD before enabling OTA mode");
            return;
        }
        ArduinoOTA.setHostname(deviceId);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.begin();
        otaReady = true;
        CGNodeLogger::printf("[INFO]: OTA maintenance mode IP=%s channel=%u\n",
                      WiFi.localIP().toString().c_str(), static_cast<unsigned>(WiFi.channel()));
    }
    else
    {
        WiFi.disconnect(false, false); // do not associate with any AP in normal mode
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        if (esp_wifi_set_channel(scanChannel, WIFI_SECOND_CHAN_NONE) != ESP_OK)
        {
            CGNodeLogger::println("[ERROR]: Could not set initial ESP-NOW scan channel");
            return;
        }
        CGNodeLogger::println("[INFO]: Normal mode: Wi-Fi association disabled; scanning 2.4 GHz channels for Master");
    }

    if (esp_now_init() != ESP_OK)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW init failed");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    if (esp_now_register_recv_cb(onDataReceived) != ESP_OK)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW RX callback registration failed");
        return;
    }
    esp_now_peer_info_t broadcastPeer{};
    memcpy(broadcastPeer.peer_addr, CGProtocol::kBroadcastMac, 6);
    broadcastPeer.channel = 0; // current channel changes while discovery scans
    broadcastPeer.ifidx = WIFI_IF_STA;
    broadcastPeer.encrypt = false;
    if (!esp_now_is_peer_exist(CGProtocol::kBroadcastMac) && esp_now_add_peer(&broadcastPeer) != ESP_OK)
    {
        CGNodeLogger::println("[ERROR]: Failed to add broadcast peer");
        return;
    }
    transportReady = true;
    CGNodeLogger::printf("[INFO]: ESP32-C3 node=%s; discovery scan starting at channel %u\n",
                  deviceId, static_cast<unsigned>(scanChannel));
    sendHello();
    lastChannelSwitchMs = millis();
}

void nodeTransportLoop()
{
    processPendingProvisioning();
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

    if (CGSensorManager::readIfDue(sensorSample))
    {
        if (sensorSample.profile == CGProfile::Type::Room && sensorSample.roomUpdated)
        {
            haveRoomReadings = true;
            CGNodeLogger::printf("[ROOM] tempC=%.1f humidityPct=%.1f dhtValid=%u mq135RawAdc=%u\n",
                          sensorSample.room.temperatureC, sensorSample.room.humidityPct,
                          sensorSample.room.dhtValid ? 1u : 0u,
                          static_cast<unsigned>(sensorSample.room.mq135RawAdc));
        }
        else if (sensorSample.profile == CGProfile::Type::Water && sensorSample.waterUpdated)
        {
            CGNodeLogger::printf("[WATER] flowLpm=%.3f totalL=%.3f pulses=%lu float=%u lm393=%u\n",
                          sensorSample.water.flowLitresPerMinute, sensorSample.water.totalLitres,
                          static_cast<unsigned long>(sensorSample.water.totalPulses),
                          sensorSample.water.floatActive ? 1u : 0u,
                          sensorSample.water.lm393Active ? 1u : 0u);
        }
    }

    if (paired && now - lastAckMs > 20000)
    {
        CGNodeLogger::println("[WARN]: Master ACK timeout; restarting channel discovery");
        paired = false;
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        setScanChannel(scanChannel);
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
            return;
        }
        if (now - lastChannelSwitchMs >= Config::ESPNOW_SCAN_DWELL_MS)
        {
            uint8_t next = scanChannel >= Config::ESPNOW_SCAN_CHANNEL_MAX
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
    CGProtocol::initializePacket(packet,
        (roomProfile && haveRoomReadings) ? CGProtocol::kPacketTelemetry : CGProtocol::kPacketHeartbeat,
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
    const esp_err_t result = esp_now_send(masterMac, frame, frameLength);
    memset(frame, 0, sizeof(frame));
    if (result != ESP_OK)
        CGNodeLogger::printf("[WARN]: Heartbeat send returned %d\n", static_cast<int>(result));
}
