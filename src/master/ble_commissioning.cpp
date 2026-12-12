#include <Arduino.h>
#include <NimBLEDevice.h>
#include <Preferences.h>
#include <mbedtls/base64.h>
#include <ArduinoJson.h>
#include "cg/config.h"

// BLE commissioning v2. Prototype-only transfer: use on an isolated demo network.
// Before campus deployment, require authenticated BLE pairing/LE Secure Connections
// and a device-possession challenge before activating the backend credential.
static const char *CG_BLE_SERVICE_UUID = "7b6d0001-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_ID_UUID      = "7b6d0002-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_STATE_UUID   = "7b6d0003-8a2f-4c91-a6d3-5e4f2a1b0001";
static const char *CG_BLE_PROVISION_UUID = "7b6d0004-8a2f-4c91-a6d3-5e4f2a1b0001";
static NimBLECharacteristic *gState = nullptr;
static Preferences gPrefs;

static bool decodeBase64Url(const char *text, uint8_t *out, size_t expected)
{
    if (!text) return false;
    String s(text); s.replace('-', '+'); s.replace('_', '/');
    while (s.length() % 4) s += '=';
    size_t written = 0;
    const int rc = mbedtls_base64_decode(out, expected, &written,
        reinterpret_cast<const unsigned char *>(s.c_str()), s.length());
    return rc == 0 && written == expected;
}

class ProvisionCallbacks final : public NimBLECharacteristicCallbacks
{
    void onWrite(NimBLECharacteristic *characteristic, NimBLEConnInfo &) override
    {
        const std::string raw = characteristic->getValue();
        if (raw.empty() || raw.size() > 512) { gState->setValue("PROVISION_REJECTED;REASON=SIZE"); return; }
        JsonDocument doc;
        if (deserializeJson(doc, raw) != DeserializationError::Ok ||
            String(doc["format"] | "") != "campus-guardian-device-provisioning/v1" ||
            String(doc["deviceId"] | "") != Config::MASTER_DEVICE_ID ||
            String(doc["algorithm"] | "") != "HMAC-SHA-256")
        { gState->setValue("PROVISION_REJECTED;REASON=CONTRACT"); return; }
        const uint32_t version = doc["keyVersion"] | 0;
        const char *keyText = doc["deviceKey"] | "";
        uint8_t key[32] = {0};
        if (version == 0 || !decodeBase64Url(keyText, key, sizeof(key)))
        { memset(key, 0, sizeof(key)); gState->setValue("PROVISION_REJECTED;REASON=KEY"); return; }
        if (!gPrefs.begin("cg-master", false))
        { memset(key, 0, sizeof(key)); gState->setValue("PROVISION_REJECTED;REASON=NVS"); return; }
        const size_t saved = gPrefs.putBytes("deviceKey", key, sizeof(key));
        gPrefs.putUInt("keyVersion", version);
        gPrefs.putString("deviceId", Config::MASTER_DEVICE_ID);
        gPrefs.end();
        memset(key, 0, sizeof(key));
        if (saved != 32) { gState->setValue("PROVISION_REJECTED;REASON=STORE"); return; }
        char state[64]; snprintf(state, sizeof(state), "MASTER_KEY_INSTALLED;KEY_VERSION=%lu", (unsigned long)version);
        gState->setValue(state);
        Serial.printf("[BLE] Master credential stored in NVS; keyVersion=%lu\n", (unsigned long)version);
    }
};

void masterBleBegin()
{
    NimBLEDevice::init(Config::MASTER_DEVICE_ID);
    NimBLEDevice::setDeviceName(Config::MASTER_DEVICE_ID);
    NimBLEServer *server = NimBLEDevice::createServer();
    NimBLEService *service = server->createService(CG_BLE_SERVICE_UUID);
    NimBLECharacteristic *identity = service->createCharacteristic(CG_BLE_ID_UUID, NIMBLE_PROPERTY::READ);
    identity->setValue(Config::MASTER_DEVICE_ID);
    gState = service->createCharacteristic(CG_BLE_STATE_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
    gPrefs.begin("cg-master", true);
    const bool provisioned = gPrefs.getBytesLength("deviceKey") == 32 && gPrefs.getUInt("keyVersion", 0) > 0;
    const uint32_t version = gPrefs.getUInt("keyVersion", 0);
    gPrefs.end();
    if (provisioned) { char state[64]; snprintf(state, sizeof(state), "MASTER_KEY_INSTALLED;KEY_VERSION=%lu", (unsigned long)version); gState->setValue(state); }
    else gState->setValue("BLE_READY;PROVISIONING=AVAILABLE");
    NimBLECharacteristic *provision = service->createCharacteristic(CG_BLE_PROVISION_UUID, NIMBLE_PROPERTY::WRITE | NIMBLE_PROPERTY::WRITE_NR);
    provision->setCallbacks(new ProvisionCallbacks());
    service->start();
    NimBLEAdvertising *advertising = NimBLEDevice::getAdvertising();
    advertising->addServiceUUID(CG_BLE_SERVICE_UUID);
    NimBLEAdvertisementData scanResponseData; scanResponseData.setName(Config::MASTER_DEVICE_ID);
    advertising->setScanResponseData(scanResponseData);
    const bool advertisingStarted = advertising->start();
    Serial.printf("[BLE] Commissioning advertising start=%s name=%s service=%s\n", advertisingStarted ? "OK" : "FAILED", Config::MASTER_DEVICE_ID, CG_BLE_SERVICE_UUID);
    Serial.printf("[BLE] Identity=%s readiness=%s provisioning-write=%s\n", CG_BLE_ID_UUID, CG_BLE_STATE_UUID, CG_BLE_PROVISION_UUID);
}
