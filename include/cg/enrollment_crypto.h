#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(CG_HOST_TEST)
#include <openssl/hmac.h>
#include <openssl/evp.h>
#else
#if defined(ESP8266)
#include <bearssl/bearssl.h>
#else
#include <mbedtls/md.h>
#endif
#endif

namespace CGEnrollmentCrypto
{
    constexpr char kProtocolVersion[] = "CG-ENROLLMENT-HMAC-SHA256-V1";
    constexpr char kDomain[] = "CAMPUS-GUARDIAN-ENROLLMENT-PROOF-V1";
    constexpr size_t kKeyLength = 32;
    constexpr size_t kChallengeLength = 32;
    constexpr size_t kProofLength = 32;
    constexpr size_t kPayloadCapacity = 256;

    inline bool appendField(uint8_t *out, size_t capacity, size_t &offset, const uint8_t *data, size_t length)
    {
        if (length > 0xFFFFFFFFu || offset + 4 + length > capacity)
            return false;
        const uint32_t n = static_cast<uint32_t>(length);
        out[offset++] = static_cast<uint8_t>(n >> 24);
        out[offset++] = static_cast<uint8_t>(n >> 16);
        out[offset++] = static_cast<uint8_t>(n >> 8);
        out[offset++] = static_cast<uint8_t>(n);
        if (length)
            memcpy(out + offset, data, length);
        offset += length;
        return true;
    }
    inline bool appendText(uint8_t *out, size_t cap, size_t &offset, const char *text)
    {
        return text && appendField(out, cap, offset, reinterpret_cast<const uint8_t *>(text), strlen(text));
    }
    inline bool buildPayload(const char *sessionId, const char *deviceId, const char *masterId,
                             const uint8_t challenge[32], uint8_t out[kPayloadCapacity], size_t &written)
    {
        written = 0;
        if (!sessionId || !deviceId || !masterId || !challenge)
            return false;
        size_t offset = 0;
        if (!appendText(out, kPayloadCapacity, offset, kDomain) ||
            !appendText(out, kPayloadCapacity, offset, kProtocolVersion) ||
            !appendText(out, kPayloadCapacity, offset, sessionId) ||
            !appendText(out, kPayloadCapacity, offset, deviceId) ||
            !appendText(out, kPayloadCapacity, offset, masterId) ||
            !appendField(out, kPayloadCapacity, offset, challenge, 32))
            return false;
        written = offset;
        return true;
    }
    inline bool hmacSha256(const uint8_t key[32], const uint8_t *message, size_t length, uint8_t out[32])
    {
        if (!key || !message || !out)
            return false;
#if defined(CG_HOST_TEST)
        unsigned int outputLength = 0;
        return HMAC(EVP_sha256(), key, 32, message, length, out, &outputLength) != nullptr && outputLength == 32;
#elif defined(ESP8266)
        br_hmac_key_context keyCtx;
        br_hmac_key_init(&keyCtx, &br_sha256_vtable, key, 32);
        br_hmac_context ctx;
        br_hmac_init(&ctx, &keyCtx, 0);
        br_hmac_update(&ctx, message, length);
        br_hmac_out(&ctx, out);
        memset(&keyCtx, 0, sizeof(keyCtx));
        memset(&ctx, 0, sizeof(ctx));
        return true;
#else
        const mbedtls_md_info_t *info = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
        if (!info)
            return false;
        return mbedtls_md_hmac(info, key, 32, message, length, out) == 0;
#endif
    }
    inline bool createProof(const uint8_t key[32], const char *sessionId, const char *deviceId,
                            const char *masterId, const uint8_t challenge[32], uint8_t proof[32])
    {
        uint8_t payload[kPayloadCapacity];
        size_t length = 0;
        if (!buildPayload(sessionId, deviceId, masterId, challenge, payload, length))
            return false;
        const bool ok = hmacSha256(key, payload, length, proof);
        memset(payload, 0, sizeof(payload));
        return ok;
    }
} // namespace CGEnrollmentCrypto
