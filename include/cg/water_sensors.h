#pragma once

#include <Arduino.h>

namespace CGWaterSensors
{
    constexpr uint32_t kSampleIntervalMs = 1000;

    struct Readings
    {
        uint32_t pulsesInWindow;
        uint32_t totalPulses;
        float flowLitresPerMinute;
        float totalLitres;
        bool floatRawHigh;
        bool floatActive;
        bool lm393RawHigh;
        bool lm393Active;
        uint32_t sampledAtMs;
    };

    void begin();
    void end();
    bool readIfDue(Readings &out);
}
