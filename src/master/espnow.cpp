#include <WiFi.h>
#include <esp_now.h>
#include <Arduino.h>
#include <freertos/queue.h>
#include <freertos/FreeRTOS.h>
#include "cg/logger.h"
#include "cg/espnow_protocol.h"

static QueueHandle_t g_packetQueue = nullptr;

bool masterEspNowPeekPacket(CGProtocol::Packet &packet)
{
    return g_packetQueue != nullptr &&
           xQueuePeek(g_packetQueue, &packet, 0) == pdTRUE;
}

void masterEspNowConsumePacket()
{
    if (g_packetQueue != nullptr)
    {
        CGProtocol::Packet discarded;
        xQueueReceive(g_packetQueue, &discarded, 0);
    }
}

static void onDataReceived(const uint8_t *macAddr, const uint8_t *data, int len)
{
    if (macAddr == nullptr || !CGProtocol::validatePacket(data, len))
    {
        Logger::warn("ESPNOW", "Dropped malformed or unsupported packet");
        return;
    }
    const auto *packet = reinterpret_cast<const CGProtocol::Packet *>(data);
    Logger::infof("ESPNOW", "RX type=%u node=%s seq=%lu uptime=%lu values=[%.2f,%.2f,%.2f] mac=%02X:%02X:%02X:%02X:%02X:%02X",
                  static_cast<unsigned>(packet->packetType), packet->deviceId,
                  static_cast<unsigned long>(packet->sequence),
                  static_cast<unsigned long>(packet->uptimeMs),
                  packet->value1, packet->value2, packet->value3,
                  macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4], macAddr[5]);
    // TODO security gate: check deviceId/MAC against backend-approved enrollment before accepting readings.

    // Temporary prototype mode:
    // Queue validated packets for MQTT forwarding.
    // Production mode must enforce enrollment authorization here.

    if (g_packetQueue == nullptr)
    {
        Logger::warn("ESPNOW", "Packet queue is not initialized");
        return;
    }

    if (xQueueSend(g_packetQueue, packet, 0) != pdTRUE)
    {
        Logger::warn(
            "ESPNOW",
            "Packet queue full; dropping received packet");
        return;
    }

    Logger::infof(
        "ESPNOW",
        "Packet queued: node=%s seq=%lu",
        packet->deviceId,
        static_cast<unsigned long>(packet->sequence));
}

void masterEspNowBegin()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Logger::warn("ESPNOW", "Wi-Fi not connected; ESP-NOW init deferred");
        return;
    }

    if (g_packetQueue == nullptr)
    {
        g_packetQueue = xQueueCreate(8, sizeof(CGProtocol::Packet));

        if (g_packetQueue == nullptr)
        {
            Logger::error("ESPNOW", "Packet queue creation failed");
            return;
        }
    }

    if (esp_now_init() != ESP_OK)
    {
        Logger::error("ESPNOW", "ESP-NOW initialization failed");
        return;
    }
    const esp_err_t result = esp_now_register_recv_cb(onDataReceived);
    if (result != ESP_OK)
    {
        Logger::error("ESPNOW", "ESP-NOW receive callback registration failed");
        return;
    }
    Logger::infof("ESPNOW", "Receiver ready on Wi-Fi channel %u", WiFi.channel());

    // if (xQueueSend(g_packetQueue, packet, 0) != pdTRUE)
    // {
    //     // Queue is full; drop this packet rather than block the Wi-Fi task.
    // }
}
