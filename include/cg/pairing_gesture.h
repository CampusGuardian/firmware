#pragma once

#include <Arduino.h>
#if defined(ESP8266)
extern "C"
{
#include <user_interface.h>
}
#include "cg/pairing_gesture_logic.h"

namespace CGPairingGesture
{
    // ESP8266 SDK reserves RTC user-memory words 0..63. Use a small region after it.
    constexpr uint32_t kRtcUserAddress = 64;

    inline bool readRtcState(RtcState &state)
    {
        memset(&state, 0, sizeof(state));
        return system_rtc_mem_read(kRtcUserAddress, &state, sizeof(state)) != 0;
    }

    inline bool writeRtcState(const RtcState &state)
    {
        return system_rtc_mem_write(kRtcUserAddress, const_cast<RtcState *>(&state), sizeof(state)) != 0;
    }

    inline bool begin(bool isUnprovisioned)
    {
        if (!isUnprovisioned)
        {
            // A provisioned node must never enter initial provisioning mode via reset gesture.
            RtcState cleared{};
            writeRtcState(cleared);
            return false;
        }

        RtcState state{};
        readRtcState(state);
        const bool triggered = recordBoot(state, system_get_rtc_time());
        if (triggered)
        {
            // Consume the gesture so later ordinary resets do not retrigger it.
            RtcState cleared{};
            writeRtcState(cleared);
            return true;
        }
        writeRtcState(state);
        return false;
    }
}
#else
namespace CGPairingGesture
{
    // Keep the same initial pairing-intent window on ESP32 and ESP32-C3.
    // The reset-gesture detector itself is ESP8266-specific; these boards
    // currently do not implement RTC-backed triple-reset detection.
    constexpr uint32_t kPairingWindowMs = 60000UL;
    inline bool begin(bool) { return false; }
}
#endif
