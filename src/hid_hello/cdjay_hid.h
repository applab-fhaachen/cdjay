#pragma once
/*
 * cdjay_hid.h - USB identity and HID report layout for the CDJay HID hello world.
 *
 * Report layout follows the real CDJ-850 HID protocol
 * (see headers/cdj_hid.h on branch feat/hid-handschake):
 *   CDJ -> PC  (IN,  20 bytes): byte 0 = 0x00, byte 1 = 0x20, then buttons
 *   PC  -> CDJ (OUT, 36 bytes): byte 0 = 0x00, byte 1 = 0x21, then LEDs
 */

#include <stdint.h>

// ---- USB identity ------------------------------------------------------
// Own test IDs (not Pioneer's), so only our own Mixxx mapping matches.
// The mapping mixxx/CDJay HID Hello.hid.xml uses the same two numbers.
#define CDJAY_USB_VID         0x2E8A   // Raspberry Pi (Pico core default vendor)
#define CDJAY_USB_PID         0x1085   // CDJay test product id
#define CDJAY_MANUFACTURER    "CDJay"
#define CDJAY_PRODUCT         "CDJay CDJ-850 HID"
#define HIDDescription        "CDJay CDJ-850 HID"

// ---- Report sizes (must match the report descriptor in hid.cpp) --------
#define CDJ_IN_REPORT_SIZE    20       // CDJ -> PC
#define CDJ_OUT_REPORT_SIZE   36       // PC -> CDJ

// ---- IN report (CDJ -> PC) ---------------------------------------------
#define CDJ_IN_TYPE           0x20     // byte 1
#define CDJ_IN_BUTTONS        2        // byte index of the first button byte
#define CDJ_BTN_PLAY          (1 << 7) // byte 2
#define CDJ_BTN_CUE           (1 << 6) // byte 2

// ---- OUT report (PC -> CDJ) --------------------------------------------
#define CDJ_OUT_TYPE          0x21     // byte 1
#define CDJ_OUT_LEDS          2        // byte index of the first LED byte
#define CDJ_LED_PLAY          (1 << 7) // byte 2
#define CDJ_LED_CUE           (1 << 6) // byte 2
