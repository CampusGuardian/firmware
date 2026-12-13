#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cg/enrollment_frame.h"

namespace CGNodeEnrollment {
enum FailureReason : uint8_t {
    kNoFailure = 0,
    kInvalidArguments,
    kFrameDecodeFailed,
    kWrongMessageType,
    kDeviceIdMismatch,
    kKeyVersionMismatch,
    kMasterIdMismatch,
    kProofGenerationFailed,
    kResponseEncodeFailed
};
inline const char *failureName(FailureReason reason) {
    switch (reason) {
        case kInvalidArguments: return "INVALID_ARGUMENTS";
        case kFrameDecodeFailed: return "FRAME_DECODE_FAILED";
        case kWrongMessageType: return "WRONG_MESSAGE_TYPE";
        case kDeviceIdMismatch: return "DEVICE_ID_MISMATCH";
        case kKeyVersionMismatch: return "KEY_VERSION_MISMATCH";
        case kMasterIdMismatch: return "MASTER_ID_MISMATCH";
        case kProofGenerationFailed: return "PROOF_GENERATION_FAILED";
        case kResponseEncodeFailed: return "RESPONSE_ENCODE_FAILED";
        default: return "NONE";
    }
}
inline bool makeProofResponse(const uint8_t *data,size_t length,const char *ownDeviceId,
                              const char *expectedMasterId, const uint8_t deviceKey[32],uint32_t ownKeyVersion,
                              uint8_t *out,size_t capacity,size_t &written, FailureReason *failure = nullptr) {
    written=0;
    auto fail = [failure](FailureReason reason) { if (failure) *failure = reason; return false; };
    if (failure) *failure = kNoFailure;
    if(!deviceKey||!ownDeviceId||!expectedMasterId||!out) return fail(kInvalidArguments);
    CGEnrollmentFrame::Message challenge{};
    if(!CGEnrollmentFrame::decode(data,length,challenge)) return fail(kFrameDecodeFailed);
    if(challenge.type!=CGEnrollmentFrame::kChallenge) return fail(kWrongMessageType);
    if(strcmp(challenge.deviceId,ownDeviceId)!=0) return fail(kDeviceIdMismatch);
    if(challenge.keyVersion!=ownKeyVersion) return fail(kKeyVersionMismatch);
    if(strcmp(challenge.masterId,expectedMasterId)!=0) return fail(kMasterIdMismatch);
    CGEnrollmentFrame::Message response=challenge;
    response.type=CGEnrollmentFrame::kProof;
    if(!CGEnrollmentCrypto::createProof(deviceKey,response.sessionId,response.deviceId,
        response.masterId,response.challenge,response.proof)) return fail(kProofGenerationFailed);
    if(!CGEnrollmentFrame::encode(response,out,capacity,written)) return fail(kResponseEncodeFailed);
    return true;
}
} // namespace CGNodeEnrollment
