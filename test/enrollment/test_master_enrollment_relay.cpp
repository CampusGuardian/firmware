#define CG_HOST_TEST
#include <cassert>
#include <cstring>
#include <iostream>
#include "cg/master_enrollment_relay.h"

static CGEnrollmentFrame::Message sample(uint8_t type)
{
    CGEnrollmentFrame::Message m{};
    m.type = type;
    m.keyVersion = 3;
    strcpy(m.deviceId, "CG-NODE-001");
    strcpy(m.sessionId, "123e4567-e89b-42d3-a456-426614174000");
    strcpy(m.masterId, "CG-MASTER-001");
    strcpy(m.protocolVersion, CGEnrollmentCrypto::kProtocolVersion);
    for (size_t i = 0; i < 32; ++i)
    {
        m.challenge[i] = static_cast<uint8_t>(i + 1);
        m.proof[i] = static_cast<uint8_t>(0xA0 + i);
    }
    if (type == CGEnrollmentFrame::kChallenge)
        memset(m.proof, 0, 32);
    return m;
}
int main()
{
    CGMasterEnrollmentRelay::Pending slots[2]{};
    const uint8_t mac[6] = {1, 2, 3, 4, 5, 6};
    const uint8_t wrongMac[6] = {6, 5, 4, 3, 2, 1};
    auto challenge = sample(CGEnrollmentFrame::kChallenge);
    assert(CGMasterEnrollmentRelay::remember(slots, 2, challenge, mac, 1500, 1000));
    assert(!CGMasterEnrollmentRelay::remember(slots, 2, challenge, mac, 600001, 1000)); // >600 seconds rejected

    // Same session may be retransmitted only byte-for-byte for the same peer.
    const uint32_t originalExpiry = slots[0].expiresAtMs;
    assert(CGMasterEnrollmentRelay::remember(slots, 2, challenge, mac, 5000, 1200));
    assert(slots[0].expiresAtMs == originalExpiry); // retry cannot extend challenge lifetime
    auto replacement = challenge;
    replacement.challenge[0] ^= 0x01;
    assert(!CGMasterEnrollmentRelay::remember(slots, 2, replacement, mac, 1500, 1200));
    assert(!CGMasterEnrollmentRelay::remember(slots, 2, challenge, wrongMac, 1500, 1200));

    auto proof = sample(CGEnrollmentFrame::kProof);
    uint8_t frame[CGEnrollmentFrame::kFrameSize];
    size_t length = 0;
    assert(CGEnrollmentFrame::encode(proof, frame, sizeof(frame), length));
    CGEnrollmentFrame::Message decoded{};

    assert(!CGMasterEnrollmentRelay::acceptProof(slots, 2, wrongMac, frame, length, 1100, decoded, false));
    assert(!CGMasterEnrollmentRelay::acceptProof(slots, 2, mac, frame, length, 2601, decoded, false));
    assert(slots[0].used == false); // expired entries are invalidated

    assert(CGMasterEnrollmentRelay::remember(slots, 2, challenge, mac, 1500, 1000));
    auto altered = proof;
    altered.challenge[0] ^= 0x55;
    uint8_t alteredFrame[CGEnrollmentFrame::kFrameSize];
    size_t alteredLength = 0;
    assert(CGEnrollmentFrame::encode(altered, alteredFrame, sizeof(alteredFrame), alteredLength));
    assert(!CGMasterEnrollmentRelay::acceptProof(slots, 2, mac, alteredFrame, alteredLength, 1100, decoded, false));

    assert(CGMasterEnrollmentRelay::acceptProof(slots, 2, mac, frame, length, 1100, decoded, false));
    assert(strcmp(decoded.sessionId, challenge.sessionId) == 0);
    assert(slots[0].used);
    CGMasterEnrollmentRelay::consumeSession(slots, 2, decoded.sessionId);
    assert(!slots[0].used);

    uint8_t tampered[CGEnrollmentFrame::kFrameSize];
    memcpy(tampered, frame, sizeof(frame));
    tampered[4] = 99;
    assert(!CGMasterEnrollmentRelay::acceptProof(slots, 2, mac, tampered, sizeof(tampered), 1100, decoded));
    std::cout << "Master enrollment relay tests passed\n";
}
