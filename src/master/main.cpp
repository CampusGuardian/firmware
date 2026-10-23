
#include <Arduino.h>
#include <WiFi.h>

#include "cg/config.h"
#include "cg/logger.h"

// Master ESP-NOW interface
void masterEspNowBegin();

// Master Wi-Fi / MQTT / OTA interface
void masterMqttBegin();
void masterMqttLoop();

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
        static_cast<unsigned>(Config::SCHEMA_VERSION)
    );

    // 1. Initialize Wi-Fi first.
    //    This also configures OTA and MQTT in the current firmware.
    masterMqttBegin();

    // 2. Initialize ESP-NOW after Wi-Fi connects.
    //    Discovery will use the Wi-Fi AP's current channel.
    masterEspNowBegin();

    Logger::info("BOOT", "Master initialization sequence completed");
}

void loop()
{
    static uint32_t lastChannelCheck = 0;

    // Report Wi-Fi status and channel every five seconds.
    if (millis() - lastChannelCheck >= 5000)
    {
        lastChannelCheck = millis();

        Logger::infof(
            "DIAG",
            "WiFi status=%d channel=%d",
            static_cast<int>(WiFi.status()),
            WiFi.channel()
        );
    }

    // Process OTA and MQTT service tasks.
    masterMqttLoop();

    // Keep the main loop responsive.
    delay(5);
}
