#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace CGProtocol
{
    constexpr uint8_t kProtocolVersion = 1;
    constexpr uint8_t kPacketHeartbeat = 1;
    constexpr uint8_t kPacketTelemetry = 2;
    constexpr uint8_t kPacketHello = 3;
    constexpr uint8_t kPacketHelloAck = 4;
    constexpr uint8_t kPacketAck = 5;
    // Reserved legacy packet IDs. Production firmware does not transmit or process PING/PONG.
    constexpr uint8_t kPacketPing = 6;
    constexpr uint8_t kPacketPong = 7;
    constexpr size_t kDeviceIdLength = 40;
    constexpr size_t kFrameSize = 68;
    constexpr size_t kMaxFrameSize = 250; // Conservative ESP-NOW application-frame ceiling.
    constexpr uint8_t kBroadcastMac[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    constexpr char kMasterDeviceId[] = "CG-MASTER-00001";

    // Logical in-memory representation only. NEVER transmit this struct directly.
    struct Packet
    {
        uint8_t protocolVersion;
        uint8_t packetType;
        char deviceId[kDeviceIdLength];
        uint32_t sequence;
        uint32_t uptimeMs;
        float value1;
        float value2;
        float value3;
    };

    // Wire format v1 (68 bytes), all integer fields little-endian:
    // 0..3 magic "CG01"; 4 version; 5 type; 6..7 total frame length;
    // 8..47 NUL-terminated ASCII device ID, zero padded;
    // 48..51 sequence u32; 52..55 uptimeMs u32;
    // 56..59, 60..63, 64..67 IEEE-754 binary32 bit patterns, little-endian.
    // This codec deliberately avoids native struct layout, alignment and padding.

    namespace Wire
    {
        constexpr size_t kMagicOffset = 0;
        constexpr size_t kVersionOffset = 4;
        constexpr size_t kTypeOffset = 5;
        constexpr size_t kLengthOffset = 6;
        constexpr size_t kDeviceIdOffset = 8;
        constexpr size_t kSequenceOffset = 48;
        constexpr size_t kUptimeOffset = 52;
        constexpr size_t kValue1Offset = 56;
        constexpr size_t kValue2Offset = 60;
        constexpr size_t kValue3Offset = 64;
    }

    inline bool isKnownPacketType(uint8_t type)
    {
        return type == kPacketHeartbeat || type == kPacketTelemetry ||
               type == kPacketHello || type == kPacketHelloAck || type == kPacketAck ||
               type == kPacketPing || type == kPacketPong;
    }

    inline void initializePacket(Packet &packet, uint8_t packetType,
                                 const char *deviceId, uint32_t sequence,
                                 uint32_t uptimeMs)
    {
        memset(&packet, 0, sizeof(packet));
        packet.protocolVersion = kProtocolVersion;
        packet.packetType = packetType;
        if (deviceId != nullptr)
        {
            strncpy(packet.deviceId, deviceId, sizeof(packet.deviceId) - 1);
        }
        packet.sequence = sequence;
        packet.uptimeMs = uptimeMs;
    }

    inline void writeU16LE(uint8_t *out, uint16_t value)
    {
        out[0] = static_cast<uint8_t>(value & 0xFFu);
        out[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
    }

    inline uint16_t readU16LE(const uint8_t *in)
    {
        return static_cast<uint16_t>(in[0]) |
               static_cast<uint16_t>(static_cast<uint16_t>(in[1]) << 8);
    }

    inline void writeU32LE(uint8_t *out, uint32_t value)
    {
        out[0] = static_cast<uint8_t>(value & 0xFFu);
        out[1] = static_cast<uint8_t>((value >> 8) & 0xFFu);
        out[2] = static_cast<uint8_t>((value >> 16) & 0xFFu);
        out[3] = static_cast<uint8_t>((value >> 24) & 0xFFu);
    }

    inline uint32_t readU32LE(const uint8_t *in)
    {
        return static_cast<uint32_t>(in[0]) |
               (static_cast<uint32_t>(in[1]) << 8) |
               (static_cast<uint32_t>(in[2]) << 16) |
               (static_cast<uint32_t>(in[3]) << 24);
    }

    inline void writeFloatLE(uint8_t *out, float value)
    {
        static_assert(sizeof(float) == 4, "Campus Guardian wire format requires 32-bit float");
        uint32_t bits = 0;
        memcpy(&bits, &value, sizeof(bits));
        writeU32LE(out, bits);
    }

    inline float readFloatLE(const uint8_t *in)
    {
        uint32_t bits = readU32LE(in);
        float value = 0.0f;
        memcpy(&value, &bits, sizeof(value));
        return value;
    }

    inline bool encodePacket(const Packet &packet, uint8_t *out,
                             size_t capacity, size_t &written)
    {
        written = 0;
        if (out == nullptr || capacity < kFrameSize)
            return false;
        if (packet.protocolVersion != kProtocolVersion || !isKnownPacketType(packet.packetType))
            return false;
        if (packet.deviceId[0] == '\0' || memchr(packet.deviceId, '\0', kDeviceIdLength) == nullptr)
            return false;

        const char *deviceIdEnd = static_cast<const char *>(memchr(packet.deviceId, '\0', kDeviceIdLength));
        const size_t deviceIdBytes = static_cast<size_t>(deviceIdEnd - packet.deviceId);

        memset(out, 0, kFrameSize);
        memcpy(out + Wire::kMagicOffset, "CG01", 4);
        out[Wire::kVersionOffset] = packet.protocolVersion;
        out[Wire::kTypeOffset] = packet.packetType;
        writeU16LE(out + Wire::kLengthOffset, static_cast<uint16_t>(kFrameSize));
        memcpy(out + Wire::kDeviceIdOffset, packet.deviceId, deviceIdBytes);
        writeU32LE(out + Wire::kSequenceOffset, packet.sequence);
        writeU32LE(out + Wire::kUptimeOffset, packet.uptimeMs);
        writeFloatLE(out + Wire::kValue1Offset, packet.value1);
        writeFloatLE(out + Wire::kValue2Offset, packet.value2);
        writeFloatLE(out + Wire::kValue3Offset, packet.value3);
        written = kFrameSize;
        return true;
    }

    inline bool decodePacket(const uint8_t *data, size_t length, Packet &packet)
    {
        if (data == nullptr || length != kFrameSize || length > kMaxFrameSize)
            return false;
        if (memcmp(data + Wire::kMagicOffset, "CG01", 4) != 0)
            return false;
        if (data[Wire::kVersionOffset] != kProtocolVersion)
            return false;
        if (readU16LE(data + Wire::kLengthOffset) != kFrameSize)
            return false;
        if (!isKnownPacketType(data[Wire::kTypeOffset]))
            return false;
        const uint8_t *deviceId = data + Wire::kDeviceIdOffset;
        const uint8_t *terminator = static_cast<const uint8_t *>(memchr(deviceId, '\0', kDeviceIdLength));
        if (terminator == nullptr || deviceId[0] == '\0')
            return false;
        for (const uint8_t *p = terminator + 1; p < deviceId + kDeviceIdLength; ++p)
        {
            if (*p != 0)
                return false; // Require canonical zero padding.
        }

        Packet decoded{};
        decoded.protocolVersion = data[Wire::kVersionOffset];
        decoded.packetType = data[Wire::kTypeOffset];
        memcpy(decoded.deviceId, data + Wire::kDeviceIdOffset, kDeviceIdLength);
        decoded.deviceId[kDeviceIdLength - 1] = '\0';
        decoded.sequence = readU32LE(data + Wire::kSequenceOffset);
        decoded.uptimeMs = readU32LE(data + Wire::kUptimeOffset);
        decoded.value1 = readFloatLE(data + Wire::kValue1Offset);
        decoded.value2 = readFloatLE(data + Wire::kValue2Offset);
        decoded.value3 = readFloatLE(data + Wire::kValue3Offset);
        packet = decoded;
        return true;
    }

    inline bool validatePacket(const uint8_t *data, int length)
    {
        Packet ignored{};
        return length >= 0 && decodePacket(data, static_cast<size_t>(length), ignored);
    }
} // namespace CGProtocol
