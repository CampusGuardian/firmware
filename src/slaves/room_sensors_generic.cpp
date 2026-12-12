#include <Arduino.h>
#include <math.h>
#include <DHT.h>
#include "cg/board_pins.h"
#include "cg/node_logger.h"
#include "cg/room_sensors.h"

namespace {
constexpr float kInvalidReading = -1.0f;
DHT dht(CGBoardPins::DHT_DATA, DHT11);
uint32_t lastSampleMs = 0;
bool hasSampled = false;
}
namespace CGRoomSensors {
void begin() {
    dht.begin();
    lastSampleMs = 0;
    hasSampled = false;
    pinMode(CGBoardPins::MQ135_ADC, INPUT);
    CGNodeLogger::printf("[SENSOR] ROOM DHT11 GPIO=%u MQ135 ADC GPIO=%u\n",
                  CGBoardPins::DHT_DATA, CGBoardPins::MQ135_ADC);
    CGNodeLogger::println("[SENSOR] MQ135 value is raw ADC only; it is not ppm or AQI.");
}
bool readIfDue(Readings &out) {
    const uint32_t now = millis();
    if (hasSampled && now - lastSampleMs < kSampleIntervalMs) return false;
    const float t = dht.readTemperature();
    const float h = dht.readHumidity();
    const bool valid = isfinite(t) && isfinite(h) && t >= 0.0f && t <= 50.0f &&
                       h >= 0.0f && h <= 100.0f;
    out.temperatureC = valid ? t : kInvalidReading;
    out.humidityPct = valid ? h : kInvalidReading;
    out.dhtValid = valid;
    out.mq135RawAdc = static_cast<uint16_t>(analogRead(CGBoardPins::MQ135_ADC));
    out.sampledAtMs = now;
    lastSampleMs = now;
    hasSampled = true;
    return true;
}
}
