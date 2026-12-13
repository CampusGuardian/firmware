#define CG_HOST_TEST
#include <cassert>
#include <cstring>
#include <cstdio>
#include "cg/enrollment_frame.h"
#include "cg/node_enrollment.h"


static void testHostHmacKnownVector()
{
    const uint8_t key[32] = {
        0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,
        0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,
        0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,
        0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b,0x0b
    };
    const uint8_t message[] = {'H','i',' ','T','h','e','r','e'};
    const uint8_t expected[32] = {
        0x19,0x8a,0x60,0x7e,0xb4,0x4b,0xfb,0xc6,
        0x99,0x03,0xa0,0xf1,0xcf,0x2b,0xbd,0xc5,
        0xba,0x0a,0xa3,0xf3,0xd9,0xae,0x3c,0x1c,
        0x7a,0x3b,0x16,0x96,0xa0,0xb6,0x8c,0xf7
    };
    uint8_t actual[32] = {};
    assert(CGEnrollmentCrypto::hmacSha256(key, message, sizeof(message), actual));
    assert(std::memcmp(actual, expected, sizeof(expected)) == 0);
}

int main() {
    testHostHmacKnownVector();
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
    // Validate node-side challenge matching and ensure failures are diagnosable.
    const uint8_t testKey[32] = {1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,
                                 17,18,19,20,21,22,23,24,25,26,27,28,29,30,31,32};
    assert(CGEnrollmentFrame::encode(challenge,wire,sizeof(wire),written));
    uint8_t proofWire[CGEnrollmentFrame::kFrameSize]; size_t proofLength=0;
    CGNodeEnrollment::FailureReason failure=CGNodeEnrollment::kNoFailure;
    assert(CGNodeEnrollment::makeProofResponse(wire,written,challenge.deviceId,challenge.masterId,
        testKey,1,proofWire,sizeof(proofWire),proofLength,&failure));
    assert(failure==CGNodeEnrollment::kNoFailure && proofLength==CGEnrollmentFrame::kFrameSize);
    assert(CGEnrollmentFrame::decode(proofWire,proofLength,decoded));
    assert(decoded.type==CGEnrollmentFrame::kProof);
    assert(!CGNodeEnrollment::makeProofResponse(wire,written,challenge.deviceId,challenge.masterId,
        testKey,2,proofWire,sizeof(proofWire),proofLength,&failure));
    assert(failure==CGNodeEnrollment::kKeyVersionMismatch);
    assert(!CGNodeEnrollment::makeProofResponse(wire,written,challenge.deviceId,"CG-MASTER-WRONG",
        testKey,1,proofWire,sizeof(proofWire),proofLength,&failure));
    assert(failure==CGNodeEnrollment::kMasterIdMismatch);
    assert(!CGNodeEnrollment::makeProofResponse(wire,written,"CG-PEND-WRONG",challenge.masterId,
        testKey,1,proofWire,sizeof(proofWire),proofLength,&failure));
    assert(failure==CGNodeEnrollment::kDeviceIdMismatch);
    wire[0]='X';
    assert(!CGEnrollmentFrame::decode(wire,written,decoded));
    assert(!CGNodeEnrollment::makeProofResponse(wire,written,challenge.deviceId,challenge.masterId,
        testKey,1,proofWire,sizeof(proofWire),proofLength,&failure));
    assert(failure==CGNodeEnrollment::kFrameDecodeFailed);

    uint8_t payload[CGEnrollmentCrypto::kPayloadCapacity]; size_t payloadLength=0;
    assert(CGEnrollmentCrypto::buildPayload(challenge.sessionId,challenge.deviceId,
        challenge.masterId,challenge.challenge,payload,payloadLength));
    FILE *f=std::fopen("enrollment-payload.bin","wb"); assert(f);
    assert(std::fwrite(payload,1,payloadLength,f)==payloadLength); std::fclose(f);
    std::printf("Enrollment frame and canonical payload tests passed (%lu bytes)\n",
        static_cast<unsigned long>(payloadLength));
    return 0;
}
