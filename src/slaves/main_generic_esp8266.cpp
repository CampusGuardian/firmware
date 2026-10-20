#include <Arduino.h>

// Generic ESP8266 sensing-node entry point.
// Sensor drivers, identity/configuration management, and the shared
// ESP-NOW protocol will be integrated in subsequent implementation steps.

void setup()
{
    Serial.begin(115200);
    delay(50);
    Serial.println();
    Serial.println("Campus Guardian | generic_esp8266 | firmware 0.1.0");
}

void loop()
{
    // Keep the main loop non-blocking. Node services will be added here.
    delay(10);
}
