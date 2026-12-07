#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "cg/espnow_protocol.h"

static void testRoundTripAndGoldenBytes()
{
    CGProtocol::Packet source{};
    CGProtocol::initializePacket(source, CGProtocol::kPacketTelemetry,
                                 "NODE-A", 0x12345678u, 0x90ABCDEFu);
    source.value1 = 1.0f;
    source.value2 = -2.5f;
    source.value3 = 0.0f;

    uint8_t frame[CGProtocol::kFrameSize] = {};
    size_t written = 0;
    assert(CGProtocol::encodePacket(source, frame, sizeof(frame), written));
    assert(written == 68);
    assert(std::memcmp(frame, "CG01", 4) == 0);
    assert(frame[4] == 1 && frame[5] == CGProtocol::kPacketTelemetry);
    assert(frame[6] == 68 && frame[7] == 0);
    assert(frame[48] == 0x78 && frame[49] == 0x56 && frame[50] == 0x34 && frame[51] == 0x12);
    assert(frame[52] == 0xEF && frame[53] == 0xCD && frame[54] == 0xAB && frame[55] == 0x90);
    assert(frame[56] == 0x00 && frame[57] == 0x00 && frame[58] == 0x80 && frame[59] == 0x3F); // 1.0f
    assert(frame[60] == 0x00 && frame[61] == 0x00 && frame[62] == 0x20 && frame[63] == 0xC0); // -2.5f

    CGProtocol::Packet decoded{};
    assert(CGProtocol::decodePacket(frame, written, decoded));
    assert(decoded.protocolVersion == source.protocolVersion);
    assert(decoded.packetType == source.packetType);
    assert(std::strcmp(decoded.deviceId, "NODE-A") == 0);
    assert(decoded.sequence == source.sequence);
    assert(decoded.uptimeMs == source.uptimeMs);
    assert(decoded.value1 == 1.0f);
    assert(decoded.value2 == -2.5f);
    assert(decoded.value3 == 0.0f);
}

static void testRejectsMalformedFrames()
{
    CGProtocol::Packet source{};
    CGProtocol::initializePacket(source, CGProtocol::kPacketHello, "NODE-B", 7, 9);
    uint8_t frame[CGProtocol::kFrameSize] = {};
    size_t written = 0;
    assert(CGProtocol::encodePacket(source, frame, sizeof(frame), written));
    CGProtocol::Packet decoded{};

    assert(!CGProtocol::decodePacket(nullptr, written, decoded));
    assert(!CGProtocol::decodePacket(frame, written - 1, decoded));
    assert(!CGProtocol::decodePacket(frame, written + 1, decoded));

    uint8_t bad[CGProtocol::kFrameSize];
    std::memcpy(bad, frame, sizeof(bad));
    bad[0] = 'X';
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
    std::memcpy(bad, frame, sizeof(bad));
    bad[4] = 99;
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
    std::memcpy(bad, frame, sizeof(bad));
    bad[5] = 99;
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
    std::memcpy(bad, frame, sizeof(bad));
    bad[6] = 51;
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
    std::memcpy(bad, frame, sizeof(bad));
    std::memset(bad + 8, 'A', CGProtocol::kDeviceIdLength);
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
    std::memcpy(bad, frame, sizeof(bad));
    bad[8 + 7] = 0;
    bad[8 + 8] = 'X';
    assert(!CGProtocol::decodePacket(bad, sizeof(bad), decoded));
}

static void testConnectivityPingPongTypes()
{
    const uint8_t types[] = {CGProtocol::kPacketPing, CGProtocol::kPacketPong};
    for (uint8_t type : types)
    {
        CGProtocol::Packet source{};
        CGProtocol::initializePacket(source, type, "CG-PEND-TEST", 42, 1234);
        uint8_t frame[CGProtocol::kFrameSize] = {};
        size_t written = 0;
        assert(CGProtocol::encodePacket(source, frame, sizeof(frame), written));
        CGProtocol::Packet decoded{};
        assert(CGProtocol::decodePacket(frame, written, decoded));
        assert(decoded.packetType == type);
        assert(decoded.sequence == 42);
        assert(std::strcmp(decoded.deviceId, "CG-PEND-TEST") == 0);
    }
}

static void testEncodeGuards()
{
    CGProtocol::Packet packet{};
    CGProtocol::initializePacket(packet, CGProtocol::kPacketHeartbeat, "NODE-C", 1, 2);
    uint8_t frame[CGProtocol::kFrameSize] = {};
    size_t written = 123;
    assert(!CGProtocol::encodePacket(packet, frame, sizeof(frame) - 1, written));
    assert(written == 0);
    packet.packetType = 0xFE;
    assert(!CGProtocol::encodePacket(packet, frame, sizeof(frame), written));
    packet.packetType = CGProtocol::kPacketHeartbeat;
    packet.protocolVersion = 2;
    assert(!CGProtocol::encodePacket(packet, frame, sizeof(frame), written));
}

int main()
{
    testRoundTripAndGoldenBytes();
    testRejectsMalformedFrames();
    testEncodeGuards();
    testConnectivityPingPongTypes();
    std::puts("PASS: Campus Guardian ESP-NOW codec tests");
    return 0;
}
