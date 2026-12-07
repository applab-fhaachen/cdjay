// CDJay: sends deck 1's BPM to the CDJ-800 panel display.
//
// Loaded next to Mixxx's own Pioneer-CDJ-850-scripts.js by
// "CDJay CDJ-850.midi.xml". The panel lights (Play, Cue, Rev, loop, hot cues,
// Master Tempo) and the play state are plain output mappings in that XML.
// Only the BPM is sent from here, because an output mapping can only send a
// fixed "on" and "off" value, not a number.
//
// The value is the deck's current BPM (track BPM with the rate fader
// applied), so at 0 % the panel shows the track's original BPM. Sent as
// BPM x 10 on CC 0x50 (MSB) + CC 0x51 (LSB), channel 1; 0 = no track loaded.
// Must match MIDI_CC_BPM_* in src/main2.cpp.

var CDJay = {};

CDJay.CC_BPM_MSB = 0x50;
CDJay.CC_BPM_LSB = 0x51;

CDJay.sendBpm = function(bpm) {
    var v = Math.round(bpm * 10);
    if (!(v > 0)) v = 0;          // also catches NaN
    if (v > 16383) v = 16383;
    midi.sendShortMsg(0xB0, CDJay.CC_BPM_MSB, (v >> 7) & 0x7F);
    midi.sendShortMsg(0xB0, CDJay.CC_BPM_LSB, v & 0x7F);
};

CDJay.init = function(id, debugging) {
    CDJay.bpmConnection = engine.makeConnection("[Channel1]", "bpm", CDJay.sendBpm);
    CDJay.bpmConnection.trigger();   // send the current value right away
};

CDJay.shutdown = function() {
    CDJay.sendBpm(0);                // blank the BPM field when Mixxx closes
};

// Browse mode (MEMORY on the panel): Note 0x34 127 = open, 0 = close the big
// library view. Set explicitly, since a plain mapping treats the control as a
// toggle and ignores the 0 ("release"), so the view never closed.
CDJay.showLibrary = function(channel, control, value) {
    engine.setValue("[Skin]", "show_maximized_library", value > 0 ? 1 : 0);
};
