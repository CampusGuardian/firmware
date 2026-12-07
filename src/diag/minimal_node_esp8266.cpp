#include <Arduino.h>
#include <ESP8266WiFi.h>
extern "C" {
#include <espnow.h>
#include <user_interface.h>
}
#include <cstring>

namespace {
constexpr uint8_t kChannel = 6;
uint8_t kMasterMac[6] = {0x8C, 0x4F, 0x00, 0x3A, 0x72, 0xAC};
constexpr uint8_t kBroadcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
constexpr uint32_t kMagic = 0x43474447;
enum : uint8_t { kPing = 1, kPong = 2 };
struct __attribute__((packed)) Frame { uint32_t magic; uint8_t type; uint32_t seq; };
uint32_t seqNo = 0;
uint32_t lastStep = 0;
uint8_t stepNo = 0;
bool ready = false;

void printMac(const uint8_t *m) {
  if (!m) { Serial.print("<null>"); return; }
  char b[18]; snprintf(b, sizeof(b), "%02X:%02X:%02X:%02X:%02X:%02X", m[0],m[1],m[2],m[3],m[4],m[5]); Serial.print(b);
}
void onSent(uint8_t *mac, uint8_t status) {
  Serial.print("[NODE] TX_STATUS="); Serial.print(status == 0 ? "SUCCESS" : "FAIL"); Serial.print(" status="); Serial.print(status); Serial.print(" dst="); printMac(mac); Serial.print(" channel="); Serial.println(wifi_get_channel());
}
void onRecv(uint8_t *mac, uint8_t *data, uint8_t len) {
  Serial.print("[NODE] RX_RAW len="); Serial.print(len); Serial.print(" src="); printMac(mac);
  if (!mac || !data || len != sizeof(Frame)) { Serial.println(" invalid_length"); return; }
  Serial.println();
  Frame f{}; memcpy(&f, data, sizeof(f));
  if (f.magic != kMagic) { Serial.println("[NODE] RX_INVALID_MAGIC"); return; }
  if (f.seq == 0xBEEFu) { Serial.println("[NODE] RX=MASTER_BROADCAST_BEACON"); return; }
  if (f.type != kPong) { Serial.println("[NODE] RX_NON_PONG"); return; }
  Serial.print("[NODE] RX=PONG seq="); Serial.print(f.seq); Serial.print(" src="); printMac(mac); Serial.println();
}
bool setMasterPeer(uint8_t role) {
  if (esp_now_is_peer_exist(kMasterMac)) esp_now_del_peer(kMasterMac);
  int r = esp_now_add_peer(kMasterMac, role, kChannel, nullptr, 0);
  Serial.print("[NODE] PEER_ROLE="); Serial.print(role); Serial.print(" addResult="); Serial.print(r); Serial.print(" readback="); Serial.print(esp_now_get_peer_role(kMasterMac)); Serial.print(" peerChannel="); Serial.println(esp_now_get_peer_channel(kMasterMac));
  return r == 0;
}
void sendTest(const char *label, uint8_t *dst) {
  Frame f{kMagic, kPing, ++seqNo};
  Serial.print("[NODE] SEND mode="); Serial.print(label); Serial.print(" seq="); Serial.print(f.seq); Serial.print(" dst="); printMac(dst); Serial.print(" ch="); Serial.println(wifi_get_channel());
  int r = esp_now_send(dst, reinterpret_cast<uint8_t *>(&f), sizeof(f));
  Serial.print("[NODE] SEND_CALL_RESULT="); Serial.println(r);
}
}

void setup() {
  Serial.begin(115200); delay(500);
  Serial.println("\n[NODE] Campus Guardian minimal ESP-NOW diagnostic");
  WiFi.mode(WIFI_STA); WiFi.disconnect(false); delay(100);
  wifi_set_sleep_type(NONE_SLEEP_T);
  bool ch = wifi_set_channel(kChannel); delay(50);
  Serial.print("[NODE] STA_MAC="); Serial.println(WiFi.macAddress()); Serial.print("[NODE] CHANNEL_SET="); Serial.print(ch); Serial.print(" actual="); Serial.println(wifi_get_channel());
  int r = esp_now_init(); Serial.print("[NODE] ESPNOW_INIT="); Serial.println(r); if (r != 0) return;
  int roleResult = esp_now_set_self_role(ESP_NOW_ROLE_CONTROLLER);
  Serial.print("[NODE] SELF_ROLE_SET="); Serial.print(roleResult); Serial.print(" readback="); Serial.println(esp_now_get_self_role());
  esp_now_register_send_cb(onSent); esp_now_register_recv_cb(onRecv);
  r = esp_now_add_peer(const_cast<uint8_t *>(kBroadcast), ESP_NOW_ROLE_COMBO, kChannel, nullptr, 0);
  Serial.print("[NODE] BROADCAST_PEER_ADD="); Serial.println(r);
  setMasterPeer(ESP_NOW_ROLE_CONTROLLER);
  ready = true;
  lastStep = millis();
}
void loop() {
  if (!ready || millis() - lastStep < 1800) { delay(5); return; }
  lastStep = millis();
  switch (stepNo) {
    case 0: setMasterPeer(ESP_NOW_ROLE_CONTROLLER); sendTest("UNICAST_PEER_CONTROLLER", kMasterMac); break;
    case 1: setMasterPeer(ESP_NOW_ROLE_SLAVE); sendTest("UNICAST_PEER_SLAVE", kMasterMac); break;
    case 2: setMasterPeer(ESP_NOW_ROLE_COMBO); sendTest("UNICAST_PEER_COMBO", kMasterMac); break;
    case 3: sendTest("BROADCAST", const_cast<uint8_t *>(kBroadcast)); break;
    case 4: sendTest("NULL_ALL_PEERS", nullptr); break;
  }
  stepNo = (stepNo + 1) % 5;
}
