#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BIN="${TMPDIR:-/tmp}/cg_pairing_gesture_logic_test"
g++ -std=c++11 -Wall -Wextra -Werror -I"$ROOT/include" "$ROOT/test/pairing_gesture_logic_test.cpp" -o "$BIN"
"$BIN"
echo "PASS: pairing gesture logic host tests"
