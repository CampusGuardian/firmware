#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// v1: pending ID only; v2: ID/key/version; v3 adds persistent boot counter.
// v4 adds a generation counter and is stored in two EEPROM slots for recoverable rotation.
// The checksum detects accidental corruption only; it is NOT cryptographic protection.
namespace CGIdentityRecord
{
    constexpr size_t kIdLength = 40;
    constexpr size_t kKeyLength = 32;
    constexpr size_t kV1RecordSize = 49;
    constexpr size_t kV2RecordSize = 85;
    constexpr size_t kV3RecordSize = 89;
    constexpr size_t kV4RecordSize = 93;
    constexpr uint8_t kSchemaV1 = 1;
    constexpr uint8_t kSchemaV2 = 2;
    constexpr uint8_t kSchemaV3 = 3;
    constexpr uint8_t kSchemaV4 = 4;
    constexpr uint8_t kMagic[4] = {'C', 'G', 'I', 'D'};

    inline uint32_t checksum(const uint8_t *data, size_t length)
    {
        uint32_t hash = 2166136261u;
        for (size_t i = 0; i < length; ++i)
        {
            hash ^= data[i];
            hash *= 16777619u;
        }
        return hash;
    }
    inline void writeU32LE(uint8_t *p, uint32_t v)
    {
        p[0] = static_cast<uint8_t>(v);
        p[1] = static_cast<uint8_t>(v >> 8);
        p[2] = static_cast<uint8_t>(v >> 16);
        p[3] = static_cast<uint8_t>(v >> 24);
    }
    inline uint32_t readU32LE(const uint8_t *p)
    {
        return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
               (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
    }
    inline bool validId(const char *id)
    {
        if (!id || !id[0])
            return false;
        const char *end = static_cast<const char *>(memchr(id, '\0', kIdLength));
        if (!end)
            return false;
        for (const char *p = id; p < end; ++p)
        {
            const char c = *p;
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
                return false;
        }
        return true;
    }
    inline void encodePending(const char *id, uint8_t out[kV1RecordSize])
    {
        memset(out, 0, kV1RecordSize);
        memcpy(out, kMagic, 4);
        out[4] = kSchemaV1;
        strncpy(reinterpret_cast<char *>(out + 5), id, kIdLength - 1);
        writeU32LE(out + kV1RecordSize - 4, checksum(out, kV1RecordSize - 4));
    }
    inline bool decodePending(const uint8_t *in, size_t length, char outId[kIdLength])
    {
        if (!in || length < kV1RecordSize || memcmp(in, kMagic, 4) != 0 || in[4] != kSchemaV1)
            return false;
        if (readU32LE(in + kV1RecordSize - 4) != checksum(in, kV1RecordSize - 4))
            return false;
        char id[kIdLength];
        memcpy(id, in + 5, kIdLength);
        if (!validId(id))
            return false;
        memcpy(outId, id, kIdLength);
        return true;
    }
    inline void encodeProvisionedV4(const char *id, const uint8_t key[kKeyLength], uint32_t keyVersion,
                                    uint32_t bootCounter, uint32_t generation, uint8_t out[kV4RecordSize])
    {
        memset(out, 0, kV4RecordSize);
        memcpy(out, kMagic, 4);
        out[4] = kSchemaV4;
        strncpy(reinterpret_cast<char *>(out + 5), id, kIdLength - 1);
        const size_t keyOffset = 5 + kIdLength;
        memcpy(out + keyOffset, key, kKeyLength);
        writeU32LE(out + keyOffset + kKeyLength, keyVersion);
        writeU32LE(out + keyOffset + kKeyLength + 4, bootCounter);
        writeU32LE(out + keyOffset + kKeyLength + 8, generation);
        writeU32LE(out + kV4RecordSize - 4, checksum(out, kV4RecordSize - 4));
    }
    inline bool decodeProvisionedV4(const uint8_t *in, size_t length, char outId[kIdLength],
                                    uint8_t outKey[kKeyLength], uint32_t &keyVersion,
                                    uint32_t &bootCounter, uint32_t &generation)
    {
        if (!in || length < kV4RecordSize || memcmp(in, kMagic, 4) != 0 || in[4] != kSchemaV4)
            return false;
        if (readU32LE(in + kV4RecordSize - 4) != checksum(in, kV4RecordSize - 4))
            return false;
        char id[kIdLength];
        memcpy(id, in + 5, kIdLength);
        if (!validId(id))
            return false;
        const size_t keyOffset = 5 + kIdLength;
        uint8_t any = 0;
        for (size_t i = 0; i < kKeyLength; ++i)
            any |= in[keyOffset + i];
        const uint32_t version = readU32LE(in + keyOffset + kKeyLength);
        const uint32_t gen = readU32LE(in + keyOffset + kKeyLength + 8);
        if (any == 0 || version == 0 || gen == 0)
            return false;
        memcpy(outId, id, kIdLength);
        memcpy(outKey, in + keyOffset, kKeyLength);
        keyVersion = version;
        bootCounter = readU32LE(in + keyOffset + kKeyLength + 4);
        generation = gen;
        return true;
    }
    inline bool decodeProvisionedV3(const uint8_t *in, size_t length, char outId[kIdLength],
                                    uint8_t outKey[kKeyLength], uint32_t &keyVersion, uint32_t &bootCounter)
    {
        if (!in || length < kV3RecordSize || memcmp(in, kMagic, 4) != 0 || in[4] != kSchemaV3)
            return false;
        if (readU32LE(in + kV3RecordSize - 4) != checksum(in, kV3RecordSize - 4))
            return false;
        char id[kIdLength];
        memcpy(id, in + 5, kIdLength);
        if (!validId(id))
            return false;
        const size_t keyOffset = 5 + kIdLength;
        uint8_t any = 0;
        for (size_t i = 0; i < kKeyLength; ++i)
            any |= in[keyOffset + i];
        const uint32_t version = readU32LE(in + keyOffset + kKeyLength);
        if (any == 0 || version == 0)
            return false;
        memcpy(outId, id, kIdLength);
        memcpy(outKey, in + keyOffset, kKeyLength);
        keyVersion = version;
        bootCounter = readU32LE(in + keyOffset + kKeyLength + 4);
        return true;
    }
    inline bool decodeProvisionedV2(const uint8_t *in, size_t length, char outId[kIdLength],
                                    uint8_t outKey[kKeyLength], uint32_t &keyVersion)
    {
        if (!in || length < kV2RecordSize || memcmp(in, kMagic, 4) != 0 || in[4] != kSchemaV2)
            return false;
        if (readU32LE(in + kV2RecordSize - 4) != checksum(in, kV2RecordSize - 4))
            return false;
        char id[kIdLength];
        memcpy(id, in + 5, kIdLength);
        if (!validId(id))
            return false;
        const size_t keyOffset = 5 + kIdLength;
        uint8_t any = 0;
        for (size_t i = 0; i < kKeyLength; ++i)
            any |= in[keyOffset + i];
        const uint32_t version = readU32LE(in + keyOffset + kKeyLength);
        if (any == 0 || version == 0)
            return false;
        memcpy(outId, id, kIdLength);
        memcpy(outKey, in + keyOffset, kKeyLength);
        keyVersion = version;
        return true;
    }
    inline bool isErased(const uint8_t *in, size_t length)
    {
        bool ff = true, zero = true;
        for (size_t i = 0; i < length; ++i)
        {
            if (in[i] != 0xFF)
                ff = false;
            if (in[i] != 0)
                zero = false;
        }
        return ff || zero;
    }
} // namespace CGIdentityRecord
