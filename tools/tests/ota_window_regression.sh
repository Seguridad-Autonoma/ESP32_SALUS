#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
touch "$tmp"/{Update,ota_telnet,pi_comms,quad_functions,hall_speed,ArduinoOTA,WiFi,esp_system}.h
for profile in 1 2; do
g++ -std=c++17 -DSALUS_UART_OTA=$profile -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -I"$tmp" -Iinclude tools/tests/ota_window_host.cpp -o "$tmp/test"
"$tmp/test"
echo "PASS: OTA window profile $profile, inert I/O"
done
