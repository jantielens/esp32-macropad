#!/bin/bash

# ESP32 Build Script
# Compiles the Arduino sketch to board-specific build directories
# Usage: ./build.sh [board-name]
#   - No parameter: Build all configured boards
#   - With board name: Build only that specific board

set -e

# Load common configuration and functions
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
source "$SCRIPT_DIR/config.sh"

# Get arduino-cli path
ARDUINO_CLI=$(find_arduino_cli)

# Parse command line arguments
TARGET_BOARD="$1"
# Optional board profile for build properties (e.g., PSRAM/flash options)
PROFILE="${BOARD_PROFILE:-${PROFILE:-}}"

COMPILE_FLAGS_DOC="$SCRIPT_DIR/docs/compile-time-flags.md"
COMPILE_FLAGS_DOC_HASH=""
if [[ -f "$COMPILE_FLAGS_DOC" ]]; then
    COMPILE_FLAGS_DOC_HASH=$(python3 - "$COMPILE_FLAGS_DOC" <<'PY'
import hashlib
from pathlib import Path
import sys

path = Path(sys.argv[1])
data = path.read_bytes()
print(hashlib.sha256(data).hexdigest())
PY
    )
fi

board_has_display() {
    local board_name="$1"
    local overrides_file="$SCRIPT_DIR/src/boards/$board_name/board_overrides.h"
    _override_defines_display "$overrides_file"
}

# Recursively check an override file — and any base-board override files it
# pulls in via `#include "../<base>/board_overrides.h"` — for an explicit
# `#define HAS_DISPLAY true`. Device-class variant boards (e.g.
# jc4880p433-shutter) inherit HAS_DISPLAY from their base board rather than
# redefining it, so a flat grep of the variant file alone would miss it.
_override_defines_display() {
    local file="$1"

    # Default config has HAS_DISPLAY=false; require explicit override.
    if [[ ! -f "$file" ]]; then
        return 1
    fi

    # Match: #define HAS_DISPLAY true (allow whitespace)
    if grep -qE '^[[:space:]]*#define[[:space:]]+HAS_DISPLAY[[:space:]]+true[[:space:]]*$' "$file"; then
        return 0
    fi

    # Follow base-board inheritance via relative #include of board_overrides.h.
    local dir inc inc_path
    dir="$(dirname "$file")"
    while IFS= read -r inc; do
        inc_path="$(cd "$dir" && realpath -m "$inc" 2>/dev/null)"
        if [[ -n "$inc_path" ]] && _override_defines_display "$inc_path"; then
            return 0
        fi
    done < <(grep -oE '#include[[:space:]]+"[^"]*board_overrides\.h"' "$file" | sed -E 's/.*"([^"]*)".*/\1/')

    return 1
}

# Determine the device-class-specific PROJECT_DISPLAY_NAME for a board,
# mirroring the compile-time registry in src/app/device_class_registry.cpp.
# Detection + brand-prefix mapping live in config.sh
# (device_class_for_board + device_class_brand_prefix).
project_display_name_for_board() {
    local board_name="$1"
    local cls
    cls="$(device_class_for_board "$board_name")"
    local prefix
    prefix="$(device_class_brand_prefix "$cls")"
    if [[ -z "$prefix" ]]; then
        prefix="ESP32 Macropad"
    fi
    echo "$prefix"
}

should_generate_png_assets() {
    local target_board="$1"

    # Only run if assets folder exists.
    if [[ ! -d "$SCRIPT_DIR/assets/png" ]]; then
        return 1
    fi

    # Only run if there is at least one PNG file at the top level.
    if ! find "$SCRIPT_DIR/assets/png" -maxdepth 1 -type f \( -iname '*.png' \) -print -quit | grep -q .; then
        return 1
    fi

    if [[ -n "$target_board" ]]; then
        board_has_display "$target_board"
        return $?
    fi

    # Building all boards: generate if ANY configured board has a display.
    for board_name in "${!FQBN_TARGETS[@]}"; do
        if board_has_display "$board_name"; then
            return 0
        fi
    done

    return 1
}

