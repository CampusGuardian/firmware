#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/identity_record.h"
int main()
{
    using namespace CGIdentityRecord;
    const char *id = "CG-0123456789ABCDEF0123456789ABCDEF";
    uint8_t key[32];
    for (size_t i = 0; i < 32; ++i)
        key[i] = uint8_t(i + 1);
    uint8_t record[kRecordSize];
    char actual[kIdLength] = {0};
    uint8_t actualKey[32] = {0};
    uint32_t version = 0, boot = 0;
    assert(validId(id));
    encodeProvisioned(id, key, 1, 42, record);
    assert(decodeProvisionedV3(record, sizeof(record), actual, actualKey, version, boot));
    assert(strcmp(id, actual) == 0 && memcmp(key, actualKey, 32) == 0 && version == 1 && boot == 42);
    uint8_t damaged[kRecordSize];
    memcpy(damaged, record, sizeof(record));
    damaged[20] ^= 1;
    assert(!decodeProvisionedV3(damaged, sizeof(damaged), actual, actualKey, version, boot));
    uint8_t pending[kV1RecordSize];
    encodePending(id, pending);
    assert(decodePending(pending, sizeof(pending), actual));
    assert(strcmp(id, actual) == 0);
    uint8_t erased[kRecordSize];
    memset(erased, 0xff, sizeof(erased));
    assert(isErased(erased, sizeof(erased)));
    assert(!validId("CG_bad_id"));
    std::cout << "Identity record v3 tests passed\n";
}
