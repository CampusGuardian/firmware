#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>
#include "cg/espnow_protocol.h"
#include "cg/logger.h"

namespace
{
    bool addPeer(const uint8_t *mac)
    {
        if (mac == nullptr)
            return false;
        if (esp_now_is_peer_exist(mac))
            return true;
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = 0; // use the current AP channel
        peer.ifidx = WIFI_IF_STA;
        peer.encrypt = false;
        const esp_err_t result = esp_now_add_peer(&peer);
        if (result != ESP_OK)
        {
            Logger::warnf("ESPNOW", "Adding peer failed: %d", static_cast<int>(result));
            return false;
        }
        return true;
    }

    void sendReply(const uint8_t *mac, uint8_t type, uint32_t sequence)
    {
        CGProtocol::Packet reply{};
        CGProtocol::initializePacket(reply, type, CGProtocol::kMasterDeviceId,
                                     sequence, millis());
        const esp_err_t result = esp_now_send(mac,
                                              reinterpret_cast<const uint8_t *>(&reply), sizeof(reply));
        if (result != ESP_OK)
        {
            Logger::warnf("ESPNOW", "Reply send returned %d", static_cast<int>(result));
        }
    }

    void onDataSent(const uint8_t *macAddr, esp_now_send_status_t status)
    {
        if (status != ESP_NOW_SEND_SUCCESS && macAddr != nullptr)
        {
            Logger::warnf("ESPNOW", "Send failed to %02X:%02X:%02X:%02X:%02X:%02X",
                          macAddr[0], macAddr[1], macAddr[2], macAddr[3], macAddr[4], macAddr[5]);
        }
    }

    void onDataReceived(const uint8_t *macAddr, const uint8_t *data, int len)
    {
        if (macAddr == nullptr || !CGProtocol::validatePacket(data, len))
        {
            Logger::warn("ESPNOW", "Dropped malformed or unsupported packet");
            return;
        }
        const auto *packet = reinterpret_cast<const CGProtocol::Packet *>(data);

        if (packet->packetType == CGProtocol::kPacketHello)
        {
            if (!addPeer(macAddr))
                return;
            Logger::infof("ESPNOW", "HELLO device=%s MAC=%02X:%02X:%02X:%02X:%02X:%02X",
                          packet->deviceId, macAddr[0], macAddr[1], macAddr[2],
                          macAddr[3], macAddr[4], macAddr[5]);
            sendReply(macAddr, CGProtocol::kPacketHelloAck, packet->sequence);
            return;
        }

        // Only reply to a node that completed the HELLO exchange.
        if (!esp_now_is_peer_exist(macAddr))
        {
            Logger::warnf("ESPNOW", "Ignoring packet from unpaired device=%s", packet->deviceId);
            return;
        }

        if (packet->packetType == CGProtocol::kPacketHeartbeat)
        {
            Logger::infof("ESPNOW", "Heartbeat device=%s seq=%lu",
                          packet->deviceId, static_cast<unsigned long>(packet->sequence));
            sendReply(macAddr, CGProtocol::kPacketAck, packet->sequence);
            return;
        }

        if (packet->packetType == CGProtocol::kPacketTelemetry)
        {
            Logger::infof("ESPNOW", "Telemetry device=%s seq=%lu values=[%.2f,%.2f,%.2f]",
                          packet->deviceId, static_cast<unsigned long>(packet->sequence),
                          packet->value1, packet->value2, packet->value3);
            sendReply(macAddr, CGProtocol::kPacketAck, packet->sequence);
            // MQTT forwarding is intentionally not added here: this firmware package's
            // MQTT gateway is still a credential/configuration placeholder.
            return;
        }

        if (packet->packetType == CGProtocol::kPacketAck ||
            packet->packetType == CGProtocol::kPacketHelloAck)
        {
            Logger::warn("ESPNOW", "Unexpected reply packet received by Master");
        }
    }
} // namespace

void masterEspNowBegin()
{
    if (WiFi.status() != WL_CONNECTED)
    {
        Logger::warn("ESPNOW", "Wi-Fi not connected; ESP-NOW init deferred");
        return;
    }
    if (esp_now_init() != ESP_OK)
    {
        Logger::error("ESPNOW", "ESP-NOW initialization failed");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    const esp_err_t result = esp_now_register_recv_cb(onDataReceived);
    if (result != ESP_OK)
    {
        Logger::error("ESPNOW", "ESP-NOW receive callback registration failed");
        return;
    }
    Logger::infof("ESPNOW", "Dynamic discovery ready on Wi-Fi channel %u", WiFi.channel());
}
