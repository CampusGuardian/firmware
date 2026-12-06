#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

printf '\n== Campus Guardian Hour 1 baseline ==\n'
printf '\n[1/3] Host tests\n'
bash scripts/run-phase10-host-tests.sh
bash scripts/test_identity_store_host.sh

printf '\n[2/3] Python utility syntax\n'
# if command -v python3 >/dev/null 2>&1; then
#   PYTHON_CMD=python3
# elif command -v python >/dev/null 2>&1; then
#   PYTHON_CMD=python
# else
#   printf 'SKIPPED: Python 3 is not installed or not on PATH.\n'
#   printf 'Install Python 3 and ensure the python command is available.\n'
#   exit 1
# fi
python -m py_compile scripts/provision_node.py
printf 'Provisioning utility syntax check passed using %s.\n' "python"

printf '\n[3/3] Embedded board builds\n'
if command -v pio >/dev/null 2>&1; then
  pio run -e master_esp32 -e generic_esp8266
elif command -v platformio >/dev/null 2>&1; then
  platformio run -e master_esp32 -e generic_esp8266
else
  printf 'SKIPPED: PlatformIO CLI is not installed.\n'
  printf 'Run locally: pio run -e master_esp32 -e generic_esp8266\n'
fi

rm -f enrollment-payload.bin
printf '\nBaseline checks completed. Review the embedded-build status above.\n'
