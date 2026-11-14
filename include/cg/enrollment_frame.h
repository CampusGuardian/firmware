#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cg/enrollment_crypto.h"

namespace CGEnrollmentFrame {
constexpr uint8_t kVersion=1;
constexpr uint8_t kChallenge=1;
constexpr uint8_t kProof=2;
constexpr size_t kDeviceIdBytes=40;
constexpr size_t kSessionIdBytes=37;
constexpr size_t kMasterIdBytes=40;
constexpr size_t kProtocolBytes=32;
constexpr size_t kHeaderBytes=12;
constexpr size_t kFrameSize=kHeaderBytes+kDeviceIdBytes+kSessionIdBytes+kMasterIdBytes+
                            kProtocolBytes+32+32;
constexpr char kMagic[4]={'C','G','E','N'};

struct Message {
    uint8_t type;
    uint32_t keyVersion;
    char deviceId[kDeviceIdBytes];
    char sessionId[kSessionIdBytes];
    char masterId[kMasterIdBytes];
    char protocolVersion[kProtocolBytes];
    uint8_t challenge[32];
    uint8_t proof[32];
};
inline void writeU32BE(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
inline uint32_t readU32BE(const uint8_t *p){return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|p[3];}
inline bool validTextField(const uint8_t *p,size_t n) {
    const uint8_t *z=static_cast<const uint8_t *>(memchr(p,0,n));
    if(!z || z==p) return false;
    for(const uint8_t *q=z+1;q<p+n;++q) if(*q!=0) return false;
    return true;
}
inline bool encode(const Message &m,uint8_t *out,size_t cap,size_t &written) {
    written=0;
    if(!out||cap<kFrameSize||(m.type!=kChallenge&&m.type!=kProof)||m.keyVersion==0) return false;
    if(!memchr(m.deviceId,0,kDeviceIdBytes)||!m.deviceId[0]||
       !memchr(m.sessionId,0,kSessionIdBytes)||!m.sessionId[0]||
       !memchr(m.masterId,0,kMasterIdBytes)||!m.masterId[0]||
       !memchr(m.protocolVersion,0,kProtocolBytes)||!m.protocolVersion[0]) return false;
    memset(out,0,kFrameSize); memcpy(out,kMagic,4); out[4]=kVersion; out[5]=m.type;
    out[6]=static_cast<uint8_t>(kFrameSize>>8); out[7]=static_cast<uint8_t>(kFrameSize);
    writeU32BE(out+8,m.keyVersion);
    size_t o=kHeaderBytes;
    memcpy(out+o,m.deviceId,kDeviceIdBytes);o+=kDeviceIdBytes;
    memcpy(out+o,m.sessionId,kSessionIdBytes);o+=kSessionIdBytes;
    memcpy(out+o,m.masterId,kMasterIdBytes);o+=kMasterIdBytes;
    memcpy(out+o,m.protocolVersion,kProtocolBytes);o+=kProtocolBytes;
    memcpy(out+o,m.challenge,32);o+=32; memcpy(out+o,m.proof,32);
    written=kFrameSize;return true;
}
inline bool decode(const uint8_t *data,size_t length,Message &m) {
    if(!data||length!=kFrameSize||memcmp(data,kMagic,4)!=0||data[4]!=kVersion||
       (data[5]!=kChallenge&&data[5]!=kProof)||
       ((size_t(data[6])<<8)|data[7])!=kFrameSize) return false;
    Message x{}; x.type=data[5];x.keyVersion=readU32BE(data+8);
    size_t o=kHeaderBytes;
    memcpy(x.deviceId,data+o,kDeviceIdBytes);o+=kDeviceIdBytes;
    memcpy(x.sessionId,data+o,kSessionIdBytes);o+=kSessionIdBytes;
    memcpy(x.masterId,data+o,kMasterIdBytes);o+=kMasterIdBytes;
    memcpy(x.protocolVersion,data+o,kProtocolBytes);o+=kProtocolBytes;
    memcpy(x.challenge,data+o,32);o+=32;memcpy(x.proof,data+o,32);
    if(x.keyVersion==0||!validTextField(data+kHeaderBytes,kDeviceIdBytes)||
       !validTextField(data+kHeaderBytes+kDeviceIdBytes,kSessionIdBytes)||
       !validTextField(data+kHeaderBytes+kDeviceIdBytes+kSessionIdBytes,kMasterIdBytes)||
       !validTextField(data+kHeaderBytes+kDeviceIdBytes+kSessionIdBytes+kMasterIdBytes,kProtocolBytes)||
       strcmp(x.protocolVersion,CGEnrollmentCrypto::kProtocolVersion)!=0) return false;
    if(x.type==kChallenge) {
        uint8_t any=0;for(size_t i=0;i<32;++i)any|=x.proof[i];
        if(any!=0) return false;
    }
    m=x;return true;
}
} // namespace CGEnrollmentFrame
