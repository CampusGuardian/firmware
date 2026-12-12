#include <Arduino.h>
#include <WiFi.h>
#include "cg/config.h"
#include "cg/logger.h"
#include "cg/espnow_protocol.h"
#include "cg/runtime_frame.h"
#include "cg/enrollment_frame.h"
#include "cg/master_discovery.h"

void masterBleBegin();
void masterBleLoop();
void masterEspNowBegin();
void masterEspNowLoop();
bool masterEspNowPeekFrame(uint8_t *out, size_t capacity, size_t &length);
void masterEspNowConsumeFrame();
bool masterEspNowPeekDiscovery(CGMasterDiscovery::Event &out);
void masterEspNowConsumeDiscovery();
bool masterEspNowPeekEnrollmentProof(CGEnrollmentFrame::Message &out);
void masterEspNowConsumeEnrollmentProof();
void masterMqttBegin();
void masterMqttLoop();
bool masterMqttIsConnected();
bool masterMqttPublishRuntimeFrame(const uint8_t *frame, size_t frameLength);
bool masterMqttPublishEnrollmentProof(const CGEnrollmentFrame::Message &proof);
bool masterMqttPublishDiscovery(const CGMasterDiscovery::Event &event);
bool masterMqttPublishStatus();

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
    masterBleBegin();
    masterMqttBegin();
    masterEspNowBegin();
}

void loop()
{
    masterBleLoop();
    masterEspNowLoop();
    masterMqttLoop();

    if (masterMqttIsConnected())
    {
        CGMasterDiscovery::Event discovery{};
        if (masterEspNowPeekDiscovery(discovery))
        {
            if (masterMqttPublishDiscovery(discovery))
                masterEspNowConsumeDiscovery();
        }
        CGEnrollmentFrame::Message enrollmentProof{};
        if (masterEspNowPeekEnrollmentProof(enrollmentProof))
        {
            if (masterMqttPublishEnrollmentProof(enrollmentProof))
                masterEspNowConsumeEnrollmentProof();
        }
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
