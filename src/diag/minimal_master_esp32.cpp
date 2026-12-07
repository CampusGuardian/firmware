#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <cstring>
#include "diag_wifi_credentials.h"

namespace {
constexpr uint8_t kChannel = 6;
constexpr uint32_t kWifiJoinTimeoutMs = 20000;
constexpr uint8_t kNodeMac[6] = {0xE0, 0x98, 0x06, 0x91, 0x94, 0xB0};
constexpr uint32_t kMagic = 0x43474447; // "CGDG"
enum : uint8_t { kPing = 1, kPong = 2 };
struct __attribute__((packed)) Frame { uint32_t magic; uint8_t type; uint32_t seq; };

void printMac(const uint8_t *m) {
  if (!m) { Serial.print("<null>"); return; }
  char b[18]; snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0],m[1],m[2],m[3],m[4],m[5]);
  Serial.print(b);
}

void onSent(const uint8_t *mac, esp_now_send_status_t status) {
  Serial.print("[MASTER] TX_STATUS="); Serial.print(status == ESP_NOW_SEND_SUCCESS ? "SUCCESS" : "FAIL");
  Serial.print(" dst="); printMac(mac); Serial.println();
}

void onRecv(const uint8_t *mac, const uint8_t *data, int len) {
  Serial.print("[MASTER] RX len="); Serial.print(len); Serial.print(" src="); printMac(mac);
  if (!data || len != (int)sizeof(Frame)) { Serial.println(" invalid_length"); return; }
  Frame f{}; memcpy(&f, data, sizeof(f));
  if (f.magic != kMagic || f.type != kPing) { Serial.println(" invalid_frame"); return; }
  Serial.print(" type=PING seq="); Serial.println(f.seq);
  Frame pong{kMagic, kPong, f.seq};
  esp_err_t r = esp_now_send(mac, reinterpret_cast<const uint8_t *>(&pong), sizeof(pong));
  Serial.print("[MASTER] PONG_ENQUEUE seq="); Serial.print(f.seq); Serial.print(" result="); Serial.println((int)r);
}
}

void setup() {
  Serial.begin(115200); delay(500);
  Serial.println("\n[MASTER] Campus Guardian minimal ESP-NOW diagnostic");
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
#if CG_DIAG_WIFI_ENABLED
  Serial.print("[MASTER] WIFI_CONNECT ssid="); Serial.println(CG_DIAG_WIFI_SSID);
  WiFi.begin(CG_DIAG_WIFI_SSID, CG_DIAG_WIFI_PASSWORD);
  const uint32_t wifiStart = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - wifiStart < kWifiJoinTimeoutMs) {
    delay(250);
    Serial.print(".");
  }
  Serial.println();
  Serial.print("[MASTER] WIFI_STATUS="); Serial.println((int)WiFi.status());
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("[MASTER] WIFI_IP="); Serial.println(WiFi.localIP());
    Serial.print("[MASTER] WIFI_CHANNEL="); Serial.println(WiFi.channel());
    if (WiFi.channel() != kChannel) {
      Serial.println("[MASTER] ERROR hotspot channel is not diagnostic channel 6; aborting ESP-NOW init");
      return;
    }
  } else {
    Serial.println("[MASTER] ERROR hotspot association failed; aborting ESP-NOW init");
    return;
  }
#else
  WiFi.disconnect(false, true);
  delay(100);
#endif
  // Disable modem power-save: ESP-NOW must remain promptly available while STA is associated.
  esp_err_t ps = esp_wifi_set_ps(WIFI_PS_NONE);
  Serial.print("[MASTER] WIFI_PS_NONE="); Serial.println((int)ps);
  // When associated, the AP owns the channel. Do not force a channel switch.
  esp_err_t ch = ESP_OK;
  if (WiFi.status() != WL_CONNECTED) {
    ch = esp_wifi_set_channel(kChannel, WIFI_SECOND_CHAN_NONE);
  }
  uint8_t primary = 0; wifi_second_chan_t second;
  esp_wifi_get_channel(&primary, &second);
  Serial.print("[MASTER] STA_MAC="); Serial.println(WiFi.macAddress());
  Serial.print("[MASTER] CHANNEL_SET="); Serial.print((int)ch); Serial.print(" actual="); Serial.println(primary);
  esp_err_t r = esp_now_init(); Serial.print("[MASTER] ESPNOW_INIT="); Serial.println((int)r);
  if (r != ESP_OK) return;
  esp_now_register_send_cb(onSent); esp_now_register_recv_cb(onRecv);
  esp_now_peer_info_t p{}; memcpy(p.peer_addr, kNodeMac, 6); p.channel = kChannel; p.ifidx = WIFI_IF_STA; p.encrypt = false;
  r = esp_now_add_peer(&p);
  Serial.print("[MASTER] NODE_PEER_ADD="); Serial.print((int)r); Serial.print(" node="); printMac(kNodeMac); Serial.println();
  Serial.println("[MASTER] READY: waiting for unicast and broadcast frames");
}

void loop() {
  static uint32_t lastBeacon = 0;
  if (millis() - lastBeacon >= 5000) {
    lastBeacon = millis();
    Frame beacon{kMagic, kPong, 0xBEEFu};
    esp_err_t r = esp_now_send(nullptr, reinterpret_cast<const uint8_t *>(&beacon), sizeof(beacon));
    Serial.print("[MASTER] BROADCAST_BEACON enqueue="); Serial.println((int)r);
  }
  delay(10);
}
