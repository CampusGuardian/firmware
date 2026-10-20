# Firmware implementation notes

## Contract decisions to freeze before full implementation

1. Permanent device ID and factory/provisioning source.
2. ESP-NOW packet envelope, max payload, versioning and authentication.
3. Master radio channel policy. ESP-NOW and the Master Wi-Fi interface must use a compatible channel.
4. Enrollment authorization and replay protection; discovery alone must not trust a node.
5. Canonical JSON telemetry and topic: `cg/{siteId}/{floorId}/{nodeType}/{deviceId}/telemetry`.
6. Node heartbeat, stale/offline thresholds, retry policy and sequence handling.
7. Sensor BOM, board revision, pin map, voltage compatibility and calibration model.

## Known constraints

- ESP8266 has tighter RAM/flash constraints than ESP32; keep packets small and avoid unbounded JSON documents.
- Do not connect 5 V sensor outputs directly to ESP8266/ESP32 GPIOs. Confirm signal voltage and interface circuitry.
- ESP-NOW and Wi-Fi channel selection must be designed together for the Master.
- MQTT credentials and Wi-Fi secrets must never be committed.
- Sensor thresholds are not safety-rated controls; prototype alerts must be labeled accordingly.
