#include <Arduino.h>
#include "cg/config.h"
#include "cg/logger.h"

void masterEspNowBegin();
void masterMqttBegin();
void masterMqttLoop();

void setup()
{
    Serial.begin(Config::SERIAL_BAUD_RATE);
    const uint32_t waitStarted = millis();
    while (!Serial && millis() - waitStarted < Config::SERIAL_STARTUP_WAIT_MS)
    {
        delay(10);
    }

    Logger::begin();
    Logger::info("BOOT", "Campus Guardian Master starting");
    Logger::infof("CONFIG", "firmwareVersion=%s schemaVersion=%u",
                  Config::FIRMWARE_VERSION,
                  static_cast<unsigned>(Config::SCHEMA_VERSION));

    masterEspNowBegin();
    masterMqttBegin();
}

void loop()
{
    masterMqttLoop();
    delay(10);
}
