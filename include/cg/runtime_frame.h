#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <math.h>
#include "cg/enrollment_crypto.h"
#include "cg/espnow_protocol.h"

namespace CGRuntimeFrame {
constexpr uint8_t kVersion = 1;
constexpr uint8_t kHeartbeat = 1;
constexpr uint8_t kTelemetry = 2;
constexpr size_t kDeviceIdBytes = CGProtocol::kDeviceIdLength;
constexpr size_t kBootIdBytes = 16;
constexpr size_t kHeaderBytes = 82;
constexpr size_t kPayloadMax = 64;
constexpr size_t kTagBytes = 16;
constexpr size_t kMaxFrameSize = kHeaderBytes + kPayloadMax + kTagBytes;
constexpr char kMagic[4] = {'C','G','R','2'};
constexpr char kProtocol[] = "CG-ESP-NOW-HMAC-SHA256-128-V1";

namespace Offset {
constexpr size_t Magic=0, Version=4, Type=5, Length=6, DeviceId=8, KeyVersion=48,
                 BootCounter=52, BootId=56, Sequence=72, Uptime=76, PayloadLength=80, Payload=82;
}
inline void writeU16BE(uint8_t *p,uint16_t v){p[0]=uint8_t(v>>8);p[1]=uint8_t(v);}
inline uint16_t readU16BE(const uint8_t *p){return uint16_t((uint16_t(p[0])<<8)|p[1]);}
inline void writeU32BE(uint8_t *p,uint32_t v){p[0]=uint8_t(v>>24);p[1]=uint8_t(v>>16);p[2]=uint8_t(v>>8);p[3]=uint8_t(v);}
inline uint32_t readU32BE(const uint8_t *p){return (uint32_t(p[0])<<24)|(uint32_t(p[1])<<16)|(uint32_t(p[2])<<8)|uint32_t(p[3]);}

struct View {
  uint8_t type=0; char deviceId[kDeviceIdBytes]={0}; uint32_t keyVersion=0;
  uint32_t bootCounter=0; uint8_t bootId[kBootIdBytes]={0}; uint32_t sequence=0;
  uint32_t uptimeMs=0; const uint8_t *payload=nullptr; uint16_t payloadLength=0;
  const uint8_t *tag=nullptr; size_t frameLength=0;
};

inline bool parse(const uint8_t *data,size_t length,View &out) {
  if(!data || length<kHeaderBytes+kTagBytes || length>kMaxFrameSize) return false;
  if(memcmp(data,kMagic,4)!=0 || data[Offset::Version]!=kVersion) return false;
  if(data[Offset::Type]!=kHeartbeat && data[Offset::Type]!=kTelemetry) return false;
  if(readU16BE(data+Offset::Length)!=length) return false;
  const uint16_t payloadLen=readU16BE(data+Offset::PayloadLength);
  if(payloadLen!=12 || payloadLen>kPayloadMax || length!=kHeaderBytes+payloadLen+kTagBytes) return false;
  const uint8_t *id=data+Offset::DeviceId;
  const uint8_t *end=static_cast<const uint8_t *>(memchr(id,0,kDeviceIdBytes));
  if(!end || end==id) return false;
  for(const uint8_t *p=end+1;p<id+kDeviceIdBytes;++p) if(*p!=0) return false;
  uint8_t bootIdAny=0; for(size_t i=0;i<kBootIdBytes;++i) bootIdAny|=data[Offset::BootId+i]; if(bootIdAny==0) return false;
  View v{}; v.type=data[Offset::Type]; memcpy(v.deviceId,id,kDeviceIdBytes);
  v.keyVersion=readU32BE(data+Offset::KeyVersion); v.bootCounter=readU32BE(data+Offset::BootCounter);
  memcpy(v.bootId,data+Offset::BootId,kBootIdBytes); v.sequence=readU32BE(data+Offset::Sequence);
  v.uptimeMs=readU32BE(data+Offset::Uptime); v.payload=data+Offset::Payload; v.payloadLength=payloadLen;
  v.tag=data+length-kTagBytes; v.frameLength=length;
  if(v.keyVersion==0 || v.bootCounter==0 || v.sequence==0) return false;
  out=v; return true;
}

inline bool encode(const CGProtocol::Packet &packet,const uint8_t bootId[kBootIdBytes],
                   uint32_t bootCounter,uint32_t keyVersion,const uint8_t key[32],
                   uint8_t *out,size_t capacity,size_t &written) {
  written=0;
  if(!out||!bootId||!key||packet.deviceId[0]=='\0'||bootCounter==0||keyVersion==0) return false;
  if(!isfinite(packet.value1)||!isfinite(packet.value2)||!isfinite(packet.value3)) return false;
  if(packet.packetType!=CGProtocol::kPacketHeartbeat && packet.packetType!=CGProtocol::kPacketTelemetry) return false;
  const size_t payloadLen=12, total=kHeaderBytes+payloadLen+kTagBytes;
  if(capacity<total || total>kMaxFrameSize) return false;
  memset(out,0,total); memcpy(out,kMagic,4); out[Offset::Version]=kVersion; out[Offset::Type]=(packet.packetType==CGProtocol::kPacketTelemetry)?kTelemetry:kHeartbeat;
  writeU16BE(out+Offset::Length,uint16_t(total)); strncpy(reinterpret_cast<char *>(out+Offset::DeviceId),packet.deviceId,kDeviceIdBytes-1);
  writeU32BE(out+Offset::KeyVersion,keyVersion); writeU32BE(out+Offset::BootCounter,bootCounter);
  memcpy(out+Offset::BootId,bootId,kBootIdBytes); writeU32BE(out+Offset::Sequence,packet.sequence);
  writeU32BE(out+Offset::Uptime,packet.uptimeMs); writeU16BE(out+Offset::PayloadLength,uint16_t(payloadLen));
  CGProtocol::writeFloatLE(out+Offset::Payload,packet.value1); CGProtocol::writeFloatLE(out+Offset::Payload+4,packet.value2); CGProtocol::writeFloatLE(out+Offset::Payload+8,packet.value3);
  uint8_t digest[32];
  if(!CGEnrollmentCrypto::hmacSha256(key,out,total-kTagBytes,digest)) { memset(out,0,total); return false; }
  memcpy(out+total-kTagBytes,digest,kTagBytes); memset(digest,0,sizeof(digest)); written=total; return true;
}

inline bool verify(const uint8_t *data,size_t length,const uint8_t key[32],View &view) {
  if(!parse(data,length,view)||!key) return false;
  uint8_t digest[32]; if(!CGEnrollmentCrypto::hmacSha256(key,data,length-kTagBytes,digest)) return false;
  uint8_t diff=0; for(size_t i=0;i<kTagBytes;++i) diff|=uint8_t(digest[i]^view.tag[i]);
  memset(digest,0,sizeof(digest)); return diff==0;
}
} // namespace CGRuntimeFrame
