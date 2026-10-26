#pragma once
// Over-the-air updates: flash new firmware over Wi-Fi, no USB cable.
//
//   pio run -e e32r40t-ota -t upload
//
// How it works: flash has two firmware slots (app0, app1). ArduinoOTA announces
// the clock as lcd-clock.local and listens on UDP 3232. The Mac's espota tool
// sends an invitation (password checked), the clock connects back to the Mac
// over TCP and downloads the new image into the slot that isn't running,
// verifies it, marks it as the boot slot, and restarts. An interrupted update
// leaves the old slot untouched, so the clock still boots.
//
// The first OTA-capable firmware has to go on over USB.

#include "display.h"

namespace ota {

// Call once Wi-Fi is connected. Draws progress on the screen during an update.
void begin(LGFX& lcd);

// Call every pass of loop(). During an update this blocks until it finishes
// (the clock then reboots) or fails (the clock carries on).
void handle();

// True once after a failed update (the screen was cleared), so loop() knows to
// redraw the whole face.
bool takeRedraw();

}  // namespace ota
