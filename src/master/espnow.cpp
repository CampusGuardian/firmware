
#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>

#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>

#include "cg/logger.h"
#include "cg/espnow_protocol.h"

namespace
{

    constexpr UBaseType_t kPacketQueueLength = 8;
    constexpr UBaseType_t kAckQueueLength = 8;

    QueueHandle_t g_packetQueue = nullptr;
    QueueHandle_t g_ackQueue = nullptr;

    struct AckRequest
    {
        uint8_t mac[6];
        CGProtocol::Packet receivedPacket;
    };

    // Called when a packet is received.
    // Keep this callback short: queue work for the main loop.
    void onDataReceived(
        const uint8_t *macAddr,
        const uint8_t *data,
        int len)
    {
        if (macAddr == nullptr ||
            !CGProtocol::validatePacket(data, len))
        {
            Logger::warn(
                "ESPNOW",
                "Dropped malformed or unsupported packet");
            return;
        }

        const auto *packet =
            reinterpret_cast<const CGProtocol::Packet *>(data);

        Logger::infof(
            "ESPNOW",
            "RX type=%u node=%s seq=%lu uptime=%lu "
            "values=[%.2f,%.2f,%.2f] "
            "mac=%02X:%02X:%02X:%02X:%02X:%02X",
            static_cast<unsigned>(packet->packetType),
            packet->deviceId,
            static_cast<unsigned long>(packet->sequence),
            static_cast<unsigned long>(packet->uptimeMs),
            packet->value1,
            packet->value2,
            packet->value3,
            macAddr[0], macAddr[1], macAddr[2],
            macAddr[3], macAddr[4], macAddr[5]);

        // ACK packets are not forwarded to MQTT or acknowledged again.
        if (packet->packetType == CGProtocol::kPacketAck)
        {
            Logger::warn(
                "ESPNOW",
                "Unexpected ACK received by Master");
            return;
        }

        // This implementation forwards and acknowledges telemetry only.
        if (packet->packetType != CGProtocol::kPacketTelemetry)
        {
            Logger::info(
                "ESPNOW",
                "Non-telemetry packet received; ACK skipped");
            return;
        }

        if (g_packetQueue == nullptr)
        {
            Logger::warn(
                "ESPNOW",
                "Packet queue is not initialized");
            return;
        }

        // Preserve the existing queue used by MQTT forwarding.
        if (xQueueSend(g_packetQueue, packet, 0) != pdTRUE)
        {
            Logger::warn(
                "ESPNOW",
                "Packet queue full; dropping received packet");
            return;
        }

        // Schedule an ACK for the node that sent this packet.
        AckRequest request{};
        memcpy(request.mac, macAddr, sizeof(request.mac));
        memcpy(
            &request.receivedPacket,
            packet,
            sizeof(request.receivedPacket));

        if (g_ackQueue == nullptr ||
            xQueueSend(g_ackQueue, &request, 0) != pdTRUE)
        {
            Logger::warn(
                "ESPNOW",
                "Telemetry queued, but ACK request could not be queued");
            return;
        }

        Logger::infof(
            "ESPNOW",
            "ACK scheduled: node=%s seq=%lu",
            packet->deviceId,
            static_cast<unsigned long>(packet->sequence));

        Logger::infof(
            "ESPNOW",
            "Packet queued: node=%s seq=%lu",
            packet->deviceId,
            static_cast<unsigned long>(packet->sequence));
    }

    // Reports transmission status for packets sent by the Master.
    // In this implementation, that primarily means outgoing ACKs.
    void onDataSent(
        const uint8_t *macAddr,
        esp_now_send_status_t status)
    {
        if (macAddr == nullptr)
        {
            Logger::warn(
                "ESPNOW",
                "Send callback received null MAC");
            return;
        }

        Logger::infof(
            "ESPNOW",
            "TX callback: MAC=%02X:%02X:%02X:%02X:%02X:%02X status=%s",
            macAddr[0], macAddr[1], macAddr[2],
            macAddr[3], macAddr[4], macAddr[5],
            status == ESP_NOW_SEND_SUCCESS ? "SUCCESS" : "FAIL");
    }

} // namespace

