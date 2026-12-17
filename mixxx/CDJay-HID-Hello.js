// CDJay HID hello world mapping (Mixxx 2.4+).
// IN  report (Pico -> Mixxx, 20 bytes): [0x00, 0x20, buttons, ...]  Play = byte 2 bit 7
// OUT report (Mixxx -> Pico, 36 bytes): [0x00, 0x21, leds, ...]     Play LED = byte 2 bit 7
// Must match src/hid_hello/cdjay_hid.h.

var CDJayHID = {
    IN_TYPE: 0x20,
    OUT_TYPE: 0x21,
    OUT_SIZE: 36,
    PLAY: 0x80,
    lastButtons: 0,
};

CDJayHID.init = function(id, debugging) {
    // Every change of deck 1's play state sends a new OUT report.
    CDJayHID.playConnection = engine.makeConnection("[Channel1]", "play_indicator", CDJayHID.sendLeds);
    CDJayHID.playConnection.trigger();
};

CDJayHID.shutdown = function() {
    CDJayHID.sendLeds(0);
};

// Called by Mixxx for every IN report.
CDJayHID.incomingData = function(data, length) {
    var bytes = new Uint8Array(data);
    // Find the 0x20 type byte (index 1; index 2 if a report ID byte was added in front).
    var offset = bytes[1] === CDJayHID.IN_TYPE ? 0 : (bytes[2] === CDJayHID.IN_TYPE ? 1 : -1);
    if (offset < 0) {
        return;
    }
    var buttons = bytes[2 + offset];
    var pressed = buttons & ~CDJayHID.lastButtons;   // bits that went 0 -> 1
    CDJayHID.lastButtons = buttons;

    if (pressed & CDJayHID.PLAY) {
        engine.setValue("[Channel1]", "play", !engine.getValue("[Channel1]", "play"));
    }
};

CDJayHID.sendLeds = function(play) {
    var report = new Uint8Array(CDJayHID.OUT_SIZE);
    report[0] = 0x00;
    report[1] = CDJayHID.OUT_TYPE;
    if (play) {
        report[2] |= CDJayHID.PLAY;
    }
    controller.sendOutputReport(0x00, report.buffer);
};
