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
#include "cg/master_discovery.h"

namespace
{
    constexpr size_t kQueueCapacity = 10;
    constexpr size_t kPeerCapacity = 16;
    constexpr size_t kEnrollmentQueueCapacity = 8;
    constexpr size_t kDiscoveryQueueCapacity = 16;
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
    CGMasterDiscovery::Event discoveryQueue[kDiscoveryQueueCapacity];
    size_t discoveryHead = 0, discoveryCount = 0;
    portMUX_TYPE discoveryMux = portMUX_INITIALIZER_UNLOCKED;
    size_t enrollmentHead = 0, enrollmentCount = 0;
    size_t queueHead = 0, queueCount = 0;
    portMUX_TYPE queueMux = portMUX_INITIALIZER_UNLOCKED;
    portMUX_TYPE peerMux = portMUX_INITIALIZER_UNLOCKED;
    portMUX_TYPE pendingMux = portMUX_INITIALIZER_UNLOCKED;
    bool espNowReady = false;
    uint32_t lastInitAttemptMs = 0;
    uint8_t lastRadioChannel = 0;

    bool addPeer(const uint8_t *mac)
    {
        if (!mac)
            return false;
        const uint8_t channel = WiFi.channel();
        if (channel == 0)
        {
            Logger::warn("ESPNOW", "Cannot register peer while station channel is unknown");
            return false;
        }

        esp_now_peer_info_t desired{};
        memcpy(desired.peer_addr, mac, 6);
        desired.channel = channel;
        desired.ifidx = WIFI_IF_STA;
        desired.encrypt = false;

        esp_now_peer_info_t current{};
        const esp_err_t getResult = esp_now_get_peer(mac, &current);
        const bool exists = (getResult == ESP_OK);
        if (exists && current.channel == desired.channel && current.ifidx == desired.ifidx &&
            current.encrypt == desired.encrypt)
            return true;

        if (exists)
        {
            const esp_err_t removeResult = esp_now_del_peer(mac);
            Logger::warnf("ESPNOW", "PEER_REFRESH_DELETE_RESULT=%d oldChannel=%u oldIfidx=%u newChannel=%u",
                          int(removeResult), unsigned(current.channel), unsigned(current.ifidx), unsigned(channel));
            if (removeResult != ESP_OK && esp_now_is_peer_exist(mac))
                return false;
        }

        const esp_err_t result = esp_now_add_peer(&desired);
        esp_now_peer_info_t verified{};
        const esp_err_t verifyResult = esp_now_get_peer(mac, &verified);
        const bool verifiedExists = (verifyResult == ESP_OK);
        Logger::infof("ESPNOW", "PEER_ADD_RESULT=%d verifyResult=%d channel=%u ifidx=STA existsAfter=%u verifiedChannel=%u verifiedIfidx=%u",
                      int(result), int(verifyResult), unsigned(channel), unsigned(verifiedExists),
                      unsigned(verifiedExists ? verified.channel : 0),
                      unsigned(verifiedExists ? verified.ifidx : 0));
        return result == ESP_OK && verifiedExists && verified.channel == desired.channel &&
               verified.ifidx == desired.ifidx && verified.encrypt == desired.encrypt;
    }

