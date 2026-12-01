#!/bin/sh
# Builds CardLink and flashes it to the Tab5 (connected via USB-C).
# Usage: ./flash.sh [serial port]      e.g. ./flash.sh /dev/ttyACM0
# Needs ESP-IDF 5.5: either already sourced (idf.py in PATH) or set IDF_PATH.
set -e
cd "$(dirname "$0")"
if ! command -v idf.py >/dev/null 2>&1; then
    [ -n "$IDF_PATH" ] || { echo "ESP-IDF not found: run '. <esp-idf>/export.sh' or set IDF_PATH."; exit 1; }
    . "$IDF_PATH/export.sh" >/dev/null
fi
PORT=${1:-$(ls /dev/ttyACM* 2>/dev/null | head -1)}
[ -n "$PORT" ] || { echo "Tab5 not found – connect it via USB-C."; exit 1; }
idf.py -p "$PORT" build flash monitor
