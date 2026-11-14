#include <Arduino.h>
#include <WiFi.h>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"

void masterEspNowBegin();
void masterEspNowLoop();
bool masterEspNowPeekFrame(uint8_t *out, size_t capacity, size_t &length);
void masterEspNowConsumeFrame();
void masterMqttBegin();
void masterMqttLoop();
bool masterMqttIsConnected();
bool masterMqttPublishRuntimeFrame(const uint8_t *frame, size_t frameLength);

void setup()
{
    Serial.begin(Config::SERIAL_BAUD_RATE);
    const uint32_t waitStarted = millis();
    while (!Serial && millis() - waitStarted < Config::SERIAL_STARTUP_WAIT_MS)
        delay(10);
    Logger::begin();
    Logger::info("BOOT", "Campus Guardian Master starting (Windows hotspot mode)");
    Logger::infof("CONFIG", "firmwareVersion=%s schemaVersion=%u",
                  Config::FIRMWARE_VERSION, static_cast<unsigned>(Config::SCHEMA_VERSION));
    masterMqttBegin();
    masterEspNowBegin();
}

void loop()
{
    masterEspNowLoop();
    masterMqttLoop();

    if (masterMqttIsConnected())
    {
        uint8_t frame[CGRuntimeFrame::kMaxFrameSize];
        size_t frameLength = 0;
        if (masterEspNowPeekFrame(frame, sizeof(frame), frameLength))
        {
            if (masterMqttPublishRuntimeFrame(frame, frameLength))
                masterEspNowConsumeFrame();
        }
    }
    delay(5);
}
