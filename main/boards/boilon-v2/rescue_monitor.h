#pragma once

#include <string>

// Rescue monitor for Boilon V2.
//
// The board's power comes from a firmware-held latch (GPIO15), and the normal
// long-press shutdown runs inside the button callback. When the firmware hangs
// (2026-11-29: a stalled WebSocket send blocked the esp_timer task that runs
// every button callback), no button works and the battery has to run flat.
//
// This module runs one small high-priority task that does not depend on the
// main loop, esp_timer, the network or the button library:
//   - power button held 10 s  -> restart (works even when everything else hangs)
//   - main loop silent 60 s   -> restart (it normally wakes every second)
// Before restarting it keeps PWR_EN held so the board stays powered, and it
// records why in RTC memory. BootReport() turns that and esp_reset_reason()
// into the JSON sent to the server as client_event system/boot.
namespace rescue {

// Start the monitor task. Call once, after the power latch is on.
void Start();

// JSON object describing how the previous run ended.
std::string BootReport();

}  // namespace rescue
