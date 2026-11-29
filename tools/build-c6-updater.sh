#!/bin/bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
source "$ROOT_DIR/config.sh"

if [[ $# -gt 1 ]]; then
    echo "Usage: $0 [board]" >&2
    exit 1
fi

case "${1:-jc4880p433}" in
    jc4880p433|jc4880p433-sd|jc4880p433-shutter|jc4880p433-hx711|jc4880p433-nau7802|jc4880p433-darkroom)
        BOARD=jc4880p433
        PROFILE=1
        USB_SERIAL=1
        SERIAL_NAME="USB Serial/JTAG"
        ;;
    jc1060p470c|jc1060p470c-sd)
        BOARD=jc1060p470c
        PROFILE=2
        USB_SERIAL=1
        SERIAL_NAME="USB Serial/JTAG"
        ;;
    esp32-p4-lcd4b|esp32-p4-lcd4b-sd|esp32-p4-lcd4b-voice)
        BOARD=esp32-p4-lcd4b
        PROFILE=3
        USB_SERIAL=0
        SERIAL_NAME="UART0"
        ;;
    crowpanel-9-advanced|crowpanel-9-advanced-sd)
        BOARD=crowpanel-9-advanced
        PROFILE=4
        USB_SERIAL=0
        SERIAL_NAME="UART0"
        ;;
    m5stack-tab5|m5stack-tab5-sd)
        BOARD=m5stack-tab5
        PROFILE=5
        USB_SERIAL=1
        SERIAL_NAME="USB Serial/JTAG"
        ;;
    *)
        echo "Error: unsupported C6 updater board: ${1:-}" >&2
        exit 1
        ;;
esac

ARDUINO_CLI="$(find_arduino_cli)"
BUILD_DIR="$ROOT_DIR/build/c6-updater"
TARGET_BUILD_DIR="$BUILD_DIR/$BOARD"
SKETCH_DIR="$TARGET_BUILD_DIR/c6_updater"
IMAGE="$BUILD_DIR/esp32c6-v2.12.13.bin"
EXPECTED_SHA256="f8509949826c197a4fa3c7958943b4e8985cffdfdf4204c2847d8953905121c9"
IMAGE_URL="https://espressif.github.io/arduino-esp32/hosted/esp32c6-v2.12.13.bin"

for tool in curl sha256sum xxd; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "Error: $tool is required" >&2
        exit 1
    fi
done

mkdir -p "$SKETCH_DIR"
if [[ ! -f "$IMAGE" ]]; then
    echo "Downloading official ESP-Hosted 2.12.13 C6 image..."
    curl --fail --location --proto '=https' --tlsv1.2 --output "$IMAGE.part" "$IMAGE_URL"
    mv "$IMAGE.part" "$IMAGE"
fi
if [[ "$(sha256sum "$IMAGE" | cut -d' ' -f1)" != "$EXPECTED_SHA256" ]]; then
    echo "Error: C6 image SHA-256 mismatch: $IMAGE" >&2
    echo "Remove that specific file and retry; it will not be embedded." >&2
    exit 1
fi
echo "C6 image SHA-256 verified."

cp "$ROOT_DIR/tools/c6-updater/c6_updater.ino" "$SKETCH_DIR/c6_updater.ino"
cp "$ROOT_DIR/tools/c6-updater/c6_update_policy.h" "$SKETCH_DIR/c6_update_policy.h"
cp "$ROOT_DIR/tools/c6-updater/tab5_c6_power.h" "$SKETCH_DIR/tab5_c6_power.h"
cp "$ROOT_DIR/partitions/partitions_ota_6mb_16MB_ext.csv" "$SKETCH_DIR/partitions.csv"
printf '#define C6_UPDATER_PROFILE %s\n#define C6_UPDATER_TARGET "%s"\n#define C6_UPDATER_USB_SERIAL %s\n#define C6_UPDATER_SERIAL_NAME "%s"\n' \
    "$PROFILE" "$BOARD" "$USB_SERIAL" "$SERIAL_NAME" > "$SKETCH_DIR/c6_updater_config.h"
(
    cd "$BUILD_DIR"
    xxd -i "$(basename "$IMAGE")" | sed \
        -e 's/^unsigned char [^[]*/static const unsigned char c6_firmware_bin/' \
        -e 's/^unsigned int [^ ]*/static const unsigned int c6_firmware_bin_len/' \
        > "$SKETCH_DIR/c6_firmware.h"
)

# The sketch's partitions.csv selects the existing Macropad layout.
FQBN="${FQBN_TARGETS[$BOARD]/PartitionScheme=ota_6mb_16MB_ext/PartitionScheme=default}"
if [[ "$USB_SERIAL" == 1 ]]; then
    FQBN="${FQBN/USBMode=default/USBMode=hwcdc}"
    FQBN="${FQBN/CDCOnBoot=default/CDCOnBoot=cdc}"
fi
echo "Building $BOARD updater with $FQBN..."
"$ARDUINO_CLI" compile --fqbn "$FQBN" --build-path "$TARGET_BUILD_DIR/intermediate" \
    --build-property upload.maximum_size=6553600 --output-dir "$TARGET_BUILD_DIR" "$SKETCH_DIR"
mv "$TARGET_BUILD_DIR/c6_updater.ino.bin" "$BUILD_DIR/c6-updater-$BOARD.bin"
echo "Updater application: $BUILD_DIR/c6-updater-$BOARD.bin"
echo "Build only: no device was flashed."
