#pragma once
#include <stdint.h>

namespace CGMasterDiscovery
{
    struct Event
    {
        char deviceId[40];
        uint8_t macAddress[6];
        uint8_t hardware; // 1=ESP8266, 2=ESP32, 3=ESP32_C3
    };
}
