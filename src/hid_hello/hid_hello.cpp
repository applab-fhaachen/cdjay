/*
 * hid_hello.cpp - entry point of the CDJay HID hello world.
 *
 * Build env: pico2_hid_hello (platformio.ini). The Pico is plugged into the
 * CDJ-800 panel:
 *   panel Play button -> HID IN report  -> Mixxx deck 1 play/pause
 *   Mixxx play state  -> HID OUT report -> panel Play light
 *
 * The panel link (PicoTransport) and the button decoder (StatusMessage) are
 * the same ones the MIDI firmware (main2.cpp) uses.
 */

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include "../PicoTransport.h"
#include "../StatusMessage.h"
#include "hid.h"
#include "cdjay_hid.h"

// GP15 is the 3.3 V supply (VA) of the TXS0108E level shifter on the test board.
#define PIN_SHIFTER_VA     15

// Play light on the panel: display group 5, byte 13, bit 5 (as in main2.cpp).
#define DISP_GROUP_LIGHTS  5
#define LIGHT_PLAY_INDEX   13
#define LIGHT_PLAY_BIT     5

// No status frame for this long = panel offline (same value as main2.cpp).
#define PANEL_TIMEOUT_MS   500

static void set_play_light(bool on) {
    uint8_t v = pico_spi_slave_get_display_byte(DISP_GROUP_LIGHTS, LIGHT_PLAY_INDEX);
    bitWrite(v, LIGHT_PLAY_BIT, on);
    pico_spi_slave_set_display_byte(DISP_GROUP_LIGHTS, LIGHT_PLAY_INDEX, v);
}

void setup() {
    // Power the level shifter first so the panel lines are live.
    pinMode(PIN_SHIFTER_VA, OUTPUT);
    digitalWrite(PIN_SHIFTER_VA, HIGH);
    delay(10);

    // The Pico core starts USB before setup(); set our identity, then add HID.
    if (!TinyUSBDevice.isInitialized()) TinyUSBDevice.begin(0);
    TinyUSBDevice.setID(CDJAY_USB_VID, CDJAY_USB_PID);
    TinyUSBDevice.setManufacturerDescriptor(CDJAY_MANUFACTURER);
    TinyUSBDevice.setProductDescriptor(CDJAY_PRODUCT);

    Serial.begin(115200);
    hidSetup();

    // Re-enumerate so the PC sees the new ID and the HID interface.
    TinyUSBDevice.detach();
    delay(300);
    TinyUSBDevice.attach();

    pico_spi_slave_init();
    set_play_light(false);
}

void loop() {
#ifdef TINYUSB_NEED_POLLING_TASK
    TinyUSBDevice.task();
#endif

    // Panel -> PC: Play button state from the newest status frame.
    uint8_t frame[BUFFER_LENGTH];
    static uint32_t last_frame_ms = 0;
    static bool panel_online = false;
    if (pico_spi_slave_read_frame(frame)) {
        const StatusMessage msg = StatusMessage::createMessage(frame);
        hidSetPlayButton(bitRead(msg.buttons(), (uint8_t)Button::Play));
        last_frame_ms = millis();
        if (!panel_online) { panel_online = true; Serial.println("Panel online"); }
    } else if (panel_online && millis() - last_frame_ms > PANEL_TIMEOUT_MS) {
        panel_online = false;
        Serial.println("Panel offline (no frames for 500 ms)");
    }
    hidLoop();

    // PC -> panel: Play light follows the OUT report (written only on a change).
    static bool light_shown = false;
    const bool led = hidPlayLed();
    if (led != light_shown) {
        light_shown = led;
        set_play_light(led);
        Serial.printf("Play LED from PC: %s\n", led ? "on" : "off");
    }
}
