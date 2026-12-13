#!/bin/bash
# Builds and runs the hub logic tests on a normal Linux/macOS PC (g++ needed).
# No board or Bluetooth required. Usage: ./run_tests.sh   (add -v for hub log output)
set -e
cd "$(dirname "$0")"
EXTRA=""
[ "$1" = "-v" ] && EXTRA="-DTEST_VERBOSE"
# The hub source is in src/ (v2.4x) or src/targets/nrf52/ (v2.2x)
SRC=../../src/btparahub.cpp
[ -f ../../src/targets/nrf52/btparahub.cpp ] && SRC=../../src/targets/nrf52/btparahub.cpp
g++ -std=c++11 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -g \
  -fsanitize=address,undefined $EXTRA \
  -DHUB_SRC="\"$SRC\"" -I stubs -I ../../src/include test_hub.cpp -o /tmp/test_hub
/tmp/test_hub
