#include <Arduino.h>
#include "cg/config.h"
#include "cg/node_logger.h"
#include "cg/profile_manager.h"
#include "cg/sensor_manager.h"

void nodeTransportBegin();
void nodeTransportLoop();

void setup()
{
    CGNodeLogger::begin(Config::SERIAL_BAUD_RATE);
    CGNodeLogger::boot("ESP32-C3 SuperMini");

    const auto profileResult = CGProfileManager::begin();
    if (profileResult != CGNodeConfig::Result::Loaded &&
        profileResult != CGNodeConfig::Result::CreatedDefault)
    {
        CGNodeLogger::error("Profile storage invalid/unavailable; sensor startup halted.");
        while (true) delay(1000);
    }
    if (!CGSensorManager::begin(CGProfileManager::current()))
    {
        CGNodeLogger::error("Sensor manager initialization failed.");
        while (true) delay(1000);
    }
    CGNodeLogger::profile(CGProfile::name(CGProfileManager::current()));
    nodeTransportBegin();
}

void loop()
{
    nodeTransportLoop();
    delay(10);
}
