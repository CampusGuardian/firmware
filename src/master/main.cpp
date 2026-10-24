#include <Arduino.h>
#include <WiFi.h>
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
bool masterMqttPublishPacket(const CGProtocol::Packet &packet);

void setup() {
    Serial.begin(Config::SERIAL_BAUD_RATE);
    const uint32_t waitStarted = millis();
    while (!Serial && millis() - waitStarted < Config::SERIAL_STARTUP_WAIT_MS) delay(10);
    Logger::begin();
    Logger::info("BOOT", "Campus Guardian Master starting (Windows hotspot mode)");
    Logger::infof("CONFIG", "firmwareVersion=%s schemaVersion=%u",
                  Config::FIRMWARE_VERSION, static_cast<unsigned>(Config::SCHEMA_VERSION));
    masterMqttBegin();
    masterEspNowBegin();
}

void loop() {
    masterEspNowLoop();
    masterMqttLoop();

    if (masterMqttIsConnected()) {
        CGProtocol::Packet packet{};
        if (masterEspNowPeekPacket(packet)) {
            if (masterMqttPublishPacket(packet)) masterEspNowConsumePacket();
        }
    }
    delay(5);
}