    void refreshDiscoveredPeersForCurrentChannel()
    {
        const uint8_t channel = WiFi.channel();
        if (channel == 0 || channel == lastRadioChannel)
            return;
        lastRadioChannel = channel;
        uint8_t macs[kPeerCapacity][6]{};
        size_t count = 0;
        portENTER_CRITICAL(&peerMux);
        for (size_t i = 0; i < kPeerCapacity; ++i)
            if (peers[i].used && count < kPeerCapacity)
                memcpy(macs[count++], peers[i].mac, 6);
        portEXIT_CRITICAL(&peerMux);
        Logger::warnf("ESPNOW", "RADIO_CHANNEL_CHANGED channel=%u refreshingPeers=%u",
                      unsigned(channel), unsigned(count));
        for (size_t i = 0; i < count; ++i)
            if (!addPeer(macs[i]))
                Logger::errorf("ESPNOW", "PEER_REFRESH_FAILED channel=%u mac=%02X:%02X:%02X:%02X:%02X:%02X",
                               unsigned(channel), macs[i][0], macs[i][1], macs[i][2],
                               macs[i][3], macs[i][4], macs[i][5]);
    }
    bool rememberPeer(const uint8_t *mac, const char *deviceId)
    {
        bool changed = false;
        portENTER_CRITICAL(&peerMux);
        size_t slot = kPeerCapacity;
        for (size_t i = 0; i < kPeerCapacity; ++i)
        {
            if (peers[i].used && memcmp(peers[i].mac, mac, 6) == 0)
            {
                slot = i;
                changed = strcmp(peers[i].deviceId, deviceId) != 0;
                break;
            }
            if (!peers[i].used && slot == kPeerCapacity)
                slot = i;
        }
        if (slot < kPeerCapacity)
        {
            if (!peers[slot].used)
                changed = true;
            memcpy(peers[slot].mac, mac, 6);
            strncpy(peers[slot].deviceId, deviceId, sizeof(peers[slot].deviceId) - 1);
            peers[slot].deviceId[sizeof(peers[slot].deviceId) - 1] = 0;
            peers[slot].used = true;
        }
        portEXIT_CRITICAL(&peerMux);
        return changed;
    }
    bool enqueueDiscovery(const uint8_t *mac, const char *deviceId)
    {
        if (!mac || !deviceId || !deviceId[0])
            return false;
        bool ok = false;
        portENTER_CRITICAL(&discoveryMux);
        if (discoveryCount < kDiscoveryQueueCapacity)
        {
            const size_t tail = (discoveryHead + discoveryCount) % kDiscoveryQueueCapacity;
            memset(&discoveryQueue[tail], 0, sizeof(discoveryQueue[tail]));
            strncpy(discoveryQueue[tail].deviceId, deviceId, sizeof(discoveryQueue[tail].deviceId) - 1);
            memcpy(discoveryQueue[tail].macAddress, mac, 6);
            discoveryQueue[tail].hardware = 1;
            ++discoveryCount;
            ok = true;
        }
        portEXIT_CRITICAL(&discoveryMux);
        return ok;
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
        const uint32_t now = millis();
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
        Logger::debugf("ESPNOW", "REPLY_SEND_CALL_RESULT=%d channel=%u type=%u seq=%lu",
                      int(e), unsigned(WiFi.channel()), unsigned(type), static_cast<unsigned long>(sequence));
        if (e != ESP_OK)
            Logger::warnf("ESPNOW", "Reply enqueue failed type=%u seq=%lu error=%d",
                          unsigned(type), static_cast<unsigned long>(sequence), int(e));
        else
            Logger::debugf("ESPNOW", "REPLY_QUEUED type=%u seq=%lu", unsigned(type), static_cast<unsigned long>(sequence));
    }
    void handleDataSent(const uint8_t *mac, esp_now_send_status_t status)
    {
        if (mac)
            Logger::infof("ESPNOW", "TX_STATUS=%s mac=%02X:%02X:%02X:%02X:%02X:%02X",
                          status == ESP_NOW_SEND_SUCCESS ? "SUCCESS" : "FAIL",
                          mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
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
            if (p.packetType == CGProtocol::kPacketPing)
            {
                if (!esp_now_is_peer_exist(mac) || !isDiscoveredPeer(mac, p.deviceId))
                {
                    Logger::warnf("ESPNOW", "Connectivity PING rejected from undiscovered peer device=%s", p.deviceId);
                    return;
                }
                Logger::debugf("ESPNOW", "CONNECTIVITY_PING_RX device=%s seq=%lu channel=%u source=%02X:%02X:%02X:%02X:%02X:%02X",
                              p.deviceId, static_cast<unsigned long>(p.sequence), unsigned(WiFi.channel()),
                              mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
                sendReply(mac, CGProtocol::kPacketPong, p.sequence);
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
            if (rememberPeer(mac, p.deviceId) && !enqueueDiscovery(mac, p.deviceId))
                Logger::warnf("ESPNOW", "MQTT discovery queue full; node=%s will be announced after rediscovery", p.deviceId);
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
        Logger::debugf("ESPNOW", "RUNTIME_ENVELOPE_QUEUED device=%s seq=%lu keyVersion=%lu bootCounter=%lu bytes=%u; HMAC verification is delegated to backend",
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

    // Wi-Fi and BLE share the ESP32 2.4 GHz radio. With NimBLE active,
    // WIFI_PS_NONE can trigger a Wi-Fi driver abort on ESP32 classic.
    // Keep modem power-save enabled for Wi-Fi/Bluetooth coexistence.
    // ESP-NOW remains on the hotspot channel; validate latency under load.
    const esp_err_t powerSaveResult = esp_wifi_set_ps(WIFI_PS_MIN_MODEM);
    Logger::infof("ESPNOW", "WIFI_PS_MIN_MODEM_RESULT=%d channel=%u",
                  int(powerSaveResult), unsigned(WiFi.channel()));
    if (powerSaveResult != ESP_OK)
        Logger::warnf("ESPNOW", "Could not disable Wi-Fi power save: %d", int(powerSaveResult));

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
    lastRadioChannel = WiFi.channel();
    Logger::infof("ESPNOW", "MASTER_RADIO_READY channel=%u staMac=%02X:%02X:%02X:%02X:%02X:%02X",
                  unsigned(lastRadioChannel), staMac[0], staMac[1], staMac[2], staMac[3], staMac[4], staMac[5]);
}
void masterEspNowLoop()
{
    if (!espNowReady)
        masterEspNowBegin();
    else if (WiFi.status() == WL_CONNECTED)
        refreshDiscoveredPeersForCurrentChannel();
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

bool masterEspNowSendEnrollmentChallenge(const CGEnrollmentFrame::Message &challenge, uint32_t ttlMs)
{
    if (!espNowReady || challenge.type != CGEnrollmentFrame::kChallenge || ttlMs == 0 || ttlMs > 600000)
        return false;
    uint8_t peerMac[6];
    if (findPeerByDeviceId(challenge.deviceId, peerMac) < 0)
    {
        Logger::warnf("ESPNOW", "ENROLL_RELAY_FAIL reason=NODE_NOT_DISCOVERED device=%s", challenge.deviceId);
        return false;
    }
    if (!addPeer(peerMac))
    {
        Logger::warnf("ESPNOW", "ENROLL_RELAY_FAIL reason=PEER_REGISTER_FAILED device=%s mac=%02X:%02X:%02X:%02X:%02X:%02X",
                      challenge.deviceId, peerMac[0], peerMac[1], peerMac[2], peerMac[3], peerMac[4], peerMac[5]);
        return false;
    }
    const uint32_t now = millis();
    portENTER_CRITICAL(&pendingMux);
    const int slot = CGMasterEnrollmentRelay::reserveSlot(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId, now);
    // Reuse the existing slot when this exact session is retried.
    const bool remembered = slot >= 0 &&
        CGMasterEnrollmentRelay::remember(pendingEnrollments, kPendingEnrollmentCapacity,
                                          challenge, peerMac, ttlMs, now);
    portEXIT_CRITICAL(&pendingMux);
    if (!remembered)
    {
        Logger::warnf("ESPNOW", "ENROLL_RELAY_FAIL reason=PENDING_SLOT_UNAVAILABLE device=%s", challenge.deviceId);
        return false;
    }
    uint8_t frame[CGEnrollmentFrame::kFrameSize];
    size_t length = 0;
    if (!CGEnrollmentFrame::encode(challenge, frame, sizeof(frame), length))
    {
        Logger::warnf("ESPNOW", "ENROLL_RELAY_FAIL reason=FRAME_ENCODE_FAILED device=%s", challenge.deviceId);
        portENTER_CRITICAL(&pendingMux);
        CGMasterEnrollmentRelay::consumeSession(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId);
        portEXIT_CRITICAL(&pendingMux);
        return false;
    }
    const esp_err_t sent = esp_now_send(peerMac, frame, length);
    memset(frame, 0, sizeof(frame));
    if (sent != ESP_OK)
    {
        Logger::warnf("ESPNOW", "ENROLL_RELAY_FAIL reason=SEND_API_ERROR espErr=%d device=%s",
                      int(sent), challenge.deviceId);
        portENTER_CRITICAL(&pendingMux);
        CGMasterEnrollmentRelay::consumeSession(pendingEnrollments, kPendingEnrollmentCapacity, challenge.sessionId);
        portEXIT_CRITICAL(&pendingMux);
        return false;
    }
    Logger::infof("ESPNOW", "ENROLL_CHALLENGE_TX_QUEUED device=%s mac=%02X:%02X:%02X:%02X:%02X:%02X ttlMs=%lu",
                  challenge.deviceId, peerMac[0], peerMac[1], peerMac[2], peerMac[3], peerMac[4], peerMac[5],
                  static_cast<unsigned long>(ttlMs));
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


bool masterEspNowPeekDiscovery(CGMasterDiscovery::Event &out)
{
    bool ok = false;
    portENTER_CRITICAL(&discoveryMux);
    if (discoveryCount)
    {
        out = discoveryQueue[discoveryHead];
        ok = true;
    }
    portEXIT_CRITICAL(&discoveryMux);
    return ok;
}

void masterEspNowConsumeDiscovery()
{
    portENTER_CRITICAL(&discoveryMux);
    if (discoveryCount)
    {
        memset(&discoveryQueue[discoveryHead], 0, sizeof(discoveryQueue[discoveryHead]));
        discoveryHead = (discoveryHead + 1) % kDiscoveryQueueCapacity;
        --discoveryCount;
    }
    portEXIT_CRITICAL(&discoveryMux);
}
