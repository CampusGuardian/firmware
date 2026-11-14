#define CG_HOST_TEST
#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/runtime_frame.h"
int main(){
  CGProtocol::Packet p{}; CGProtocol::initializePacket(p,CGProtocol::kPacketHeartbeat,"CG-0123456789ABCDEF0123456789ABCDEF",17,9000);
  p.value1=1.25f;p.value2=-2.5f;p.value3=99.0f;
  uint8_t boot[16];for(size_t i=0;i<16;++i)boot[i]=uint8_t(i+1);
  uint8_t key[32];for(size_t i=0;i<32;++i)key[i]=uint8_t(0xA0+i);
  uint8_t frame[CGRuntimeFrame::kMaxFrameSize];size_t n=0;
  assert(CGRuntimeFrame::encode(p,boot,3,1,key,frame,sizeof(frame),n));
  assert(n==110);
  CGRuntimeFrame::View view{};assert(CGRuntimeFrame::verify(frame,n,key,view));
  assert(strcmp(view.deviceId,p.deviceId)==0&&view.bootCounter==3&&view.sequence==17&&view.payloadLength==12);
  uint8_t altered[CGRuntimeFrame::kMaxFrameSize];memcpy(altered,frame,n);altered[CGRuntimeFrame::Offset::Payload]^=1;
  assert(!CGRuntimeFrame::verify(altered,n,key,view));
  memcpy(altered,frame,n);altered[n-1]^=1;assert(!CGRuntimeFrame::verify(altered,n,key,view));
  assert(!CGRuntimeFrame::parse(frame,n-1,view));
  CGProtocol::Packet invalid=p; invalid.value1=0.0f/0.0f;
  assert(!CGRuntimeFrame::encode(invalid,boot,3,1,key,frame,sizeof(frame),n));
  std::cout << "Authenticated runtime frame tests passed\n";
  return 0;
}