// Peek without removing the packet.
// Existing MQTT code consumes it only after successful publication.
bool masterEspNowPeekPacket(CGProtocol::Packet &packet)
{
    return g_packetQueue != nullptr &&
           xQueuePeek(g_packetQueue, &packet, 0) == pdTRUE;
}

// Remove the packet at the front of the MQTT forwarding queue.
void masterEspNowConsumePacket()
{
    if (g_packetQueue != nullptr)
    {
        CGProtocol::Packet discarded{};
        xQueueReceive(g_packetQueue, &discarded, 0);
    }
}

void masterEspNowBegin()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Logger::warn(
            "ESPNOW",
            "Wi-Fi not connected; ESP-NOW initialization deferred");
        return;
    }

    if (g_packetQueue == nullptr)
    {
        g_packetQueue = xQueueCreate(
            kPacketQueueLength,
            sizeof(CGProtocol::Packet));

        if (g_packetQueue == nullptr)
        {
            Logger::error(
                "ESPNOW",
                "Packet queue creation failed");
            return;
        }
    }

    if (g_ackQueue == nullptr)
    {
        g_ackQueue = xQueueCreate(
            kAckQueueLength,
            sizeof(AckRequest));

        if (g_ackQueue == nullptr)
        {
            Logger::error(
                "ESPNOW",
                "ACK queue creation failed");
            return;
        }
    }

    esp_err_t initResult = esp_now_init();

    if (initResult != ESP_OK)
    {
        Logger::errorf(
            "ESPNOW",
            "ESP-NOW initialization failed: error=%d",
            static_cast<int>(initResult));
        return;
    }

    esp_err_t recvResult =
        esp_now_register_recv_cb(onDataReceived);

    if (recvResult != ESP_OK)
    {
        Logger::errorf(
            "ESPNOW",
            "Receive callback registration failed: error=%d",
            static_cast<int>(recvResult));
        return;
    }

    esp_err_t sendResult =
        esp_now_register_send_cb(onDataSent);

    if (sendResult != ESP_OK)
    {
        Logger::errorf(
            "ESPNOW",
            "Send callback registration failed: error=%d",
            static_cast<int>(sendResult));
        return;
    }

    Logger::infof(
        "ESPNOW",
        "Receive/send callbacks registered; Wi-Fi channel=%u",
        WiFi.channel());
}

// Call frequently from the existing main loop.
// Sends at most one queued ACK per invocation.
void masterEspNowLoop()
{
    if (g_ackQueue == nullptr)
    {
        return;
    }

    AckRequest request{};

    if (xQueueReceive(g_ackQueue, &request, 0) != pdTRUE)
    {
        return;
    }

    // Add the sending node as an unencrypted unicast peer.
    // Channel 0 means use the current local Wi-Fi channel.
    if (!esp_now_is_peer_exist(request.mac))
    {
        esp_now_peer_info_t peerInfo{};

        memcpy(
            peerInfo.peer_addr,
            request.mac,
            sizeof(request.mac));

        peerInfo.channel = 5;
        peerInfo.encrypt = false;

        esp_err_t peerResult = esp_now_add_peer(&peerInfo);

        if (peerResult != ESP_OK &&
            peerResult != ESP_ERR_ESPNOW_EXIST)
        {
            Logger::errorf(
                "ESPNOW",
                "Failed to add ACK peer: error=%d",
                static_cast<int>(peerResult));
            return;
        }
    }

    // Echo the received node ID and sequence in the ACK.
    CGProtocol::Packet ack{};

    CGProtocol::initializePacket(
        ack,
        CGProtocol::kPacketAck,
        request.receivedPacket.deviceId,
        request.receivedPacket.sequence,
        millis());

    esp_err_t result = esp_now_send(
        request.mac,
        reinterpret_cast<const uint8_t *>(&ack),
        sizeof(ack));

    if (result == ESP_OK)
    {
        Logger::infof(
            "ESPNOW",
            "ACK send requested: node=%s seq=%lu",
            ack.deviceId,
            static_cast<unsigned long>(ack.sequence));
    }
    else
    {
        Logger::errorf(
            "ESPNOW",
            "ACK send request failed: seq=%lu error=%d",
            static_cast<unsigned long>(ack.sequence),
            static_cast<int>(result));
    }
}
