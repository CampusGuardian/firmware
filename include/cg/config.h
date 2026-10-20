#pragma once
#include <Arduino.h>

#ifndef CG_SCHEMA_VERSION
#define CG_SCHEMA_VERSION 1
#endif
#ifndef CG_FIRMWARE_VERSION
#define CG_FIRMWARE_VERSION "0.1.0"
#endif

namespace cg
{
    static constexpr uint32_t kSerialBaud = 115200;
    static constexpr uint32_t kTelemetryIntervalMs = 5000;
    static constexpr char kSiteId[] = "CAMPUS01";
    static constexpr char kBuildingId[] = "BUILDING01";
    static constexpr char kFloorId[] = "FLOOR01";
}