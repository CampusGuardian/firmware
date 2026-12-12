#include <Arduino.h>
#include "cg/config.h"
#include "cg/node_logger.h"

void nodeTransportBegin();
void nodeTransportLoop();

void setup()
{
    CGNodeLogger::begin(Config::SERIAL_BAUD_RATE);
    delay(200);
    
    CGNodeLogger::boot("ESP8266 NodeMCU");
    nodeTransportBegin();
}
void loop()
{
    nodeTransportLoop();
    delay(10);
}
