#!/usr/bin/env bash
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
FW_DIR="$(cd "$SCRIPT_DIR/../../firmware/wlc_admin_console" && pwd)"
BIN="$SCRIPT_DIR/wlc_host_tests"

clang++ -std=c++17 -O2 -Wall -Wextra -Werror \
  -DWLC_HOST_TEST=1 \
  -DWLC_FW_GIT='"hosttest"' \
  -DWLC_CONTRACT_PATH="\"$SCRIPT_DIR/../contract/provision-contract.json\"" \
  -I"$FW_DIR" \
  -I/opt/homebrew/opt/libsodium/include \
  -I/opt/homebrew/opt/openssl@3/include \
  "$FW_DIR/wlc_json.cpp" \
  "$FW_DIR/wlc_ble_frag.cpp" \
  "$FW_DIR/wlc_boot_button.cpp" \
  "$FW_DIR/wlc_crypto_auth.cpp" \
  "$FW_DIR/wlc_flight_recorder.cpp" \
  "$FW_DIR/wlc_config.cpp" \
  "$FW_DIR/wlc_serial_mux.cpp" \
  "$FW_DIR/wlc_ctl_rpc.cpp" \
  "$FW_DIR/wlc_ssh_server.cpp" \
  "$SCRIPT_DIR/test_main.cpp" \
  -L/opt/homebrew/opt/libsodium/lib -lsodium \
  -L/opt/homebrew/opt/openssl@3/lib -lcrypto \
  -pthread \
  -o "$BIN"

"$BIN"
