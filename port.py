from pathlib import Path
src=Path('/mnt/data/cg_fw_work/src/slaves/node_transport_esp8266.cpp').read_text()
# Platform-specific headers and radio compatibility layer
src=src.replace('#include <ESP8266WiFi.h>\n#include <WiFiManager.h>\n#include <ArduinoOTA.h>\nextern "C"\n{\n#include <espnow.h>\n#include <user_interface.h>\n}', '''#include <WiFi.h>
#include <ArduinoOTA.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include <esp_idf_version.h>''')
src=src.replace('#include "cg/identity_store.h"', '#include "cg/identity_store.h"\n#include "cg/pairing_gesture.h"')
# insert wrappers after namespace opening
needle='namespace\n{\n'
wrapper='''namespace
{
    uint8_t radioChannel()
    {
        uint8_t primary = 0;
        wifi_second_chan_t secondary = WIFI_SECOND_CHAN_NONE;
        return esp_wifi_get_channel(&primary, &secondary) == ESP_OK ? primary : 0;
    }
    bool setRadioChannel(uint8_t channel)
    {
        return esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE) == ESP_OK;
    }
    bool addPeerVerified(const uint8_t *mac, uint8_t channel)
    {
        if (esp_now_is_peer_exist(mac))
        {
            esp_now_del_peer(mac);
            if (esp_now_is_peer_exist(mac)) return false;
        }
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, mac, 6);
        peer.channel = channel;
        peer.ifidx = WIFI_IF_STA;
        peer.encrypt = false;
        return esp_now_add_peer(&peer) == ESP_OK && esp_now_is_peer_exist(mac);
    }
    bool addBroadcastPeer()
    {
        if (esp_now_is_peer_exist(CGProtocol::kBroadcastMac)) return true;
        esp_now_peer_info_t peer{};
        memcpy(peer.peer_addr, CGProtocol::kBroadcastMac, 6);
        peer.channel = 0;
        peer.ifidx = WIFI_IF_STA;
        peer.encrypt = false;
        return esp_now_add_peer(&peer) == ESP_OK || esp_now_is_peer_exist(CGProtocol::kBroadcastMac);
    }
'''
src=src.replace(needle,wrapper,1)
# API calls channel
src=src.replace('wifi_get_channel()', 'radioChannel()').replace('wifi_set_channel(', 'setRadioChannel(')
# callbacks replace legacy callback definitions
start=src.index('    void onDataSent(uint8_t *mac, uint8_t status)')
end=src.index('    void onDataReceived(', start)
src=src[:start]+'''    void handleDataSent(const uint8_t *mac, esp_now_send_status_t status)
    {
        if (status != ESP_NOW_SEND_SUCCESS && mac)
            CGNodeLogger::printf("[WARN]: ESP-NOW TX failed to %02X:%02X:%02X:%02X:%02X:%02X status=%u\\n",
                          mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], static_cast<unsigned>(status));
    }
#if ESP_IDF_VERSION >= ESP_IDF_VERSION_VAL(5, 5, 0)
    void onDataSent(const wifi_tx_info_t *txInfo, esp_now_send_status_t status)
    { handleDataSent(txInfo ? txInfo->des_addr : nullptr, status); }
#else
    void onDataSent(const uint8_t *mac, esp_now_send_status_t status)
    { handleDataSent(mac, status); }
#endif
''' + src[end:]
# recv callback currently legacy signature; rename core and add wrappers before handleProfileCommand
src=src.replace('    void onDataReceived(uint8_t *mac, uint8_t *data, uint8_t len)\n', '    void handleDataReceived(const uint8_t *mac, const uint8_t *data, int len)\n',1)
insert_at=src.index('    bool handleProfileCommand(')
recvwrap='''#if ESP_IDF_VERSION_MAJOR >= 5
    void onDataReceived(const esp_now_recv_info_t *info, const uint8_t *data, int len)
    { handleDataReceived(info ? info->src_addr : nullptr, data, len); }
#else
    void onDataReceived(const uint8_t *mac, const uint8_t *data, int len)
    { handleDataReceived(mac, data, len); }
#endif

'''
src=src[:insert_at]+recvwrap+src[insert_at:]
# peer add block in hello ack: replace legacy delete/add and readback segment
old='''            const int peerExists = esp_now_is_peer_exist(masterMac);
            int peerDeleteResult = 0;
            if (peerExists)
            {
                peerDeleteResult = esp_now_del_peer(masterMac);
                CGNodeLogger::printf("[INFO]: MASTER_PEER_REFRESH_DELETE_RESULT=%d existsAfterDelete=%d\\n",
                              peerDeleteResult, esp_now_is_peer_exist(masterMac));
                if (peerDeleteResult != 0 && esp_now_is_peer_exist(masterMac) != 0)
                {
                    CGNodeLogger::println("[ERROR]: Could not remove stale Master peer; refusing to reuse its configuration");
                    return;
                }
            }
            // The local ESP8266 is a station-mode CONTROLLER. The peer-role field
            // describes the remote peer; for this controller->Master diagnostic,
            // register the ESP32 Master as a SLAVE receiver. The ESP32 side does
            // not implement the legacy ESP8266 role API, so this does not change
            // the Master firmware's ability to send PONGs back to this node.
            const int peerAddResult = esp_now_add_peer(masterMac, ESP_NOW_ROLE_SLAVE, scanChannel, nullptr, 0);
            const int peerExistsAfter = esp_now_is_peer_exist(masterMac);
            const int peerRoleReadback = esp_now_get_peer_role(masterMac);
            const int peerChannelReadback = esp_now_get_peer_channel(masterMac);
            CGNodeLogger::printf("[INFO]: MASTER_PEER_REFRESH_RESULT existsBefore=%d deleteResult=%d addResult=%d channel=%u existsAfter=%d peerRole=%d peerChannel=%d selfRole=%d\\n",
                          peerExists, peerDeleteResult, peerAddResult, scanChannel, peerExistsAfter,
                          peerRoleReadback, peerChannelReadback, esp_now_get_self_role());
            if (peerAddResult != 0 || peerExistsAfter == 0 || peerRoleReadback != ESP_NOW_ROLE_SLAVE ||
                peerChannelReadback != scanChannel)
            {
                CGNodeLogger::println("[ERROR]: Could not add/verify refreshed Master peer role/channel");
                return;
            }
'''
new='''            const int peerExists = esp_now_is_peer_exist(masterMac);
            const bool peerAdded = addPeerVerified(masterMac, scanChannel);
            esp_now_peer_info_t peerReadback{};
            const bool peerRead = esp_now_get_peer(masterMac, &peerReadback) == ESP_OK;
            CGNodeLogger::printf("[INFO]: MASTER_PEER_REFRESH_RESULT existsBefore=%d addVerified=%u channel=%u existsAfter=%d peerRead=%u peerChannel=%u ifidx=%u\\n",
                          peerExists, peerAdded ? 1u : 0u, scanChannel,
                          esp_now_is_peer_exist(masterMac) ? 1 : 0, peerRead ? 1u : 0u,
                          peerRead ? peerReadback.channel : 255u,
                          peerRead ? static_cast<unsigned>(peerReadback.ifidx) : 255u);
            if (!peerAdded || !peerRead || (peerReadback.channel != 0 && peerReadback.channel != scanChannel) ||
                peerReadback.ifidx != WIFI_IF_STA)
            {
                CGNodeLogger::println("[ERROR]: Could not add/verify refreshed Master peer channel/interface");
                return;
            }
'''
if old not in src: print('peer block not found')
src=src.replace(old,new)
# ESP32 espnow send callback send type casts and API uses
src=src.replace('esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),\n                                        frame, static_cast<uint8_t>(frameLength))', 'esp_now_send(CGProtocol::kBroadcastMac, frame, frameLength)')
src=src.replace('esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),\n                                          response, static_cast<uint8_t>(responseLength))', 'esp_now_send(CGProtocol::kBroadcastMac, response, responseLength)')
src=src.replace('esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),\n                                    frame, static_cast<uint8_t>(frameLength))', 'esp_now_send(CGProtocol::kBroadcastMac, frame, frameLength)')
src=src.replace('esp_now_send(masterMac,response,static_cast<uint8_t>(responseLength))', 'esp_now_send(masterMac,response,responseLength)')
src=src.replace('esp_now_send(const_cast<uint8_t *>(CGProtocol::kBroadcastMac),\n                                    frame, static_cast<uint8_t>(frameLength))', 'esp_now_send(CGProtocol::kBroadcastMac, frame, frameLength)')
# int comparisons: esp_now_send returns esp_err_t; compare ESP_OK
src=src.replace('result != 0)', 'result != ESP_OK)').replace('sent == 0)', 'sent == ESP_OK)').replace('sent):', 'sent):')
# setScanChannel etc use bool wrappers already.
# begin radio setup
src=src.replace('''    WiFi.mode(WIFI_STA);
    wifi_set_sleep_type(NONE_SLEEP_T); // Keep ESP8266 radio awake for ESP-NOW.
    CGNodeLogger::printf("[DEBUG]: WIFI_SLEEP_TYPE=NONE resultReadback=%u\\n",
                  static_cast<unsigned>(wifi_get_sleep_type()));''','''    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);
    CGNodeLogger::printf("[DEBUG]: WIFI_SLEEP=DISABLED channel=%u\\n", radioChannel());''')
