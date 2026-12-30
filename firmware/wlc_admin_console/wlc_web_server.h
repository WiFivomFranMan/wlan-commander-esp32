/*
 * WLAN Commander Admin & Console Sensor Firmware
 * Copyright (c) 2026 Kevin Franzen / WLAN Geeks LLC
 * SPDX-License-Identifier: MIT
 */

// Carries wlc_web_api over HTTPS. Port 80 only sends browsers to the encrypted page. The board makes
// its certificate itself on first use, so a browser warns once; people compare the fingerprint.

#pragma once

#include "wlc_web_api.h"

#include <cstdint>

namespace wlc {

// Before anything uses TLS: its larger buffers go to PSRAM, where the board has some.
void web_server_use_psram();

void web_server_start(WebApi* api, ConfigStore* cfg);
void web_server_stop();
bool web_server_running();
void web_server_poll(uint64_t now_ms);  // from the main loop

}  // namespace wlc
