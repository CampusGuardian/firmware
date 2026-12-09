# Campus Guardian Firmware

PlatformIO firmware workspace for the Campus Guardian Master and sensor nodes.

## Targets

- `master_esp32`: ESP32 DevKit V1 gateway (ESP-NOW + Wi-Fi/MQTT foundation)
- `generic_esp32`: ESP32 DevKit V1 generic node target
- `generic_esp8266`: ESP8266 NodeMCU generic node target


## Requirements

- VS Code
- PlatformIO IDE extension (recommended), or PlatformIO Core CLI
- USB data cables and the correct USB/UART driver for each board

PlatformIO installs the target platforms and declared libraries on the first build. ESP-NOW uses the ESP platform's native SDK APIs and does not require a separate library.

## First commands

```sh
pio project config
pio run -e master_esp32
pio run -e generic_esp32
pio run -e generic_esp8266
```

Upload (replace the port as appropriate):

```sh
pio run -e generic_esp8266 -t upload --upload-port COM5
pio device monitor --port COM5 --baud 115200
```

On macOS/Linux, the port is commonly `/dev/ttyUSB0` or `/dev/ttyACM0`.

## Important implementation boundary

This is the initial compiling-oriented scaffold, not a finished field firmware release. Sensor pin assignments and sensor models must be confirmed against the approved BOM and wiring plan before enabling physical drivers. Wi-Fi credentials, MQTT broker settings, ESP-NOW pairing/security, node identity provisioning, and the final shared discovery/configuration protocol are deliberately not hard-coded yet.

Do not commit credentials. Copy `include/cg/secrets.example.h` to `include/cg/secrets.h` for local credentials. The real `include/cg/secrets.h` and `.env` files are excluded from distributable archives. Alternatively, use PlatformIO build flags / CI secrets.


## Hour 4 — Water sensor bench integration

A dedicated `water_sensor_test_esp8266` PlatformIO environment tests YF-S201 flow pulses, float switch state, and LM393 digital output. See `docs/HOUR4_WATER_SENSOR_INTEGRATION.md`. The default `generic_esp8266` target remains the Hour 3 Room firmware; unified runtime Room/Water profiles are not implemented yet.


## Unified ESP8266 Room/Water profile (Hour 5)

The `generic_esp8266` image supports persistent Room and Water profiles. It defaults to Room on first boot. Use the serial monitor at 115200 baud to send `CGPROFILE|ROOM` or `CGPROFILE|WATER`. See `docs/HOUR5_UNIFIED_NODE_PROFILES.md` for EEPROM layout, telemetry limitations, and validation steps.

Water readings are currently sampled and logged locally. They are not yet forwarded as telemetry because authenticated runtime payload v1 has no typed profile discriminator; the node sends authenticated heartbeats while in Water mode.
\n\n## Hour 6E — ESP8266 Station-role diagnostic\n\nSee `docs/HOUR6E_ESP8266_STATION_ROLE_FIX.md`. The ESP8266 is configured in STA-only mode, so its legacy ESP-NOW self-role is now CONTROLLER rather than COMBO, following Espressif SDK guidance. Host tests pass; embedded builds and hardware validation remain pending.\n
### Hour 6F — ESP8266 Master peer-role diagnostic

The ESP8266 local role remains `CONTROLLER`, while the registered ESP32 Master peer role is changed from `COMBO` to `SLAVE` for a controlled controller-to-receiver unicast test. See `docs/HOUR6F_PEER_ROLE_DIAGNOSTIC.md`. This is a diagnostic candidate; compile and physical validation are required.


## Hour 6I production radio patch

- Master disables ESP32 Wi-Fi power save before ESP-NOW initialization.
- ESP8266 remains awake and scans channels 1–13 to follow the hotspot's actual channel.
- Node-originated PING, enrollment proof, telemetry and heartbeat use broadcast uplink because the tested ESP8266 explicit unicast uplink fails on this hotspot.
- Master responses remain unicast.
- See `docs/HOUR6I_PRODUCTION_RADIO_FIX.md` for evidence, limitations and physical validation steps.

This is a compatibility workaround, not a root-cause fix for ESP8266 unicast.


## Hour 7B — log throttling
The production cleanup was corrected to preserve the full discovery/keepalive/application protocol. HELLO, PING/PONG, runtime telemetry, ACKs, enrollment and recovery remain. Routine success logs are moved to DEBUG, successful TX callbacks are quiet, sensor snapshots are limited to 30 seconds, and keepalive cadence is 10 seconds. See `docs/HOUR7B_LOG_THROTTLING.md`.


## Hour 7C — local demo MQTT
The Master target now has an explicitly enabled prototype-only anonymous plaintext MQTT mode for the isolated Windows hotspot demo. Configure Mosquitto's hotspot listener to allow anonymous clients as documented in `docs/HOUR7C_DEMO_MQTT.md`. This mode must be disabled before campus/public deployment.
