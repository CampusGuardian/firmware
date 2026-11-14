#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#include <cstring>
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"
#include "cg/logger.h"

namespace
{
    constexpr size_t kQueueCapacity = 10;
    constexpr size_t kPeerCapacity = 16;
    struct QueuedFrame
    {
        uint8_t bytes[CGRuntimeFrame::kMaxFrameSize];
        uint16_t length;
    };
    struct DiscoveredPeer
    {
        uint8_t mac[6];
        char deviceId[CGProtocol::kDeviceIdLength];
        bool used;
    };
    QueuedFrame queue[kQueueCapacity];
    DiscoveredPeer peers[kPeerCapacity];
    size_t queueHead = 0, queueCount = 0;
    portMUX_TYPE queueMux = portMUX_INITIALIZER_UNLOCKED;
    bool espNowReady = false;
    uint32_t lastInitAttemptMs = 0;

    bool addPeer(const uint8_t *mac)
    {
        if (!mac)
            return false;
        if (esp_now_is_peer_exist(mac))
            return true;
        esp_now_peer_info_t p{};
        memcpy(p.peer_addr, mac, 6);
        p.channel = 0;
        p.ifidx = WIFI_IF_STA;
        p.encrypt = false;
        return esp_now_add_peer(&p) == ESP_OK;
    }
    void rememberPeer(const uint8_t *mac, const char *deviceId)
    {
        size_t slot = kPeerCapacity;
        for (size_t i = 0; i < kPeerCapacity; ++i)
        {
            if (peers[i].used && memcmp(peers[i].mac, mac, 6) == 0)
            {
                slot = i;
                break;
            }
            if (!peers[i].used && slot == kPeerCapacity)
                slot = i;
        }
        if (slot == kPeerCapacity)
            return;
        memcpy(peers[slot].mac, mac, 6);
        strncpy(peers[slot].deviceId, deviceId, sizeof(peers[slot].deviceId) - 1);
        peers[slot].deviceId[sizeof(peers[slot].deviceId) - 1] = 0;
        peers[slot].used = true;
    }
    bool isDiscoveredPeer(const uint8_t *mac, const char *deviceId)
    {
        for (size_t i = 0; i < kPeerCapacity; ++i)
            if (peers[i].used && memcmp(peers[i].mac, mac, 6) == 0 && strcmp(peers[i].deviceId, deviceId) == 0)
                return true;
        return false;
    }
    bool enqueueFrame(const uint8_t *data, size_t length)
    {
        if (!data || length > CGRuntimeFrame::kMaxFrameSize)
            return false;
        bool ok = false;
        portENTER_CRITICAL(&queueMux);
        if (queueCount < kQueueCapacity)
        {
            size_t tail = (queueHead + queueCount) % kQueueCapacity;
            memcpy(queue[tail].bytes, data, length);
            queue[tail].length = static_cast<uint16_t>(length);
            ++queueCount;
            ok = true;
        }
        portEXIT_CRITICAL(&queueMux);
        return ok;
    }
    void sendReply(const uint8_t *mac, uint8_t type, uint32_t sequence)
    {
        CGProtocol::Packet p{};
        CGProtocol::initializePacket(p, type, CGProtocol::kMasterDeviceId, sequence, millis());
        uint8_t frame[CGProtocol::kFrameSize];
        size_t n = 0;
        if (!CGProtocol::encodePacket(p, frame, sizeof(frame), n))
            return;
        const esp_err_t e = esp_now_send(mac, frame, n);
        if (e != ESP_OK)
            Logger::warnf("ESPNOW", "Reply send failed: %d", int(e));
    }
    void handleDataSent(const uint8_t *mac, esp_now_send_status_t status)
    {
        if (status != ESP_NOW_SEND_SUCCESS && mac)
            Logger::warnf("ESPNOW", "Send failed to %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
    void handleDataReceived(const uint8_t *mac, const uint8_t *data, int len)
    {
        if (!mac || !data || len <= 0)
            return;
        if (static_cast<size_t>(len) == CGProtocol::kFrameSize)
        {
            CGProtocol::Packet p{};
            if (!CGProtocol::decodePacket(data, static_cast<size_t>(len), p))
            {
                Logger::warn("ESPNOW", "Malformed discovery frame rejected");
                return;
            }
            if (p.packetType != CGProtocol::kPacketHello)
            {
                Logger::warn("ESPNOW", "Unauthenticated legacy runtime/control frame rejected");
                return;
            }
            if (!addPeer(mac))
                return;
            rememberPeer(mac, p.deviceId);
            Logger::infof("ESPNOW", "Discovery HELLO device=%s (not authenticated)", p.deviceId);
            sendReply(mac, CGProtocol::kPacketHelloAck, p.sequence);
            return;
        }
        CGRuntimeFrame::View view{};
        if (!CGRuntimeFrame::parse(data, static_cast<size_t>(len), view))
        {
            Logger::warn("ESPNOW", "Malformed or unsupported authenticated-frame envelope rejected");
            return;
        }
        if (!esp_now_is_peer_exist(mac) || !isDiscoveredPeer(mac, view.deviceId))
        {
            Logger::warnf("ESPNOW", "Runtime frame from undiscovered MAC/device binding rejected: %s", view.deviceId);
            return;
        }
        // The Master intentionally has no node deviceKey. It cannot verify node HMACs.
        // It validates frame structure and relays the original bytes; backend verification is authoritative.
        if (!enqueueFrame(data, static_cast<size_t>(len)))
        {
            Logger::warn("ESPNOW", "Runtime queue full; authenticated frame dropped");
            return;
        }
        sendReply(mac, CGProtocol::kPacketAck, view.sequence);
    }
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
    void onDataSent(const wifi_tx_info_t *info, esp_now_send_status_t status) { handleDataSent(info ? info->des_addr : nullptr, status); }
#else
    void onDataSent(const uint8_t *mac, esp_now_send_status_t status) { handleDataSent(mac, status); }
#endif
#if ESP_IDF_VERSION_MAJOR >= 5
    void onDataReceived(const esp_now_recv_info_t *info, const uint8_t *data, int len) { handleDataReceived(info ? info->src_addr : nullptr, data, len); }
#else
    void onDataReceived(const uint8_t *mac, const uint8_t *data, int len) { handleDataReceived(mac, data, len); }
#endif
}
void masterEspNowBegin()
{
    if (espNowReady || WiFi.status() != WL_CONNECTED)
        return;
    if (millis() - lastInitAttemptMs < 2000 && lastInitAttemptMs != 0)
        return;
    lastInitAttemptMs = millis();
    if (esp_now_init() != ESP_OK)
    {
        Logger::error("ESPNOW", "Initialization failed; retrying");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    if (esp_now_register_recv_cb(onDataReceived) != ESP_OK)
    {
        esp_now_deinit();
        return;
    }
    espNowReady = true;
    Logger::infof("ESPNOW", "Master ready on channel %u", unsigned(WiFi.channel()));
}
void masterEspNowLoop()
{
    if (!espNowReady)
        masterEspNowBegin();
}
bool masterEspNowPeekFrame(uint8_t *out, size_t capacity, size_t &length)
{
    length = 0;
    if (!out)
        return false;
    bool ok = false;
    portENTER_CRITICAL(&queueMux);
    if (queueCount)
    {
        const QueuedFrame &f = queue[queueHead];
        if (capacity >= f.length)
        {
            memcpy(out, f.bytes, f.length);
            length = f.length;
            ok = true;
        }
    }
    portEXIT_CRITICAL(&queueMux);
    return ok;
}
void masterEspNowConsumeFrame()
{
    portENTER_CRITICAL(&queueMux);
    if (queueCount)
    {
        queueHead = (queueHead + 1) % kQueueCapacity;
        --queueCount;
    }
    portEXIT_CRITICAL(&queueMux);
}
