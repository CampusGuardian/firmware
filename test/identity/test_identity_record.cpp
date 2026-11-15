#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/identity_record.h"

int main() {
    using namespace CGIdentityRecord;
    const char *id = "CG-0123456789ABCDEF0123456789ABCDEF";
    uint8_t key[32]; for (size_t i=0;i<32;++i) key[i]=uint8_t(i+1);
    uint8_t record[kV4RecordSize]; char actual[kIdLength]={0}; uint8_t actualKey[32]={0};
    uint32_t version=0, boot=0, generation=0;
    assert(validId(id));
    encodeProvisionedV4(id,key,1,42,7,record);
    assert(decodeProvisionedV4(record,sizeof(record),actual,actualKey,version,boot,generation));
    assert(strcmp(id,actual)==0 && memcmp(key,actualKey,32)==0 && version==1 && boot==42 && generation==7);
    uint8_t damaged[kV4RecordSize]; memcpy(damaged,record,sizeof(record)); damaged[20]^=1;
    assert(!decodeProvisionedV4(damaged,sizeof(damaged),actual,actualKey,version,boot,generation));
    uint8_t pending[kV1RecordSize]; encodePending(id,pending);
    assert(decodePending(pending,sizeof(pending),actual) && strcmp(id,actual)==0);
    uint8_t erased[192]; memset(erased,0xff,sizeof(erased)); assert(isErased(erased,sizeof(erased)));
    assert(!validId("CG_bad_id"));
    std::cout << "Identity record v4 tests passed\n";
}
