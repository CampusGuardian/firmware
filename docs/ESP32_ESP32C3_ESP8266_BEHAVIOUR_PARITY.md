# ESP32 / ESP32-C3 Behaviour Parity Port

## Source of truth

`src/slaves/node_transport_esp8266.cpp` is the behavioural reference. The ESP32 and ESP32-C3 transport implementations have been rebuilt to follow its state machine and protocol behaviour while using ESP32-family Arduino/ESP-IDF radio APIs.

## Behaviour carried across

- Persistent identity load and fail-closed handling for corrupt/unavailable identity storage.
- Master ID and HELLO sequence validation before pairing.
- Master MAC validation while paired.
- Explicit ESP-NOW channel set/readback and Master peer refresh/readback.
- Paired-channel lock; normal scanning stops while paired.
- Connectivity PING/PONG sequence matching and timeout handling.
- Last-known-channel rediscovery hold before broad channel scanning.
- Authenticated runtime frames, runtime sequence tracking and Master application ACK logs.
- Room telemetry mapping and water-profile authenticated heartbeat behaviour (water measurements remain local until the backend/runtime protocol has typed water fields).
- Provisioning frame receive, deferred EEPROM write/readback, and provisioning ACK.
- Enrollment challenge proof response.
- Persistent ROOM/WATER profile selection and `CGPROFILE|ROOM` / `CGPROFILE|WATER` serial commands.
- Sensor log throttling and the same diagnostic event names.

## Board-specific differences

- ESP32 DevKit V1 advertises hardware family code `2`.
- ESP32-C3 SuperMini advertises hardware family code `3`.
- Both use `esp_now_peer_info_t`, ESP-IDF channel APIs, and the ESP-IDF-version-appropriate ESP-NOW callback signatures.
- Sensor GPIO assignments remain in `include/cg/board_pins.h`; they are not copied from ESP8266 pin labels because the boards have different pin maps.

## Important limitations and validation

- This is a source-level port, not a claim of successful PlatformIO builds or physical-board validation.
- PlatformIO was not available in the preparation environment, so `pio run -e generic_esp32` and `pio run -e generic_esp32c3supermini` were not run.
- Existing host firmware tests were run and passed; they do not compile the ESP32 Arduino/ESP-IDF transport files.
- Validate both targets on the actual installed PlatformIO platform/core versions before flashing. In particular, confirm the ESP-NOW send callback signature against the installed ESP-IDF version.
- ESP-NOW provisioning frames are not encrypted/authenticated at the radio layer in this prototype. CRC is corruption detection, not security.
