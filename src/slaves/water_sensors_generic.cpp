#include <Arduino.h>
#include "cg/board_pins.h"
#include "cg/node_logger.h"
#include "cg/water_sensor_math.h"
#include "cg/water_sensors.h"

namespace {
constexpr bool kFloatActiveLow = true;
constexpr bool kLm393ActiveLow = true;
volatile uint32_t flowPulseCount = 0;
volatile uint32_t totalFlowPulseCount = 0;
uint32_t lastSampleMs = 0;
bool hasSampled = false;
void IRAM_ATTR onFlowPulse() { ++flowPulseCount; ++totalFlowPulseCount; }
}
namespace CGWaterSensors {
void end() {
    detachInterrupt(digitalPinToInterrupt(CGBoardPins::FLOW_PULSE));
    noInterrupts(); flowPulseCount = 0; totalFlowPulseCount = 0; interrupts();
    hasSampled = false;
}
void begin() {
    pinMode(CGBoardPins::FLOW_PULSE, INPUT_PULLUP);
    pinMode(CGBoardPins::FLOAT_SWITCH, INPUT_PULLUP);
    pinMode(CGBoardPins::LM393_DO, INPUT_PULLUP);
    attachInterrupt(digitalPinToInterrupt(CGBoardPins::FLOW_PULSE), onFlowPulse, FALLING);
    noInterrupts(); flowPulseCount = 0; totalFlowPulseCount = 0; interrupts();
    lastSampleMs = millis(); hasSampled = true;
    CGNodeLogger::printf("[WATER] YF-S201 GPIO=%u float GPIO=%u LM393_DO GPIO=%u\n",
                  CGBoardPins::FLOW_PULSE, CGBoardPins::FLOAT_SWITCH, CGBoardPins::LM393_DO);
    CGNodeLogger::println("[WATER] Nominal flow factor 450 pulses/litre; calibrate with measured volume.");
    CGNodeLogger::println("[WATER] Float/LM393 default active-low; verify actual module polarity.");
}
bool readIfDue(Readings &out) {
    const uint32_t now = millis();
    if (!hasSampled) { lastSampleMs = now; hasSampled = true; return false; }
    const uint32_t elapsed = now - lastSampleMs;
    if (elapsed < kSampleIntervalMs) return false;
    uint32_t windowPulses, totalPulses;
    noInterrupts(); windowPulses = flowPulseCount; flowPulseCount = 0;
    totalPulses = totalFlowPulseCount; interrupts();
    const bool floatHigh = digitalRead(CGBoardPins::FLOAT_SWITCH) == HIGH;
    const bool lmHigh = digitalRead(CGBoardPins::LM393_DO) == HIGH;
    out.pulsesInWindow = windowPulses;
    out.totalPulses = totalPulses;
    out.flowLitresPerMinute = CGWaterMath::flowLitresPerMinute(windowPulses, elapsed);
    out.totalLitres = CGWaterMath::totalLitres(totalPulses);
    out.floatRawHigh = floatHigh; out.floatActive = kFloatActiveLow ? !floatHigh : floatHigh;
    out.lm393RawHigh = lmHigh; out.lm393Active = kLm393ActiveLow ? !lmHigh : lmHigh;
    out.sampledAtMs = now; lastSampleMs = now;
    return true;
}
}
