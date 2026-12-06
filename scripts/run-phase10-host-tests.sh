#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"
CXX="${CXX:-g++}"
TMP_DIR="$(mktemp -d)"
trap 'rm -rf "$TMP_DIR"' EXIT
TESTS=(
  test/identity/test_identity_record.cpp
  test/identity/test_identity_store_rotation.cpp
  test/protocol/test_codec.cpp
  test/enrollment/test_enrollment_frame.cpp
  test/enrollment/test_master_enrollment_relay.cpp
  test/runtime/test_runtime_frame.cpp
  test/water/test_water_sensor_math.cpp
  test/water/test_node_config_store.cpp
)
# Host-side HMAC-SHA256 is self-contained; no OpenSSL/Windows crypto
# development library is required for the unit tests.
for source in "${TESTS[@]}"; do
  name="$(basename "$source" .cpp)"
  "$CXX" -std=c++17 -Wall -Wextra -Werror -Itest/host_stubs -Iinclude "$source" -o "$TMP_DIR/$name"
  "$TMP_DIR/$name"
done
echo "All Phase 10 firmware host tests passed."
