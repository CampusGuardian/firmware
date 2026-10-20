#include <Arduino.h>
#include "../../include/cg/config.h"

void masterEspNowBegin();
void masterMqttBegin();
void masterMqttLoop();

void setup()
{
    Serial.begin(cg::kSerialBaud);
    delay(200);
    Serial.println("[INFO]: Campus Guardian Master Booting...");
    Serial.printf("Firmware: %s | Schema: %d\n", CG_FIRMWARE_VERSION, CG_SCHEMA_VERSION);
    masterEspNowBegin();
    masterMqttBegin();
}

void loop()
{
    masterMqttLoop();
    delay(10);
}