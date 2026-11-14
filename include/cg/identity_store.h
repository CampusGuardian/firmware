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
    inline void fillRandom(uint8_t *out, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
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
    inline void readBytes(uint8_t *out, size_t n)
    {
        for (size_t i = 0; i < n; ++i)
            out[i] = EEPROM.read(i);
    }
    inline bool writeBytes(const uint8_t *data, size_t n)
    {
        if (n > CGIdentityRecord::kRecordSize)
            return false;
        for (size_t i = 0; i < n; ++i)
            EEPROM.write(i, data[i]);
        if (!EEPROM.commit())
            return false;
        uint8_t check[CGIdentityRecord::kRecordSize];
        readBytes(check, n);
        return memcmp(check, data, n) == 0;
    }
    inline bool decodeLegacyV1(const uint8_t *raw, char outId[CGIdentityRecord::kIdLength])
    {
        if (memcmp(raw, "CGID", 4) != 0 || raw[4] != 1 || CGIdentityRecord::readU32LE(raw + 29) != CGIdentityRecord::checksum(raw, 29))
            return false;
        char oldId[24];
        memcpy(oldId, raw + 5, 24);
        if (!memchr(oldId, 0, 24) || oldId[0] == 0)
            return false;
        for (size_t i = 0; oldId[i]; ++i)
        {
            char c = oldId[i];
            if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
                return false;
        }
        memset(outId, 0, CGIdentityRecord::kIdLength);
        strncpy(outId, oldId, CGIdentityRecord::kIdLength - 1);
        return true;
    }
    inline Result begin(char *outId, size_t outCapacity, uint8_t outKey[32], uint32_t &keyVersion, uint32_t &bootCounter)
    {
        if (!outId || outCapacity < CGIdentityRecord::kIdLength || !outKey)
            return Result::StorageFailure;
        memset(outKey, 0, 32);
        keyVersion = 0;
        bootCounter = 0;
        if (!beginEeprom())
            return Result::StorageFailure;
        uint8_t raw[CGIdentityRecord::kRecordSize];
        readBytes(raw, sizeof(raw));
        if (CGIdentityRecord::decodeProvisionedV3(raw, sizeof(raw), outId, outKey, keyVersion, bootCounter))
        {
            if (bootCounter == UINT32_MAX)
                return Result::StorageFailure;
            ++bootCounter;
            uint8_t encoded[CGIdentityRecord::kRecordSize];
            CGIdentityRecord::encodeProvisioned(outId, outKey, keyVersion, bootCounter, encoded);
            if (!writeBytes(encoded, sizeof(encoded)))
                return Result::StorageFailure;
            return Result::Loaded;
        }
        if (CGIdentityRecord::decodeProvisionedV2(raw, sizeof(raw), outId, outKey, keyVersion))
        {
            bootCounter = 1;
            uint8_t encoded[CGIdentityRecord::kRecordSize];
            CGIdentityRecord::encodeProvisioned(outId, outKey, keyVersion, bootCounter, encoded);
            if (!writeBytes(encoded, sizeof(encoded)))
                return Result::StorageFailure;
            return Result::Loaded;
        }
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
            outId[outCapacity - 1] = 0;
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
            id[pos++] = hex[randomBytes[i] & 15];
        }
        id[pos] = 0;
        uint8_t pending[CGIdentityRecord::kV1RecordSize];
        CGIdentityRecord::encodePending(id, pending);
        if (!writeBytes(pending, sizeof(pending)))
            return Result::StorageFailure;
        strncpy(outId, id, outCapacity - 1);
        outId[outCapacity - 1] = 0;
        return Result::CreatedPending;
    }
    inline bool incrementBootCounter(uint32_t &counter)
    {
        if (!beginEeprom())
            return false;
        uint8_t raw[CGIdentityRecord::kRecordSize];
        readBytes(raw, sizeof(raw));
        char id[CGIdentityRecord::kIdLength] = {0};
        uint8_t key[32] = {0};
        uint32_t version = 0, stored = 0;
        if (!CGIdentityRecord::decodeProvisionedV3(raw, sizeof(raw), id, key, version, stored) || stored == UINT32_MAX)
            return false;
        ++stored;
        uint8_t encoded[CGIdentityRecord::kRecordSize];
        CGIdentityRecord::encodeProvisioned(id, key, version, stored, encoded);
        if (!writeBytes(encoded, sizeof(encoded)))
            return false;
        counter = stored;
        memset(key, 0, sizeof(key));
        return true;
    }
    inline bool provision(const char *deviceId, const uint8_t key[32], uint32_t version)
    {
        if (!deviceId || !key || version == 0 || !CGIdentityRecord::validId(deviceId) || !beginEeprom())
            return false;
        uint8_t raw[CGIdentityRecord::kRecordSize];
        readBytes(raw, sizeof(raw));
        char existing[CGIdentityRecord::kIdLength] = {0};
        uint8_t oldKey[32] = {0};
        uint32_t oldVersion = 0, oldBoot = 0;
        if (CGIdentityRecord::decodeProvisionedV3(raw, sizeof(raw), existing, oldKey, oldVersion, oldBoot))
            return strcmp(existing, deviceId) == 0 && oldVersion == version && memcmp(oldKey, key, 32) == 0;
        if (CGIdentityRecord::decodeProvisionedV2(raw, sizeof(raw), existing, oldKey, oldVersion))
        {
            if (strcmp(existing, deviceId) != 0 || oldVersion != version || memcmp(oldKey, key, 32) != 0)
                return false;
            uint8_t migrated[CGIdentityRecord::kRecordSize];
            CGIdentityRecord::encodeProvisioned(existing, oldKey, oldVersion, 0, migrated);
            return writeBytes(migrated, sizeof(migrated));
        }
        char pendingId[CGIdentityRecord::kIdLength] = {0};
        bool pending = CGIdentityRecord::decodePending(raw, sizeof(raw), pendingId);
        bool legacy = decodeLegacyV1(raw, pendingId);
        if ((pending || legacy) && strcmp(pendingId, deviceId) != 0)
            return false;
        if (!pending && !legacy && !CGIdentityRecord::isErased(raw, sizeof(raw)))
            return false;
        uint8_t encoded[CGIdentityRecord::kRecordSize];
        CGIdentityRecord::encodeProvisioned(deviceId, key, version, 0, encoded);
        return writeBytes(encoded, sizeof(encoded));
    }
} // namespace CGIdentityStore
