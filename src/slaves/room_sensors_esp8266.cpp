#include <Arduino.h>
#include <math.h>
#include <DHT.h>
#include "cg/room_sensors.h"

namespace
{
    // Project wiring: DHT11 DATA -> D5/GPIO14, MQ-135 AO -> A0.
    constexpr uint8_t kDhtPin = D5;
    constexpr uint8_t kMq135AnalogPin = A0;
    constexpr float kInvalidReading = -1.0f;

    DHT dht(kDhtPin, DHT11);
    uint32_t lastSampleMs = 0;
    bool hasSampled = false;
}

namespace CGRoomSensors
{
    void begin()
    {
        dht.begin();
        lastSampleMs = 0;
        hasSampled = false;
        Serial.println("[SENSOR] Room sensors initialized: DHT11=D5/GPIO14, MQ135= A0");
        Serial.println("[SENSOR] MQ-135 reports raw ADC only; no calibrated ppm/AQI is calculated");
    }

    bool readIfDue(Readings &out)
    {
        const uint32_t now = millis();
        if (hasSampled && (now - lastSampleMs) < kSampleIntervalMs)
            return false;

        // Read the DHT once per 5 seconds; this is slower than its minimum sampling interval.
        const float temperature = dht.readTemperature();
        const float humidity = dht.readHumidity();
        const bool valid = isfinite(temperature) && isfinite(humidity) &&
                           temperature >= 0.0f && temperature <= 50.0f &&
                           humidity >= 0.0f && humidity <= 100.0f;

        out.temperatureC = valid ? temperature : kInvalidReading;
        out.humidityPct = valid ? humidity : kInvalidReading;
        out.dhtValid = valid;
        out.mq135RawAdc = static_cast<uint16_t>(analogRead(kMq135AnalogPin));
        out.sampledAtMs = now;

        lastSampleMs = now;
        hasSampled = true;
        return true;
    }
}
