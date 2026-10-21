#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include "cg/config.h"

namespace Telemetry
{
    struct TelemetryIdentity
    {
        const char *deviceId;
        const char *masterId;
        const char *nodeType;
        const char *siteId;
        const char *buildingId;
        const char *floorId;
        const char *locationId;
    };

    inline void writeCommonTelemetry(JsonDocument &doc,
                                     const TelemetryIdentity &id,
                                     uint32_t sequence,
                                     uint32_t uptimeMs)
    {
        doc["schemaVersion"] = Config::SCHEMA_VERSION;
        doc["deviceId"] = id.deviceId;
        doc["masterId"] = id.masterId;
        doc["nodeType"] = id.nodeType;
        doc["siteId"] = id.siteId;
        doc["buildingId"] = id.buildingId;
        doc["floorId"] = id.floorId;
        doc["locationId"] = id.locationId;
        doc["firmwareVersion"] = Config::FIRMWARE_VERSION;
        doc["sequence"] = sequence;
        doc["uptimeMs"] = uptimeMs;
        doc["readings"].to<JsonObject>();
    }
}
