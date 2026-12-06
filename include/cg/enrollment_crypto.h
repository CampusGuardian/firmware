#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#if defined(CG_HOST_TEST)
// Host tests use a small, self-contained SHA-256/HMAC implementation so they
// build with stock MinGW and do not require OpenSSL or Windows SDK libraries.
#else
#if defined(ESP8266)
#include <bearssl/bearssl.h>
#else
#include <mbedtls/md.h>
#endif
#endif

namespace CGEnrollmentCrypto
{

#if defined(CG_HOST_TEST)
namespace HostSha256
{
    static inline uint32_t rotr(uint32_t x, uint8_t n) { return (x >> n) | (x << (32 - n)); }

    static const uint32_t k[64] = {
        0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
        0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
        0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
        0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
        0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
        0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
        0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
        0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
    };

    struct Context {
        uint32_t state[8];
        uint64_t totalBytes;
        uint8_t block[64];
        size_t used;
    };

    static inline void init(Context &c)
    {
        const uint32_t initial[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                                     0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
        memcpy(c.state, initial, sizeof(initial));
        c.totalBytes = 0;
        c.used = 0;
        memset(c.block, 0, sizeof(c.block));
    }

    static inline void transform(Context &c, const uint8_t block[64])
    {
        uint32_t w[64];
        for (size_t i = 0; i < 16; ++i)
            w[i] = (uint32_t(block[i*4]) << 24) | (uint32_t(block[i*4+1]) << 16) |
                   (uint32_t(block[i*4+2]) << 8) | uint32_t(block[i*4+3]);
        for (size_t i = 16; i < 64; ++i) {
            const uint32_t s0 = rotr(w[i-15],7) ^ rotr(w[i-15],18) ^ (w[i-15] >> 3);
            const uint32_t s1 = rotr(w[i-2],17) ^ rotr(w[i-2],19) ^ (w[i-2] >> 10);
            w[i] = w[i-16] + s0 + w[i-7] + s1;
        }
        uint32_t a=c.state[0], b=c.state[1], cc=c.state[2], d=c.state[3];
        uint32_t e=c.state[4], f=c.state[5], g=c.state[6], h=c.state[7];
        for (size_t i = 0; i < 64; ++i) {
            const uint32_t s1=rotr(e,6)^rotr(e,11)^rotr(e,25);
            const uint32_t ch=(e&f)^(~e&g);
            const uint32_t t1=h+s1+ch+k[i]+w[i];
            const uint32_t s0=rotr(a,2)^rotr(a,13)^rotr(a,22);
            const uint32_t maj=(a&b)^(a&cc)^(b&cc);
            const uint32_t t2=s0+maj;
            h=g; g=f; f=e; e=d+t1; d=cc; cc=b; b=a; a=t1+t2;
        }
        c.state[0]+=a; c.state[1]+=b; c.state[2]+=cc; c.state[3]+=d;
        c.state[4]+=e; c.state[5]+=f; c.state[6]+=g; c.state[7]+=h;
        memset(w, 0, sizeof(w));
    }

    static inline void update(Context &c, const uint8_t *data, size_t length)
    {
        if (!data || length == 0) return;
        c.totalBytes += length;
        while (length) {
            const size_t take = (length < (64 - c.used)) ? length : (64 - c.used);
            memcpy(c.block + c.used, data, take);
            c.used += take; data += take; length -= take;
            if (c.used == 64) { transform(c, c.block); c.used = 0; }
        }
    }

    static inline void finish(Context &c, uint8_t out[32])
    {
        const uint64_t bitLength = c.totalBytes * 8u;
        c.block[c.used++] = 0x80;
        if (c.used > 56) {
            while (c.used < 64) c.block[c.used++] = 0;
            transform(c, c.block);
            c.used = 0;
        }
        while (c.used < 56) c.block[c.used++] = 0;
        for (int i = 7; i >= 0; --i)
            c.block[c.used++] = uint8_t(bitLength >> (i * 8));
        transform(c, c.block);
        for (size_t i = 0; i < 8; ++i) {
            out[i*4] = uint8_t(c.state[i] >> 24);
            out[i*4+1] = uint8_t(c.state[i] >> 16);
            out[i*4+2] = uint8_t(c.state[i] >> 8);
            out[i*4+3] = uint8_t(c.state[i]);
        }
        memset(&c, 0, sizeof(c));
    }
}
#endif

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
        uint8_t normalizedKey[64] = {0};
        // The public API accepts a fixed 32-byte key, shorter than SHA-256's
        // 64-byte HMAC block size.
        memcpy(normalizedKey, key, 32);

        uint8_t innerPad[64], outerPad[64], innerDigest[32];
        for (size_t i = 0; i < 64; ++i) {
            innerPad[i] = uint8_t(normalizedKey[i] ^ 0x36);
            outerPad[i] = uint8_t(normalizedKey[i] ^ 0x5c);
        }
        HostSha256::Context ctx;
        HostSha256::init(ctx);
        HostSha256::update(ctx, innerPad, sizeof(innerPad));
        HostSha256::update(ctx, message, length);
        HostSha256::finish(ctx, innerDigest);
        HostSha256::init(ctx);
        HostSha256::update(ctx, outerPad, sizeof(outerPad));
        HostSha256::update(ctx, innerDigest, sizeof(innerDigest));
        HostSha256::finish(ctx, out);
        memset(normalizedKey, 0, sizeof(normalizedKey));
        memset(innerPad, 0, sizeof(innerPad));
        memset(outerPad, 0, sizeof(outerPad));
        memset(innerDigest, 0, sizeof(innerDigest));
        return true;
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
