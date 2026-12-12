# Campus Guardian Radio + Enrollment Recovery v2

Read `docs/RECOVERY_PLAN_v2.md` before flashing.

Changed:
- `include/cg/config.h`
- `include/cg/master_enrollment_relay.h`
- `src/master/espnow.cpp`
- `src/master/mqtt_gateway.cpp`

Sensor source files are unchanged. Keep your local `include/cg/secrets.h`; it is intentionally
excluded. Do not overwrite it.

Build targets: `ESP32_MASTER` and `ESP8266_GENERIC_NODE`.
Build and test one node before powering all three.