# ----------------------------------------------------------------------------
# Optional compiler cache (ccache) support
# ----------------------------------------------------------------------------
# When USE_CCACHE=1 and the `ccache` binary is available, prepend ccache to the
# core's C/C++ compile recipes. This caches object files keyed on preprocessed
# source, so unchanged translation units (notably the large ESP32 core and LVGL)
# are not recompiled — even across boards of the same architecture, or after a
# board switch invalidates arduino-cli's own intermediate sketch cache.
#
# Recommended for dedicated build hosts (e.g. a LAN build server). Off by
# default so local and CI behavior are unchanged.
#
# Implementation: rather than hardcode the (version-specific) recipe strings, we
# read the installed core's recipe.{c,cpp}.o.pattern from its platform.txt and
# prepend "ccache " to each. The {compiler.path}/{flags}/... placeholders are
# re-expanded by arduino-cli, so ccache runs as a prefix around the real
# compiler with no PATH manipulation or symlink shims.
#
# Populates the global CCACHE_FLAGS array with --build-property overrides.
CCACHE_FLAGS=()
compute_ccache_flags() {
    local fqbn="$1"
    CCACHE_FLAGS=()

    [[ "${USE_CCACHE:-0}" == "1" ]] || return 0

    if ! command -v ccache >/dev/null 2>&1; then
        echo -e "${YELLOW}USE_CCACHE=1 but 'ccache' is not installed; building without cache.${NC}"
        return 0
    fi

    # Give the cache enough room for multiple ESP32 cores/architectures.
    export CCACHE_MAXSIZE="${CCACHE_MAXSIZE:-10G}"

    # Resolve the platform.txt for this FQBN's core so we prepend ccache to the
    # exact recipes the installed core uses (version-independent).
    local vendor arch rest data_dir platform_txt
    vendor="${fqbn%%:*}"
    rest="${fqbn#*:}"
    arch="${rest%%:*}"
    data_dir="$("$ARDUINO_CLI" config get directories.data 2>/dev/null)"
    if [[ -z "$data_dir" ]]; then
        data_dir="$HOME/.arduino15"
    fi
    platform_txt="$(ls -d "$data_dir/packages/$vendor/hardware/$arch/"*/platform.txt 2>/dev/null | sort -V | tail -n1)"
    if [[ -z "$platform_txt" || ! -f "$platform_txt" ]]; then
        echo -e "${YELLOW}ccache: could not locate platform.txt for $vendor:$arch; building without cache.${NC}"
        return 0
    fi

    local c_recipe cpp_recipe
    c_recipe="$(grep -E '^recipe\.c\.o\.pattern=' "$platform_txt" | head -n1 | cut -d'=' -f2-)"
    cpp_recipe="$(grep -E '^recipe\.cpp\.o\.pattern=' "$platform_txt" | head -n1 | cut -d'=' -f2-)"
    if [[ -z "$c_recipe" || -z "$cpp_recipe" ]]; then
        echo -e "${YELLOW}ccache: could not read compile recipes from platform.txt; building without cache.${NC}"
        return 0
    fi

    CCACHE_FLAGS=(
        --build-property "recipe.c.o.pattern=ccache $c_recipe"
        --build-property "recipe.cpp.o.pattern=ccache $cpp_recipe"
    )
    echo -e "${GREEN}Cache:     ccache enabled (CCACHE_MAXSIZE=$CCACHE_MAXSIZE)${NC}"
}

copy_boot_app0_bin() {
    local fqbn="$1"
    local output_dir="$2"
    local vendor rest arch data_dir boot_app0_bin
    vendor="${fqbn%%:*}"
    rest="${fqbn#*:}"
    arch="${rest%%:*}"
    data_dir="$("$ARDUINO_CLI" config get directories.data 2>/dev/null)"
    if [[ -z "$data_dir" ]]; then
        data_dir="$HOME/.arduino15"
    fi
    boot_app0_bin="$(ls -d "$data_dir/packages/$vendor/hardware/$arch/"*/tools/partitions/boot_app0.bin 2>/dev/null | sort -V | tail -n 1)"
    if [[ -n "$boot_app0_bin" && -f "$boot_app0_bin" ]]; then
        cp "$boot_app0_bin" "$output_dir/boot_app0.bin"
    fi
}

