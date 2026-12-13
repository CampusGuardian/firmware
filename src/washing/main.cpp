/*
 * Campus Guardian - Washing Machine BLE Demo
 * Board: ESP32 DevKit V1
 * Sensor: MPU6050 (I2C)
 *
 * Wiring:
 * MPU6050 VCC -> ESP32 3V3
 * MPU6050 GND -> ESP32 GND
 * MPU6050 SDA -> GPIO 21
 * MPU6050 SCL -> GPIO 22
 *
 * BLE name: CG-WASH-01
 * Status characteristic sends: RUNNING or STOPPED
 *
 * This is an isolated demo sketch. It does NOT alter Campus Guardian
 * production Master/Slave firmware or communicate with the backend.
 */
#include <Arduino.h>
#include <Wire.h>
#include <BLEDevice.h>
#include <BLEServer.h>
#include <BLEUtils.h>
#include <BLE2902.h>
#include <math.h>

static const char *BLE_NAME = "CG-WASH-01";
static const char *SERVICE_UUID = "cafe0001-7a3b-4c2d-9e1f-1234567890ab";
static const char *STATUS_UUID = "cafe0002-7a3b-4c2d-9e1f-1234567890ab";

static const uint8_t MPU_ADDR = 0x68;
static const float VIBRATION_THRESHOLD_G = 0.025f; // Tune after observing real machine
static const uint32_t SAMPLE_INTERVAL_MS = 20;     // 50 Hz
static const uint32_t WINDOW_MS = 2000;
static const uint32_t PUBLISH_INTERVAL_MS = 5000;

BLECharacteristic *statusCharacteristic = nullptr;
bool clientConnected = false;
bool machineRunning = false;
uint32_t lastSample = 0;
uint32_t windowStarted = 0;
uint32_t lastPublish = 0;
float vibrationSum = 0;
uint16_t vibrationSamples = 0;
uint8_t activeWindows = 0;
uint8_t quietWindows = 0;

class ServerCallbacks : public BLEServerCallbacks
{
  void onConnect(BLEServer *) override { clientConnected = true; }
  void onDisconnect(BLEServer *server) override
  {
    clientConnected = false;
    server->startAdvertising();
  }
};

bool writeMPU(uint8_t reg, uint8_t value)
{
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readAcceleration(float &ax, float &ay, float &az)
{
  Wire.beginTransmission(MPU_ADDR);
  Wire.write(0x3B);
  if (Wire.endTransmission(false) != 0)
    return false;
  if (Wire.requestFrom(MPU_ADDR, (uint8_t)6, (uint8_t)true) != 6)
    return false;
  int16_t x = (Wire.read() << 8) | Wire.read();
  int16_t y = (Wire.read() << 8) | Wire.read();
  int16_t z = (Wire.read() << 8) | Wire.read();
  // MPU6050 default +/-2g range: 16384 LSB per g.
  ax = x / 16384.0f;
  ay = y / 16384.0f;
  az = z / 16384.0f;
  return true;
}

void publishStatus(bool force = false)
{
  static String lastValue = "";
  String value = machineRunning ? "RUNNING" : "STOPPED";
  uint32_t now = millis();
  if (force || value != lastValue || now - lastPublish >= PUBLISH_INTERVAL_MS)
  {
    statusCharacteristic->setValue(value.c_str());
    statusCharacteristic->notify();
    Serial.printf("MACHINE_STATUS=%s\n", value.c_str());
    lastValue = value;
    lastPublish = now;
  }
}

void setup()
{
  Serial.begin(115200);
  Wire.begin(21, 22);
  Wire.setClock(400000);

  BLEDevice::init(BLE_NAME);
  BLEServer *server = BLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  BLEService *service = server->createService(SERVICE_UUID);
  statusCharacteristic = service->createCharacteristic(
      STATUS_UUID,
      BLECharacteristic::PROPERTY_READ | BLECharacteristic::PROPERTY_NOTIFY);
  statusCharacteristic->addDescriptor(new BLE2902());
  statusCharacteristic->setValue("STOPPED");
  service->start();

  BLEAdvertising *advertising = BLEDevice::getAdvertising();
  advertising->addServiceUUID(SERVICE_UUID);
  advertising->setScanResponse(true);
  advertising->start();

  lastSample = millis();
  windowStarted = millis();
  Serial.println("Ready. BLE name: CG-WASH-01");

  // Wake MPU6050 and select +/-2g, 50Hz sample rate.
  if (!writeMPU(0x6B, 0x00))
  {
    Serial.println("ERROR: MPU6050 not found. Check power, GND, SDA/SCL.");
    while (true)
      delay(1000);
  }
  writeMPU(0x1C, 0x00);
  writeMPU(0x19, 0x13); // 1kHz/(1+19) = 50Hz
  delay(100);
}

void loop()
{
  uint32_t now = millis();
  if (now - lastSample >= SAMPLE_INTERVAL_MS)
  {
    lastSample = now;
    float ax, ay, az;
    if (readAcceleration(ax, ay, az))
    {
      // Difference from gravity magnitude acts as a simple vibration score.
      float magnitude = sqrtf(ax * ax + ay * ay + az * az);
      float vibration = fabsf(magnitude - 1.0f);
      vibrationSum += vibration;
      vibrationSamples++;
    }
  }

  if (now - windowStarted >= WINDOW_MS)
  {
    float score = vibrationSamples ? vibrationSum / vibrationSamples : 0.0f;
    bool active = score >= VIBRATION_THRESHOLD_G;
    if (active)
    {
      activeWindows++;
      quietWindows = 0;
    }
    else
    {
      quietWindows++;
      activeWindows = 0;
    }

    bool oldState = machineRunning;
    if (!machineRunning && activeWindows >= 3)
      machineRunning = true;
    if (machineRunning && quietWindows >= 8)
      machineRunning = false;

    Serial.printf("VIBRATION_SCORE=%.4f g STATE=%s\n", score, machineRunning ? "RUNNING" : "STOPPED");
    if (oldState != machineRunning)
      publishStatus(true);

    vibrationSum = 0;
    vibrationSamples = 0;
    windowStarted = now;
  }

  if (now - lastPublish >= PUBLISH_INTERVAL_MS)
    publishStatus(true);
  delay(2);
}
