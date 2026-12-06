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
  constexpr size_t kSlotSize = 96;
  constexpr size_t kIdentityStorageSize = kSlotSize * 2;
  // Reserve a separate 64-byte region for the persistent Room/Water profile.
  // Existing identity slots remain at offsets 0 and 96.
  constexpr size_t kProfileStorageOffset = kIdentityStorageSize;
  constexpr size_t kProfileStorageSize = 64;
  constexpr size_t kEepromSize = kIdentityStorageSize + kProfileStorageSize;
  enum class Result
  {
    Loaded,
    CreatedPending,
    Unprovisioned,
    Corrupt,
    StorageFailure
  };
  struct Record
  {
    char id[CGIdentityRecord::kIdLength];
    uint8_t key[32];
    uint32_t keyVersion;
    uint32_t bootCounter;
    uint32_t generation;
    int slot;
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
  inline void readAt(size_t offset, uint8_t *out, size_t n)
  {
    for (size_t i = 0; i < n; ++i)
      out[i] = EEPROM.read(offset + i);
  }
  inline bool writeAt(size_t offset, const uint8_t *data, size_t n)
  {
    if (offset + n > kEepromSize)
      return false;
    for (size_t i = 0; i < n; ++i)
      EEPROM.write(offset + i, data[i]);
    if (!EEPROM.commit())
      return false;
    uint8_t check[CGIdentityRecord::kV4RecordSize];
    if (n > sizeof(check))
      return false;
    readAt(offset, check, n);
    return memcmp(check, data, n) == 0;
  }
  inline bool readSlot(int slot, Record &r)
  {
    uint8_t raw[CGIdentityRecord::kV4RecordSize];
    readAt(size_t(slot) * kSlotSize, raw, sizeof(raw));
    r.slot = slot;
    return CGIdentityRecord::decodeProvisionedV4(raw, sizeof(raw), r.id, r.key, r.keyVersion, r.bootCounter, r.generation);
  }
  inline bool latestRecord(Record &out)
  {
    Record a{}, b{};
    const bool va = readSlot(0, a), vb = readSlot(1, b);
    if (!va && !vb)
      return false;
    if (va && vb && (strcmp(a.id, b.id) != 0 || (a.generation == b.generation && (a.keyVersion != b.keyVersion || a.bootCounter != b.bootCounter || memcmp(a.key, b.key, 32) != 0))))
      return false;
    out = (!vb || (va && a.generation > b.generation)) ? a : b;
    return true;
  }
  inline bool writeRecord(const Record &current, const uint8_t *newKey, uint32_t newVersion, uint32_t newBoot, Record *written = nullptr)
  {
    if (current.generation == UINT32_MAX)
      return false;
    Record next{};
    strncpy(next.id, current.id, sizeof(next.id) - 1);
    memcpy(next.key, newKey ? newKey : current.key, 32);
    next.keyVersion = newVersion;
    next.bootCounter = newBoot;
    next.generation = current.generation + 1;
    next.slot = 1 - current.slot;
    uint8_t encoded[CGIdentityRecord::kV4RecordSize];
    CGIdentityRecord::encodeProvisionedV4(next.id, next.key, next.keyVersion, next.bootCounter, next.generation, encoded);
    if (!writeAt(size_t(next.slot) * kSlotSize, encoded, sizeof(encoded)))
    {
      memset(next.key, 0, sizeof(next.key));
      return false;
    }
    if (written)
      *written = next;
    memset(next.key, 0, sizeof(next.key));
    return true;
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
    Record current{};
    if (latestRecord(current))
    {
      if (current.bootCounter == UINT32_MAX)
      {
        memset(current.key, 0, 32);
        return Result::StorageFailure;
      }
      Record updated{};
      if (!writeRecord(current, nullptr, current.keyVersion, current.bootCounter + 1, &updated))
      {
        memset(current.key, 0, 32);
        return Result::StorageFailure;
      }
      strncpy(outId, updated.id, outCapacity - 1);
      outId[outCapacity - 1] = 0;
      memcpy(outKey, updated.key, 32);
      keyVersion = updated.keyVersion;
      bootCounter = updated.bootCounter;
      memset(current.key, 0, 32);
      memset(updated.key, 0, 32);
      return Result::Loaded;
    }
    uint8_t raw[CGIdentityRecord::kV3RecordSize];
    readAt(0, raw, sizeof(raw));
    char oldId[CGIdentityRecord::kIdLength] = {0};
    uint8_t oldKey[32] = {0};
    uint32_t oldVersion = 0, oldBoot = 0;
    if (CGIdentityRecord::decodeProvisionedV3(raw, sizeof(raw), oldId, oldKey, oldVersion, oldBoot))
    {
      if (oldBoot == UINT32_MAX)
      {
        memset(oldKey, 0, 32);
        return Result::StorageFailure;
      }
      Record legacy{};
      strncpy(legacy.id, oldId, sizeof(legacy.id) - 1);
      memcpy(legacy.key, oldKey, 32);
      legacy.keyVersion = oldVersion;
      legacy.bootCounter = oldBoot + 1;
      legacy.generation = 0;
      legacy.slot = 0;
      Record updated{};
      const bool ok = writeRecord(legacy, nullptr, oldVersion, legacy.bootCounter, &updated);
      memset(oldKey, 0, 32);
      memset(legacy.key, 0, 32);
      if (!ok)
        return Result::StorageFailure;
      strncpy(outId, updated.id, outCapacity - 1);
      outId[outCapacity - 1] = 0;
      memcpy(outKey, updated.key, 32);
      keyVersion = updated.keyVersion;
      bootCounter = updated.bootCounter;
      memset(updated.key, 0, 32);
      return Result::Loaded;
    }
    if (CGIdentityRecord::decodeProvisionedV2(raw, sizeof(raw), oldId, oldKey, oldVersion))
    {
      Record legacy{};
      strncpy(legacy.id, oldId, sizeof(legacy.id) - 1);
      memcpy(legacy.key, oldKey, 32);
      legacy.keyVersion = oldVersion;
      legacy.bootCounter = 1;
      legacy.generation = 0;
      legacy.slot = 0;
      Record updated{};
      const bool ok = writeRecord(legacy, nullptr, oldVersion, 1, &updated);
      memset(oldKey, 0, 32);
      memset(legacy.key, 0, 32);
      if (!ok)
        return Result::StorageFailure;
      strncpy(outId, updated.id, outCapacity - 1);
      outId[outCapacity - 1] = 0;
      memcpy(outKey, updated.key, 32);
      keyVersion = updated.keyVersion;
      bootCounter = updated.bootCounter;
      memset(updated.key, 0, 32);
      return Result::Loaded;
    }
    readAt(0, raw, CGIdentityRecord::kV3RecordSize);
    uint8_t all[kIdentityStorageSize];
    readAt(0, all, sizeof(all));
    if (CGIdentityRecord::decodePending(raw, sizeof(raw), outId))
    {
      if (!CGIdentityRecord::isErased(all + kSlotSize, kSlotSize))
        return Result::Corrupt;
      return Result::Unprovisioned;
    }
    char legacyId[CGIdentityRecord::kIdLength] = {0};
    if (decodeLegacyV1(raw, legacyId))
    {
      if (!CGIdentityRecord::isErased(all + kSlotSize, kSlotSize))
        return Result::Corrupt;
      uint8_t pending[CGIdentityRecord::kV1RecordSize];
      CGIdentityRecord::encodePending(legacyId, pending);
      if (!writeAt(0, pending, sizeof(pending)))
        return Result::StorageFailure;
      strncpy(outId, legacyId, outCapacity - 1);
      outId[outCapacity - 1] = 0;
      return Result::Unprovisioned;
    }
    if (!CGIdentityRecord::isErased(all, sizeof(all)))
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
    if (!writeAt(0, pending, sizeof(pending)))
      return Result::StorageFailure;
    strncpy(outId, id, outCapacity - 1);
    outId[outCapacity - 1] = 0;
    return Result::CreatedPending;
  }
  inline bool incrementBootCounter(uint32_t &counter)
  {
    if (!beginEeprom())
      return false;
    Record current{};
    if (!latestRecord(current) || current.bootCounter == UINT32_MAX)
    {
      memset(current.key, 0, 32);
      return false;
    }
    Record updated{};
    const bool ok = writeRecord(current, nullptr, current.keyVersion, current.bootCounter + 1, &updated);
    memset(current.key, 0, 32);
    if (!ok)
      return false;
    counter = updated.bootCounter;
    memset(updated.key, 0, 32);
    return true;
  }
  inline bool provision(const char *deviceId, const uint8_t key[32], uint32_t version)
  {
    if (!deviceId || !key || version == 0 || !CGIdentityRecord::validId(deviceId) || !beginEeprom())
      return false;
    Record current{};
    if (latestRecord(current))
    {
      const bool allowed = strcmp(current.id, deviceId) == 0 && version > current.keyVersion && current.generation < UINT32_MAX;
      const bool ok = allowed && writeRecord(current, key, version, current.bootCounter, nullptr);
      memset(current.key, 0, 32);
      return ok;
    }
    uint8_t raw[CGIdentityRecord::kV3RecordSize];
    readAt(0, raw, sizeof(raw));
    char pendingId[CGIdentityRecord::kIdLength] = {0};
    bool pending = CGIdentityRecord::decodePending(raw, sizeof(raw), pendingId);
    bool legacy = decodeLegacyV1(raw, pendingId);
    uint8_t oldKey[32] = {0};
    char oldId[CGIdentityRecord::kIdLength] = {0};
    uint32_t oldVersion = 0, oldBoot = 0;
    if (CGIdentityRecord::decodeProvisionedV3(raw, sizeof(raw), oldId, oldKey, oldVersion, oldBoot))
    {
      const bool ok = strcmp(oldId, deviceId) == 0 && version > oldVersion;
      Record base{};
      strncpy(base.id, oldId, sizeof(base.id) - 1);
      memcpy(base.key, oldKey, 32);
      base.keyVersion = oldVersion;
      base.bootCounter = oldBoot;
      base.generation = 0;
      base.slot = 0;
      const bool written = ok && writeRecord(base, key, version, oldBoot, nullptr);
      memset(oldKey, 0, 32);
      memset(base.key, 0, 32);
      return written;
    }
    if (CGIdentityRecord::decodeProvisionedV2(raw, sizeof(raw), oldId, oldKey, oldVersion))
    {
      const bool ok = strcmp(oldId, deviceId) == 0 && version > oldVersion;
      Record base{};
      strncpy(base.id, oldId, sizeof(base.id) - 1);
      memcpy(base.key, oldKey, 32);
      base.keyVersion = oldVersion;
      base.bootCounter = 1;
      base.generation = 0;
      base.slot = 0;
      const bool written = ok && writeRecord(base, key, version, 1, nullptr);
      memset(oldKey, 0, 32);
      memset(base.key, 0, 32);
      return written;
    }
    if ((pending || legacy) && strcmp(pendingId, deviceId) != 0)
      return false;
    uint8_t all[kIdentityStorageSize];
    readAt(0, all, sizeof(all));
    if (pending || legacy)
    {
      if (!CGIdentityRecord::isErased(all + kSlotSize, kSlotSize))
        return false;
    }
    else if (!CGIdentityRecord::isErased(all, sizeof(all)))
      return false;
    Record base{};
    strncpy(base.id, deviceId, sizeof(base.id) - 1);
    memset(base.key, 0, 32);
    base.keyVersion = 0;
    base.bootCounter = 0;
    base.generation = 0;
    base.slot = 0;
    return writeRecord(base, key, version, 0, nullptr);
  }
} // namespace CGIdentityStore
