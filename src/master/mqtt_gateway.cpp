#include <Arduino.h>
#include <WiFi.h>
#include <PubSubClient.h>

// Configure via ignored local secrets / build environment before connecting.
static const char *kWifiSsid = "SET_WIFI_SSID";
static const char *kWifiPassword = "SET_WIFI_PASSWORD";
static const char *kMqttHost = "SET_MQTT_HOST";
static constexpr uint16_t kMqttPort = 1883;
static WiFiClient wifiClient;
static PubSubClient mqttClient(wifiClient);
static uint32_t lastAttemptMs = 0;

void masterMqttBegin()
{
  mqttClient.setServer(kMqttHost, kMqttPort);
  Serial.println("[INFO]: MQTT Gateway configured with placeholders; Set local credentials before use!");
}

void masterMqttLoop()
{
  if (WiFi.status() != WL_CONNECTED && millis() - lastAttemptMs > 10000)
  {
    lastAttemptMs = millis();
    Serial.printf("[INFO]: Connecting to Wi-Fi SSID '%s'...\n", kWifiSsid);
    WiFi.begin(kWifiSsid, kWifiPassword);
  }
  if (WiFi.status() == WL_CONNECTED && !mqttClient.connected())
  {
    // TODO: use a stable device client ID, authenticated broker credentials and reconnect backoff.
    Serial.printf("[INFO]: Wi-Fi Connected! MQTT Broker %s:%u still requires credentials/configuration!\n", kMqttHost, kMqttPort);
  }
  if (mqttClient.connected())
    mqttClient.loop();
}
