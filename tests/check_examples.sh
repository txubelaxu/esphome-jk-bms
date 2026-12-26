#!/bin/sh
# Validates every example with the components of this folder.
# Writes test values to the missing secrets.yaml files; existing ones are kept.
# Usage: tests/check_examples.sh [--secrets-only]
set -eu
cd "$(dirname "$0")/.."
# Needs a rewrite for the current modbus_controller (address 0 and register_count are gone)
skip="esp32-jk-pb-modbus-example.yaml"

for dir in . yaml-snippets tests; do
  [ -e "$dir/secrets.yaml" ] && continue
  for name in $(cat ./*.yaml yaml-snippets/*.yaml tests/*.yaml | grep -oE '!secret \w+' | cut -d' ' -f2 | sort -u); do
    case $name in
      mac_*) echo "$name: 'C8:47:8C:E1:E2:AA'" ;;
      *) echo "$name: test-value" ;;
    esac
  done > "$dir/secrets.yaml.tmp"
  mv "$dir/secrets.yaml.tmp" "$dir/secrets.yaml"
done
[ "${1:-}" = "--secrets-only" ] && exit 0

export COMPONENTS="$PWD/components"
grep -lE '^(esphome|<<|packages):' ./*.yaml yaml-snippets/*.yaml tests/*.yaml | grep -vF "$skip" |
  xargs -P 4 -I{} sh -c '
    if out=$(esphome -q -s external_components_source "$COMPONENTS" config "{}" 2>&1); then
      echo "ok      {}"
    else
      echo "FAILED  {}"; echo "$out" | head -40; exit 1
    fi'
