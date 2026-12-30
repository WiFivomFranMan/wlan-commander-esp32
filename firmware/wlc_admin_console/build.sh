#!/usr/bin/env bash
# Build the console firmware. The result depends only on the source, the revision, the build time
# and the tool versions, not on the folders it was built in: the same input gives the same bytes.
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd -P)"
ARDUINO_CLI="${ARDUINO_CLI:-$(command -v arduino-cli || echo /opt/homebrew/bin/arduino-cli)}"

# A source archive has no git history. It names its revision and build time in SOURCE_REVISION.
if [ -f "$REPO_ROOT/SOURCE_REVISION" ]; then
  FW_GIT="${WLC_FW_GIT:-$(sed -n 's/^WLC_FW_GIT=//p' "$REPO_ROOT/SOURCE_REVISION")}"
  SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(sed -n 's/^SOURCE_DATE_EPOCH=//p' "$REPO_ROOT/SOURCE_REVISION")}"
else
  FW_GIT="${WLC_FW_GIT:-$(git -C "$REPO_ROOT" rev-parse --short=7 HEAD 2>/dev/null || echo 'dev0001')}"
  SOURCE_DATE_EPOCH="${SOURCE_DATE_EPOCH:-$(git -C "$REPO_ROOT" log -1 --format=%ct 2>/dev/null || date +%s)}"
fi
# The compiler puts this time, in UTC, wherever the source says __DATE__ or __TIME__.
export SOURCE_DATE_EPOCH

TARGET="${1:-all}"

S3_FQBN="esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=default,CDCOnBoot=default"
# ESP32-S3 USB: route TinyUSB control replies through wlc_usb_s3.cpp so the CDC-NCM
# NTB parameters satisfy Windows 11 usbncm.sys (KB5124008). See __wrap_tud_control_xfer.
# The USB interrupt gets the lock it misses there (USB network stopped sending): __wrap_esp_intr_alloc.
S3_LDFLAGS="-Wl,--wrap=tud_control_xfer -Wl,--wrap=esp_intr_alloc"

# compile <output folder> <fqbn> [more arduino-cli arguments]; EXTRA_FLAGS go to every compiler
compile() (
  out_dir="$1" fqbn="$2"
  shift 2
  # A build folder and a core cache of its own: Arduino's shared cache ignores the flags below,
  # and objects left from an earlier build keep that build's paths.
  work="$(mktemp -d)"
  trap 'rm -rf "$work"' EXIT
  work="$(cd "$work" && pwd -P)"
  export ARDUINO_BUILD_CACHE_PATH="$work/cache"
  mkdir -p "$out_dir" "$work/cache" "$work/build"
  out_dir="$(cd "$out_dir" && pwd -P)"
  data_dir="$("$ARDUINO_CLI" config get directories.data)"
  user_dir="$("$ARDUINO_CLI" config get directories.user)"

  # Asserts and debug data name the files they came from, which would publish this computer's
  # folders and user name. GCC takes the last map that matches, so the home folder comes first.
  map=""
  for pair in "$HOME=/home-dir" "$data_dir=/arduino" "$user_dir=/sketchbook" \
              "$REPO_ROOT=/src" "$work/build=/build"; do
    case "${pair%=*}" in
      *[[:space:]]*) echo "build.sh: cannot map a folder with a space in its name: ${pair%=*}" >&2; exit 1 ;;
    esac
    map="$map -ffile-prefix-map=$pair"
  done

  # The debug data also records the folder the compiler was started in.
  cd "$work/build"

  # runtime.os is only the "Compile Host OS" line of the core's debug report; fixing it lets a
  # Mac and a Linux computer make the same file.
  "$ARDUINO_CLI" compile \
    --fqbn "$fqbn" \
    "$@" \
    --build-property "runtime.os=linux" \
    --build-property "compiler.c.extra_flags=${EXTRA_FLAGS:-} $map" \
    --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"${FW_GIT}\" ${EXTRA_FLAGS:-} $map" \
    --build-property "compiler.S.extra_flags=${EXTRA_FLAGS:-} $map" \
    --build-path "$work/build" \
    --output-dir "$out_dir" \
    "$SCRIPT_DIR"
)

build_s3() {
  local out_dir="${S3_OUT_DIR:-/tmp/wlc-s3-console-build}"
  echo "==> Building ESP32-S3 N16R8 (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  compile "$out_dir" "$S3_FQBN" \
    --build-property "build.partitions=large_spiffs_16MB" \
    --build-property "compiler.c.elf.extra_flags=$S3_LDFLAGS"
}

# Boards with a touch screen. LVGL is configured by flags (no lv_conf.h).
LV_FLAGS="-DLV_CONF_SKIP=1 -DLV_COLOR_DEPTH=16 -DLV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM"
LV_FLAGS="$LV_FLAGS -DLV_FONT_MONTSERRAT_16=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_USE_QRCODE=1"

# build_screen_board <name> <define> <output folder>
build_screen_board() {
  echo "==> Building $1 (WLC_FW_GIT=$FW_GIT) -> $3"
  EXTRA_FLAGS="-D$2=1 -DWLC_SCREEN_DEBUG=${WLC_SCREEN_DEBUG:-0} $LV_FLAGS" compile "$3" "$S3_FQBN" \
    --build-property "build.partitions=large_spiffs_16MB" \
    --build-property "compiler.c.elf.extra_flags=$S3_LDFLAGS"
}

build_c5() {
  local out_dir="${C5_OUT_DIR:-/tmp/wlc-c5-console-build}"
  echo "==> Building ESP32-C5 MAX3232 Console (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  compile "$out_dir" "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,CDCOnBoot=cdc"
}

case "$TARGET" in
  s3) build_s3 ;;
  c5) build_c5 ;;
  waveshare-s3-3.5) build_screen_board "Waveshare ESP32-S3-Touch-LCD-3.5" WLC_BOARD_WAVESHARE_S3_TOUCH_LCD_35 "${WAVESHARE35_OUT_DIR:-/tmp/wlc-waveshare-s3-35-build}" ;;
  es3c28p) build_screen_board "LCDwiki ES3C28P" WLC_BOARD_ES3C28P "${ES3C28P_OUT_DIR:-/tmp/wlc-es3c28p-console-build}" ;;
  es3c35p) build_screen_board "LCDwiki ES3C35P" WLC_BOARD_ES3C35P "${ES3C35P_OUT_DIR:-/tmp/wlc-es3c35p-console-build}" ;;
  all) build_s3 && build_c5 ;;
  *)
    echo "Usage: $0 [s3|c5|waveshare-s3-3.5|es3c28p|es3c35p|all]" >&2
    exit 1
    ;;
esac
