#include <Arduino.h>
#include "cg/config.h"
#include "cg/water_sensors.h"

namespace
{
    CGWaterSensors::Readings readings{};
}

void setup()
{
    Serial.begin(Config::SERIAL_BAUD_RATE);
    delay(250);
    Serial.println();
    Serial.println("[INFO] Campus Guardian Water Sensor Bench Test");
    CGWaterSensors::begin();
}

void loop()
{
    if (CGWaterSensors::readIfDue(readings))
    {
        Serial.printf(
            "[WATER_SAMPLE] flowLpm=%.3f totalLitres=%.3f windowPulses=%lu totalPulses=%lu "
            "floatRaw=%s floatActive=%u lm393Raw=%s lm393Active=%u\\n",
            readings.flowLitresPerMinute,
            readings.totalLitres,
            static_cast<unsigned long>(readings.pulsesInWindow),
            static_cast<unsigned long>(readings.totalPulses),
            readings.floatRawHigh ? "HIGH" : "LOW",
            readings.floatActive ? 1u : 0u,
            readings.lm393RawHigh ? "HIGH" : "LOW",
            readings.lm393Active ? 1u : 0u);
    }
    delay(10);
}
