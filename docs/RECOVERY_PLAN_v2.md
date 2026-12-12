# Campus Guardian — Radio and Enrollment Recovery Plan v2

## Source authority
This revision follows the Combined Firmware/Software Implementation Plan Phase 1, the
Firmware Architecture Interface Contract v1.1, and the Frozen System Contract v1.

- Phase 1 requires repeatable ESP8266-to-ESP32 ESP-NOW delivery and resolution of channel,
  packet-loss, reconnect and duplicate behavior before later phases.
- The Master reads its actual Wi-Fi channel. Nodes rediscover after channel changes or Master loss.
- Node wall-clock time may be absent. Expiry must use trusted time, relative expiry or bounded
  command-age; monotonic uptime must not be treated as wall-clock time.

## Evidence from current logs
- Master joined the laptop hotspot and reported channel 11.
- Node reported `CHANNEL_LOCKED channel=12`.
- Node then sent PINGs on channel 12 and timed out.
- Master repeatedly reported NTP unavailable.
These indicate radio-channel recovery and time-base issues, not sensor faults.

## Patch decisions
1. Keep the Master on the actual hotspot channel; no hardcoded channel.
2. Keep node discovery scanning channels 1–13.
3. Reduce scan dwell 450 ms to 250 ms.
4. Reduce stale-link timeout 90 s to 20 s and rediscovery hold 10 s to 1 s.
5. In anonymous local-demo MQTT, derive challenge lifetime from backend `issuedAt` and
   `expiresAtUnixMs`; validate a 1–600 second duration.
6. Enforce the duration with wrap-safe monotonic `millis()` deadlines in the Master.
7. Backend remains authoritative for session expiry and HMAC proof verification.
8. Sensor source and sensor values are unchanged.

## Test order
1. Build `ESP32_MASTER` and `ESP8266_GENERIC_NODE`.
2. Flash Master; record `MASTER_RADIO_READY channel=N`.
3. Power one node. Require `PAIRED ... channel=N` to match the Master channel.
4. Require Master `CONNECTIVITY_PING_RX` and node `CONNECTIVITY_PONG_RX`.
5. Start a fresh Expo enrollment; confirm challenge relay and proof relay.
6. Confirm backend proof acceptance and complete the existing authorized approval/configuration flow.
7. Only then power the other two nodes.

## Delivery semantics
- `TX_STATUS=SUCCESS` is not backend persistence.
- `AUTHENTICATED_*_TELEMETRY_QUEUED` is a local queue event.
- PONG confirms radio round-trip only.
- Backend proof acceptance and ACTIVE state are separate milestones.

## Build status
This is a source patch, not a verified hardware build. Compile with the project's pinned
PlatformIO toolchain before flashing.
