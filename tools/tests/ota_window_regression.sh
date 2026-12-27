#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
touch "$tmp"/{ota_telnet,pi_comms,quad_functions,hall_speed,ArduinoOTA,WiFi,esp_system}.h
g++ -std=c++17 -DSALUS_UART_OTA -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -I"$tmp" -Iinclude tools/tests/ota_window_host.cpp -o "$tmp/test"
"$tmp/test"
echo 'PASS: OTA window, inert I/O'
