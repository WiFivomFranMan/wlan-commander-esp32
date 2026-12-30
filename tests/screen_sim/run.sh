#!/usr/bin/env bash
# Runs the touch screen code on this computer: every page must be readable to its end.
# Needs clang and the Arduino library lvgl. Usage: run.sh [folder for the pictures] [width height]
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"; fw="$here/../../firmware/wlc_admin_console"
lvgl="${LVGL_DIR:-$HOME/Documents/Arduino/libraries/lvgl}"
out="${1:-$(mktemp -d)}"; w="${2:-480}"; h="${3:-320}"; mkdir -p "$out"
obj="${TMPDIR:-/tmp}/wlc-screen-sim-$(id -u)"; mkdir -p "$obj"
flags=(-O1 -w -DLV_CONF_SKIP=1 -DLV_COLOR_DEPTH=16 -DLV_USE_STDLIB_MALLOC=LV_STDLIB_CLIB -DLV_FONT_MONTSERRAT_16=1
       -DLV_FONT_MONTSERRAT_20=1 -DLV_FONT_MONTSERRAT_28=1 -DLV_USE_QRCODE=1 -I"$lvgl" -I"$lvgl/src")
if [ ! -f "$obj/lvgl.a" ]; then
  (cd "$obj" && find "$lvgl/src" -name '*.c' -print0 | xargs -0 -P 4 -n 24 clang -c "${flags[@]}" && ar rcs lvgl.a ./*.o && rm -f ./*.o)
fi
clang++ -std=c++17 "${flags[@]}" -DCONFIG_IDF_TARGET_ESP32S3=1 -DWLC_BOARD_WAVESHARE_S3_TOUCH_LCD_35=1 -DSIM_W="$w" -DSIM_H="$h" \
  -I"$here/stubs" -I"$fw" "$here/sim.cpp" "$fw/wlc_ui_live.cpp" "$fw/wlc_term.cpp" "$fw/wlc_screen_lock.cpp" "$obj/lvgl.a" -o "$obj/sim-${w}x$h"
"$obj/sim-${w}x$h" "$out"
