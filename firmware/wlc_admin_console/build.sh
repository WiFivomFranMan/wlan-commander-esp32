#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
FW_GIT="${WLC_FW_GIT:-$(git -C "$REPO_ROOT" rev-parse --short=7 HEAD 2>/dev/null || echo 'dev0001')}"
ARDUINO_CLI="${ARDUINO_CLI:-/opt/homebrew/bin/arduino-cli}"

TARGET="${1:-all}"

# ESP32-S3 USB: route TinyUSB control replies through wlc_usb_s3.cpp so the CDC-NCM
# NTB parameters satisfy Windows 11 usbncm.sys (KB5124008). See __wrap_tud_control_xfer.
S3_LDFLAGS="-Wl,--wrap=tud_control_xfer"

build_s3() {
  local out_dir="${S3_OUT_DIR:-/tmp/wlc-s3-console-build}"
  local cache_dir="/tmp/wlc-s3-console-cache"
  mkdir -p "$out_dir" "$cache_dir"
  echo "==> Building ESP32-S3 N16R8 (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  "$ARDUINO_CLI" compile \
    --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=default,CDCOnBoot=default" \
    --build-property "build.partitions=large_spiffs_16MB" \
    --build-property "compiler.c.elf.extra_flags=${S3_LDFLAGS}" \
    --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"${FW_GIT}\"" \
    --build-path "$cache_dir" \
    --output-dir "$out_dir" \
    "$SCRIPT_DIR"
}

build_es3c28p() {
  local out_dir="${ES3C28P_OUT_DIR:-/tmp/wlc-es3c28p-console-build}"
  local cache_dir="/tmp/wlc-es3c28p-console-cache"
  mkdir -p "$out_dir" "$cache_dir"
  # LVGL is configured by flags (no lv_conf.h); the C files need them too.
  local lv_flags="-DLV_CONF_SKIP=1 -DLV_COLOR_DEPTH=16 -DLV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM -DLV_FONT_MONTSERRAT_16=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_USE_QRCODE=1"
  echo "==> Building ES3C28P 2.8in touch board (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  "$ARDUINO_CLI" compile \
    --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=default,CDCOnBoot=default" \
    --build-property "build.partitions=large_spiffs_16MB" \
    --build-property "compiler.c.elf.extra_flags=${S3_LDFLAGS}" \
    --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"${FW_GIT}\" -DWLC_BOARD_ES3C28P=1 ${lv_flags}" \
    --build-property "compiler.c.extra_flags=${lv_flags}" \
    --build-property "compiler.S.extra_flags=${lv_flags}" \
    --build-path "$cache_dir" \
    --output-dir "$out_dir" \
    "$SCRIPT_DIR"
}

build_es3c35p() {
  local out_dir="${ES3C35P_OUT_DIR:-/tmp/wlc-es3c35p-console-build}"
  local cache_dir="/tmp/wlc-es3c35p-console-cache"
  mkdir -p "$out_dir" "$cache_dir"
  # LVGL is configured by flags (no lv_conf.h); the C files need them too.
  local lv_flags="-DLV_CONF_SKIP=1 -DLV_COLOR_DEPTH=16 -DLV_USE_STDLIB_MALLOC=LV_STDLIB_CUSTOM -DLV_FONT_MONTSERRAT_16=1 -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_USE_QRCODE=1"
  echo "==> Building ES3C35P 3.5in touch board (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  "$ARDUINO_CLI" compile \
    --fqbn "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,PartitionScheme=custom,USBMode=default,CDCOnBoot=default" \
    --build-property "build.partitions=large_spiffs_16MB" \
    --build-property "compiler.c.elf.extra_flags=${S3_LDFLAGS}" \
    --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"${FW_GIT}\" -DWLC_BOARD_ES3C35P=1 ${lv_flags}" \
    --build-property "compiler.c.extra_flags=${lv_flags}" \
    --build-property "compiler.S.extra_flags=${lv_flags}" \
    --build-path "$cache_dir" \
    --output-dir "$out_dir" \
    "$SCRIPT_DIR"
}

build_c5() {
  local out_dir="${C5_OUT_DIR:-/tmp/wlc-c5-console-build}"
  local cache_dir="/tmp/wlc-c5-console-cache"
  mkdir -p "$out_dir" "$cache_dir"
  echo "==> Building ESP32-C5 MAX3232 Console (WLC_FW_GIT=$FW_GIT) -> $out_dir"
  "$ARDUINO_CLI" compile \
    --fqbn "esp32:esp32:esp32c5:PartitionScheme=min_spiffs,CDCOnBoot=cdc" \
    --build-property "compiler.cpp.extra_flags=-DWLC_FW_GIT=\"${FW_GIT}\"" \
    --build-path "$cache_dir" \
    --output-dir "$out_dir" \
    "$SCRIPT_DIR"
}

case "$TARGET" in
  s3) build_s3 ;;
  c5) build_c5 ;;
  es3c28p) build_es3c28p ;;
  es3c35p) build_es3c35p ;;
  all) build_s3 && build_c5 ;;
  *)
    echo "Usage: $0 [s3|c5|es3c28p|es3c35p|all]" >&2
    exit 1
    ;;
esac
