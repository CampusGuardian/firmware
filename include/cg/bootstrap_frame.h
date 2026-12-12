#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cg/identity_record.h"

// Credential payload for the encrypted ESP-NOW bootstrap link.
// This frame MUST only be sent after the peer link has been encrypted with
// the installation bootstrap key. It is not safe to send over broadcast/plain ESP-NOW.
namespace CGBootstrapFrame {
constexpr uint8_t kVersion = 1;
constexpr uint8_t kTypeProvision = 1;
constexpr size_t kDeviceIdBytes = CGIdentityRecord::kIdLength;
constexpr size_t kDeviceKeyBytes = 32;
constexpr size_t kTransactionBytes = 8;
constexpr size_t kFrameSize = 4 + 1 + 1 + 2 + kDeviceIdBytes + 4 + kDeviceKeyBytes + kTransactionBytes + 4;
constexpr size_t kMaxFrameSize = 250;
struct Provision {
  char deviceId[kDeviceIdBytes];
  uint32_t keyVersion;
  uint8_t deviceKey[kDeviceKeyBytes];
  uint8_t transactionId[kTransactionBytes];
};
inline void put16(uint8_t *p, uint16_t v) { p[0]=uint8_t(v); p[1]=uint8_t(v>>8); }
inline uint16_t get16(const uint8_t *p) { return uint16_t(p[0]) | uint16_t(uint16_t(p[1])<<8); }
inline void put32(uint8_t *p, uint32_t v) { for (unsigned i=0;i<4;i++) p[i]=uint8_t(v>>(8*i)); }
inline uint32_t get32(const uint8_t *p) { return uint32_t(p[0]) | (uint32_t(p[1])<<8) | (uint32_t(p[2])<<16) | (uint32_t(p[3])<<24); }
inline uint32_t crc32(const uint8_t *p, size_t n) {
  uint32_t c=0xFFFFFFFFu;
  for(size_t i=0;i<n;i++){ c^=p[i]; for(unsigned b=0;b<8;b++) c=(c>>1) ^ (0xEDB88320u & (0u-(c&1u))); }
  return ~c;
}
inline bool encode(const Provision &m, uint8_t *out, size_t capacity, size_t &written) {
  written=0;
  if(!out || capacity<kFrameSize || !CGIdentityRecord::validId(m.deviceId) || m.keyVersion==0) return false;
  bool nonzero=false; for(size_t i=0;i<kDeviceKeyBytes;i++) nonzero |= m.deviceKey[i]!=0;
  if(!nonzero) return false;
  memset(out,0,kFrameSize); memcpy(out,"CGBP",4); out[4]=kVersion; out[5]=kTypeProvision; put16(out+6,uint16_t(kFrameSize));
  memcpy(out+8,m.deviceId,kDeviceIdBytes); put32(out+8+kDeviceIdBytes,m.keyVersion);
  memcpy(out+12+kDeviceIdBytes,m.deviceKey,kDeviceKeyBytes);
  memcpy(out+12+kDeviceIdBytes+kDeviceKeyBytes,m.transactionId,kTransactionBytes);
  put32(out+kFrameSize-4,crc32(out,kFrameSize-4)); written=kFrameSize; return true;
}
inline bool decode(const uint8_t *in, size_t length, Provision &out) {
  if(!in || length!=kFrameSize || length>kMaxFrameSize || memcmp(in,"CGBP",4)!=0 || in[4]!=kVersion || in[5]!=kTypeProvision || get16(in+6)!=kFrameSize) return false;
  if(get32(in+kFrameSize-4)!=crc32(in,kFrameSize-4)) return false;
  Provision m{}; memcpy(m.deviceId,in+8,kDeviceIdBytes);
  if(!memchr(m.deviceId,'\0',kDeviceIdBytes) || !CGIdentityRecord::validId(m.deviceId)) return false;
  m.keyVersion=get32(in+8+kDeviceIdBytes); if(m.keyVersion==0) return false;
  memcpy(m.deviceKey,in+12+kDeviceIdBytes,kDeviceKeyBytes);
  bool nonzero=false; for(size_t i=0;i<kDeviceKeyBytes;i++) nonzero |= m.deviceKey[i]!=0;
  if(!nonzero) return false;
  memcpy(m.transactionId,in+12+kDeviceIdBytes+kDeviceKeyBytes,kTransactionBytes);
  out=m; return true;
}
inline void clear(Provision &m) { memset(&m,0,sizeof(m)); }
}
