#!/usr/bin/env bash
# Opt-in ESPHome native API interoperability check for the HA Assist satellite.
# Requires a C++ compiler, libsodium development files, and Python 3 with venv.
set -euo pipefail

HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
WORK="${HA_SATELLITE_INTEROP_DIR:-$ROOT/build/ha-satellite-interop}"
AIOESPHOMEAPI_VERSION=46.30.0 # Required by Home Assistant 2026.12.2.
NOISE="$ROOT/libraries/MacropadNoise/src"

mkdir -p "$WORK"
cat > "$WORK/harness_config.h" <<'EOF'
#ifndef BOARD_CONFIG_H
#define BOARD_CONFIG_H
#define HAS_HA_ASSIST_SATELLITE 1
#endif
EOF

sources=("$HERE/server.cpp" "$ROOT/src/app/ha_satellite_api.cpp" "$ROOT/src/app/ha_satellite_proto.cpp")
objects=()
for source in "$NOISE"/protocol/*.c "$NOISE"/backend/sodium/*.c; do
    object="$WORK/$(basename "$source" .c).o"
    cc -c -O2 -Wall -I"$NOISE" "$source" -o "$object"
    objects+=("$object")
done
c++ -std=c++17 -O2 -Wall -Wextra -include "$WORK/harness_config.h" -I"$NOISE" \
    "${sources[@]}" "${objects[@]}" -lsodium -o "$WORK/server"

if [ ! -x "$WORK/venv/bin/python" ]; then
    python3 -m venv "$WORK/venv"
fi
"$WORK/venv/bin/pip" install --quiet "aioesphomeapi==$AIOESPHOMEAPI_VERSION"
"$WORK/venv/bin/python" "$HERE/interop.py" "$WORK/server"
