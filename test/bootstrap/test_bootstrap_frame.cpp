#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "cg/bootstrap_frame.h"
int main() {
  CGBootstrapFrame::Provision p{};
  std::strcpy(p.deviceId,"CG-PEND-1234567890ABCDEF"); p.keyVersion=1;
  for(size_t i=0;i<32;i++) p.deviceKey[i]=uint8_t(i+1);
  for(size_t i=0;i<8;i++) p.transactionId[i]=uint8_t(0xA0+i);
  uint8_t frame[CGBootstrapFrame::kFrameSize]{}; size_t n=0;
  assert(CGBootstrapFrame::encode(p,frame,sizeof(frame),n)); assert(n==CGBootstrapFrame::kFrameSize);
  CGBootstrapFrame::Provision q{}; assert(CGBootstrapFrame::decode(frame,n,q));
  assert(std::strcmp(q.deviceId,p.deviceId)==0 && q.keyVersion==1);
  assert(std::memcmp(q.deviceKey,p.deviceKey,32)==0 && std::memcmp(q.transactionId,p.transactionId,8)==0);
  uint8_t bad[CGBootstrapFrame::kFrameSize]; std::memcpy(bad,frame,n); bad[30]^=0x01;
  assert(!CGBootstrapFrame::decode(bad,n,q));
  assert(!CGBootstrapFrame::decode(frame,n-1,q));
  CGBootstrapFrame::Provision invalid=p; invalid.keyVersion=0;
  assert(!CGBootstrapFrame::encode(invalid,frame,sizeof(frame),n));
  std::puts("PASS: encrypted-bootstrap credential frame codec");
}
