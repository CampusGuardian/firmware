#include <cassert>
#include <cstring>
#include "cg/provisioning_frame.h"
int main() {
    CGProvisioningFrame::Message m{};
    m.type=CGProvisioningFrame::kInstall;
    std::strcpy(m.deviceId,"CG-PEND-F4AB9CC45664");
    m.keyVersion=1;
    for (size_t i=0;i<32;++i) m.deviceKey[i]=uint8_t(i+1);
    for (size_t i=0;i<16;++i) m.transactionId[i]=uint8_t(0xA0+i);
    uint8_t frame[CGProvisioningFrame::kFrameSize]{}; size_t n=0;
    assert(CGProvisioningFrame::encode(m,frame,sizeof(frame),n));
    assert(n==CGProvisioningFrame::kFrameSize);
    CGProvisioningFrame::Message decoded{};
    assert(CGProvisioningFrame::decode(frame,n,decoded));
    assert(decoded.type==m.type && decoded.keyVersion==1);
    assert(std::strcmp(decoded.deviceId,m.deviceId)==0);
    assert(std::memcmp(decoded.deviceKey,m.deviceKey,32)==0);
    assert(std::memcmp(decoded.transactionId,m.transactionId,16)==0);
    frame[50]^=1;
    assert(!CGProvisioningFrame::decode(frame,n,decoded));
    m.type=CGProvisioningFrame::kAck;
    std::memset(m.deviceKey,0,32);
    assert(CGProvisioningFrame::encode(m,frame,sizeof(frame),n));
    assert(CGProvisioningFrame::decode(frame,n,decoded));
    return 0;
}
