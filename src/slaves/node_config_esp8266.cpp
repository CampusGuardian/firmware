#include <Arduino.h>
#include <EEPROM.h>
#include <string.h>
#include "cg/node_config.h"

namespace
{
    constexpr size_t kEepromBytes = 256;
    constexpr size_t kProfileOffset = 192; // after the two 96-byte identity slots
    constexpr size_t kProfileBytes = 64;
    constexpr size_t kSlotBytes = 24;
    constexpr size_t kSlot0 = kProfileOffset;
    constexpr size_t kSlot1 = kSlot0 + kSlotBytes;
    constexpr uint8_t kVersion = 1;
    constexpr char kMagic[4] = {'C','G','P','F'};

    struct Record
    {
        CGProfile::Type profile;
        uint32_t generation;
        int slot;
    };

    uint32_t crc32(const uint8_t *data, size_t length)
    {
        uint32_t crc = 0xFFFFFFFFu;
        for (size_t i = 0; i < length; ++i)
        {
            crc ^= data[i];
            for (uint8_t bit = 0; bit < 8; ++bit)
                crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
        }
        return ~crc;
    }

    void writeU32(uint8_t *p, uint32_t v)
    {
        p[0] = uint8_t(v); p[1] = uint8_t(v >> 8);
        p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
    }

    uint32_t readU32(const uint8_t *p)
    {
        return uint32_t(p[0]) | (uint32_t(p[1]) << 8) |
               (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }

    void encode(const Record &r, uint8_t raw[kSlotBytes])
    {
        memset(raw, 0xFF, kSlotBytes);
        memcpy(raw, kMagic, sizeof(kMagic));
        raw[4] = kVersion;
        raw[5] = static_cast<uint8_t>(r.profile);
        writeU32(raw + 8, r.generation);
        writeU32(raw + 12, crc32(raw, 12));
    }

    bool decode(int slot, Record &out)
    {
        uint8_t raw[kSlotBytes];
        const size_t offset = slot == 0 ? kSlot0 : kSlot1;
        for (size_t i = 0; i < sizeof(raw); ++i)
            raw[i] = EEPROM.read(offset + i);
        if (memcmp(raw, kMagic, 4) != 0 || raw[4] != kVersion)
            return false;
        const auto profile = static_cast<CGProfile::Type>(raw[5]);
        if (!CGProfile::isValid(profile) || readU32(raw + 12) != crc32(raw, 12))
            return false;
        out.profile = profile;
        out.generation = readU32(raw + 8);
        out.slot = slot;
        return out.generation != 0;
    }

    bool regionErased()
    {
        for (size_t i = 0; i < kProfileBytes; ++i)
            if (EEPROM.read(kSlot0 + i) != 0xFF)
                return false;
        return true;
    }

    bool load(Record &out)
    {
        Record a{}, b{};
        const bool va = decode(0, a);
        const bool vb = decode(1, b);
        if (!va && !vb)
            return false;
        if (va && vb && a.generation == b.generation &&
            (a.profile != b.profile))
            return false;
        out = (!vb || (va && a.generation > b.generation)) ? a : b;
        return true;
    }

    bool write(const Record &current, CGProfile::Type profile, Record &saved)
    {
        if (!CGProfile::isValid(profile) || current.generation == UINT32_MAX)
            return false;
        Record next{profile, current.generation + 1, 1 - current.slot};
        uint8_t raw[kSlotBytes];
        encode(next, raw);
        const size_t offset = next.slot == 0 ? kSlot0 : kSlot1;
        for (size_t i = 0; i < sizeof(raw); ++i)
            EEPROM.write(offset + i, raw[i]);
        if (!EEPROM.commit())
            return false;
        Record verify{};
        if (!decode(next.slot, verify) || verify.profile != profile ||
            verify.generation != next.generation)
            return false;
        saved = verify;
        return true;
    }

    Record active{CGProfile::Type::Room, 0, 0};
    bool initialized = false;
}

namespace CGNodeConfig
{
    Result begin(CGProfile::Type &profile)
    {
        // ESP8266 Arduino core exposes EEPROM.begin(size) as void.
        // Unlike some other Arduino EEPROM implementations, it has no
        // boolean result to test here.
        EEPROM.begin(kEepromBytes);
        Record loaded{};
        if (load(loaded))
        {
            active = loaded;
            initialized = true;
            profile = active.profile;
            return Result::Loaded;
        }
        if (!regionErased())
            return Result::Corrupt;

        // First boot defaults to Room. It is persisted immediately.
        Record empty{CGProfile::Type::Room, 0, 1};
        Record saved{};
        if (!write(empty, CGProfile::Type::Room, saved))
            return Result::StorageFailure;
        active = saved;
        initialized = true;
        profile = active.profile;
        return Result::CreatedDefault;
    }

    bool setProfile(CGProfile::Type profile)
    {
        if (!initialized || !CGProfile::isValid(profile))
            return false;
        if (profile == active.profile)
            return true;
        Record saved{};
        if (!write(active, profile, saved))
            return false;
        active = saved;
        return true;
    }

    CGProfile::Type currentProfile()
    {
        return active.profile;
    }
}
