#pragma once

#include <Arduino.h>

namespace CGRoomSensors
{
    constexpr uint32_t kSampleIntervalMs = 5000;

    struct Readings
    {
        // -1.0 means the DHT11 reading was invalid at this sample.
        float temperatureC;
        float humidityPct;
        // Raw ESP8266 ADC counts (nominally 0..1023); not ppm or AQI.
        uint16_t mq135RawAdc;
        bool dhtValid;
        uint32_t sampledAtMs;
    };

    void begin();
    bool readIfDue(Readings &out);
}
