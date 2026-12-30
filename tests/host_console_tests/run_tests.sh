#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW_DIR="$(cd "$SCRIPT_DIR/../../firmware/wlc_admin_console" && pwd)"
BIN="${HOST_TEST_BIN:-$SCRIPT_DIR/wlc_host_tests}"

python3 "$SCRIPT_DIR/../../scripts/make_web_assets.py" --check

INC_LIBS=()
LINK_LIBS=()
if [ -d /opt/homebrew/opt/libsodium/include ]; then
  INC_LIBS+=(-I/opt/homebrew/opt/libsodium/include)
  LINK_LIBS+=(-L/opt/homebrew/opt/libsodium/lib)
fi
if [ -d /opt/homebrew/opt/openssl@3/include ]; then
  INC_LIBS+=(-I/opt/homebrew/opt/openssl@3/include)
  LINK_LIBS+=(-L/opt/homebrew/opt/openssl@3/lib)
fi
EXTRA_FLAGS=()
if [ -n "${EXTRA_CXXFLAGS:-}" ]; then
  read -r -a EXTRA_FLAGS <<< "$EXTRA_CXXFLAGS"
fi

clang++ -std=c++17 -O2 -Wall -Wextra -Werror \
  ${EXTRA_FLAGS[@]+"${EXTRA_FLAGS[@]}"} \
  -DWLC_HOST_TEST=1 \
  -DWLC_FW_GIT='"hosttest"' \
  -DWLC_CONTRACT_PATH="\"$SCRIPT_DIR/../contract/provision-contract.json\"" \
  -I"$FW_DIR" \
  ${INC_LIBS[@]+"${INC_LIBS[@]}"} \
  "$FW_DIR/wlc_json.cpp" \
  "$FW_DIR/wlc_ble_frag.cpp" \
  "$FW_DIR/wlc_boot_button.cpp" \
  "$FW_DIR/wlc_crypto_auth.cpp" \
  "$FW_DIR/wlc_flight_recorder.cpp" \
  "$FW_DIR/wlc_config.cpp" \
  "$FW_DIR/wlc_serial_mux.cpp" \
  "$FW_DIR/wlc_ctl_rpc.cpp" \
  "$FW_DIR/wlc_ssh_server.cpp" \
  "$FW_DIR/wlc_web_api.cpp" \
  "$FW_DIR/wlc_term.cpp" \
  "$FW_DIR/wlc_screen_lock.cpp" \
  "$SCRIPT_DIR/test_main.cpp" \
  ${LINK_LIBS[@]+"${LINK_LIBS[@]}"} -lsodium -lcrypto \
  -pthread \
  -o "$BIN"

"$BIN"
