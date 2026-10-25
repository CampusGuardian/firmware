#pragma once

// Copy this file to include/cg/secrets.h and edit local values.
// secrets.h is ignored by Git and must never be committed.
namespace CGSecrets {
    constexpr char WIFI_SSID[] = "CHANGE_ME_WIFI_SSID";
    constexpr char WIFI_PASSWORD[] = "CHANGE_ME_WIFI_PASSWORD";

    // Keep empty only when the local broker is intentionally configured
    // without authentication. Prefer a dedicated broker account.
    constexpr char MQTT_USERNAME[] = "";
    constexpr char MQTT_PASSWORD[] = "";

    // Use a unique strong password for local development OTA. OTA is not a
    // production update mechanism and should remain disabled until reviewed.
    constexpr char OTA_PASSWORD[] = "CHANGE_ME_CG_OTA_PASSWORD";
}
