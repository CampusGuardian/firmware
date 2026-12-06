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
