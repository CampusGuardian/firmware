#include <Arduino.h>
#include <NimBLEDevice.h>
#include "cg/config.h"

// Phase 1 commissioning GATT contract: identity + readiness only.
// No credentials or provisioning secrets are exposed over this service.
static const char *CG_BLE_SERVICE_UUID = "7b6d0001-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_ID_UUID      = "7b6d0002-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_STATE_UUID   = "7b6d0003-8a2f-4c91-a6d3-5e4f2a1b0001";

void masterBleBegin()
{
    NimBLEDevice::init(Config::MASTER_DEVICE_ID);
    NimBLEDevice::setDeviceName(Config::MASTER_DEVICE_ID);
    NimBLEServer *server = NimBLEDevice::createServer();
    NimBLEService *service = server->createService(CG_BLE_SERVICE_UUID);
    NimBLECharacteristic *identity = service->createCharacteristic(
        CG_BLE_ID_UUID, NIMBLE_PROPERTY::READ);
    identity->setValue(Config::MASTER_DEVICE_ID);
    NimBLECharacteristic *state = service->createCharacteristic(
        CG_BLE_STATE_UUID, NIMBLE_PROPERTY::READ);
    state->setValue("BLE_READY;PROVISIONING=DISABLED");
    service->start();
    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    // Keep the 128-bit commissioning UUID in the primary advertisement.
    // Put the full device name in scan-response data to stay within the
    // 31-byte legacy advertising payload limit.
    advertising->addServiceUUID(CG_BLE_SERVICE_UUID);
    NimBLEAdvertisementData scanResponseData;
    scanResponseData.setName(Config::MASTER_DEVICE_ID);
    advertising->setScanResponseData(scanResponseData);
    const bool advertisingStarted = advertising->start();
    Serial.printf("[BLE] Commissioning advertising start=%s name=%s service=%s\n",
                  advertisingStarted ? "OK" : "FAILED",
                  Config::MASTER_DEVICE_ID,
                  CG_BLE_SERVICE_UUID);
    Serial.printf("[BLE] Identity characteristic=%s readiness characteristic=%s\n",
                  CG_BLE_ID_UUID, CG_BLE_STATE_UUID);
}
