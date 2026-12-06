#include <Arduino.h>
#include "cg/config.h"
#include "cg/room_sensors.h"

void nodeTransportBegin();
void nodeTransportLoop();

void setup()
{
    Serial.begin(Config::SERIAL_BAUD_RATE);
    delay(200);
    Serial.println();
    Serial.println("[INFO]: Campus Guardian ESP8266 sensing node booting");
    CGRoomSensors::begin();
    nodeTransportBegin();
}
void loop()
{
    nodeTransportLoop();
    delay(10);
}
