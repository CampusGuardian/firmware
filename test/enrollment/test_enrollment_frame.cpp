#define CG_HOST_TEST
#include <cassert>
#include <cstring>
#include <cstdio>
#include "cg/enrollment_frame.h"
#include "cg/node_enrollment.h"

int main() {
    CGEnrollmentFrame::Message challenge{};
    challenge.type=CGEnrollmentFrame::kChallenge;
    challenge.keyVersion=1;
    std::strcpy(challenge.deviceId,"CG-0123456789ABCDEF0123456789ABCDEF");
    std::strcpy(challenge.sessionId,"12345678-1234-1234-1234-123456789abc");
    std::strcpy(challenge.masterId,"CG-MASTER-00001");
    std::strcpy(challenge.protocolVersion,CGEnrollmentCrypto::kProtocolVersion);
    for(size_t i=0;i<32;++i) challenge.challenge[i]=static_cast<uint8_t>(i);
    uint8_t wire[CGEnrollmentFrame::kFrameSize]; size_t written=0;
    assert(CGEnrollmentFrame::encode(challenge,wire,sizeof(wire),written));
    assert(written==225);
    CGEnrollmentFrame::Message decoded{};
    assert(CGEnrollmentFrame::decode(wire,written,decoded));
    assert(decoded.type==CGEnrollmentFrame::kChallenge);
    assert(std::strcmp(decoded.deviceId,challenge.deviceId)==0);
    assert(std::memcmp(decoded.challenge,challenge.challenge,32)==0);
    wire[0]='X';
    assert(!CGEnrollmentFrame::decode(wire,written,decoded));

    uint8_t payload[CGEnrollmentCrypto::kPayloadCapacity]; size_t payloadLength=0;
    assert(CGEnrollmentCrypto::buildPayload(challenge.sessionId,challenge.deviceId,
        challenge.masterId,challenge.challenge,payload,payloadLength));
    FILE *f=std::fopen("enrollment-payload.bin","wb"); assert(f);
    assert(std::fwrite(payload,1,payloadLength,f)==payloadLength); std::fclose(f);
    std::printf("Enrollment frame and canonical payload tests passed (%lu bytes)\n",
        static_cast<unsigned long>(payloadLength));
    return 0;
}
