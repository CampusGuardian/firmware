#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace CGProvisioningFrame {
constexpr uint8_t kVersion = 1;
constexpr uint8_t kInstall = 1;
constexpr uint8_t kAck = 2;
constexpr size_t kIdBytes = 40;
constexpr size_t kTxnBytes = 16;
constexpr size_t kKeyBytes = 32;
constexpr size_t kFrameSize = 4 + 1 + 1 + 2 + kIdBytes + kTxnBytes + 4 + kKeyBytes + 4;
constexpr char kMagic[4] = {'C','G','P','V'};

struct Message {
    uint8_t type = 0;
    char deviceId[kIdBytes]{};
    uint8_t transactionId[kTxnBytes]{};
    uint32_t keyVersion = 0;
    uint8_t deviceKey[kKeyBytes]{};
};

inline uint32_t crc32(const uint8_t *data, size_t length) {
    uint32_t crc = 0xFFFFFFFFu;
    for (size_t i = 0; i < length; ++i) {
        crc ^= data[i];
        for (uint8_t b = 0; b < 8; ++b)
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}
inline void put32(uint8_t *p, uint32_t v) {
    p[0] = uint8_t(v); p[1] = uint8_t(v >> 8); p[2] = uint8_t(v >> 16); p[3] = uint8_t(v >> 24);
}
inline uint32_t get32(const uint8_t *p) {
    return uint32_t(p[0]) | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
}
inline bool validId(const char *id) {
    if (!id || !id[0]) return false;
    const char *z = static_cast<const char *>(memchr(id, 0, kIdBytes));
    if (!z) return false;
    const size_t n = size_t(z-id);
    if (n < 12 || n >= kIdBytes || strncmp(id, "CG-PEND-", 8) != 0) return false;
    for (size_t i=8; i<n; ++i) {
        const char c=id[i];
        if (!((c>='A'&&c<='Z')||(c>='0'&&c<='9'))) return false;
    }
    return true;
}
inline bool encode(const Message &m, uint8_t *out, size_t capacity, size_t &written) {
    written=0;
    if (!out || capacity<kFrameSize || (m.type!=kInstall && m.type!=kAck) ||
        !validId(m.deviceId) || m.keyVersion==0) return false;
    memset(out,0,kFrameSize);
    memcpy(out,kMagic,4); out[4]=kVersion; out[5]=m.type;
    out[6]=uint8_t(kFrameSize); out[7]=uint8_t(kFrameSize>>8);
    size_t o=8;
    memcpy(out+o,m.deviceId,kIdBytes); o+=kIdBytes;
    memcpy(out+o,m.transactionId,kTxnBytes); o+=kTxnBytes;
    put32(out+o,m.keyVersion); o+=4;
    if (m.type==kInstall) memcpy(out+o,m.deviceKey,kKeyBytes);
    o+=kKeyBytes;
    put32(out+o,crc32(out,o));
    written=kFrameSize; return true;
}
inline bool decode(const uint8_t *data,size_t length,Message &out) {
    if (!data || length!=kFrameSize || memcmp(data,kMagic,4)!=0 ||
        data[4]!=kVersion || (data[5]!=kInstall && data[5]!=kAck) ||
        (size_t(data[6]) | (size_t(data[7])<<8))!=kFrameSize ||
        get32(data+kFrameSize-4)!=crc32(data,kFrameSize-4)) return false;
    Message m{}; m.type=data[5]; size_t o=8;
    memcpy(m.deviceId,data+o,kIdBytes); o+=kIdBytes;
    if (!validId(m.deviceId)) return false;
    memcpy(m.transactionId,data+o,kTxnBytes); o+=kTxnBytes;
    m.keyVersion=get32(data+o); o+=4;
    if (!m.keyVersion) return false;
    memcpy(m.deviceKey,data+o,kKeyBytes);
    if (m.type==kAck) {
        uint8_t any=0; for(size_t i=0;i<kKeyBytes;++i) any|=m.deviceKey[i];
        if (any) return false;
    }
    out=m; return true;
}
} // namespace CGProvisioningFrame
