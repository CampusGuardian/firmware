#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/identity_record.h"

int main() {
    using namespace CGIdentityRecord;
    const char *expected = "CG-PEND-0123456789AB";
    uint8_t record[kRecordSize];
    char actual[kIdLength] = {};

    assert(validId(expected));
    encode(expected, record);
    assert(decode(record, actual));
    assert(std::strcmp(expected, actual) == 0);
    assert(!isErased(record));

    uint8_t damaged[kRecordSize];
    std::memcpy(damaged, record, sizeof(record));
    damaged[12] ^= 0x01;
    assert(!decode(damaged, actual));
    assert(!isErased(damaged)); // corruption must not be treated as blank storage

    uint8_t blankFF[kRecordSize];
    std::memset(blankFF, 0xFF, sizeof(blankFF));
    assert(isErased(blankFF));
    uint8_t blankZero[kRecordSize];
    std::memset(blankZero, 0, sizeof(blankZero));
    assert(isErased(blankZero));

    assert(!validId(""));
    assert(!validId("CG_bad_id"));
    std::cout << "Identity record tests passed\n";
    return 0;
}
