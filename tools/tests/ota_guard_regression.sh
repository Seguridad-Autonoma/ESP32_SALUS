#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
touch "$tmp"/{Arduino,esp_ota_ops,esp_timer,hall_speed,pi_comms,quad_functions}.h
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -I"$tmp" -Iinclude tools/tests/ota_guard_host.cpp -o "$tmp/test"
cases=(same-slot no-slot overlap no-data short-data timer-refused valid serial undefined not-supported new no-backup read-error timer-fail wrap confirm-fail rollback-fail
       hang gap stale released transient armed command hall moving brake ok lost{0..3} bad{0..3})
for scenario in "${cases[@]}"; do "$tmp/test" "$scenario"; done
echo "PASS: ${#cases[@]} OTA supervisor cases (IDF and peripherals simulated)"

g++ -std=c++17 -DSALUS_UART_OTA -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -I"$tmp" -Iinclude tools/tests/ota_guard_host.cpp -o "$tmp/rehearsal"
for scenario in "${cases[@]}"; do "$tmp/rehearsal" "$scenario"; done
echo "PASS: ${#cases[@]} bench-only OTA cases (no trial confirmation)"

g++ -std=c++17 -DSALUS_UART_OTA=2 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
  -I"$tmp" -Iinclude tools/tests/ota_guard_host.cpp -o "$tmp/production"
for scenario in "${cases[@]}"; do "$tmp/production" "$scenario"; done
echo "PASS: ${#cases[@]} UART OTA supervisor cases"
