#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>

#include "cg/config.h"
#include "cg/espnow_protocol.h"

namespace
{
    // Must match the Wi-Fi channel used by the Master.
    constexpr uint8_t kWifiChannel = 5;

    constexpr uint32_t kTelemetryIntervalMs = 10000;

    const char *kDeviceId = "CG-NODE-ESP32C3-TEST";

    uint32_t g_sequence = 0;
    uint32_t g_lastTelemetryMs = 0;
    bool g_transportReady = false;
}

uint32_t g_lastSentSequence = 0;
uint32_t g_lastAckSequence = 0;
uint32_t g_totalSent = 0;
uint32_t g_totalAcked = 0;
uint32_t g_lastReportedMs = 0;

static void onDataSent(
    const uint8_t *macAddr,
    esp_now_send_status_t status)
{
    if (status == ESP_NOW_SEND_SUCCESS)
    {
        Serial.println("[ESPNOW] SEND STATUS: SUCCESS");
    }
    else
    {
        Serial.println("[ESPNOW] SEND STATUS: FAIL");
    }
}

static void onDataReceived(
    const uint8_t *macAddr,
    const uint8_t *data,
    int len)
{
    if (macAddr == nullptr ||
        !CGProtocol::validatePacket(data, len))
    {
        Serial.println("[ESPNOW] Invalid packet received");
        return;
    }

    const auto *packet =
        reinterpret_cast<const CGProtocol::Packet *>(data);

    if (packet->packetType != CGProtocol::kPacketAck)
    {
        return;
    }

    if (strncmp(packet->deviceId, kDeviceId,
                sizeof(packet->deviceId)) != 0)
    {
        Serial.println("[ESPNOW] ACK device ID mismatch");
        return;
    }

    // Reject duplicate or older ACKs.
    // This permits an ACK to arrive after a newer packet was sent.
    if (packet->sequence <= g_lastAckSequence)
    {
        Serial.printf(
            "[ESPNOW] Duplicate/old ACK ignored | sequence=%lu lastAck=%lu\n",
            static_cast<unsigned long>(packet->sequence),
            static_cast<unsigned long>(g_lastAckSequence));
        return;
    }

    if (packet->sequence > g_lastSentSequence)
    {
        Serial.printf(
            "[ESPNOW] Unexpected future ACK | received=%lu lastSent=%lu\n",
            static_cast<unsigned long>(packet->sequence),
            static_cast<unsigned long>(g_lastSentSequence));
        return;
    }

    g_lastAckSequence = packet->sequence;
    g_totalAcked++;
    
    Serial.printf(
        "[ESPNOW] ACK RECEIVED | sequence=%lu | Master MAC=%02X:%02X:%02X:%02X:%02X:%02X\n",
        static_cast<unsigned long>(packet->sequence),
        macAddr[0], macAddr[1], macAddr[2],
        macAddr[3], macAddr[4], macAddr[5]);

    g_totalAcked++;
}

void nodeTransportBegin()
{
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();

    delay(100);

    Serial.print("[INFO] Node MAC Address: ");
    Serial.println(WiFi.macAddress());

    // Set the node's radio channel before initializing ESP-NOW.
    esp_err_t channelResult =
        esp_wifi_set_channel(kWifiChannel, WIFI_SECOND_CHAN_NONE);

    if (channelResult != ESP_OK)
    {
        Serial.printf(
            "[ERROR] Failed to set Wi-Fi channel: %d\n",
            static_cast<int>(channelResult));
        return;
    }

    Serial.printf(
        "[INFO] ESP-NOW channel: %u\n",
        static_cast<unsigned>(kWifiChannel));

    if (esp_now_init() != ESP_OK)
    {
        Serial.println("[ERROR] ESP-NOW initialization failed");
        return;
    }

    esp_err_t sendCbResult =
        esp_now_register_send_cb(onDataSent);

    esp_err_t recvCbResult =
        esp_now_register_recv_cb(onDataReceived);

    if (sendCbResult != ESP_OK || recvCbResult != ESP_OK)
    {
        Serial.println("[ERROR] Failed to register ESP-NOW callbacks");
        return;
    }

    Serial.println("[INFO] Send and receive callbacks registered");

    // Broadcast peer: no hardcoded Master MAC required for this test.
    esp_now_peer_info_t peerInfo = {};

    memcpy(
        peerInfo.peer_addr,
        CGProtocol::kBroadcastMac,
        sizeof(peerInfo.peer_addr));

    peerInfo.channel = kWifiChannel;
    peerInfo.encrypt = false;

    if (!esp_now_is_peer_exist(CGProtocol::kBroadcastMac))
    {
        esp_err_t peerResult = esp_now_add_peer(&peerInfo);

        if (peerResult != ESP_OK)
        {
            Serial.printf(
                "[ERROR] Failed to add broadcast peer: %d\n",
                static_cast<int>(peerResult));
            return;
        }
    }

    g_transportReady = true;

    Serial.println("[INFO] ESP-NOW initialized successfully");
    Serial.println("[INFO] Broadcast telemetry test enabled");
}

void nodeTransportLoop()
{
    if (!g_transportReady)
    {
        return;
    }

    const uint32_t now = millis();

    if (now - g_lastTelemetryMs < kTelemetryIntervalMs)
    {
        return;
    }

    g_lastTelemetryMs = now;

    CGProtocol::Packet packet;

    CGProtocol::initializePacket(
        packet,
        CGProtocol::kPacketTelemetry,
        kDeviceId,
        ++g_sequence,
        now);

    // Synthetic readings for transport testing only.
    packet.value1 = 25.0f;
    packet.value2 = 60.0f;
    packet.value3 = 1.0f;

    g_lastSentSequence = packet.sequence;
    g_totalSent++;
    esp_err_t result = esp_now_send(
        CGProtocol::kBroadcastMac,
        reinterpret_cast<const uint8_t *>(&packet),
        sizeof(packet));

    if (result == ESP_OK)
    {
        Serial.printf(
            "[INFO] Telemetry queued | sequence=%lu | uptime=%lu ms\n",
            static_cast<unsigned long>(packet.sequence),
            static_cast<unsigned long>(packet.uptimeMs));
    }
    else
    {
        Serial.printf(
            "[ESPNOW] SEND REQUEST FAILED | sequence=%lu | error=%d\n",
            static_cast<unsigned long>(packet.sequence),
            static_cast<int>(result));
    }

    if (now - g_lastReportedMs >= 30000)
    {
        g_lastReportedMs = now;

        Serial.printf(
            "[DIAG] Sent=%lu | ACKed=%lu | Unacked=%lu\n",
            (unsigned long)g_totalSent,
            (unsigned long)g_totalAcked,
            (unsigned long)(g_totalSent - g_totalAcked));
    }
}
