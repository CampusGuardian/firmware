#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cg/enrollment_frame.h"

namespace CGNodeEnrollment {
inline bool makeProofResponse(const uint8_t *data,size_t length,const char *ownDeviceId,
                              const uint8_t deviceKey[32],uint32_t ownKeyVersion,
                              uint8_t *out,size_t capacity,size_t &written) {
    written=0;
    if(!deviceKey||!ownDeviceId||!out)return false;
    CGEnrollmentFrame::Message challenge{};
    if(!CGEnrollmentFrame::decode(data,length,challenge)||
       challenge.type!=CGEnrollmentFrame::kChallenge||
       challenge.keyVersion!=ownKeyVersion||
       strcmp(challenge.deviceId,ownDeviceId)!=0) return false;
    CGEnrollmentFrame::Message response=challenge;
    response.type=CGEnrollmentFrame::kProof;
    if(!CGEnrollmentCrypto::createProof(deviceKey,response.sessionId,response.deviceId,
        response.masterId,response.challenge,response.proof)) return false;
    return CGEnrollmentFrame::encode(response,out,capacity,written);
}
} // namespace CGNodeEnrollment
