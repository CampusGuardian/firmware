#pragma once
#include <Arduino.h>

namespace CGProtocol
{
    constexpr uint8_t kProtocolVersion = 1;
    constexpr uint8_t kPacketHeartbeat = 1;
    constexpr uint8_t kPacketTelemetry = 2;
    constexpr uint8_t kPacketAck = 3;
    constexpr size_t kDeviceIdLength = 24;
    constexpr uint8_t kBroadcastMac[6] = {0x00, 0x70, 0x07, 0x3A, 0x4F, 0xC0};

    // Keep this packed, fixed-size structure identical on every supported MCU.
    // This first-stage packet carries heartbeat metadata and three generic values.
    // It is not yet an authenticated enrollment/security contract.
    struct __attribute__((packed)) Packet
    {
        char magic[4]; // "CG18"
        uint8_t protocolVersion;
        uint8_t packetType;
        uint16_t payloadLength; // sizeof(Packet) for protocol v1
        char deviceId[kDeviceIdLength];
        uint32_t sequence;
        uint32_t uptimeMs;
        float value1;
        float value2;
        float value3;
    };

    inline void initializePacket(Packet &packet, uint8_t packetType,
                                 const char *deviceId, uint32_t sequence,
                                 uint32_t uptimeMs)
    {
        memset(&packet, 0, sizeof(packet));
        memcpy(packet.magic, "CG18", 4);
        packet.protocolVersion = kProtocolVersion;
        packet.packetType = packetType;
        packet.payloadLength = static_cast<uint16_t>(sizeof(Packet));
        if (deviceId != nullptr)
        {
            strncpy(packet.deviceId, deviceId, sizeof(packet.deviceId) - 1);
        }
        packet.sequence = sequence;
        packet.uptimeMs = uptimeMs;
    }

    inline bool validatePacket(const uint8_t *data, int length)
    {
        if (data == nullptr || length != static_cast<int>(sizeof(Packet)))
            return false;
        const Packet *packet = reinterpret_cast<const Packet *>(data);
        if (memcmp(packet->magic, "CG18", 4) != 0)
            return false;
        if (packet->protocolVersion != kProtocolVersion)
            return false;
        if (packet->payloadLength != sizeof(Packet))
            return false;
        if (packet->packetType != kPacketHeartbeat && packet->packetType != kPacketTelemetry &&
            packet->packetType != kPacketAck)
            return false;
        if (packet->deviceId[0] == '\0')
            return false;
        if (memchr(packet->deviceId, '\0', sizeof(packet->deviceId)) == nullptr)
            return false;
        return true;
    }
} // namespace CGProtocol
