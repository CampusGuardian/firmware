#include <Arduino.h>
#include <WiFi.h>
#include <esp_now.h>

static void onDataReceived(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    Serial.printf("ESP-NOW RX: %d bytes from %02X:%02X:%02X:%02X:%02X:%02X\n", len,
                  info->src_addr[0], info->src_addr[1], info->src_addr[2],
                  info->src_addr[3], info->src_addr[4], info->src_addr[5]);
    // TODO: validate packet framing, schema version, sender enrollment and payload size.
    (void)data;
}

void masterEspNowBegin()
{
    WiFi.mode(WIFI_STA);
    if (esp_now_init() != ESP_OK)
    {
        Serial.println("[ERROR]: ESP-NOW Initialization Failed!");
        return;
    }
    esp_now_register_recv_cb(onDataReceived);
    Serial.println("[INFO]: ESP-NOW Initialized! (receive-only foundation)");
}
