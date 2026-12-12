#pragma once
#include <Arduino.h>

// Board-specific sensor pin assignments. Verify these against the exact board
// revision and wiring before powering sensors. Do not connect 5V analog outputs
// directly to ESP32-family ADC pins.
#if defined(ESP8266)
namespace CGBoardPins {
constexpr uint8_t DHT_DATA = D5;       // GPIO14
constexpr uint8_t MQ135_ADC = A0;      // ESP8266 ADC; board input range varies
constexpr uint8_t FLOW_PULSE = D5;     // mutually exclusive ROOM/WATER profile
constexpr uint8_t FLOAT_SWITCH = D6;   // GPIO12
constexpr uint8_t LM393_DO = D7;       // GPIO13
}
#elif defined(CONFIG_IDF_TARGET_ESP32C3)
namespace CGBoardPins {
constexpr uint8_t DHT_DATA = 4;
constexpr uint8_t MQ135_ADC = 0;       // ADC-capable GPIO0 on ESP32-C3
constexpr uint8_t FLOW_PULSE = 5;
constexpr uint8_t FLOAT_SWITCH = 6;
constexpr uint8_t LM393_DO = 7;
}
#else
namespace CGBoardPins {
constexpr uint8_t DHT_DATA = 4;
constexpr uint8_t MQ135_ADC = 34;      // input-only ADC1 pin on ESP32 DevKit V1
constexpr uint8_t FLOW_PULSE = 27;
constexpr uint8_t FLOAT_SWITCH = 26;
constexpr uint8_t LM393_DO = 25;
}
#endif
