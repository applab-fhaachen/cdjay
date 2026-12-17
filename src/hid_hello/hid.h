#pragma once
#include <stdbool.h>

// Register the HID interface. Call in setup(), before the USB re-enumeration.
void hidSetup();

// Call every loop(): sends a pending IN report as soon as the endpoint is free.
void hidLoop();

// Play button state from the panel. Sends an IN report when it changes.
void hidSetPlayButton(bool pressed);

// Play LED state last received from the PC (OUT report).
bool hidPlayLed();
