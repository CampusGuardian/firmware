#include <cassert>
#include <cstring>
#include "EEPROM.h"
FakeEEPROM EEPROM;
#include "cg/identity_store.h"

int main() {
    char id[CGIdentityRecord::kIdLength] = {0};
    uint8_t loadedKey[32] = {0}; uint32_t keyVersion=0, bootCounter=0;
    assert(CGIdentityStore::begin(id,sizeof(id),loadedKey,keyVersion,bootCounter)==CGIdentityStore::Result::CreatedPending);

    uint8_t key1[32], key2[32];
    for (size_t i=0;i<32;++i) { key1[i]=uint8_t(i+1); key2[i]=uint8_t(255-i); }
    assert(CGIdentityStore::provision(id,key1,1));
    assert(CGIdentityStore::incrementBootCounter(bootCounter));
    EEPROM.reboot();
    assert(CGIdentityStore::begin(id,sizeof(id),loadedKey,keyVersion,bootCounter)==CGIdentityStore::Result::Loaded);
    assert(keyVersion==1 && memcmp(loadedKey,key1,32)==0);

    // Simulate power loss during the inactive-slot write: the committed old slot must survive.
    EEPROM.failCommit=true;
    assert(!CGIdentityStore::provision(id,key2,2));
    EEPROM.reboot();
    CGIdentityStore::Record current{};
    assert(CGIdentityStore::latestRecord(current));
    assert(current.keyVersion==1 && memcmp(current.key,key1,32)==0);

    // Successful rotation advances generation and key version without changing device ID.
    assert(CGIdentityStore::provision(id,key2,2));
    assert(CGIdentityStore::latestRecord(current));
    assert(current.keyVersion==2 && memcmp(current.key,key2,32)==0);

    // A corrupted newest slot falls back only to the last valid committed slot; no new ID is generated.
    EEPROM.data[size_t(current.slot)*CGIdentityStore::kSlotSize+20] ^= 0x01;
    EEPROM.reboot();
    CGIdentityStore::Record fallback{};
    assert(CGIdentityStore::latestRecord(fallback));
    assert(fallback.keyVersion==1 && strcmp(fallback.id,id)==0 && memcmp(fallback.key,key1,32)==0);
    assert(!CGIdentityStore::provision(id,key1,1)); // key-version downgrade rejected

    // A v3 identity migrates into v4 slots without changing its ID or key.
    FakeEEPROM legacy{}; EEPROM = legacy; EEPROM.initialized = true;
    memset(EEPROM.data, 0xff, sizeof(EEPROM.data));
    uint8_t v3[CGIdentityRecord::kV3RecordSize] = {0};
    memcpy(v3, "CGID", 4); v3[4] = CGIdentityRecord::kSchemaV3;
    strncpy(reinterpret_cast<char *>(v3+5), id, CGIdentityRecord::kIdLength-1);
    memcpy(v3+5+CGIdentityRecord::kIdLength, key1, 32);
    CGIdentityRecord::writeU32LE(v3+5+CGIdentityRecord::kIdLength+32, 4);
    CGIdentityRecord::writeU32LE(v3+5+CGIdentityRecord::kIdLength+36, 12);
    CGIdentityRecord::writeU32LE(v3+CGIdentityRecord::kV3RecordSize-4, CGIdentityRecord::checksum(v3,CGIdentityRecord::kV3RecordSize-4));
    memcpy(EEPROM.data, v3, sizeof(v3)); EEPROM.reboot();
    memset(loadedKey,0,32); keyVersion=0; bootCounter=0;
    assert(CGIdentityStore::begin(id,sizeof(id),loadedKey,keyVersion,bootCounter)==CGIdentityStore::Result::Loaded);
    assert(keyVersion==4 && bootCounter==13 && memcmp(loadedKey,key1,32)==0);

    // A v2 identity also migrates and receives an initial persistent boot counter.
    FakeEEPROM legacyV2{}; EEPROM = legacyV2; EEPROM.initialized = true;
    memset(EEPROM.data, 0xff, sizeof(EEPROM.data));
    uint8_t v2[CGIdentityRecord::kV2RecordSize] = {0};
    memcpy(v2, "CGID", 4); v2[4] = CGIdentityRecord::kSchemaV2;
    strncpy(reinterpret_cast<char *>(v2+5), id, CGIdentityRecord::kIdLength-1);
    memcpy(v2+5+CGIdentityRecord::kIdLength, key1, 32);
    CGIdentityRecord::writeU32LE(v2+5+CGIdentityRecord::kIdLength+32, 3);
    CGIdentityRecord::writeU32LE(v2+CGIdentityRecord::kV2RecordSize-4, CGIdentityRecord::checksum(v2,CGIdentityRecord::kV2RecordSize-4));
    memcpy(EEPROM.data, v2, sizeof(v2)); EEPROM.reboot();
    assert(CGIdentityStore::begin(id,sizeof(id),loadedKey,keyVersion,bootCounter)==CGIdentityStore::Result::Loaded);
    assert(keyVersion==3 && bootCounter==1 && memcmp(loadedKey,key1,32)==0);

    // Non-erased, invalid storage fails closed instead of inventing a replacement ID.
    FakeEEPROM corrupt{}; EEPROM = corrupt; EEPROM.initialized = true;
    memset(EEPROM.data, 0x5a, sizeof(EEPROM.data)); EEPROM.reboot();
    memset(id,0,sizeof(id));
    assert(CGIdentityStore::begin(id,sizeof(id),loadedKey,keyVersion,bootCounter)==CGIdentityStore::Result::Corrupt);
    return 0;
}
