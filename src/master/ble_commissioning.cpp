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
    if(c=='+'||c=='-') return 62;
    if(c=='/'||c=='_') return 63;
    return -1;
}
static bool decodeBase64Json(const std::string &input,std::string &output) {
    output.clear(); uint32_t acc=0; unsigned bits=0; bool padding=false; size_t useful=0;
    for(unsigned char c:input) {
        if(c=='\r'||c=='\n'||c==' '||c=='\t') continue;
        if(c=='=') { padding=true; continue; }
        if(padding) return false;
        const int v=b64StdValue(static_cast<char>(c)); if(v<0) return false;
        ++useful; acc=(acc<<6)|uint32_t(v); bits+=6;
        if(bits>=8) { bits-=8; output.push_back(char((acc>>bits)&0xFF)); }
        if(output.size()>512) return false;
    }
    return useful>0 && useful%4!=1 && !output.empty();
}

// Chunk protocol: CGP1|index|count|base64-fragment. Each BLE write is
// independently acknowledged; the bundle is decoded only after all chunks arrive.
static std::string gProvisionAssembly;
static uint16_t gProvisionChunkCount=0;
static uint16_t gProvisionNextChunk=0;
static uint32_t gProvisionAssemblyStartedMs=0;
static void resetProvisionAssembly() {
    gProvisionAssembly.clear(); gProvisionChunkCount=0; gProvisionNextChunk=0; gProvisionAssemblyStartedMs=0;
}
class ProvisionWriteCallbacks final : public NimBLECharacteristicCallbacks {
    void onWrite(NimBLECharacteristic *characteristic,NimBLEConnInfo &connInfo) override {
        (void)connInfo;
        const std::string packet=characteristic->getValue();
        Serial.printf("[BLE][PROVISION] chunk_write_received bytes=%u\n",static_cast<unsigned>(packet.size()));
        if(packet.rfind("CGP1|",0)!=0) {
            Serial.println("[BLE][PROVISION][ERROR] EXPECTED_CHUNK_FRAME");
            strncpy(gLastProvisioningStatus,"ERROR;EXPECTED_CHUNK_FRAME",sizeof(gLastProvisioningStatus)-1); return;
        }
        const size_t a=packet.find('|',5), b=(a==std::string::npos)?a:packet.find('|',a+1);
        if(a==std::string::npos||b==std::string::npos) {
            strncpy(gLastProvisioningStatus,"ERROR;BAD_CHUNK_HEADER",sizeof(gLastProvisioningStatus)-1); return;
        }
        const int index=atoi(packet.substr(5,a-5).c_str());
        const int count=atoi(packet.substr(a+1,b-a-1).c_str());
        const std::string fragment=packet.substr(b+1);
        if(count<1||count>32||index<0||index>=count||fragment.empty()||fragment.size()>180) {
            Serial.printf("[BLE][PROVISION][ERROR] BAD_CHUNK index=%d count=%d fragmentBytes=%u\n",index,count,static_cast<unsigned>(fragment.size()));
            resetProvisionAssembly(); strncpy(gLastProvisioningStatus,"ERROR;BAD_CHUNK",sizeof(gLastProvisioningStatus)-1); return;
        }
        const uint32_t now=millis();
        if(index==0) { resetProvisionAssembly(); gProvisionChunkCount=static_cast<uint16_t>(count); gProvisionAssemblyStartedMs=now; }
        if(gProvisionChunkCount!=count || gProvisionNextChunk!=index || now-gProvisionAssemblyStartedMs>30000 || gProvisionAssembly.size()+fragment.size()>1024) {
            Serial.printf("[BLE][PROVISION][ERROR] CHUNK_SEQUENCE expected=%u received=%d count=%d\n",gProvisionNextChunk,index,count);
            resetProvisionAssembly(); strncpy(gLastProvisioningStatus,"ERROR;CHUNK_SEQUENCE",sizeof(gLastProvisioningStatus)-1); return;
        }
        gProvisionAssembly += fragment; ++gProvisionNextChunk;
        if(gProvisionNextChunk<count) {
            snprintf(gLastProvisioningStatus,sizeof(gLastProvisioningStatus),"CHUNK_OK;%u/%u",gProvisionNextChunk,gProvisionChunkCount);
            return;
        }
        const std::string encoded=gProvisionAssembly; resetProvisionAssembly();
        Serial.printf("[BLE][PROVISION] all_chunks_received encodedBytes=%u\n",static_cast<unsigned>(encoded.size()));
        std::string json;
        if(!decodeBase64Json(encoded,json)) {
            Serial.printf("[BLE][PROVISION][ERROR] INVALID_BASE64 encodedBytes=%u\n",static_cast<unsigned>(encoded.size()));
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_BASE64",sizeof(gLastProvisioningStatus)-1); return;
        }
        JsonDocument doc;
        if(deserializeJson(doc,json)) {
            Serial.printf("[BLE][PROVISION][ERROR] INVALID_JSON decodedBytes=%u\n",static_cast<unsigned>(json.size()));
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_JSON",sizeof(gLastProvisioningStatus)-1); return;
        }
        const char *format=doc["format"] | "";
        const char *deviceId=doc["deviceId"] | "";
        const char *deviceKey=doc["deviceKey"] | "";
        const uint32_t keyVersion=doc["keyVersion"] | 0u;
        if(strcmp(format,"campus-guardian-device-provisioning/v1")!=0 || !deviceId[0] || strlen(deviceId)>=40 || strlen(deviceKey)!=43 || keyVersion==0) {
            Serial.println("[BLE][PROVISION][ERROR] INVALID_PROVISIONING_BUNDLE");
            strncpy(gLastProvisioningStatus,"ERROR;INVALID_PROVISIONING_BUNDLE",sizeof(gLastProvisioningStatus)-1); return;
        }
        if(!masterEspNowProvisionNode(deviceId,deviceKey,keyVersion)) {
            char status[128]={0}; masterEspNowGetProvisioningStatus(status,sizeof(status));
            strncpy(gLastProvisioningStatus,status,sizeof(gLastProvisioningStatus)-1); gLastProvisioningStatus[sizeof(gLastProvisioningStatus)-1]=0; return;
        }
        snprintf(gLastProvisioningStatus,sizeof(gLastProvisioningStatus),"NODE_KEY_SENT;%s;WAITING_FOR_EEPROM_ACK",deviceId);
        Serial.printf("[BLE][PROVISION] transfer_queued device=%s keyVersion=%lu (key omitted)\n",deviceId,static_cast<unsigned long>(keyVersion));
    }
};
static ProvisionWriteCallbacks gProvisionCallbacks;

class CampusGuardianServerCallbacks final : public NimBLEServerCallbacks
{
    void onDisconnect(NimBLEServer *server, NimBLEConnInfo &connInfo, int reason) override
    {
        (void)server;
        (void)connInfo;
        Serial.printf("[BLE] Client disconnected reason=%d; restarting commissioning advertising\n", reason);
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
    Serial.printf("[BLE] Commissioning advertising start=%s name=%s service=%s\n",
                  advertisingStarted ? "OK" : "FAILED",
                  Config::MASTER_DEVICE_ID,
                  CG_BLE_SERVICE_UUID);
    Serial.printf("[BLE] Identity=%s state=%s provision=%s\n",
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
            Serial.printf("[BLE] Advertising watchdog restart=%s\n",
                          restarted ? "OK" : "FAILED");
        }
    }
}
