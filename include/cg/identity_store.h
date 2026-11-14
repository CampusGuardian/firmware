#pragma once
#include <Arduino.h>
#include <EEPROM.h>
#include <cstring>
#include "cg/identity_record.h"

#if defined(ESP8266)
extern "C"
{
#include <user_interface.h>
}
#else
#include <esp_system.h>
#endif

namespace CGIdentityStore
{
    constexpr size_t kEepromSize = 128;
    enum class Result
    {
        Loaded,
        CreatedPending,
        Unprovisioned,
        Corrupt,
        StorageFailure
    };

    inline void fillRandom(uint8_t *out, size_t length)
    {
        for (size_t i = 0; i < length; ++i)
        {
#if defined(ESP8266)
            out[i] = static_cast<uint8_t>(os_random());
#else
            out[i] = static_cast<uint8_t>(esp_random());
#endif
        }
    }
    inline bool beginEeprom()
    {
#if defined(ESP8266)
        EEPROM.begin(kEepromSize);
        return true;
#else
        return EEPROM.begin(kEepromSize);
#endif
    }
    inline bool readBytes(uint8_t *out, size_t length)
    {
        for (size_t i = 0; i < length; ++i)
            out[i] = EEPROM.read(i);
        return true;
    }
    inline bool writeBytes(const uint8_t *data, size_t length)
    {
        for (size_t i = 0; i < length; ++i)
            EEPROM.write(i, data[i]);
        if (!EEPROM.commit())
            return false;
        uint8_t check[CGIdentityRecord::kRecordSize];
        if (length > sizeof(check))
            return false;
        readBytes(check, length);
        return memcmp(check, data, length) == 0;
    }

    // Existing v0.3 firmware stored a 24-byte ID-only record (33 bytes).
    inline bool decodeLegacyV1(const uint8_t *raw, char outId[CGIdentityRecord::kIdLength])
    {
        if (memcmp(raw, "CGID", 4) != 0 || raw[4] != 1)
            return false;
        const uint32_t stored = CGIdentityRecord::readU32LE(raw + 29);
        if (stored != CGIdentityRecord::checksum(raw, 29))
            return false;
        char oldId[24];
        memcpy(oldId, raw + 5, 24);
        if (memchr(oldId, '\0', 24) == nullptr || oldId[0] == '\0')
            return false;
        for (size_t i = 0; oldId[i]; ++i)
        {
            const char c = oldId[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
                return false;
        }
        memset(outId, 0, CGIdentityRecord::kIdLength);
        strncpy(outId, oldId, CGIdentityRecord::kIdLength - 1);
        return true;
    }

    inline Result begin(char *outId, size_t outCapacity, uint8_t outKey[32], uint32_t &keyVersion)
    {
        if (!outId || outCapacity < CGIdentityRecord::kIdLength || !outKey)
            return Result::StorageFailure;
        memset(outKey, 0, 32);
        keyVersion = 0;
        if (!beginEeprom())
            return Result::StorageFailure;
        uint8_t raw[CGIdentityRecord::kRecordSize];
        readBytes(raw, sizeof(raw));
        if (CGIdentityRecord::decodeProvisioned(raw, sizeof(raw), outId, outKey, keyVersion))
            return Result::Loaded;
        if (CGIdentityRecord::decodePending(raw, sizeof(raw), outId))
            return Result::Unprovisioned;
        char legacyId[CGIdentityRecord::kIdLength] = {0};
        if (decodeLegacyV1(raw, legacyId))
        {
            uint8_t pending[CGIdentityRecord::kV1RecordSize];
            CGIdentityRecord::encodePending(legacyId, pending);
            if (!writeBytes(pending, sizeof(pending)))
                return Result::StorageFailure;
            strncpy(outId, legacyId, outCapacity - 1);
            outId[outCapacity - 1] = '\0';
            return Result::Unprovisioned;
        }
        if (!CGIdentityRecord::isErased(raw, sizeof(raw)))
            return Result::Corrupt;

        uint8_t randomBytes[8];
        fillRandom(randomBytes, sizeof(randomBytes));
        static const char hex[] = "0123456789ABCDEF";
        char id[CGIdentityRecord::kIdLength] = "CG-PEND-";
        size_t pos = 8;
        for (size_t i = 0; i < sizeof(randomBytes); ++i)
        {
            id[pos++] = hex[randomBytes[i] >> 4];
            id[pos++] = hex[randomBytes[i] & 0x0F];
        }
        id[pos] = '\0';
        uint8_t pending[CGIdentityRecord::kV1RecordSize];
        CGIdentityRecord::encodePending(id, pending);
        if (!writeBytes(pending, sizeof(pending)))
            return Result::StorageFailure;
        strncpy(outId, id, outCapacity - 1);
        outId[outCapacity - 1] = '\0';
        return Result::CreatedPending;
    }

    inline bool provision(const char *deviceId, const uint8_t key[32], uint32_t version)
    {
        if (!deviceId || !key || version == 0 || !CGIdentityRecord::validId(deviceId))
            return false;
        if (!beginEeprom())
            return false;
        uint8_t raw[CGIdentityRecord::kRecordSize];
        readBytes(raw, sizeof(raw));
        char existingId[CGIdentityRecord::kIdLength] = {0};
        uint8_t existingKey[32] = {0};
        uint32_t existingVersion = 0;
        if (CGIdentityRecord::decodeProvisioned(raw, sizeof(raw), existingId, existingKey, existingVersion))
        {
            // No overwrite/rotation from the serial console. Existing identity is immutable here.
            return strcmp(existingId, deviceId) == 0 && existingVersion == version &&
                   memcmp(existingKey, key, 32) == 0;
        }
        char pendingId[CGIdentityRecord::kIdLength] = {0};
        const bool pending = CGIdentityRecord::decodePending(raw, sizeof(raw), pendingId);
        const bool legacy = decodeLegacyV1(raw, pendingId);
        if (!pending && !legacy && !CGIdentityRecord::isErased(raw, sizeof(raw)))
            return false;
        uint8_t encoded[CGIdentityRecord::kRecordSize];
        CGIdentityRecord::encodeProvisioned(deviceId, key, version, encoded);
        return writeBytes(encoded, sizeof(encoded));
    }
} // namespace CGIdentityStore
