
function PioneerCDJ850() {}

PioneerCDJ850.debug = false;
PioneerCDJ850.reverse_play = false;
PioneerCDJ850.last_hotcue = 0;

PioneerCDJ850.jog_sensitivity = 2.0;
PioneerCDJ850.scratch_sensitivity = 1.0;

// CDJAY: send deck 1's current BPM (with pitch applied) to the CDJ-800
// panel bridge. 14-bit value = BPM x 10, CC 0x60 = high 7 bits, CC 0x61 =
// low 7 bits (the firmware updates the display when the low byte arrives).
PioneerCDJ850.BPM_CC_MSB = 0x60;
PioneerCDJ850.BPM_CC_LSB = 0x61;

PioneerCDJ850.send_bpm = function(value, group, control) {
    var v = Math.round(value * 10);
    if (v < 0) v = 0;
    if (v > 16383) v = 16383;
    midi.sendShortMsg(0xB0, PioneerCDJ850.BPM_CC_MSB, (v >> 7) & 0x7F);
    midi.sendShortMsg(0xB0, PioneerCDJ850.BPM_CC_LSB, v & 0x7F);
}

// CDJAY: exact tempo from the CDJ-800, so Mixxx matches its display.
// CC 0x62 = range in % (6, 10, 16, 100), CC 0x63/0x64 = tempo in hundredths
// of a percent + 8192 (high/low 7 bits). rate_dir keeps "+" = faster whichever
// slider direction is set in Preferences > Decks.
PioneerCDJ850.tempo_range_pct = 6;
PioneerCDJ850.tempo_hi = 64;

PioneerCDJ850.tempo_range = function(channel, control, value, status, group) {
    if (value > 0) PioneerCDJ850.tempo_range_pct = value;
}
PioneerCDJ850.tempo_msb = function(channel, control, value, status, group) {
    PioneerCDJ850.tempo_hi = value;
}
PioneerCDJ850.tempo_lsb = function(channel, control, value, status, group) {
    var hundredths = ((PioneerCDJ850.tempo_hi << 7) | value) - 8192;
    var range = PioneerCDJ850.tempo_range_pct / 100;          // e.g. 0.06
    engine.setValue(group, "rateRange", range);
    var dir = engine.getValue(group, "rate_dir") < 0 ? -1 : 1;
    engine.setValue(group, "rate", dir * (hundredths / 10000) / range);
}

PioneerCDJ850.init = function(id) {
    PioneerCDJ850.bpm_connection =
        engine.makeConnection("[Channel1]", "bpm", PioneerCDJ850.send_bpm);
    PioneerCDJ850.bpm_connection.trigger();  // send the current value now
}
PioneerCDJ850.shutdown = function(id) {
    PioneerCDJ850.send_bpm(0);  // blank the BPM field
}

PioneerCDJ850.hotcue_activate = function(group,hotcue,value) {
    PioneerCDJ850.last_hotcue = hotcue;
    key = 'hotcue_' + hotcue + '_activate';
    engine.setValue(group,key,value);
}

PioneerCDJ850.reverse_toggle = function(channel, control, value, status, group) {
    if (value == 0)
        return;
    if (PioneerCDJ850.reverse_play)
       PioneerCDJ850.reverse_play = false;
    else
       PioneerCDJ850.reverse_play = true;
    engine.setValue(group,'reverse',PioneerCDJ850.reverse_play);
}

PioneerCDJ850.jog_wheel = function(channel, control, value, status, group) {
    value = (value-0x40) / PioneerCDJ850.jog_sensitivity;
    engine.setValue(group,'jog',value);
};

// CDJAY: Vinyl mode. Note 0x20 = hand on the jog plate (the CDJ-800's touch
// sensor). While it is held the track stops and follows the plate, like a
// record; on release it plays on. Jog pulses per turn: the jog ring has 135
// positions and moves one per pulse.
PioneerCDJ850.JOG_TICKS_PER_TURN = 135;

PioneerCDJ850.deck_number = function(group) {
    return parseInt(group.substring(8, group.length - 1));   // "[Channel1]" -> 1
};

PioneerCDJ850.jog_touch = function(channel, control, value, status, group) {
    var deck = PioneerCDJ850.deck_number(group);
    if (value > 0) {
        var alpha = 1.0 / 8;
        engine.scratchEnable(deck, PioneerCDJ850.JOG_TICKS_PER_TURN, 33 + 1 / 3,
                             alpha, alpha / 32);
    } else {
        engine.scratchDisable(deck);
    }
};

PioneerCDJ850.jog_scratch = function(channel, control, value, status, group) {
    var deck = PioneerCDJ850.deck_number(group);
    var ticks = (value - 0x40) / PioneerCDJ850.scratch_sensitivity;
    if (engine.isScratching(deck)) {
        engine.scratchTick(deck, ticks);
    } else {
        engine.setValue(group, 'jog', ticks);
    }
};

PioneerCDJ850.select_track_knob = function(channel, control, value, status, group) {
    if (value >= 0x01 && value <= 0x1e) {
        value = value;
    } else if (value >= 0x62 && value <= 0x7f) {
        value = 0 - (0x7f-value+1);
    } else {
        return;
    }
    engine.setValue(group,'SelectTrackKnob',value);
};

PioneerCDJ850.hotcue_1_activate = function(channel, control, value, status, group) {
    PioneerCDJ850.hotcue_activate(group,1,value);
}
PioneerCDJ850.hotcue_2_activate = function(channel, control, value, status, group) {
    PioneerCDJ850.hotcue_activate(group,2,value);
}
PioneerCDJ850.hotcue_3_activate = function(channel, control, value, status, group) {
    PioneerCDJ850.hotcue_activate(group,3,value);
}
PioneerCDJ850.hotcue_4_activate = function(channel, control, value, status, group) {
    PioneerCDJ850.hotcue_activate(group,4,value);
}

PioneerCDJ850.hotcue_last_delete = function(channel, control, value, status, group) {
    if (PioneerCDJ850.last_hotcue < 1 || PioneerCDJ850.last_hotcue > 4)
        return;
    key = 'hotcue_' + PioneerCDJ850.last_hotcue + '_clear';
    engine.setValue(group,key,value);
    PioneerCDJ850.last_hotcue = 0;
}
