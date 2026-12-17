/*
 * hid.cpp - CDJay HID hello world.
 *
 *   Panel Play pressed   -> IN report with the Play bit set   (PC sees "Play pressed")
 *   Panel Play released  -> IN report with the Play bit clear (PC sees "Play released")
 *   OUT report from PC   -> Play LED bit, read with hidPlayLed()
 *
 * USB handling comes from Adafruit TinyUSB (Adafruit_USBD_HID).
 */

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include "hid.h"
#include "cdjay_hid.h"

static Adafruit_USBD_HID usb_hid;

// Vendor-specific report descriptor: one 20-byte input and one 36-byte output
// report, no report IDs. Same shape as the CDJ-850's own HID interface.
static const uint8_t desc_hid_report[] = {
    0x06, 0xA0, 0xFF,  // Usage Page (Vendor 0xFFA0)
    0x09, 0x01,        // Usage (0x01)
    0xA1, 0x01,        // Collection (Application)
    0x09, 0x02,        //   Usage (0x02)
    0xA1, 0x00,        //   Collection (Physical)
    0x06, 0xA1, 0xFF,  //     Usage Page (Vendor 0xFFA1)
    0x09, 0x03,        //     Usage (0x03)
    0x09, 0x04,        //     Usage (0x04)
    0x15, 0x80,        //     Logical Minimum (-128)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x35, 0x00,        //     Physical Minimum (0)
    0x45, 0xFF,        //     Physical Maximum
    0x75, 0x08,        //     Report Size (8 bits)
    0x95, 0x14,        //     Report Count (20)
    0x81, 0x02,        //     Input (Data, Var, Abs)   -> 20 bytes CDJ -> PC
    0x09, 0x05,        //     Usage (0x05)
    0x09, 0x06,        //     Usage (0x06)
    0x15, 0x80,        //     Logical Minimum (-128)
    0x25, 0x7F,        //     Logical Maximum (127)
    0x35, 0x00,        //     Physical Minimum (0)
    0x45, 0xFF,        //     Physical Maximum
    0x75, 0x08,        //     Report Size (8 bits)
    0x95, 0x24,        //     Report Count (36)
    0x91, 0x02,        //     Output (Data, Var, Abs)  -> 36 bytes PC -> CDJ
    0xC0,              //   End Collection
    0xC0               // End Collection
};

static uint8_t in_report[CDJ_IN_REPORT_SIZE];  // last state, also answers GET_REPORT
static bool report_pending = true;             // send once after start
static volatile bool play_led = false;         // set by the OUT report from Mixxx
static volatile uint8_t  out_first[4];         // first bytes of the last OUT report (debug)
static volatile uint16_t out_size = 0;
static volatile uint32_t out_count = 0;

// Fill the IN report for the current button state.
static void build_in_report(bool play_pressed) {
    memset(in_report, 0, sizeof(in_report));
    in_report[0] = 0x00;
    in_report[1] = CDJ_IN_TYPE;
    if (play_pressed) in_report[CDJ_IN_BUTTONS] |= CDJ_BTN_PLAY;
}

// PC asks for the current state (GET_REPORT): answer with the last IN report.
static uint16_t get_report_callback(uint8_t report_id, hid_report_type_t report_type,
                                    uint8_t* buffer, uint16_t reqlen) {
    (void) report_id;
    (void) report_type;
    uint16_t n = reqlen < sizeof(in_report) ? reqlen : sizeof(in_report);
    memcpy(buffer, in_report, n);
    return n;
}

// PC sends an OUT report (lights). Only the Play LED is used in the hello world.
static void set_report_callback(uint8_t report_id, hid_report_type_t report_type,
                                uint8_t const* buffer, uint16_t bufsize) {
    (void) report_id;
    (void) report_type;
    // Keep the first bytes for the serial log (printed in hidLoop, not here:
    // this callback runs in the USB background task).
    for (uint8_t i = 0; i < sizeof(out_first); ++i) out_first[i] = i < bufsize ? buffer[i] : 0;
    out_size = bufsize;
    out_count++;
    if (bufsize <= CDJ_OUT_LEDS || buffer[1] != CDJ_OUT_TYPE) return;
    play_led = (buffer[CDJ_OUT_LEDS] & CDJ_LED_PLAY) != 0;
}

void hidSetup() {
    build_in_report(false);
    usb_hid.enableOutEndpoint(true);      // PC -> CDJ reports on their own endpoint
    usb_hid.setPollInterval(1);           // 1 ms, like the real CDJ
    usb_hid.setReportDescriptor(desc_hid_report, sizeof(desc_hid_report));
    usb_hid.setStringDescriptor(HIDDescription);
    usb_hid.setReportCallback(get_report_callback, set_report_callback);
    usb_hid.begin();
}

void hidSetPlayButton(bool pressed) {
    static bool play_pressed = false;
    if (pressed == play_pressed) return;
    play_pressed = pressed;
    build_in_report(pressed);
    report_pending = true;
    Serial.printf("Play %s\n", pressed ? "pressed" : "released");
}

bool hidPlayLed() {
    return play_led;
}

void hidLoop() {
    // Send only on a change; retry until the endpoint is free.
    if (report_pending && usb_hid.ready()) {
        if (usb_hid.sendReport(0, in_report, sizeof(in_report))) report_pending = false;
    }

    // Debug: show every OUT report from the PC (size and first 4 bytes).
    // Expected from the Mixxx mapping: "OUT 36 bytes: 00 21 80 00" (Play on).
    static uint32_t out_shown = 0;
    if (out_count != out_shown) {
        out_shown = out_count;
        Serial.printf("OUT %u bytes: %02X %02X %02X %02X\n", out_size,
                      out_first[0], out_first[1], out_first[2], out_first[3]);
    }
}
