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

    const char* kDeviceId = "CG-NODE-ESP32-TEST";

    uint32_t g_sequence = 0;
    uint32_t g_lastTelemetryMs = 0;
    bool g_transportReady = false;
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
            static_cast<int>(channelResult)
        );
        return;
    }

    Serial.printf(
        "[INFO] ESP-NOW channel: %u\n",
        static_cast<unsigned>(kWifiChannel)
    );

    if (esp_now_init() != ESP_OK)
    {
        Serial.println("[ERROR] ESP-NOW initialization failed");
        return;
    }

    // Broadcast peer: no hardcoded Master MAC required for this test.
    esp_now_peer_info_t peerInfo = {};

    memcpy(
        peerInfo.peer_addr,
        CGProtocol::kBroadcastMac,
        sizeof(peerInfo.peer_addr)
    );

    peerInfo.channel = kWifiChannel;
    peerInfo.encrypt = false;

    if (!esp_now_is_peer_exist(CGProtocol::kBroadcastMac))
    {
        esp_err_t peerResult = esp_now_add_peer(&peerInfo);

        if (peerResult != ESP_OK)
        {
            Serial.printf(
                "[ERROR] Failed to add broadcast peer: %d\n",
                static_cast<int>(peerResult)
            );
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
        now
    );

    // Synthetic readings for transport testing only.
    packet.value1 = 25.0f;
    packet.value2 = 60.0f;
    packet.value3 = 1.0f;

    esp_err_t result = esp_now_send(
        CGProtocol::kBroadcastMac,
        reinterpret_cast<const uint8_t*>(&packet),
        sizeof(packet)
    );

    if (result == ESP_OK)
    {
        Serial.printf(
            "[INFO] Telemetry queued | sequence=%lu | uptime=%lu ms\n",
            static_cast<unsigned long>(packet.sequence),
            static_cast<unsigned long>(packet.uptimeMs)
        );
    }
    else
    {
        Serial.printf(
            "[ERROR] ESP-NOW send failed: %d\n",
            static_cast<int>(result)
        );
    }
}
