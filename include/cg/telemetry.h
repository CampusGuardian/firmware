#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>

namespace cg
{
    struct TelemetryIdentity
    {
        const char *deviceId;
        const char *masterId;
        const char *nodeType;
        const char *locationId;
    };

    inline void writeCommonTelemetry(JsonDocument &doc,
                                     const TelemetryIdentity &id,
                                     uint32_t sequence,
                                     uint32_t uptimeMs)
    {
        doc["schemaVersion"] = 1;
        doc["deviceId"] = id.deviceId;
        doc["masterId"] = id.masterId;
        doc["nodeType"] = id.nodeType;
        doc["siteId"] = "CAMPUS01";
        doc["buildingId"] = "BUILDING01";
        doc["floorId"] = "FLOOR01";
        doc["locationId"] = id.locationId;
        doc["firmwareVersion"] = "0.1.0";
        doc["sequence"] = sequence;
        doc["uptimeMs"] = uptimeMs;
        doc["readings"].to<JsonObject>();
    }
}