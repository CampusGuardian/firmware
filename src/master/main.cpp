#include <WiFi.h>
#include <Arduino.h>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"

void masterEspNowBegin();
void masterEspNowLoop();
bool masterEspNowPeekPacket(CGProtocol::Packet &packet);
void masterEspNowConsumePacket();

void masterMqttBegin();
void masterMqttLoop();
bool masterMqttIsConnected();
bool masterMqttPublishTelemetry(const CGProtocol::Packet &packet);

void setup()
{
    Serial.begin(Config::SERIAL_BAUD_RATE);

    const uint32_t waitStarted = millis();
    while (!Serial &&
           millis() - waitStarted < Config::SERIAL_STARTUP_WAIT_MS)
    {
        delay(10);
    }

    Logger::begin();
    Logger::info("BOOT", "Campus Guardian Master starting");
    Logger::infof(
        "CONFIG",
        "firmwareVersion=%s schemaVersion=%u",
        Config::FIRMWARE_VERSION,
        static_cast<unsigned>(Config::SCHEMA_VERSION));

    // Connect Wi-Fi first, then initialize ESP-NOW.
    masterMqttBegin();
    masterEspNowBegin();
}

void loop()
{

    static uint32_t lastChannelCheck = 0;

    if (millis() - lastChannelCheck >= 5000)
    {
        lastChannelCheck = millis();

        Logger::infof(
            "DIAG",
            "WiFi status=%d channel=%d",
            static_cast<int>(WiFi.status()),
            WiFi.channel());
    }

    masterEspNowLoop();
    masterMqttLoop();

    // Publish queued packets only while MQTT is connected.
    if (masterMqttIsConnected())
    {
        CGProtocol::Packet packet;

        if (masterEspNowPeekPacket(packet))
        {
            Logger::infof(
                "DIAG",
                "Queue packet available: node=%s seq=%lu",
                packet.deviceId,
                static_cast<unsigned long>(packet.sequence));

            if (masterMqttPublishTelemetry(packet))
            {
                Logger::info("DIAG", "Publish succeeded; consuming packet");
                masterEspNowConsumePacket();
            }
            else
            {
                Logger::warn("DIAG", "Publish failed; retaining packet");
            }
        }
    }

    delay(10);
}
