#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "cg/enrollment_frame.h"

namespace CGMasterEnrollmentRelay
{
    struct Pending
    {
        CGEnrollmentFrame::Message challenge{};
        uint8_t mac[6]{};
        uint32_t expiresAtMs = 0;
        bool used = false;
    };

    inline bool expired(uint32_t deadlineMs, uint32_t nowMs)
    {
        return static_cast<int32_t>(deadlineMs - nowMs) <= 0;
    }

    inline bool sameChallenge(const CGEnrollmentFrame::Message &a, const CGEnrollmentFrame::Message &b)
    {
        return strcmp(a.deviceId, b.deviceId) == 0 &&
               strcmp(a.sessionId, b.sessionId) == 0 &&
               strcmp(a.masterId, b.masterId) == 0 &&
               strcmp(a.protocolVersion, b.protocolVersion) == 0 &&
               a.keyVersion == b.keyVersion &&
               memcmp(a.challenge, b.challenge, 32) == 0;
    }

    inline int reserveSlot(Pending *slots, size_t capacity, const char *sessionId, uint32_t nowMs)
    {
        if (!slots || !sessionId)
            return -1;
        int freeSlot = -1;
        for (size_t i = 0; i < capacity; ++i)
        {
            if (slots[i].used && strcmp(slots[i].challenge.sessionId, sessionId) == 0)
                return static_cast<int>(i);
            if ((!slots[i].used || expired(slots[i].expiresAtMs, nowMs)) && freeSlot < 0)
                freeSlot = static_cast<int>(i);
        }
        return freeSlot;
    }

    inline bool remember(Pending *slots, size_t capacity, const CGEnrollmentFrame::Message &challenge,
                         const uint8_t mac[6], uint32_t ttlMs, uint32_t nowMs)
    {
        if (!slots || !mac || challenge.type != CGEnrollmentFrame::kChallenge ||
            ttlMs == 0 || ttlMs > 600000)
            return false;
        const int slot = reserveSlot(slots, capacity, challenge.sessionId, nowMs);
        if (slot < 0)
            return false;

        // A session ID is a one-challenge binding. A retransmission may repeat the
        // exact challenge for the same peer, but must never replace it with a new
        // challenge or move it to another MAC address. Otherwise a delayed proof
        // could be rebound to attacker-controlled session material.
        Pending &pending = slots[slot];
        if (pending.used && !expired(pending.expiresAtMs, nowMs))
        {
            return sameChallenge(pending.challenge, challenge) &&
                   memcmp(pending.mac, mac, 6) == 0;
        }

        pending.challenge = challenge;
        memcpy(pending.mac, mac, 6);
        pending.expiresAtMs = nowMs + ttlMs;
        pending.used = true;
        return true;
    }

    inline bool acceptProof(Pending *slots, size_t capacity, const uint8_t mac[6],
                            const uint8_t *frame, size_t frameLength, uint32_t nowMs,
                            CGEnrollmentFrame::Message &out, bool consume = true)
    {
        if (!slots || !mac || !frame)
            return false;
        CGEnrollmentFrame::Message proof{};
        if (!CGEnrollmentFrame::decode(frame, frameLength, proof) || proof.type != CGEnrollmentFrame::kProof)
            return false;
        for (size_t i = 0; i < capacity; ++i)
        {
            Pending &pending = slots[i];
            if (!pending.used)
                continue;
            if (expired(pending.expiresAtMs, nowMs))
            {
                pending.used = false;
                continue;
            }
            if (memcmp(pending.mac, mac, 6) == 0 && sameChallenge(pending.challenge, proof))
            {
                out = proof;
                if (consume)
                    pending.used = false;
                return true;
            }
        }
        return false;
    }

    inline void consumeSession(Pending *slots, size_t capacity, const char *sessionId)
    {
        if (!slots || !sessionId)
            return;
        for (size_t i = 0; i < capacity; ++i)
            if (slots[i].used && strcmp(slots[i].challenge.sessionId, sessionId) == 0)
                slots[i].used = false;
    }
} // namespace CGMasterEnrollmentRelay
