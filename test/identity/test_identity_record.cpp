#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/identity_record.h"

int main()
{
    using namespace CGIdentityRecord;
    const char *expected = "CG-0123456789ABCDEF0123456789ABCDEF";
    uint8_t key[kKeyLength];
    for (size_t i = 0; i < sizeof(key); ++i)
        key[i] = static_cast<uint8_t>(i + 1);
    uint8_t record[kRecordSize];
    char actual[kIdLength] = {};
    uint8_t actualKey[kKeyLength] = {};
    uint32_t version = 0;

    assert(validId(expected));
    encodeProvisioned(expected, key, 1, record);
    assert(decodeProvisioned(record, sizeof(record), actual, actualKey, version));
    assert(std::strcmp(expected, actual) == 0);
    assert(std::memcmp(key, actualKey, sizeof(key)) == 0);
    assert(version == 1);
    assert(!isErased(record, sizeof(record)));

    uint8_t damaged[kRecordSize];
    std::memcpy(damaged, record, sizeof(record));
    damaged[20] ^= 0x01;
    assert(!decodeProvisioned(damaged, sizeof(damaged), actual, actualKey, version));
    assert(!isErased(damaged, sizeof(damaged)));

    uint8_t pending[kV1RecordSize];
    encodePending(expected, pending);
    assert(decodePending(pending, sizeof(pending), actual));
    assert(std::strcmp(expected, actual) == 0);

    uint8_t blankFF[kRecordSize];
    std::memset(blankFF, 0xFF, sizeof(blankFF));
    assert(isErased(blankFF, sizeof(blankFF)));
    uint8_t blankZero[kRecordSize];
    std::memset(blankZero, 0, sizeof(blankZero));
    assert(isErased(blankZero, sizeof(blankZero)));

    assert(!validId(""));
    assert(!validId("CG_bad_id"));
    std::cout << "Identity record tests passed\n";
    return 0;
}
