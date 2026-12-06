#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>
#include <cstring>
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"
#include "cg/enrollment_frame.h"
#include "cg/master_enrollment_relay.h"
#include "cg/logger.h"

namespace
{
    constexpr size_t kQueueCapacity = 10;
    constexpr size_t kPeerCapacity = 16;
    constexpr size_t kEnrollmentQueueCapacity = 8;
    constexpr size_t kPendingEnrollmentCapacity = 8;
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
    using PendingEnrollment = CGMasterEnrollmentRelay::Pending;
    struct QueuedEnrollmentProof
    {
        CGEnrollmentFrame::Message proof;
        bool used;
    };
    QueuedFrame queue[kQueueCapacity];
    DiscoveredPeer peers[kPeerCapacity];
    PendingEnrollment pendingEnrollments[kPendingEnrollmentCapacity];
    QueuedEnrollmentProof enrollmentQueue[kEnrollmentQueueCapacity];
    size_t enrollmentHead = 0, enrollmentCount = 0;
    size_t queueHead = 0, queueCount = 0;
    portMUX_TYPE queueMux = portMUX_INITIALIZER_UNLOCKED;
    portMUX_TYPE peerMux = portMUX_INITIALIZER_UNLOCKED;
    portMUX_TYPE pendingMux = portMUX_INITIALIZER_UNLOCKED;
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
        portENTER_CRITICAL(&peerMux);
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
        if (slot < kPeerCapacity)
        {
            memcpy(peers[slot].mac, mac, 6);
            strncpy(peers[slot].deviceId, deviceId, sizeof(peers[slot].deviceId) - 1);
            peers[slot].deviceId[sizeof(peers[slot].deviceId) - 1] = 0;
            peers[slot].used = true;
        }
        portEXIT_CRITICAL(&peerMux);
    }
    bool isDiscoveredPeer(const uint8_t *mac, const char *deviceId)
    {
        bool found = false;
        portENTER_CRITICAL(&peerMux);
        for (size_t i = 0; i < kPeerCapacity; ++i)
            if (peers[i].used && memcmp(peers[i].mac, mac, 6) == 0 && strcmp(peers[i].deviceId, deviceId) == 0)
            {
                found = true;
                break;
            }
        portEXIT_CRITICAL(&peerMux);
        return found;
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
    int findPeerByDeviceId(const char *deviceId, uint8_t outMac[6])
    {
        int found = -1;
        portENTER_CRITICAL(&peerMux);
        for (size_t i = 0; i < kPeerCapacity; ++i)
            if (peers[i].used && strcmp(peers[i].deviceId, deviceId) == 0)
            {
                found = static_cast<int>(i);
                if (outMac)
                    memcpy(outMac, peers[i].mac, 6);
                break;
            }
        portEXIT_CRITICAL(&peerMux);
        return found;
    }
    bool enqueueEnrollmentProof(const CGEnrollmentFrame::Message &proof)
    {
        bool ok = false;
        portENTER_CRITICAL(&queueMux);
        if (enrollmentCount < kEnrollmentQueueCapacity)
        {
            size_t tail = (enrollmentHead + enrollmentCount) % kEnrollmentQueueCapacity;
            enrollmentQueue[tail].proof = proof;
            enrollmentQueue[tail].used = true;
            ++enrollmentCount;
            ok = true;
        }
        portEXIT_CRITICAL(&queueMux);
        return ok;
    }
    bool acceptEnrollmentProof(const uint8_t *mac, const uint8_t *data, size_t length)
    {
        CGEnrollmentFrame::Message proof{};
        if (!CGEnrollmentFrame::decode(data, length, proof) || proof.type != CGEnrollmentFrame::kProof)
        {
            Logger::warn("ESPNOW", "Malformed enrollment proof frame rejected");
            return false;
        }
        const uint32_t now = static_cast<uint32_t>(time(nullptr));
        uint8_t expectedMac[6];
        const int peerIndex = findPeerByDeviceId(proof.deviceId, expectedMac);
        if (peerIndex < 0 || memcmp(expectedMac, mac, 6) != 0)
            return false;
        portENTER_CRITICAL(&pendingMux);
        const bool matched = CGMasterEnrollmentRelay::acceptProof(pendingEnrollments, kPendingEnrollmentCapacity, mac, data, length, now, proof, false);
        if (!matched)
        {
            portEXIT_CRITICAL(&pendingMux);
            Logger::warn("ESPNOW", "Enrollment proof challenge binding changed during validation");
            return false;
        }
        const bool queued = enqueueEnrollmentProof(proof);
        if (queued)
            CGMasterEnrollmentRelay::consumeSession(pendingEnrollments, kPendingEnrollmentCapacity, proof.sessionId);
        portEXIT_CRITICAL(&pendingMux);
        if (!queued)
            return false;
        Logger::infof("ESPNOW", "Enrollment proof relayed from node=%s", proof.deviceId);
        return true;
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
            Logger::warnf("ESPNOW", "Reply enqueue failed type=%u seq=%lu error=%d",
                          unsigned(type), static_cast<unsigned long>(sequence), int(e));
        else
            Logger::infof("ESPNOW", "REPLY_QUEUED type=%u seq=%lu", unsigned(type), static_cast<unsigned long>(sequence));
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
        if (static_cast<size_t>(len) == CGEnrollmentFrame::kFrameSize)
        {
            (void)acceptEnrollmentProof(mac, data, static_cast<size_t>(len));
            return;
        }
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
            {
                Logger::warn("ESPNOW", "Could not register discovered node as ESP-NOW peer");
                return;
            }
            rememberPeer(mac, p.deviceId);
            Logger::infof("ESPNOW", "DISCOVERY_HELLO device=%s mac=%02X:%02X:%02X:%02X:%02X:%02X seq=%lu channel=%u (identity not authenticated)",
                          p.deviceId, mac[0], mac[1], mac[2], mac[3], mac[4], mac[5],
                          static_cast<unsigned long>(p.sequence), unsigned(WiFi.channel()));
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
            Logger::warn("ESPNOW", "Runtime queue full; frame dropped before backend relay");
            return;
        }
        Logger::infof("ESPNOW", "RUNTIME_ENVELOPE_QUEUED device=%s seq=%lu keyVersion=%lu bootCounter=%lu bytes=%u; HMAC verification is delegated to backend",
                      view.deviceId, static_cast<unsigned long>(view.sequence),
                      static_cast<unsigned long>(view.keyVersion), static_cast<unsigned long>(view.bootCounter),
                      static_cast<unsigned>(len));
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
    uint8_t staMac[6] = {0};
    WiFi.macAddress(staMac);
    Logger::infof("ESPNOW", "MASTER_RADIO_READY channel=%u staMac=%02X:%02X:%02X:%02X:%02X:%02X",
                  unsigned(WiFi.channel()), staMac[0], staMac[1], staMac[2], staMac[3], staMac[4], staMac[5]);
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

bool masterEspNowSendEnrollmentChallenge(const CGEnrollmentFrame::Message &challenge, uint32_t expiresAtUnix)
{
    if (!espNowReady || challenge.type != CGEnrollmentFrame::kChallenge || expiresAtUnix <= static_cast<uint32_t>(time(nullptr)))
        return false;
    uint8_t peerMac[6];
    if (findPeerByDeviceId(challenge.deviceId, peerMac) < 0 || !addPeer(peerMac))
        return false;
    const uint32_t now = static_cast<uint32_t>(time(nullptr));
    portENTER_CRITICAL(&pendingMux);
    const int slot = CGMasterEnrollmentRelay::reserveSlot(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId, now);
    const bool slotAvailable = slot >= 0 && (!pendingEnrollments[slot].used || pendingEnrollments[slot].expiresAtUnix <= now);
    const bool remembered = slotAvailable && CGMasterEnrollmentRelay::remember(pendingEnrollments, kPendingEnrollmentCapacity, challenge, peerMac, expiresAtUnix, now);
    portEXIT_CRITICAL(&pendingMux);
    if (!remembered)
        return false;
    uint8_t frame[CGEnrollmentFrame::kFrameSize];
    size_t length = 0;
    if (!CGEnrollmentFrame::encode(challenge, frame, sizeof(frame), length))
    {
        portENTER_CRITICAL(&pendingMux);
        CGMasterEnrollmentRelay::consumeSession(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId);
        portEXIT_CRITICAL(&pendingMux);
        return false;
    }
    const esp_err_t sent = esp_now_send(peerMac, frame, length);
    memset(frame, 0, sizeof(frame));
    if (sent != ESP_OK)
    {
        portENTER_CRITICAL(&pendingMux);
        CGMasterEnrollmentRelay::consumeSession(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId);
        portEXIT_CRITICAL(&pendingMux);
        return false;
    }
    Logger::infof("ESPNOW", "Enrollment challenge sent to discovered node=%s", challenge.deviceId);
    return true;
}
bool masterEspNowPeekEnrollmentProof(CGEnrollmentFrame::Message &out)
{
    bool ok = false;
    portENTER_CRITICAL(&queueMux);
    if (enrollmentCount)
    {
        out = enrollmentQueue[enrollmentHead].proof;
        ok = true;
    }
    portEXIT_CRITICAL(&queueMux);
    return ok;
}
void masterEspNowConsumeEnrollmentProof()
{
    portENTER_CRITICAL(&queueMux);
    if (enrollmentCount)
    {
        memset(&enrollmentQueue[enrollmentHead], 0, sizeof(enrollmentQueue[enrollmentHead]));
        enrollmentHead = (enrollmentHead + 1) % kEnrollmentQueueCapacity;
        --enrollmentCount;
    }
    portEXIT_CRITICAL(&queueMux);
}
