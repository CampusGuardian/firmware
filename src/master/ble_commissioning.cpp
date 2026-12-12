#include <Arduino.h>
#include <NimBLEDevice.h>
#include "cg/config.h"
#include <ArduinoJson.h>
#include <string>
#include "cg/master_provisioning.h"

// Nearby commissioning GATT: identity/readiness plus one write-only provisioning characteristic.
// Credential bytes are never logged; this prototype transport is not authenticated end-to-end.
static const char *CG_BLE_SERVICE_UUID = "7b6d0001-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_ID_UUID      = "7b6d0002-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_STATE_UUID   = "7b6d0003-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_PROVISION_UUID= "7b6d0004-8a2f-4c91-a6d3-5e4f2a1b0001";

static NimBLEServer *gBleServer = nullptr;
static NimBLECharacteristic *gStateCharacteristic = nullptr;
static uint32_t gLastAdvertisingCheckMs = 0;
static char gLastProvisioningStatus[128] = "BLE_READY;PROVISIONING=ENABLED";
static int b64StdValue(char c) {
    if(c>='A'&&c<='Z') return c-'A';
    if(c>='a'&&c<='z') return c-'a'+26;
    if(c>='0'&&c<='9') return c-'0'+52;
    if(c=='+') return 62;
    if(c=='/') return 63;
    return -1;
}
static bool decodeBase64Json(const std::string &input,std::string &output) {
    output.clear(); uint32_t acc=0; unsigned bits=0;
    for(char c:input) {
        if(c=='=') break;
        const int v=b64StdValue(c); if(v<0) return false;
        acc=(acc<<6)|uint32_t(v); bits+=6;
        if(bits>=8) { bits-=8; output.push_back(char((acc>>bits)&0xFF)); }
        if(output.size()>512) return false;
    }
    return !output.empty();
}
class ProvisionWriteCallbacks final : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *characteristic,NimBLEConnInfo &connInfo) override {
        (void)connInfo;
        const std::string encoded=characteristic->getValue();
        std::string json;
        if(!decodeBase64Json(encoded,json)) {
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_BASE64",sizeof(gLastProvisioningStatus)-1); return;
        }
        JsonDocument doc;
        if(deserializeJson(doc,json)) {
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_JSON",sizeof(gLastProvisioningStatus)-1); return;
        }
        const char *format=doc["format"] | "";
        const char *deviceId=doc["deviceId"] | "";
        const char *deviceKey=doc["deviceKey"] | "";
        const uint32_t keyVersion=doc["keyVersion"] | 0u;
        if(strcmp(format,"campus-guardian-device-provisioning/v1")!=0 ||
           !deviceId[0] || strlen(deviceId)>=40 || strlen(deviceKey)!=43 || keyVersion==0) {
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_PROVISIONING_BUNDLE",sizeof(gLastProvisioningStatus)-1); return;
        }
        if(!masterEspNowProvisionNode(deviceId,deviceKey,keyVersion)) {
            char status[128]={0}; masterEspNowGetProvisioningStatus(status,sizeof(status));
            strncpy(gLastProvisioningStatus,status,sizeof(gLastProvisioningStatus)-1);
            gLastProvisioningStatus[sizeof(gLastProvisioningStatus)-1]=0; return;
        }
        snprintf(gLastProvisioningStatus,sizeof(gLastProvisioningStatus),
                 "NODE_KEY_SENT;%s;WAITING_FOR_EEPROM_ACK",deviceId);
        Serial.printf("[BLE] Node credential transfer queued for device=%s keyVersion=%lu (key omitted)\\n",
                      deviceId,static_cast<unsigned long>(keyVersion));
    }
};
static ProvisionWriteCallbacks gProvisionCallbacks;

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
    NimBLEDevice::setMTU(247);

    gBleServer = NimBLEDevice::createServer();
    static CampusGuardianServerCallbacks callbacks;
    gBleServer->setCallbacks(&callbacks);

    NimBLEService *service = gBleServer->createService(CG_BLE_SERVICE_UUID);
    NimBLECharacteristic *identity = service->createCharacteristic(
        CG_BLE_ID_UUID, NIMBLE_PROPERTY::READ);
    identity->setValue(Config::MASTER_DEVICE_ID);
    gStateCharacteristic = service->createCharacteristic(
        CG_BLE_STATE_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    gStateCharacteristic->setValue("BLE_READY;PROVISIONING=ENABLED");
    NimBLECharacteristic *provision = service->createCharacteristic(
        CG_BLE_PROVISION_UUID, NIMBLE_PROPERTY::WRITE);
    provision->setCallbacks(&gProvisionCallbacks);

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
    Serial.printf("[BLE] Identity=%s state=%s provision=%s\\n",
                  CG_BLE_ID_UUID, CG_BLE_STATE_UUID, CG_BLE_PROVISION_UUID);
}

// Called frequently from the Master loop. If advertising stopped while no
// phone is connected, restart it so the app can connect even hours after boot.
void masterBleLoop()
{
    const uint32_t now = millis();
    if (now - gLastAdvertisingCheckMs < 2000)
        return;
    gLastAdvertisingCheckMs = now;

    if (gStateCharacteristic) {
        char radioStatus[128]={0};
        if(masterEspNowGetProvisioningStatus(radioStatus,sizeof(radioStatus)) &&
           strncmp(radioStatus,"IDLE",4)!=0) {
            strncpy(gLastProvisioningStatus,radioStatus,sizeof(gLastProvisioningStatus)-1);
            gLastProvisioningStatus[sizeof(gLastProvisioningStatus)-1]=0;
        }
        gStateCharacteristic->setValue(gLastProvisioningStatus);
    }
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
