#pragma once

#include <stdint.h>

namespace CGWaterMath
{
    // Nominal YF-S201 calibration. Verify with a measured-volume calibration.
    constexpr float kNominalPulsesPerLiter = 450.0f;

    inline float flowLitresPerMinute(uint32_t pulseCount, uint32_t elapsedMs,
                                     float pulsesPerLiter = kNominalPulsesPerLiter)
    {
        if (elapsedMs == 0 || pulsesPerLiter <= 0.0f)
            return 0.0f;
        return (static_cast<float>(pulseCount) * 60000.0f) /
               (static_cast<float>(elapsedMs) * pulsesPerLiter);
    }

    inline float totalLitres(uint32_t totalPulseCount,
                             float pulsesPerLiter = kNominalPulsesPerLiter)
    {
        if (pulsesPerLiter <= 0.0f)
            return 0.0f;
        return static_cast<float>(totalPulseCount) / pulsesPerLiter;
    }
}
