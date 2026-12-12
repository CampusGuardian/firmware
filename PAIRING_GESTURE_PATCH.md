# Campus Guardian — Stage 1 RST Pairing Gesture Patch

## What this patch implements

- Detects three ESP8266 boots caused by the board's RST button within approximately 10 seconds.
- Uses ESP8266 RTC user memory (not EEPROM) for the short-lived boot sequence marker, avoiding extra flash writes.
- Opens a 60-second in-RAM *intent window* only when the identity store reports the board is unprovisioned / pending-new.
- A provisioned node clears the gesture marker and never enters initial pairing mode through this gesture.
- Leaves the existing EEPROM identity layout, device ID, key, boot counter, Room/Water profile storage, and telemetry code unchanged.

## Critical limitation

This is only the physical-intent trigger. It does **not** implement or authenticate wireless provisioning, does not transfer a key, and does not make MAC-address-based discovery secure. The firmware logs that the window opened, but the provisioning receive path remains disabled. Do not describe this patch as end-to-end auto-enrollment.

A checksum on RTC state detects accidental corruption; it is not cryptographic authentication. RTC timing is approximate and may reset on full power loss. The three-reset gesture should be validated on the actual NodeMCU hardware.

## Test

Run from this directory:

```bash
./scripts/test_pairing_gesture_host.sh
```

The host test covers the three-boot threshold, timeout reset, 32-bit RTC counter wrap, and corrupted RTC state. It does not replace an ESP8266 board build or physical reset-button test.

## Integration notes

The code is called immediately after `CGIdentityStore::begin()` in `src/slaves/node_transport_esp8266.cpp`. It only treats `Unprovisioned` and `CreatedPending` identity states as eligible. Existing provisioned devices retain their identity and normal runtime behavior.