# Build a single board
build_board() {
    local fqbn="$1"
    local board_name="$2"
    local board_build_path="$BUILD_PATH/$board_name"
    local board_override_dir="$SCRIPT_DIR/src/boards/$board_name"
    local board_overrides_file="$board_override_dir/board_overrides.h"
    
    echo -e "${CYAN}=== Building for $board_name ===${NC}"
    echo "Board:     $board_name"
    echo "FQBN:      $fqbn"
    echo "Output:    $board_build_path"

    # Regenerate web assets per board so the embedded shell.html carries the
    # device-class-specific PROJECT_DISPLAY_NAME. Generated asset and branding
    # headers live in the board's build directory.
    local board_display_name
    board_display_name="$(project_display_name_for_board "$board_name")"
    echo "Brand:     $board_display_name"
    python3 "$SCRIPT_DIR/tools/widget_manifest.py" --firmware "$SCRIPT_DIR/src/app/widget_modules.h"
    
    # Check for board-specific configuration overrides
    EXTRA_FLAGS=()

    # Some Arduino libraries are compiled as separate translation units and do not
    # see macros defined only in board_overrides.h.
    # Keep this allowlisted to avoid arbitrary #define injection.
    EXTRA_GLOBAL_DEFINES=""
    EXTRA_GLOBAL_FLAGS=" -include $SCRIPT_DIR/src/app/async_tcp_config.h"
    if [[ -f "$board_overrides_file" ]]; then
        # Numeric-valued defines (exported as -DNAME=value)
        # NOTE: Keep this allowlist tight; only export values needed by libraries.
        numeric_allowlist=(
            CONFIG_ASYNC_TCP_STACK_SIZE
            BLE_BACKEND

            # TFT_eSPI pinout and SPI frequencies
            TFT_MISO
            TFT_MOSI
            TFT_SCLK
            TFT_CS
            TFT_DC
            TFT_RST
            TFT_BL
            SPI_FREQUENCY
            SPI_READ_FREQUENCY
            SPI_TOUCH_FREQUENCY

        )

        for macro in "${numeric_allowlist[@]}"; do
            value=$(grep -E "^[[:space:]]*#define[[:space:]]+${macro}[[:space:]]+" "$board_overrides_file" \
                | head -n 1 \
                | awk '{print $3}')
            if [[ -n "${value:-}" ]]; then
                if [[ "$value" =~ ^-?[0-9]+$ ]]; then
                    EXTRA_GLOBAL_DEFINES+=" -D${macro}=${value}"
                else
                    echo -e "${YELLOW}Warning: ignoring invalid ${macro} value in $board_overrides_file: '$value'${NC}"
                fi
            fi
        done

        # Flag-only defines (exported as -DNAME)
        flag_allowlist=(
            # TFT_eSPI controller + bus selection
            ILI9341_2_DRIVER
            USE_HSPI_PORT
        )

        for macro in "${flag_allowlist[@]}"; do
            if grep -Eq "^[[:space:]]*#define[[:space:]]+${macro}([[:space:]]+|$)" "$board_overrides_file"; then
                EXTRA_GLOBAL_DEFINES+=" -D${macro}"
            fi
        done

        # TFT_eSPI: support per-board setup without modifying global Arduino libraries.
        # If a board provides src/boards/<board>/User_Setup.h, force-include it and
        # mark USER_SETUP_LOADED so TFT_eSPI skips its default setup.
        if [[ -f "$board_override_dir/User_Setup.h" ]]; then
            EXTRA_GLOBAL_FLAGS+=" -DUSER_SETUP_LOADED=1 -include $board_override_dir/User_Setup.h"
        fi

    fi

    # Always embed board name for runtime identification (used by firmware update UX).
    # Use a string literal define: BUILD_BOARD_NAME="jc3248w535".
    # Important: do NOT include backslashes in the final define value.
    local BOARD_NAME_DEFINE="-DBUILD_BOARD_NAME=\"$board_name\""

    # Some platforms (e.g. Inkplate_Boards:esp32) stage the sketch into a temp
    # build dir before compiling, which breaks `#include "../version.h"`-style
    # relative parent paths used in app.ino and a few helpers. Always add the
    # project's src/ directory as an explicit include path so version.h resolves
    # regardless of staging behavior.
    local portal_assets_path="$board_build_path/web-assets"
    local PROJECT_INCLUDE="-I$portal_assets_path -I$SCRIPT_DIR/src -I$SCRIPT_DIR/src/app"
    local cpp_standard_flags=""
    # Inkplate defaults to C++11, but shared firmware uses C++17 features.
    if [[ "$fqbn" == Inkplate_Boards:* ]]; then
        cpp_standard_flags=" -std=gnu++17"
    fi

    EXTRA_GLOBAL_FLAGS+=" -include $SCRIPT_DIR/src/app/ble_build_config.h"

    if [[ -d "$board_override_dir" ]]; then
        echo -e "${YELLOW}Config:    Using board-specific overrides from src/boards/$board_name/${NC}"
        # Add include path and define BOARD_HAS_OVERRIDE to trigger board_overrides.h inclusion
        # Important: apply to BOTH C++ and C compilation units (LVGL is built as C).
        # Sanitize board name for valid C++ macro (alphanumeric + underscore only)
        board_macro="BOARD_${board_name^^}"
        board_macro="${board_macro//[^A-Z0-9_]/_}"
        EXTRA_FLAGS+=(--build-property "compiler.cpp.extra_flags=$PROJECT_INCLUDE -I$board_override_dir -D$board_macro -DBOARD_HAS_OVERRIDE=1 $BOARD_NAME_DEFINE$EXTRA_GLOBAL_DEFINES$EXTRA_GLOBAL_FLAGS$cpp_standard_flags")
        EXTRA_FLAGS+=(--build-property "compiler.c.extra_flags=$PROJECT_INCLUDE -I$board_override_dir -D$board_macro -DBOARD_HAS_OVERRIDE=1 $BOARD_NAME_DEFINE$EXTRA_GLOBAL_DEFINES$EXTRA_GLOBAL_FLAGS")
        # Some library .S files (e.g. lvgl's helium assembly stubs) preprocess
        # `#include "../../lv_conf.h"` and need the project src/app path even
        # though the assembly itself is gated to ARM Cortex-M targets.
        EXTRA_FLAGS+=(--build-property "compiler.S.extra_flags=$PROJECT_INCLUDE -I$board_override_dir -D$board_macro -DBOARD_HAS_OVERRIDE=1")
    else
        echo "Config:    Using default configuration"
        EXTRA_FLAGS+=(--build-property "compiler.cpp.extra_flags=$PROJECT_INCLUDE $BOARD_NAME_DEFINE$EXTRA_GLOBAL_DEFINES$EXTRA_GLOBAL_FLAGS$cpp_standard_flags")
        EXTRA_FLAGS+=(--build-property "compiler.c.extra_flags=$PROJECT_INCLUDE $BOARD_NAME_DEFINE$EXTRA_GLOBAL_DEFINES$EXTRA_GLOBAL_FLAGS")
        EXTRA_FLAGS+=(--build-property "compiler.S.extra_flags=$PROJECT_INCLUDE")
    fi
    echo ""

    # Print active compile-time flags for this board (for build logs)
    python3 "$SCRIPT_DIR/tools/compile_flags_report.py" build --board "$board_name"
    echo ""
    
    # Create board-specific build directory
    mkdir -p "$board_build_path"

    local library_flags=(--libraries "$SCRIPT_DIR/libraries")
    if [[ "$(get_chip_type_from_fqbn "$fqbn")" == "esp32p4" ]]; then
        # The enlarged idle stack addresses the ESP32-P4 CrowPanel overflow.
        EXTRA_FLAGS+=(--build-property "compiler.c.elf.extra_flags=-Wl,--wrap=vApplicationGetIdleTaskMemory")
        if [[ ! "$P4_LVGL_REVISION" =~ ^[0-9a-f]{40}$ ]]; then
            echo -e "${RED}Error: P4_LVGL_REVISION must be a full commit SHA${NC}"
            return 1
        fi
        local lvgl_libraries="$board_build_path/libraries/$P4_LVGL_REVISION"
        local lvgl_path="$lvgl_libraries/lvgl"
        mkdir -p "$lvgl_libraries" || return 1
        if [[ ! -d "$lvgl_path/.git" ]]; then
            git init -q "$lvgl_path" || return 1
        fi
        local lvgl_status
        lvgl_status="$(git -C "$lvgl_path" status --porcelain)" || return 1
        if [[ -n "$lvgl_status" ]]; then
            echo -e "${RED}Error: cached P4 LVGL has local changes: $lvgl_path${NC}"
            return 1
        fi
        if ! git -C "$lvgl_path" cat-file -e "$P4_LVGL_REVISION^{commit}" 2>/dev/null; then
            git -C "$lvgl_path" fetch --depth=1 https://github.com/lvgl/lvgl.git "$P4_LVGL_REVISION" || return 1
        fi
        git -C "$lvgl_path" checkout -q --detach "$P4_LVGL_REVISION" || return 1
        library_flags+=(--libraries "$lvgl_libraries")
        echo "LVGL:      P4 upstream revision $P4_LVGL_REVISION"
    fi
    
    # Board-specific build properties (from config.sh), optional profile
    BUILD_PROPS_ARR=()
    if declare -f get_build_props_for_board >/dev/null; then
        mapfile -t BUILD_PROPS_ARR < <(get_build_props_for_board "$board_name" "$PROFILE")
        if [[ ${#BUILD_PROPS_ARR[@]} -gt 0 ]]; then
            echo "Build props: ${BUILD_PROPS_ARR[*]}"
        fi
    fi

    # Optional ccache wrapper around the core's compile recipes (USE_CCACHE=1).
    compute_ccache_flags "$fqbn"

    # Per-board intermediate build path so switching boards does not thrash the
    # shared arduino-cli sketch cache (see GitHub issue #25).
    local board_intermediate_path="$board_build_path/intermediate"
    mkdir -p "$board_intermediate_path"

    local portal_properties="$board_build_path/portal-build.properties"
    "$ARDUINO_CLI" compile --fqbn "$fqbn" --build-path "$board_intermediate_path" \
        "${library_flags[@]}" "${EXTRA_FLAGS[@]}" "${BUILD_PROPS_ARR[@]}" --show-properties=expanded \
        "$SKETCH_PATH" > "$portal_properties"
    "$SCRIPT_DIR/tools/minify-web-assets.sh" "$PROJECT_NAME" "$board_display_name" \
        --properties "$portal_properties" --output-dir "$portal_assets_path"

    # Compile the sketch with optional board-specific includes and build props
    # Run compile and capture exit code (disable set -e temporarily to capture output even on failure)
    local build_output
    local build_exit_code
    set +e
    build_output=$("$ARDUINO_CLI" compile \
        --fqbn "$fqbn" \
        "${library_flags[@]}" \
        --build-path "$board_intermediate_path" \
        "${EXTRA_FLAGS[@]}" \
        "${BUILD_PROPS_ARR[@]}" \
        "${CCACHE_FLAGS[@]}" \
        --output-dir "$board_build_path" \
        "$SKETCH_PATH" 2>&1)
    build_exit_code=$?
    set -e
    
    # Always show the build output
    echo "$build_output"
    
    # Check for build failure
    if [[ $build_exit_code -ne 0 ]]; then
        echo ""
        echo -e "${RED}✗ Build failed for $board_name (exit code: $build_exit_code)${NC}"
        return 1
    fi
    
    # Check for undefined references (silent linker warnings)
    if echo "$build_output" | grep -q "undefined reference to"; then
        echo ""
        echo -e "${RED}✗ Build completed but has undefined symbol errors:${NC}"
        echo "$build_output" | grep "undefined reference to" | sed 's/^/  /'
        echo ""
        echo -e "${YELLOW}Common causes:${NC}"
        echo "  - Missing driver .cpp inclusion in display_drivers.cpp or touch_drivers.cpp"
        echo "  - Arduino doesn't compile subdirectory .cpp files automatically"
        echo "  - Check that driver implementation files are included via #include"
        return 1
    fi
    
    # Check for other common warning patterns that indicate problems
    if echo "$build_output" | grep -qE "(warning:.*will not be executed|error:|fatal error:)"; then
        echo ""
        echo -e "${YELLOW}⚠ Build completed with warnings/errors:${NC}"
        echo "$build_output" | grep -E "(warning:.*will not be executed|error:|fatal error:)" | sed 's/^/  /'
        echo ""
    fi

    copy_boot_app0_bin "$fqbn" "$board_build_path"
    
    echo ""
    echo -e "${GREEN}✓ Build complete for $board_name${NC}"
    ls -lh "$board_build_path"/*.bin 2>/dev/null || echo "Binary files generated"
    echo ""
}

# Generate LVGL PNG assets (only when building for a display-enabled board)
if should_generate_png_assets "$TARGET_BOARD"; then
    echo "Generating LVGL PNG assets from assets/png..."
    python3 "$SCRIPT_DIR/tools/png2lvgl_assets.py" \
        "$SCRIPT_DIR/assets/png" \
        "$SCRIPT_DIR/src/app/png_assets.cpp" \
        "$SCRIPT_DIR/src/app/png_assets.h" \
        --prefix "img_"
    echo ""
else
    echo "Skipping PNG asset generation (no display build or no PNGs)."
    echo ""
fi

# Generate web assets (re-run per board inside build_board with a
# device-class-aware PROJECT_DISPLAY_NAME).

# Determine which boards to build
if [[ -n "$TARGET_BOARD" ]]; then
    # Build specific board
    FQBN=$(get_fqbn_for_board "$TARGET_BOARD")
    if [[ -z "$FQBN" ]]; then
        echo -e "${RED}Error: Board '$TARGET_BOARD' not found${NC}"
        echo ""
        list_boards
        exit 1
    fi
    
    build_board "$FQBN" "$TARGET_BOARD"
else
    # Build all configured boards
    echo -e "${CYAN}=== Building ESP32 Firmware for All Boards ===${NC}"
    echo "Project:   $PROJECT_NAME"
    echo "Sketch:    $SKETCH_PATH"
    echo ""
    
    for board_name in "${!FQBN_TARGETS[@]}"; do
        fqbn="${FQBN_TARGETS[$board_name]}"
        build_board "$fqbn" "$board_name"
    done
    
    echo -e "${GREEN}=== All Builds Complete ===${NC}"
fi

# Update compile-time flags documentation and warn if it changed.
echo "Checking compile-time flags report..."
python3 "$SCRIPT_DIR/tools/compile_flags_report.py" md --out "docs/compile-time-flags.md"

COMPILE_FLAGS_DOC_HASH_AFTER=""
if [[ -f "$COMPILE_FLAGS_DOC" ]]; then
    COMPILE_FLAGS_DOC_HASH_AFTER=$(python3 - "$COMPILE_FLAGS_DOC" <<'PY'
import hashlib
from pathlib import Path
import sys

path = Path(sys.argv[1])
data = path.read_bytes()
print(hashlib.sha256(data).hexdigest())
PY
    )
fi

if [[ -n "$COMPILE_FLAGS_DOC_HASH" && -n "$COMPILE_FLAGS_DOC_HASH_AFTER" && "$COMPILE_FLAGS_DOC_HASH" != "$COMPILE_FLAGS_DOC_HASH_AFTER" ]]; then
    echo -e "${YELLOW}⚠ Note: docs/compile-time-flags.md was updated. Please commit the changes.${NC}"
elif [[ -n "$COMPILE_FLAGS_DOC_HASH" && -n "$COMPILE_FLAGS_DOC_HASH_AFTER" ]]; then
    echo -e "${GREEN}✓ Compile-time flags report unchanged.${NC}"
fi
