#include <Arduino.h>
#include "cg/water_sensor_math.h"
#include "cg/water_sensors.h"

namespace
{
    // Project water-node wiring:
    // YF-S201 signal -> D5/GPIO14
    // Float switch -> D6/GPIO12
    // LM393 digital output -> D7/GPIO13
    constexpr uint8_t kFlowPulsePin = D5;
    constexpr uint8_t kFloatSwitchPin = D6;
    constexpr uint8_t kLm393DigitalPin = D7;

    // Common wiring uses normally-open float contacts to GND and active-low DO.
    // Confirm actual module/switch polarity during bench validation.
    constexpr bool kFloatActiveLow = true;
    constexpr bool kLm393ActiveLow = true;

    volatile uint32_t flowPulseCount = 0;
    volatile uint32_t totalFlowPulseCount = 0;
    uint32_t lastSampleMs = 0;
    bool hasSampled = false;

    void IRAM_ATTR onFlowPulse()
    {
        ++flowPulseCount;
        ++totalFlowPulseCount;
    }
}

namespace CGWaterSensors
{
    void end()
    {
        detachInterrupt(digitalPinToInterrupt(kFlowPulsePin));
        noInterrupts();
        flowPulseCount = 0;
        totalFlowPulseCount = 0;
        interrupts();
        hasSampled = false;
    }

    void begin()
    {
        pinMode(kFlowPulsePin, INPUT_PULLUP);
        pinMode(kFloatSwitchPin, INPUT_PULLUP);
        pinMode(kLm393DigitalPin, INPUT_PULLUP);
        attachInterrupt(digitalPinToInterrupt(kFlowPulsePin), onFlowPulse, FALLING);

        noInterrupts();
        flowPulseCount = 0;
        totalFlowPulseCount = 0;
        interrupts();

        lastSampleMs = millis();
        hasSampled = true;

        Serial.println("[WATER] Water sensor bench driver initialized");
        Serial.println("[WATER] YF-S201=D5/GPIO14, float=D6/GPIO12, LM393_DO=D7/GPIO13");
        Serial.println("[WATER] Flow factor is nominal 450 pulses/litre; calibrate with measured volume");
        Serial.println("[WATER] Float and LM393 polarity defaults active-low; verify on actual modules");
    }

    bool readIfDue(Readings &out)
    {
        const uint32_t now = millis();
        if (!hasSampled)
        {
            lastSampleMs = now;
            hasSampled = true;
            return false;
        }

        const uint32_t elapsed = now - lastSampleMs;
        if (elapsed < kSampleIntervalMs)
            return false;

        uint32_t windowPulses = 0;
        uint32_t totalPulses = 0;
        noInterrupts();
        windowPulses = flowPulseCount;
        flowPulseCount = 0;
        totalPulses = totalFlowPulseCount;
        interrupts();

        const bool floatRawHigh = digitalRead(kFloatSwitchPin) == HIGH;
        const bool lm393RawHigh = digitalRead(kLm393DigitalPin) == HIGH;

        out.pulsesInWindow = windowPulses;
        out.totalPulses = totalPulses;
        out.flowLitresPerMinute =
            CGWaterMath::flowLitresPerMinute(windowPulses, elapsed);
        out.totalLitres = CGWaterMath::totalLitres(totalPulses);
        out.floatRawHigh = floatRawHigh;
        out.floatActive = kFloatActiveLow ? !floatRawHigh : floatRawHigh;
        out.lm393RawHigh = lm393RawHigh;
        out.lm393Active = kLm393ActiveLow ? !lm393RawHigh : lm393RawHigh;
        out.sampledAtMs = now;

        lastSampleMs = now;
        return true;
    }
}
