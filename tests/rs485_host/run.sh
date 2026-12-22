#!/bin/sh
# Host test of the JK RS485 components (no ESP32 and no BMS needed).
# Usage: tests/rs485_host/run.sh [path to components/]
set -eu
here=$(cd "$(dirname "$0")" && pwd)
comp=${1:-$here/../../components}
out=$(mktemp -d); trap 'rm -rf "$out"' EXIT
factor() { sed -nE "s/^ *$1: *\[[^,]+,[^,]+,[^,]+, *([0-9]+),.*/\1/p" "$comp/jk_rs485_bms/number/__init__.py"; }
g++ -std=gnu++20 -g -fsanitize=address,undefined -w -I"$here/stubs" -I"$comp" \
  "$here/test_rs485.cpp" "$comp"/jk_rs485_sniffer/*.cpp "$comp"/jk_rs485_bms/*.cpp \
  "$comp"/jk_rs485_bms/number/*.cpp "$comp"/jk_rs485_bms/switch/*.cpp -o "$out/t"
"$out/t" "$(factor CONF_SHORT_CIRCUIT_PROTECTION_DELAY)" "$(factor CONF_PRECHARGING_TIME_FROM_DISCHARGE)"
