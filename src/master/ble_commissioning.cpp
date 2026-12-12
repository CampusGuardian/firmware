#include <Arduino.h>
#include <NimBLEDevice.h>
#include "cg/config.h"

// Phase 1 commissioning GATT contract: identity + readiness only.
// No credentials or provisioning secrets are exposed over this service.
static const char *CG_BLE_SERVICE_UUID = "7b6d0001-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_ID_UUID      = "7b6d0002-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_STATE_UUID   = "7b6d0003-8a2f-4c91-a6d3-5e4f2a1b0001";

static NimBLEServer *gBleServer = nullptr;
static uint32_t gLastAdvertisingCheckMs = 0;

class CampusGuardianServerCallbacks final : public NimBLEServerCallbacks
{
    void onDisconnect(NimBLEServer *server, NimBLEConnInfo &connInfo, int reason) override
    {
        (void)server;
        (void)connInfo;
        Serial.printf("[BLE] Client disconnected reason=%d; restarting commissioning advertising\\n", reason);
        NimBLEDevice::getAdvertising()->start();
    }
};

void masterBleBegin()
{
    NimBLEDevice::init(Config::MASTER_DEVICE_ID);
    NimBLEDevice::setDeviceName(Config::MASTER_DEVICE_ID);

    gBleServer = NimBLEDevice::createServer();
    static CampusGuardianServerCallbacks callbacks;
    gBleServer->setCallbacks(&callbacks);

    NimBLEService *service = gBleServer->createService(CG_BLE_SERVICE_UUID);
    NimBLECharacteristic *identity = service->createCharacteristic(
        CG_BLE_ID_UUID, NIMBLE_PROPERTY::READ);
    identity->setValue(Config::MASTER_DEVICE_ID);
    NimBLECharacteristic *state = service->createCharacteristic(
        CG_BLE_STATE_UUID, NIMBLE_PROPERTY::READ);
    state->setValue("BLE_READY;PROVISIONING=DISABLED");

    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    advertising->addServiceUUID(CG_BLE_SERVICE_UUID);
    NimBLEAdvertisementData scanResponseData;
    scanResponseData.setName(Config::MASTER_DEVICE_ID);
    advertising->setScanResponseData(scanResponseData);

    const bool advertisingStarted = advertising->start();
    gLastAdvertisingCheckMs = millis();
    Serial.printf("[BLE] Commissioning advertising start=%s name=%s service=%s\\n",
                  advertisingStarted ? "OK" : "FAILED",
                  Config::MASTER_DEVICE_ID,
                  CG_BLE_SERVICE_UUID);
    Serial.printf("[BLE] Identity characteristic=%s readiness characteristic=%s\\n",
                  CG_BLE_ID_UUID, CG_BLE_STATE_UUID);
}

// Called frequently from the Master loop. If advertising stopped while no
// phone is connected, restart it so the app can connect even hours after boot.
void masterBleLoop()
{
    const uint32_t now = millis();
    if (now - gLastAdvertisingCheckMs < 2000)
        return;
    gLastAdvertisingCheckMs = now;

    if (gBleServer && gBleServer->getConnectedCount() == 0)
    {
        NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
        if (!advertising->isAdvertising())
        {
            const bool restarted = advertising->start();
            Serial.printf("[BLE] Advertising watchdog restart=%s\\n",
                          restarted ? "OK" : "FAILED");
        }
    }
}
