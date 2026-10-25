#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// Persistent local record format: magic[4], schema[1], deviceId[24], checksumLE[4].
// This is integrity/error detection, NOT cryptographic authentication.
namespace CGIdentityRecord {
constexpr size_t kIdLength = 24;
constexpr size_t kRecordSize = 33;
constexpr uint8_t kSchemaVersion = 1;
constexpr uint8_t kMagic[4] = {'C','G','I','D'};

inline uint32_t checksum(const uint8_t *data, size_t length) {
    uint32_t hash = 2166136261u;
    for (size_t i = 0; i < length; ++i) {
        hash ^= data[i];
        hash *= 16777619u;
    }
    return hash;
}
inline void writeU32LE(uint8_t *p, uint32_t v) {
    p[0] = static_cast<uint8_t>(v); p[1] = static_cast<uint8_t>(v >> 8);
    p[2] = static_cast<uint8_t>(v >> 16); p[3] = static_cast<uint8_t>(v >> 24);
}
inline uint32_t readU32LE(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
inline bool validId(const char *id) {
    if (id == nullptr || id[0] == '\0') return false;
    const char *end = static_cast<const char *>(memchr(id, '\0', kIdLength));
    if (end == nullptr) return false;
    for (const char *p = id; p < end; ++p) {
        const char c = *p;
        if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-')) return false;
    }
    return true;
}
inline void encode(const char *id, uint8_t out[kRecordSize]) {
    memset(out, 0, kRecordSize);
    memcpy(out, kMagic, sizeof(kMagic));
    out[4] = kSchemaVersion;
    strncpy(reinterpret_cast<char *>(out + 5), id, kIdLength - 1);
    writeU32LE(out + 29, checksum(out, 29));
}
inline bool decode(const uint8_t in[kRecordSize], char outId[kIdLength]) {
    if (memcmp(in, kMagic, sizeof(kMagic)) != 0 || in[4] != kSchemaVersion) return false;
    if (readU32LE(in + 29) != checksum(in, 29)) return false;
    char id[kIdLength];
    memcpy(id, in + 5, kIdLength);
    if (memchr(id, '\0', kIdLength) == nullptr || !validId(id)) return false;
    memcpy(outId, id, kIdLength);
    outId[kIdLength - 1] = '\0';
    return true;
}
inline bool isErased(const uint8_t in[kRecordSize]) {
    bool allFF = true, allZero = true;
    for (size_t i = 0; i < kRecordSize; ++i) {
        if (in[i] != 0xFF) allFF = false;
        if (in[i] != 0x00) allZero = false;
    }
    return allFF || allZero;
}
} // namespace CGIdentityRecord
