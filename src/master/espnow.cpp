#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#include <cstring>
#include "cg/espnow_protocol.h"
#include "cg/logger.h"

namespace {
constexpr size_t kTelemetryQueueCapacity = 10;
CGProtocol::Packet telemetryQueue[kTelemetryQueueCapacity];
size_t queueHead = 0;
size_t queueCount = 0;
portMUX_TYPE queueMux = portMUX_INITIALIZER_UNLOCKED;
bool espNowReady = false;
uint32_t lastInitAttemptMs = 0;

bool enqueueTelemetry(const CGProtocol::Packet &packet) {
    bool ok = false;
    portENTER_CRITICAL(&queueMux);
    if (queueCount < kTelemetryQueueCapacity) {
        const size_t tail = (queueHead + queueCount) % kTelemetryQueueCapacity;
        telemetryQueue[tail] = packet;
        ++queueCount;
        ok = true;
    }
    portEXIT_CRITICAL(&queueMux);
    return ok;
}

bool addPeer(const uint8_t *mac) {
    if (mac == nullptr) return false;
    if (esp_now_is_peer_exist(mac)) return true;
    esp_now_peer_info_t peer{};
    memcpy(peer.peer_addr, mac, 6);
    peer.channel = 0; // current AP channel; Master is associated to Windows hotspot
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    const esp_err_t result = esp_now_add_peer(&peer);
    if (result != ESP_OK) {
        Logger::warnf("ESPNOW", "Adding peer failed: %d", static_cast<int>(result));
        return false;
    }
    return true;
}

void sendReply(const uint8_t *mac, uint8_t type, uint32_t sequence) {
    CGProtocol::Packet reply{};
    CGProtocol::initializePacket(reply, type, CGProtocol::kMasterDeviceId, sequence, millis());
    uint8_t frame[CGProtocol::kFrameSize];
    size_t frameLength = 0;
    if (!CGProtocol::encodePacket(reply, frame, sizeof(frame), frameLength)) {
        Logger::error("ESPNOW", "Could not encode reply frame");
        return;
    }
    const esp_err_t result = esp_now_send(mac, frame, frameLength);
    if (result != ESP_OK) Logger::warnf("ESPNOW", "Reply send returned %d", static_cast<int>(result));
}

void handleDataSent(const uint8_t *macAddr, esp_now_send_status_t status) {
    if (status != ESP_NOW_SEND_SUCCESS && macAddr != nullptr) {
        Logger::warnf("ESPNOW", "Send failed to %02X:%02X:%02X:%02X:%02X:%02X",
            macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4], macAddr[5]);
    }
}

void handleDataReceived(const uint8_t *macAddr, const uint8_t *data, int len) {
    CGProtocol::Packet packet{};
    if (macAddr == nullptr || len < 0 ||
        !CGProtocol::decodePacket(data, static_cast<size_t>(len), packet)) {
        Logger::warn("ESPNOW", "Dropped malformed or unsupported packet");
        return;
    }

    if (packet.packetType == CGProtocol::kPacketHello) {
        if (!addPeer(macAddr)) return;
        Logger::infof("ESPNOW", "HELLO device=%s MAC=%02X:%02X:%02X:%02X:%02X:%02X channel=%u",
            packet.deviceId, macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4],
            macAddr[5], static_cast<unsigned>(WiFi.channel()));
        sendReply(macAddr, CGProtocol::kPacketHelloAck, packet.sequence);
        return;
    }
    if (!esp_now_is_peer_exist(macAddr)) {
        Logger::warnf("ESPNOW", "Ignoring packet from unpaired device=%s", packet.deviceId);
        return;
    }
    if (packet.packetType == CGProtocol::kPacketHeartbeat) {
        Logger::infof("ESPNOW", "Heartbeat device=%s seq=%lu",
            packet.deviceId, static_cast<unsigned long>(packet.sequence));
        if (!enqueueTelemetry(packet)) Logger::warn("ESPNOW", "Packet queue full; received packet not forwarded to MQTT");
        sendReply(macAddr, CGProtocol::kPacketAck, packet.sequence);
        return;
    }
    if (packet.packetType == CGProtocol::kPacketTelemetry) {
        Logger::infof("ESPNOW", "Telemetry device=%s seq=%lu values=[%.2f,%.2f,%.2f]",
            packet.deviceId, static_cast<unsigned long>(packet.sequence),
            packet.value1, packet.value2, packet.value3);
        if (!enqueueTelemetry(packet)) Logger::error("ESPNOW", "Packet queue full; received telemetry packet dropped");
        sendReply(macAddr, CGProtocol::kPacketAck, packet.sequence);
        return;
    }
    if (packet.packetType == CGProtocol::kPacketAck || packet.packetType == CGProtocol::kPacketHelloAck) {
        Logger::warn("ESPNOW", "Unexpected reply packet received by Master");
    }
}
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
void onDataSent(const wifi_tx_info_t *txInfo, esp_now_send_status_t status) {
    handleDataSent(txInfo ? txInfo->des_addr : nullptr, status);
}
#else
void onDataSent(const uint8_t *mac, esp_now_send_status_t status) {
    handleDataSent(mac, status);
}
#endif

#if ESP_IDF_VERSION_MAJOR >= 5
void onDataReceived(const esp_now_recv_info_t *recvInfo, const uint8_t *data, int len) {
    handleDataReceived(recvInfo ? recvInfo->src_addr : nullptr, data, len);
}
#else
void onDataReceived(const uint8_t *mac, const uint8_t *data, int len) {
    handleDataReceived(mac, data, len);
}
#endif
} // namespace

void masterEspNowBegin() {
    if (espNowReady) return;
    if (WiFi.status() != WL_CONNECTED) return;
    if (millis() - lastInitAttemptMs < 2000 && lastInitAttemptMs != 0) return;
    lastInitAttemptMs = millis();
    if (esp_now_init() != ESP_OK) {
        Logger::error("ESPNOW", "Initialization failed; will retry");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    const esp_err_t result = esp_now_register_recv_cb(onDataReceived);
    if (result != ESP_OK) {
        Logger::errorf("ESPNOW", "Receive callback registration failed: %d", static_cast<int>(result));
        esp_now_deinit();
        return;
    }
    espNowReady = true;
    Logger::infof("ESPNOW", "Master ready on actual Windows hotspot channel %u", static_cast<unsigned>(WiFi.channel()));
}

void masterEspNowLoop() {
    if (!espNowReady) masterEspNowBegin();
}

bool masterEspNowPeekPacket(CGProtocol::Packet &packet) {
    bool available = false;
    portENTER_CRITICAL(&queueMux);
    if (queueCount > 0) {
        packet = telemetryQueue[queueHead];
        available = true;
    }
    portEXIT_CRITICAL(&queueMux);
    return available;
}

void masterEspNowConsumePacket() {
    portENTER_CRITICAL(&queueMux);
    if (queueCount > 0) {
        queueHead = (queueHead + 1) % kTelemetryQueueCapacity;
        --queueCount;
    }
    portEXIT_CRITICAL(&queueMux);
}
