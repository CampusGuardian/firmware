#pragma once
#include <stdint.h>

namespace CGPairingGesture
{
    constexpr uint32_t kMagic = 0x43475047UL; // "CGPG"
    constexpr uint32_t kVersion = 1;
    constexpr uint8_t kRequiredBoots = 3;
    // ESP8266 RTC counter ticks are approximately 31.25 us each.
    constexpr uint32_t kResetWindowTicks = 320000UL; // approximately 10 seconds
    constexpr uint32_t kPairingWindowMs = 60000UL;

    struct RtcState
    {
        uint32_t magic;
        uint32_t version;
        uint32_t bootCount;
        uint32_t lastRtcTicks;
        uint32_t checksum;
    };

    inline uint32_t checksum(const RtcState &s)
    {
        // Simple corruption detector, not a security primitive.
        return s.magic ^ s.version ^ s.bootCount ^ s.lastRtcTicks ^ 0x9E3779B9UL;
    }

    inline bool valid(const RtcState &s)
    {
        return s.magic == kMagic && s.version == kVersion &&
               s.bootCount > 0 && s.bootCount < 100 && s.checksum == checksum(s);
    }

    inline bool recordBoot(RtcState &state, uint32_t nowTicks)
    {
        uint32_t count = 1;
        if (valid(state))
        {
            // Unsigned subtraction deliberately handles the 32-bit RTC counter wrap.
            const uint32_t elapsed = nowTicks - state.lastRtcTicks;
            if (elapsed <= kResetWindowTicks)
                count = state.bootCount + 1;
        }
        state.magic = kMagic;
        state.version = kVersion;
        state.bootCount = count;
        state.lastRtcTicks = nowTicks;
        state.checksum = checksum(state);
        return count >= kRequiredBoots;
    }
}
