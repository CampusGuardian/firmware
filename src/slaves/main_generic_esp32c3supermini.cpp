#include <Arduino.h>
#include "../../include/cg/config.h"

void nodeTransportBegin();
void nodeTransportLoop();

void setup()
{
    Serial.begin(cg::kSerialBaud);
    delay(200);
    Serial.println("[INFO]: Campus Guardian Generic ESP32-C3 SuperMini Node Booting...");
    Serial.println("[INFO]: Uncommissioned until Enrollment and Identity Protocol is Implemented!");
    nodeTransportBegin();
}
void loop()
{
    nodeTransportLoop();
    delay(10);
}