#!/usr/bin/env python3
"""Write a one-time Campus Guardian provisioningBundle to a node over USB serial.

The input JSON must contain: format, deviceId, deviceKey, keyVersion, algorithm.
The script never prints the device key. Protect/delete the bundle after provisioning.
Requires: python -m pip install pyserial
"""
import argparse
import json
import re
import sys
import time

try:
    import serial
except ImportError:
    print("Missing dependency: install pyserial with `python -m pip install pyserial`.", file=sys.stderr)
    raise SystemExit(2)

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--port", required=True, help="Serial port, e.g. COM5 or /dev/ttyUSB0")
    ap.add_argument("--bundle", required=True, help="Path to one-time provisioningBundle JSON")
    ap.add_argument("--baud", type=int, default=115200)
    args = ap.parse_args()

    with open(args.bundle, "r", encoding="utf-8") as f:
        bundle = json.load(f)
    if bundle.get("format") != "campus-guardian-device-provisioning/v1":
        raise SystemExit("Unsupported provisioning bundle format")
    device_id = bundle.get("deviceId", "")
    key = bundle.get("deviceKey", "")
    version = bundle.get("keyVersion")
    if not re.fullmatch(r"[A-Z0-9-]{1,39}", device_id):
        raise SystemExit("Invalid deviceId")
    if not isinstance(version, int) or version < 1:
        raise SystemExit("Invalid keyVersion")
    if not re.fullmatch(r"[A-Za-z0-9_-]{43}", key):
        raise SystemExit("deviceKey must be canonical base64url for 32 bytes")
    if bundle.get("algorithm") != "HMAC-SHA-256":
        raise SystemExit("Unsupported key algorithm")

    command = f"CGPROV1|{device_id}|{version}|{key}\n".encode("ascii")
    with serial.Serial(args.port, args.baud, timeout=0.5, write_timeout=2) as port:
        time.sleep(2.0)  # allow USB CDC/UART to settle; board may reset on open
        port.reset_input_buffer()
        port.write(command)
        port.flush()
        deadline = time.time() + 15
        expected = f"CGPROV1|OK|{device_id}"
        while time.time() < deadline:
            line = port.readline().decode("ascii", errors="replace").strip()
            if line == expected:
                print(f"Provisioned device {device_id} (key version {version}).")
                print("The device key was not echoed. Securely delete the provisioning bundle.")
                return 0
            if line.startswith("CGPROV1|ERROR|"):
                raise SystemExit("Node rejected provisioning; inspect firmware state and do not retry blindly.")
    raise SystemExit("No provisioning acknowledgement received. Check port, baud, firmware and USB connection.")

if __name__ == "__main__":
    raise SystemExit(main())
