#!/usr/bin/env bash
set -eu
cd "$(dirname "$0")/.."
host=test/steering_diagnostics/host
bin=$(mktemp)
trap 'rm -f "$bin"' EXIT
g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover -DSALUS_STEERING_REVISION=0x37700eb8u -I"$host" -Iinclude src/steering_diagnostics.cpp "$host/test.cpp" -o "$bin"
"$bin"

# Optional cross-repository test. Requires Python with pyserial.
if [[ -n "${1:-}" ]]; then
  g++ -std=c++17 -Wall -Wextra -Werror -fsanitize=undefined -fno-sanitize-recover \
    -DSALUS_STEERING_REVISION=0x37700eb8u -I"$host" -Iinclude \
    src/steering_diagnostics.cpp "$host/observer_pipe.cpp" -o "$bin"
  PYTHONPATH="$1/src/salus_control" python3 "$host/observer_pipe.py" "$bin"
fi
