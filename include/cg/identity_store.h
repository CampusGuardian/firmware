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
    constexpr size_t kEepromSize = 64;

    enum class Result
    {
        Loaded,
        CreatedPending,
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

    inline Result begin(char *outId, size_t outCapacity)
    {
        if (outId == nullptr || outCapacity < CGIdentityRecord::kIdLength)
            return Result::StorageFailure;
#if defined(ESP8266)
        EEPROM.begin(kEepromSize);
#else
        if (!EEPROM.begin(kEepromSize))
        {
            return Result::StorageFailure;
        }
#endif
        uint8_t record[CGIdentityRecord::kRecordSize];
        for (size_t i = 0; i < sizeof(record); ++i)
            record[i] = EEPROM.read(i);

        if (CGIdentityRecord::decode(record, outId))
            return Result::Loaded;
        if (!CGIdentityRecord::isErased(record))
            return Result::Corrupt; // fail closed; never silently replace a damaged ID

        // This is a stable, locally generated PENDING identity, not an enrolled/trusted identity.
        uint8_t randomBytes[6];
        fillRandom(randomBytes, sizeof(randomBytes));
        static const char hex[] = "0123456789ABCDEF";
        char id[CGIdentityRecord::kIdLength] = "CG-PEND-";
        size_t pos = 8;
        for (size_t i = 0; i < sizeof(randomBytes); ++i)
        {
            id[pos++] = hex[(randomBytes[i] >> 4) & 0x0F];
            id[pos++] = hex[randomBytes[i] & 0x0F];
        }
        id[pos] = '\0';

        CGIdentityRecord::encode(id, record);
        for (size_t i = 0; i < sizeof(record); ++i)
            EEPROM.write(i, record[i]);
        if (!EEPROM.commit())
            return Result::StorageFailure;

        // Read-after-write verification detects failed or partial persistence.
        for (size_t i = 0; i < sizeof(record); ++i)
            record[i] = EEPROM.read(i);
        if (!CGIdentityRecord::decode(record, outId))
            return Result::StorageFailure;
        return Result::CreatedPending;
    }
} // namespace CGIdentityStore
