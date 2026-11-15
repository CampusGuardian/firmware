#!/usr/bin/env sh
set -eu
ROOT="$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)"
BIN="${TMPDIR:-/tmp}/cg-identity-store-rotation-test"
g++ -std=c++17 -Wall -Wextra -Werror -I"$ROOT/test/host_stubs" -I"$ROOT/include" \
  "$ROOT/test/identity/test_identity_store_rotation.cpp" -o "$BIN"
"$BIN"
rm -f "$BIN"
echo "Identity-store rotation/recovery host test passed."
