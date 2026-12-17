#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."
binary=$(mktemp)
trap 'rm -f "$binary"' EXIT

"${CXX:-g++}" -std=c++17 -Wall -Wextra -Werror -DDIAL_MOSAIC_PREVIEW -Isrc/app \
    extensions/dial-mosaic-clock/dial_mosaic_clock.cpp \
    extensions/dial-mosaic-clock/preview.cpp -o "$binary"
"$binary" --test