src=src.replace('''        WiFi.mode(WIFI_STA);
        WiFi.disconnect(false);
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        const bool channelSet = wifi_set_channel(scanChannel);
        delay(10);
        CGNodeLogger::printf("[INFO]: Node radio initialized mode=STA channelSetResult=%u requestedChannel=%u actualChannel=%u\\n",
                      channelSet ? 1u : 0u, scanChannel, wifi_get_channel());''','''        WiFi.mode(WIFI_STA);
        WiFi.disconnect(false, false);
        scanChannel = Config::ESPNOW_SCAN_CHANNEL_MIN;
        const bool channelSet = setRadioChannel(scanChannel);
        delay(10);
        CGNodeLogger::printf("[INFO]: Node radio initialized mode=STA channelSetResult=%u requestedChannel=%u actualChannel=%u\\n",
                      channelSet ? 1u : 0u, scanChannel, radioChannel());''')
# Remove legacy ESP-NOW init role block and replace
start=src.index('    if (esp_now_init() != 0)')
end=src.index('    transportReady = true;', start)
newbegin='''    if (esp_now_init() != ESP_OK)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW init failed");
        return;
    }
    esp_now_register_send_cb(onDataSent);
    if (esp_now_register_recv_cb(onDataReceived) != ESP_OK)
    {
        CGNodeLogger::println("[ERROR]: ESP-NOW RX callback registration failed");
        return;
    }
    if (!addBroadcastPeer())
    {
        CGNodeLogger::println("[ERROR]: Failed to add/verify broadcast peer");
        return;
    }
    CGNodeLogger::printf("[INFO]: BROADCAST_PEER_ADD_RESULT=OK existsAfter=%u\\n",
                  esp_now_is_peer_exist(CGProtocol::kBroadcastMac) ? 1u : 0u);
'''
src=src[:start]+newbegin+src[end:]
# OTA / WiFi channel logging references helper changed
src=src.replace('wifi_get_channel()', 'radioChannel()')
# update board name
src=src.replace('ESP8266 node=%s', 'ESP32 node=%s')
# remove nested duplicate profile init block in transport: main already initializes it; keep no-op
start=src.find('    const CGNodeConfig::Result profileResult = CGProfileManager::begin();')
if start!=-1:
    end=src.index('    if (Config::NODE_OTA_MODE)',start)
    src=src[:start]+'''    if (!CGProfileManager::ready())
    {
        CGNodeLogger::println("[ERROR]: Profile manager was not initialized by board startup");
        return;
    }
    CGNodeLogger::printf("[INFO]: ACTIVE_PROFILE=%s profileStorage=persistent\\n", CGProfile::name(CGProfileManager::current()));

'''+src[end:]
# Correct send return conditions in all relevant code
src=src.replace('if (result != 0)', 'if (result != ESP_OK)').replace('if (sent == 0)', 'if (sent == ESP_OK)')
# `esp_now_send` return assigned int acceptable but logs
# Replace raw `Serial` with logger
src=src.replace('Serial.println("[ERROR]: Provisioning rejected or EEPROM write/read-back failed");','CGNodeLogger::println("[ERROR]: Provisioning rejected or EEPROM write/read-back failed");')
src=src.replace('Serial.printf("[INFO]: PROVISIONING_STORED', 'CGNodeLogger::printf("[INFO]: PROVISIONING_STORED')
# ESP32 family discriminator
src=src.replace('packet.value1 = 1.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3', 'packet.value1 = 2.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3')
Path('/mnt/data/cg_fw_work/src/slaves/node_transport_esp32.cpp').write_text(src)
# C3 same behavioural implementation with family discriminator 3
c3=src.replace('packet.value1 = 2.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3','packet.value1 = 3.0f; // hardware family discriminator: 1=ESP8266, 2=ESP32, 3=ESP32_C3')
c3=c3.replace('ESP32 node=%s', 'ESP32-C3 node=%s')
Path('/mnt/data/cg_fw_work/src/slaves/node_transport_esp32c3supermini.cpp').write_text(c3)
