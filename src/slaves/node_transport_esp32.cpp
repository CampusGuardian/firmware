#include <Arduino.h>
#include <WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>
#include "cg/config.h"
#include "cg/espnow_protocol.h"

namespace {
char deviceId[CGProtocol::kDeviceIdLength] = {0};
uint8_t masterMac[6] = {0};
uint32_t sequenceNumber = 0;
uint32_t lastHelloMs = 0;
uint32_t lastSendMs = 0;
bool paired = false;
bool transportReady = false;
bool otaReady = false;
constexpr uint32_t kHelloIntervalMs = 15000;

void makeDeviceId() {
    uint8_t mac[6]; WiFi.macAddress(mac);
    snprintf(deviceId, sizeof(deviceId), "esp32-%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
}

bool addPeer(const uint8_t *mac) {
    if (esp_now_is_peer_exist(mac)) return true;
    esp_now_peer_info_t peer{};
    memcpy(peer.peer_addr, mac, 6);
    peer.channel = Config::ESPNOW_CHANNEL; peer.ifidx = WIFI_IF_STA; peer.encrypt = false;
    return esp_now_add_peer(&peer) == ESP_OK;
}

void onDataSent(const uint8_t *, esp_now_send_status_t status) {
    if (status != ESP_NOW_SEND_SUCCESS) Serial.println("[WARN]: ESP-NOW send status FAIL");
}

void onDataReceived(const uint8_t *mac, const uint8_t *data, int len) {
    if (mac == nullptr || !CGProtocol::validatePacket(data, len)) return;
    const auto *packet = reinterpret_cast<const CGProtocol::Packet *>(data);
    if (packet->packetType == CGProtocol::kPacketHelloAck) {
        memcpy(masterMac, mac, sizeof(masterMac));
        if (!addPeer(masterMac)) {
            Serial.println("[ERROR]: Could not add discovered Master as peer");
            return;
        }
        if (!paired) Serial.printf("[INFO]: PAIRED with Master %02X:%02X:%02X:%02X:%02X:%02X (%s)\n",
            masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5], packet->deviceId);
        paired = true;
    } else if (packet->packetType == CGProtocol::kPacketAck && packet->sequence == sequenceNumber) {
        Serial.printf("[INFO]: Application ACK seq=%lu\n", static_cast<unsigned long>(packet->sequence));
    }
}

void sendHello() {
    CGProtocol::Packet packet{};
    CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
    const esp_err_t result = esp_now_send(CGProtocol::kBroadcastMac,
        reinterpret_cast<const uint8_t *>(&packet), sizeof(packet));
    if (result != ESP_OK) Serial.printf("[WARN]: HELLO send returned %d\n", static_cast<int>(result));
    lastHelloMs = millis();
}
}

void nodeTransportBegin() {
    // ESP-NOW uses the STA radio, but the node does not need to associate with
    // the router during normal operation. A dedicated maintenance build can
    // enable Wi-Fi + ArduinoOTA through Config::NODE_OTA_MODE.
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);

    if (Config::NODE_OTA_MODE) {
        WiFiManager manager;
        manager.setConfigPortalTimeout(Config::WIFI_PORTAL_TIMEOUT_SECONDS);
        manager.setConnectTimeout(20);
        if (!manager.autoConnect(Config::WIFI_PORTAL_NODE)) {
            Serial.println("[ERROR]: OTA-mode Wi-Fi provisioning failed; ESP-NOW will not start");
            return;
        }

        if (String(Config::OTA_PASSWORD) == "CHANGE_ME_CG_OTA_PASSWORD") {
            Serial.println("[ERROR]: OTA mode requires a unique strong OTA_PASSWORD; refusing to start OTA");
            return;
        }
        makeDeviceId();
        ArduinoOTA.setHostname(deviceId);
        ArduinoOTA.setPassword(Config::OTA_PASSWORD);
        ArduinoOTA.begin();
        otaReady = true;
        Serial.printf("[INFO]: OTA maintenance mode connected; IP=%s channel=%u\n",
            WiFi.localIP().toString().c_str(), WiFi.channel());
    } else {
        // The AP/router channel must be fixed to this same channel for ESP-NOW.
        // Wi-Fi remains in STA radio mode but is not associated with any AP.
        WiFi.disconnect(false, false);
        const esp_err_t channelResult = esp_wifi_set_channel(
            Config::ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
        if (channelResult != ESP_OK) {
            Serial.printf("[ERROR]: Could not set ESP-NOW channel %u (err=%d)\n",
                Config::ESPNOW_CHANNEL, static_cast<int>(channelResult));
            return;
        }
        makeDeviceId();
        Serial.printf("[INFO]: Normal node mode; Wi-Fi association disabled; ESP-NOW channel=%u\n",
            Config::ESPNOW_CHANNEL);
    }

    if (esp_now_init() != ESP_OK) { Serial.println("[ERROR]: ESP-NOW init failed"); return; }
    esp_now_register_send_cb(onDataSent);
    if (esp_now_register_recv_cb(onDataReceived) != ESP_OK) { Serial.println("[ERROR]: ESP-NOW RX callback registration failed"); return; }
    esp_now_peer_info_t broadcastPeer{};
    memcpy(broadcastPeer.peer_addr, CGProtocol::kBroadcastMac, 6);
    broadcastPeer.channel = Config::ESPNOW_CHANNEL;
    broadcastPeer.ifidx = WIFI_IF_STA;
    broadcastPeer.encrypt = false;
    if (!esp_now_is_peer_exist(CGProtocol::kBroadcastMac) && esp_now_add_peer(&broadcastPeer) != ESP_OK) {
        Serial.println("[ERROR]: Failed to add broadcast peer"); return;
    }
    transportReady = true;
    Serial.printf("[INFO]: ESP32 node=%s channel=%u; discovery starting\n",
        deviceId, Config::ESPNOW_CHANNEL);
    sendHello();
}

void nodeTransportLoop() {
    if (otaReady) ArduinoOTA.handle();
    if (!transportReady) return;
    const uint32_t now = millis();
    // Repeat HELLO periodically so a node can recover after the Master reboots.
    if (now - lastHelloMs >= kHelloIntervalMs) sendHello();
    if (!paired || now - lastSendMs < Config::ESPNOW_SEND_INTERVAL_MS) return;
    lastSendMs = now;
    CGProtocol::Packet packet{};
    CGProtocol::initializePacket(packet, CGProtocol::kPacketHeartbeat, deviceId, ++sequenceNumber, now);
    const esp_err_t result = esp_now_send(masterMac, reinterpret_cast<const uint8_t *>(&packet), sizeof(packet));
    if (result != ESP_OK) Serial.printf("[WARN]: Heartbeat send returned %d\n", static_cast<int>(result));
}
