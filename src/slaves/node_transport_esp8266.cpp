#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <WiFiManager.h>
#include <ArduinoOTA.h>
extern "C"
{
#include <espnow.h>
}
#include <cstring>
#include "cg/config.h"
#include "cg/espnow_protocol.h"

namespace
{
  char deviceId[CGProtocol::kDeviceIdLength] = {0};
  uint8_t masterMac[6] = {0};
  uint32_t sequenceNumber = 0, lastHelloMs = 0, lastSendMs = 0;
  bool paired = false, transportReady = false, otaReady = false;
  constexpr uint32_t kHelloIntervalMs = 15000;

  void makeDeviceId()
  {
    uint8_t mac[6];
    WiFi.macAddress(mac);
    snprintf(deviceId, sizeof(deviceId), "8266-%02X%02X%02X%02X%02X%02X",
             mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
  }
  void sendHello()
  {
    CGProtocol::Packet packet{};
    CGProtocol::initializePacket(packet, CGProtocol::kPacketHello, deviceId, ++sequenceNumber, millis());
    const int result = esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),
                                    reinterpret_cast<uint8_t *>(&packet), sizeof(packet));
    if (result != 0)
      Serial.printf("[WARN]: HELLO send returned %d\n", result);
    lastHelloMs = millis();
  }
  void onDataSent(uint8_t *, uint8_t status)
  {
    if (status != 0)
      Serial.println("[WARN]: ESP-NOW send status FAIL");
  }
  void onDataReceived(uint8_t *mac, uint8_t *data, uint8_t len)
  {
    if (mac == nullptr || !CGProtocol::validatePacket(data, len))
      return;
    const auto *packet = reinterpret_cast<const CGProtocol::Packet *>(data);
    if (packet->packetType == CGProtocol::kPacketHelloAck)
    {
      memcpy(masterMac, mac, sizeof(masterMac));
      if (esp_now_is_peer_exist(masterMac) == 0 &&
          esp_now_add_peer(masterMac, ESP_NOW_ROLE_COMBO, 0, nullptr, 0) != 0)
      {
        Serial.println("[ERROR]: Could not add discovered Master peer");
        return;
      }
      if (!paired)
        Serial.printf("[INFO]: PAIRED with Master %02X:%02X:%02X:%02X:%02X:%02X (%s)\n",
                      masterMac[0], masterMac[1], masterMac[2], masterMac[3], masterMac[4], masterMac[5], packet->deviceId);
      paired = true;
    }
    else if (packet->packetType == CGProtocol::kPacketAck && packet->sequence == sequenceNumber)
    {
      Serial.printf("[INFO]: Application ACK seq=%lu\n", static_cast<unsigned long>(packet->sequence));
    }
  }
}

void nodeTransportBegin()
{
  WiFi.mode(WIFI_STA);
  WiFiManager manager;
  manager.setConfigPortalTimeout(Config::WIFI_PORTAL_TIMEOUT_SECONDS);
  manager.setConnectTimeout(20);
  if (!manager.autoConnect(Config::WIFI_PORTAL_NODE))
  {
    Serial.println("[ERROR]: Wi-Fi provisioning failed; restarting");
    delay(3000);
    ESP.restart();
    return;
  }
  makeDeviceId();
  if (String(Config::OTA_PASSWORD) != "CHANGE_ME_CG_OTA_PASSWORD")
  {
    ArduinoOTA.setHostname(deviceId);
    ArduinoOTA.setPassword(Config::OTA_PASSWORD);
    ArduinoOTA.begin();
    otaReady = true;
  }
  else
    Serial.println("[WARN]: OTA disabled; configure a unique strong password first");
  if (esp_now_init() != 0)
  {
    Serial.println("[ERROR]: ESP-NOW init failed");
    return;
  }
  esp_now_set_self_role(ESP_NOW_ROLE_COMBO);
  esp_now_register_send_cb(onDataSent);
  esp_now_register_recv_cb(onDataReceived);
  if (esp_now_add_peer(const_cast<uint8_t *>(CGProtocol::kBroadcastMac), ESP_NOW_ROLE_COMBO, 0, nullptr, 0) != 0)
  {
    Serial.println("[ERROR]: Failed to add broadcast peer");
    return;
  }
  transportReady = true;
  Serial.printf("[INFO]: ESP8266 node=%s IP=%s channel=%u; discovery starting\n",
                deviceId, WiFi.localIP().toString().c_str(), WiFi.channel());
  sendHello();
}
void nodeTransportLoop()
{
  if (otaReady)
    ArduinoOTA.handle();
  if (!transportReady)
    return;
  const uint32_t now = millis();
  if (now - lastHelloMs >= kHelloIntervalMs)
    sendHello();
  if (!paired || now - lastSendMs < Config::ESPNOW_SEND_INTERVAL_MS)
    return;
  lastSendMs = now;
  CGProtocol::Packet packet{};
  CGProtocol::initializePacket(packet, CGProtocol::kPacketHeartbeat, deviceId, ++sequenceNumber, now);
  const int result = esp_now_send(masterMac, reinterpret_cast<uint8_t *>(&packet), sizeof(packet));
  if (result != 0)
    Serial.printf("[WARN]: Heartbeat send returned %d\n", result);
}
