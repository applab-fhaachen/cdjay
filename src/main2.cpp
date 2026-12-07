/**
 * CDJay - CDJ-800 front panel -> USB-MIDI (registers as "PIONEER CDJ-850")
 *
 * The Pico replaces the CDJ-800 MAIN board. The front panel is the SPI master
 * and polls us with 20-byte status frames; we answer with display frames.
 *
 * Libraries used here:
 *  - Arduino-Pico core: millis(), constrain(), map(), bitRead(), bitWrite(),
 *    Serial (readStringUntil(), printf()), String
 *  - Adafruit TinyUSB: USB device + USB-MIDI interface
 *  - FortySevenEffects MIDI Library: MIDI.sendNoteOn() / sendControlChange()
 *
 * Serial (115200) is only used for the "bpm" and "track" commands.
 * [CHANGED] All debug code (PanelDebug, link statistics, button/status
 * printing, frame counters) was removed; it is in the git history.
 *
 * Change markers: lines tagged [CHANGED] were simplified in the clean-up;
 * the tag says which library function replaced the hand-written code.
 */

#include <Arduino.h>
#include <Adafruit_TinyUSB.h>
#include <MIDI.h>
#include "StatusMessage.h"
#include "PicoTransport.h"
#include "PanelDisplay.h"
#include "hardware/watchdog.h"
#include <EEPROM.h>

// --- hang tracing ----------------------------------------------------------------
// The Pico froze a few times (panel stuck, USB gone). A 1 s hardware watchdog
// restarts it, and the loop writes which part it is in to a watchdog scratch
// register, which survives that restart. "status" prints what was found.
// scratch[0] = loop stage, scratch[1] = watchdog resets, scratch[2] = 1 while
// the transport's timer interrupt runs (set in PicoTransport.cpp).
enum Stage : uint32_t {
    STAGE_USB = 1, STAGE_MIDI_READ, STAGE_READ_FRAME, STAGE_HANDLE_PACKET,
    STAGE_TIMEOUT, STAGE_SERIAL, STAGE_LED,
};
static const char *const STAGE_NAMES[] = {
    "?", "USB task", "MIDI.read", "read_frame", "handle_cdj_packet",
    "panel timeout", "serial commands", "status LED",
};
#define WATCHDOG_MAGIC 0xCD1A0000u
static inline void stage(Stage s) { watchdog_hw->scratch[0] = WATCHDOG_MAGIC | s; }
static bool     wd_reset = false;
static uint32_t wd_last_stage = 0, wd_resets = 0, wd_in_irq = 0;

Adafruit_USBD_MIDI usb_midi;
MIDI_CREATE_INSTANCE(Adafruit_USBD_MIDI, usb_midi, MIDI);

#define PIN_STATUS_LED  LED_BUILTIN
// MIDI channel the panel sends and listens on, 1..4 (= Mixxx deck 1..4 in the
// CDJ-850 mapping). Chosen with DELETE + CALL < / > and kept in flash.
static uint8_t midi_ch = 1;
#define MIDI_CH_MAX 4

// On the CDJ-800 test board GP15 is the 3.3 V supply (VA) of the TXS0108E
// level shifter. It must be driven HIGH before SPI can see anything.
#define PIN_SHIFTER_VA  15

// [CHANGED] The breadboard Play/Cue buttons on GP14/GP15 were removed: they
// were switched off (GP15 powers the level shifter) and could not be used.

// [CHANGED] The note_for() switch is now a lookup table, indexed by Button.
// CDJ-850 MIDI layout, matching Mixxx's bundled "Pioneer CDJ-850" mapping
// (channel 1 = [Channel1]). Buttons Mixxx does not use get 0x60 + index.
static const uint8_t NOTE_FOR[] = {
    0x01, // Cue            cue_default
    0x21, // Rev            reverse
    0x07, // CueOut         loop_out
    0x06, // CueIn          loop_in
    0x1C, // Beat8          hotcue 4
    0x1A, // Beat4          hotcue 3
    0x19, // Beat2          hotcue 2
    0x18, // Beat1          hotcue 1
    0x08, // Reloop         reloop_exit
    0x00, // Play           play
    0x02, // SearchFwd      fwd
    0x03, // SearchRev      back
    0x04, // TrackSearchFwd [Playlist] SelectNextTrack
    0x05, // TrackSearchRev [Playlist] SelectPrevTrack
    0x11, // MasterTempo    keylock
    0x6F, // Tempo          (unmapped)
    0x70, // Vinyl          (unmapped)
    0x2F, // Eject          eject
    0x72, // QuickReturn    (unmapped)
    0x73, // FolderFwd      (unmapped)
    0x74, // FolderRev      (unmapped)
    0x75, // TimeMode       (unmapped)
    0x76, // TextMode       (unmapped)
    0x0D, // Delete         (MIDI channel menu, not sent)
    0x78, // Memory         (unmapped)
    0x79, // CallRev        (MIDI channel menu, not sent)
    0x7A, // CallFwd        (MIDI channel menu, not sent)
};
static_assert(sizeof(NOTE_FOR) == (size_t)Button::Count, "one note per button");

#define MIDI_NOTE_JOG_TOUCH  0x20  // scratch2_enable (top plate touched in Vinyl mode)
// CC 0x1D (rate) is no longer sent: see send_tempo().
#define MIDI_CC_JOG          0x30  // jog_wheel (pitch bend), relative around 0x40
#define MIDI_CC_JOG_SCRATCH  0x10  // jog_scratch, relative around 0x40

// Raw pitch fader endpoints, measured on the CDJ-800 panel, 2026-11-18.
#ifndef PITCH_RAW_MIN
#define PITCH_RAW_MIN 4388
#endif
#ifndef PITCH_RAW_MAX
#define PITCH_RAW_MAX 65472
#endif
// Fader center (the notch). The ends are not symmetric around it, so each half
// is scaled on its own; a single linear map put 0 % at 34930 and showed 0.42 %
// in the notch at +-6 %.
#ifndef PITCH_RAW_CENTER
#define PITCH_RAW_CENTER 32768
#endif
// Dead zone around the center, in 1/1000 of half the travel (0.5 %).
#ifndef PITCH_DEADZONE
#define PITCH_DEADZONE 5
#endif
// The raw value falls as the fader moves toward "+" on this panel, so it is
// flipped (checked on the display and in Mixxx).
#ifndef PITCH_INVERT
#define PITCH_INVERT 1
#endif
// Set to 1 if turning the jog clockwise moves the track backwards in Mixxx.
#ifndef JOG_INVERT
#define JOG_INVERT 0
#endif
// 0: Vinyl LED on = scratch, off = pitch bend (normal). 1 flips the jog mode
// against the LED. Tried on 2026-12-03 and reverted: 0 is right on the panel.
#ifndef VINYL_INVERT
#define VINYL_INVERT 0
#endif
// No valid frame for this long -> panel considered offline, notes released.
#define PANEL_TIMEOUT_MS 500

// Display BPM. Our Mixxx script sends deck 1's BPM (pitch already applied) as
// BPM x 10 in two CCs: 0x60 = high 7 bits, 0x61 = low 7 bits. Until the first
// one arrives, the base BPM ("bpm" command) scaled by the pitch fader is shown.
#define MIDI_CC_BPM_MSB 0x60
#define MIDI_CC_BPM_LSB 0x61
#ifndef DEFAULT_BASE_BPM
#define DEFAULT_BASE_BPM 128.0f
#endif
// Pitch ranges cycled by the TEMPO button, in hundredths of a percent.
static const long    TEMPO_RANGES[] = {600, 1000, 1600, 10000};
static const uint8_t TEMPO_RANGE_COUNT = 4;
static const uint8_t TEMPO_RANGE_WIDE = 3;

// Indicator lights: display group 5, byte 12 / 13.
// [CHANGED] Stored as bit numbers instead of masks, so Arduino's bitWrite()
// can switch them.
#define DISP_GROUP_LIGHTS 5
#define DISP_IDX_JOG      17
struct Light { uint8_t index, bit; };
// Lights switched by the firmware itself (Mixxx has no state for these).
static const Light LIGHT_VINYL = {12, 4};
static const Light LIGHT_WIDE  = {12, 2};
// Lights switched by Mixxx's output mappings (mixxx/Pioneer CDJ-850.midi.xml,
// <outputs>): Note On ch 1 on the same note as the button's input,
// 0x7F = on, 0x00 = off. So the panel matches Mixxx however a function was
// switched (panel, mouse, keyboard).
struct MixxxLight { uint8_t note; Light light; };
static const MixxxLight MIXXX_LIGHTS[] = {
    {0x00, {13, 5}},  // Play     play_indicator
    {0x01, {13, 4}},  // Cue      cue_indicator
    {0x21, {13, 3}},  // Rev      reverse
    {0x06, {13, 2}},  // Cue In   loop_enabled
    {0x07, {13, 6}},  // Cue Out  loop_enabled
    {0x18, {12, 6}},  // Beat 1   hotcue_1_enabled
    {0x19, {12, 7}},  // Beat 2   hotcue_2_enabled
    {0x1A, {13, 0}},  // Beat 4   hotcue_3_enabled
    {0x1C, {13, 1}},  // Beat 8   hotcue_4_enabled
    {0x11, {12, 3}},  // MT       keylock
};
static const uint8_t MIXXX_LIGHT_COUNT = sizeof(MIXXX_LIGHTS) / sizeof(MIXXX_LIGHTS[0]);
#define MIXXX_NOTE_KEYLOCK 0x11  // also switches the MT mark next to the tempo
// Lights that are on while their button is held (no Mixxx state to show).
// Quick Return: 12 bit 5 per AlejandroPerez92/cdj800spi.
// Reloop: not documented there (its "Auxiliary7" is 13 bit 7).
// Both confirmed on the CDJ-800 panel, 2026-12-02.
struct HeldLight { Button button; Light light; };
static const HeldLight HELD_LIGHTS[] = {
    {Button::QuickReturn, {12, 5}}, {Button::Reloop, {13, 7}},
};

// Incoming from Mixxx: deck 1 playing (127) or stopped (0). Turns the jog ring.
#define MIDI_CC_DECK_PLAYING 0x52
// Jog ring while the deck plays: 135 positions per turn, one turn per 1.8 s
// (33 1/3 rpm, like a record) -> one step every 13 ms.
#define JOG_RING_STEP_MS     13

// Browse mode (Mohamed): press MEMORY to open/close the track list. (TIME MODE
// + TEXT MODE held together cannot work: the panel never reports both at once.)
// The jog then scrolls Mixxx's library like the real CDJ-850 browse knob,
// and Play or Cue loads the selected track into deck 1.
#define BROWSE_PULSES_PER_STEP  8     // jog pulses per list entry (lower = faster)
#define MIDI_CC_BROWSE          0x4F  // select_track_knob: +1..+30 = 0x01..0x1E, -1..-30 = 0x7F..0x62
#define MIDI_NOTE_LOAD          0x33  // LoadSelectedTrack (browse knob push)
#define MIDI_NOTE_LIBRARY       0x34  // big library view: 127 = open, 0 = close

// --- state -----------------------------------------------------------------
static uint32_t last_buttons = 0;
static uint16_t last_jog_pulse = 0;
static bool     panel_online = false;
static bool     jog_touched = false;   // scratch active (Vinyl on + hand on the plate)
static unsigned long last_frame_ms = 0;

static uint16_t mixxx_lights = 0;       // one bit per MIXXX_LIGHTS entry
static bool     deck_playing = false;   // Mixxx's play state (jog ring)
static bool     master_tempo = false;   // Mixxx's keylock (MT mark)
static bool     vinyl = false;
static int      jog_ring = 1;           // 1..135
static unsigned long last_ring_step_ms = 0;
static bool     browsing = false;
static uint16_t browse_pos = 1;         // position shown in the track field
static int      browse_pulses = 0;      // jog pulses not yet turned into a list step
static uint32_t load_release_pending = 0;  // Play / Cue that loaded a track
static float    base_bpm = DEFAULT_BASE_BPM;
static uint8_t  tempo_range = 0;        // index into TEMPO_RANGES (starts at +-6 %)
static int16_t  tempo_hundredths = 0;
static uint16_t track_number = 1;
static bool     display_dirty = true;
static int16_t  shown_tempo = INT16_MIN;
static int      shown_bpm = -1;

// --- panel output ------------------------------------------------------------
static void set_light(const Light &l, bool on) {
    uint8_t v = pico_spi_slave_get_display_byte(DISP_GROUP_LIGHTS, l.index);
    bitWrite(v, l.bit, on);  // [CHANGED] Arduino bitWrite() instead of |= mask / &= ~mask
    pico_spi_slave_set_display_byte(DISP_GROUP_LIGHTS, l.index, v);
}

static void set_jog_ring(uint8_t pos) {
    for (uint8_t g = 0; g < DISPLAY_GROUPS; ++g)
        pico_spi_slave_set_display_byte(g, DISP_IDX_JOG, pos);
}

static void update_lights(uint32_t buttons) {
    for (uint8_t i = 0; i < MIXXX_LIGHT_COUNT; ++i)
        set_light(MIXXX_LIGHTS[i].light, bitRead(mixxx_lights, i));
    for (const HeldLight &h : HELD_LIGHTS)
        set_light(h.light, bitRead(buttons, (uint8_t)h.button));
    set_light(LIGHT_VINYL, vinyl);
    set_light(LIGHT_WIDE, tempo_range == TEMPO_RANGE_WIDE);
}

// Pitch fader position, -1 ("-" end) .. 0 (notch) .. +1 ("+" end).
// Each half is scaled to its own end, since the ends are not symmetric.
static float fader_pos(float raw) {
    const float p = constrain(raw, (float)PITCH_RAW_MIN, (float)PITCH_RAW_MAX);
    float pos = p >= PITCH_RAW_CENTER
        ? (p - PITCH_RAW_CENTER) / (float)(PITCH_RAW_MAX - PITCH_RAW_CENTER)
        : (p - PITCH_RAW_CENTER) / (float)(PITCH_RAW_CENTER - PITCH_RAW_MIN);
    if (PITCH_INVERT) pos = -pos;                            // low raw = "+" on this panel
    if (fabsf(pos) * 1000.0f < PITCH_DEADZONE) pos = 0.0f;   // notch reads exactly 0
    return pos;
}

// The fader is analog and its raw value jitters by a few counts at rest. At
// +-6 % one 0.02 step is only ~95 counts, so a fader resting near a step border
// flickered between two values (e.g. -4.94 / -4.96) on the display and in
// Mixxx. Two fixes: the raw value is smoothed, and the shown value only moves
// once the fader is two steps away from it (hysteresis). Two, not one: a light
// touch pushes the fader one step (0.02 % at +-6 %) and it stays there, which
// showed up as BPM changes in Mixxx (measured 2026-12-02).
#ifndef PITCH_SMOOTH
#define PITCH_SMOOTH 0.25f   // smoothing per frame (~2 ms); 1 = off
#endif
static float pitch_smoothed = -1.0f;

// Pitch fader -> tempo deviation in hundredths of a percent for the current range.
static int16_t tempo_from_pitch(uint16_t raw) {
    if (pitch_smoothed < 0.0f) pitch_smoothed = raw;
    pitch_smoothed += PITCH_SMOOTH * ((float)raw - pitch_smoothed);

    const long range = TEMPO_RANGES[tempo_range];
    const float h = fader_pos(pitch_smoothed) * range;
    // Same steps as the CDJ-800 shows: 0.02 % at +-6, 0.05 % at +-10/16, 0.5 % wide.
    const long step = range <= 600 ? 2 : range <= 1600 ? 5 : 50;
    const long rounded = lroundf(h / step) * step;
    // Keep the current value until the fader is two steps away from it.
    // (Range changes always take the new value: the old one is meaningless.)
    static int8_t last_range = -1;
    // The notch (0) and both ends (+-range) are taken at once: the fader cannot
    // go a step past an end, so with hysteresis -6.00 stuck at -5.98.
    if (labs(rounded) >= range) return (int16_t)(rounded > 0 ? range : -range);
    if (last_range == (int8_t)tempo_range && rounded != 0 &&
        fabsf(h - tempo_hundredths) < 2 * step) {
        return tempo_hundredths;
    }
    last_range = (int8_t)tempo_range;
    return (int16_t)rounded;
}

static int  host_bpm10 = -1;      // BPM x 10 from Mixxx, -1 = none received yet
static uint8_t host_bpm_msb = 0;

static void refresh_display(void) {
    int bpm = host_bpm10 >= 0
        ? (host_bpm10 + 5) / 10
        : (int)lroundf(base_bpm * (10000.0f + tempo_hundredths) / 10000.0f);
    // Only whole BPM fit on the display. Near a .5 border (115.5) the rounding
    // flipped 115/116, so keep the shown value until Mixxx's BPM is 0.2 past
    // the border.
    if (host_bpm10 > 0 && shown_bpm > 0 && abs(host_bpm10 - shown_bpm * 10) <= 7)
        bpm = shown_bpm;
    if (!display_dirty && bpm == shown_bpm && tempo_hundredths == shown_tempo) return;
    display_dirty = false;
    shown_bpm = bpm;
    shown_tempo = tempo_hundredths;
    if (host_bpm10 == 0) panel_display::clear_bpm();  // no track loaded in Mixxx
    else panel_display::set_bpm((uint16_t)max(bpm, 0));
    panel_display::set_tempo(tempo_hundredths, tempo_range == TEMPO_RANGE_WIDE, master_tempo);
    panel_display::set_track(browsing ? browse_pos : track_number);
}

// Tempo to Mixxx: exactly what the display shows, not a 7-bit fader position
// (128 steps were 0.09 % apart at +-6 %: -3.00 on the CDJ was -2.96 in Mixxx).
// CC 0x62 = range in % (6, 10, 16, 100), then the tempo in hundredths of a
// percent + 8192 as 14 bits: CC 0x63 high 7 bits, CC 0x64 low 7 bits. Our
// Mixxx script sets rateRange and rate when the low byte arrives.
#define MIDI_CC_TEMPO_RANGE 0x62
#define MIDI_CC_TEMPO_MSB   0x63
#define MIDI_CC_TEMPO_LSB   0x64
static int16_t sent_tempo = INT16_MIN;
static int8_t  sent_range = -1;

static void send_tempo(void) {
    if (tempo_hundredths == sent_tempo && tempo_range == sent_range) return;
    sent_tempo = tempo_hundredths;
    sent_range = (int8_t)tempo_range;
    const uint16_t v = (uint16_t)(tempo_hundredths + 8192);
    MIDI.sendControlChange(MIDI_CC_TEMPO_RANGE, (uint8_t)(TEMPO_RANGES[tempo_range] / 100), midi_ch);
    MIDI.sendControlChange(MIDI_CC_TEMPO_MSB, (uint8_t)((v >> 7) & 0x7F), midi_ch);
    MIDI.sendControlChange(MIDI_CC_TEMPO_LSB, (uint8_t)(v & 0x7F), midi_ch);
}

// Lights from Mixxx's output mappings. The MIDI Library delivers a Note On
// with velocity 0 to the Note Off handler (HandleNullVelocityNoteOnAsNoteOff),
// so the two handlers are "on" and "off".
static void set_light_from_mixxx(byte channel, byte note, bool on) {
    if (channel != midi_ch) return;
    for (uint8_t i = 0; i < MIXXX_LIGHT_COUNT; ++i) {
        if (MIXXX_LIGHTS[i].note != note) continue;
        bitWrite(mixxx_lights, i, on);
        set_light(MIXXX_LIGHTS[i].light, on);
    }
    if (note == MIXXX_NOTE_KEYLOCK && master_tempo != on) {
        master_tempo = on;
        display_dirty = true;
        refresh_display();
    }
}
static void on_note_on(byte channel, byte note, byte) { set_light_from_mixxx(channel, note, true); }
static void on_note_off(byte channel, byte note, byte) { set_light_from_mixxx(channel, note, false); }

// CCs from Mixxx: play state, and the BPM (latch the high byte, apply on the low byte).
static void on_midi_cc(byte channel, byte cc, byte value) {
    if (channel != midi_ch) return;
    if (cc == MIDI_CC_DECK_PLAYING) {
        deck_playing = value > 0;
    } else if (cc == MIDI_CC_BPM_MSB) {
        host_bpm_msb = value;
    } else if (cc == MIDI_CC_BPM_LSB) {
        host_bpm10 = (host_bpm_msb << 7) | value;
        refresh_display();
    }
}

// --- MIDI ------------------------------------------------------------------------
// Release is Note On with velocity 0, like the real CDJ-850. Mixxx's
// "Pioneer CDJ-850" mapping only binds status 0x90; a real Note Off (0x80)
// is ignored, so Cue stayed "held" and Search / hot cues never released.
static void send_note(uint8_t note, bool down) {
    MIDI.sendNoteOn(note, down ? 127 : 0, midi_ch);
}

static void release_all(void) {
    for (uint8_t i = 0; i < (uint8_t)Button::Count; ++i)
        if (bitRead(last_buttons, i)) send_note(NOTE_FOR[i], false);  // [CHANGED] bitRead()
    last_buttons = 0;
    if (jog_touched) send_note(MIDI_NOTE_JOG_TOUCH, false);
    jog_touched = false;
    load_release_pending = 0;
    update_lights(0);
}

static void on_button_down(Button btn) {
    switch (btn) {
        // Play, Cue, Master Tempo: no local state. The note goes to Mixxx, and
        // Mixxx's answer (on_note_on / on_note_off) sets the lights and MT.
        case Button::Vinyl: vinyl = !vinyl; break;
        case Button::Tempo:
            tempo_range = (tempo_range + 1) % TEMPO_RANGE_COUNT;
            display_dirty = true;
            break;
        case Button::TrackSearchFwd: if (track_number < 999) { track_number++; display_dirty = true; } break;
        case Button::TrackSearchRev: if (track_number > 1)   { track_number--; display_dirty = true; } break;
        default: break;
    }
}

// --- browse mode -------------------------------------------------------------
static void set_browse(bool on) {
    browsing = on;
    browse_pos = 1;
    browse_pulses = 0;
    send_note(MIDI_NOTE_LIBRARY, on);   // big library view on the PC
    display_dirty = true;
    refresh_display();
}

// --- MIDI channel menu -------------------------------------------------------
// DELETE opens / closes it, CALL < / > pick channel 1..4. The text line shows
// "MIDI CH n" while it is open. The channel is kept in flash (EEPROM
// emulation), written when the menu closes.
#define EEPROM_MAGIC      0xC4   // byte 0: marks a saved channel in byte 1
#define EEPROM_ADDR_CH    1
static bool    channel_menu = false;
static uint8_t saved_ch = 1;

static void show_channel(void) {
    char text[panel_display::TEXT_CHARS + 1];
    snprintf(text, sizeof(text), "MIDI CH %u", midi_ch);
    panel_display::set_text(text);
}

static void set_channel(uint8_t ch) {
    ch = constrain(ch, 1, MIDI_CH_MAX);
    if (ch == midi_ch) return;
    // Let go of everything on the old channel first.
    if (jog_touched) send_note(MIDI_NOTE_JOG_TOUCH, false);
    jog_touched = false;
    if (browsing) set_browse(false);
    midi_ch = ch;
    // Lights, play state and BPM belonged to the old deck: wait for the new one.
    mixxx_lights = 0;
    deck_playing = false;
    host_bpm10 = 0;                      // BPM field blank until the deck sends
    update_lights(last_buttons);
    sent_tempo = INT16_MIN;              // send tempo and range on the new channel
    send_tempo();
    display_dirty = true;
    refresh_display();
}

static void set_channel_menu(bool on) {
    channel_menu = on;
    if (on) {
        show_channel();
        return;
    }
    panel_display::clear_text();
    if (midi_ch != saved_ch) {
        EEPROM.write(0, EEPROM_MAGIC);
        EEPROM.write(EEPROM_ADDR_CH, midi_ch);
        EEPROM.commit();
        saved_ch = midi_ch;
    }
}

static void handle_cdj_packet(const StatusMessage &msg) {
    const uint32_t buttons = msg.buttons();
    const uint32_t changed = buttons ^ last_buttons;

    for (uint8_t i = 0; i < (uint8_t)Button::Count; ++i) {
        if (!bitRead(changed, i)) continue;               // [CHANGED] bitRead()
        const bool down = bitRead(buttons, i);
        const Button btn = (Button)i;
        // DELETE and CALL < / > belong to the channel menu (not sent to Mixxx).
        if (btn == Button::Delete) {
            if (down) set_channel_menu(!channel_menu);
            continue;
        }
        if (btn == Button::CallRev || btn == Button::CallFwd) {
            if (down && channel_menu) {
                set_channel(btn == Button::CallFwd ? midi_ch + 1 : midi_ch - 1);
                show_channel();
            }
            continue;
        }
        if (btn == Button::Memory) {    // opens / closes browse mode
            if (down) set_browse(!browsing);
            continue;
        }
        if (browsing && (btn == Button::Play || btn == Button::Cue)) {
            if (down) {                 // load the selected track, leave browse mode
                send_note(MIDI_NOTE_LOAD, true);
                send_note(MIDI_NOTE_LOAD, false);
                set_browse(false);
                bitSet(load_release_pending, i);
            }
            continue;
        }
        // The Play / Cue press that loaded a track is not sent to Mixxx, so
        // its release is swallowed too.
        if (!down && bitRead(load_release_pending, i)) {
            bitClear(load_release_pending, i);
            continue;
        }
        send_note(NOTE_FOR[i], down);
        if (down) on_button_down(btn);
    }
    if (changed) update_lights(buttons);
    last_buttons = buttons;

    // Jog: the counter wraps at 16 bit; the signed cast handles that.
    const int16_t delta = (int16_t)(msg.jogPulse - last_jog_pulse);
    last_jog_pulse = msg.jogPulse;

    // Vinyl ON  -> hand on the plate: Note 0x20 held (Mixxx stops the track,
    //              like a record), movement on CC 0x10 scratches.
    // Vinyl OFF -> pitch bend / nudge on CC 0x30; the plate is ignored.
    const bool scratch_mode = VINYL_INVERT ? !vinyl : vinyl;
    const bool touched = panel_online && scratch_mode && !browsing && msg.jogTouched;
    if (touched != jog_touched) {
        jog_touched = touched;
        send_note(MIDI_NOTE_JOG_TOUCH, touched);
    }

    if (panel_online && delta != 0 && browsing) {
        // Jog scrolls the list: whole steps go out on the browse-knob CC,
        // the remainder waits for the next frame.
        browse_pulses += JOG_INVERT ? -delta : delta;
        const int steps = constrain(browse_pulses / BROWSE_PULSES_PER_STEP, -30, 30);
        if (steps != 0) {
            browse_pulses -= steps * BROWSE_PULSES_PER_STEP;
            MIDI.sendControlChange(MIDI_CC_BROWSE, (uint8_t)(steps & 0x7F), midi_ch);
            browse_pos = constrain(browse_pos + steps, 1, 999);
            display_dirty = true;
        }
    } else if (panel_online && delta != 0) {
        const uint8_t cc = jog_touched ? MIDI_CC_JOG_SCRATCH : MIDI_CC_JOG;
        int remaining = JOG_INVERT ? -delta : delta;
        while (remaining != 0) {   // relative CC: 64 = no move, 65..127 fwd, 1..63 rev
            const int step = constrain(remaining, -63, 63);
            MIDI.sendControlChange(cc, (uint8_t)(64 + step), midi_ch);
            remaining -= step;
        }
        jog_ring = ((jog_ring - 1 + delta) % 135 + 135) % 135 + 1;
        set_jog_ring((uint8_t)jog_ring);
    }

    tempo_hundredths = tempo_from_pitch(msg.pitch);
    send_tempo();
    refresh_display();
}

// --- serial commands ---------------------------------------------------------------
// [CHANGED] Serial.readStringUntil() + String methods (trim, startsWith,
// substring, toFloat, toInt) replace the hand-written character buffer and
// sscanf() parsing.
// "jogmon": print frame byte 3 and byte 12 (jog flags) whenever they change,
// to find the jog touch sensor bit.
static bool jogmon = false;
static uint8_t jogmon_b3 = 0xFF, jogmon_b12 = 0xFF;
static void jogmon_frame(const uint8_t *frame) {
    if (!jogmon) return;
    const uint8_t b12 = frame[12] & ~0xC0;  // without moving / direction
    if (frame[3] == jogmon_b3 && b12 == jogmon_b12) return;
    jogmon_b3 = frame[3]; jogmon_b12 = b12;
    Serial.printf("%lu byte3=%02X byte12=%02X (full %02X)\n",
                  millis(), frame[3], b12, frame[12]);
}

static void poll_serial(void) {
    if (!Serial.available()) return;
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.startsWith("bpm ")) {
        const float b = line.substring(4).toFloat();
        if (b > 0.0f && b < 400.0f) {
            base_bpm = b; display_dirty = true; refresh_display();
            Serial.printf("base BPM = %.1f\n", base_bpm);
        } else {
            Serial.println("bpm must be 1..399");
        }
    } else if (line.startsWith("track ")) {
        const long t = line.substring(6).toInt();
        if (t >= 1 && t <= 999) {
            track_number = (uint16_t)t; display_dirty = true; refresh_display();
            Serial.printf("track = %u\n", track_number);
        } else {
            Serial.println("track must be 1..999");
        }
    } else if (line == "lamp") {
        panel_display::lamp_test();
        Serial.println("lamp test: all display bytes 1..16 = FF ('clear' to undo)");
    } else if (line == "clear") {
        panel_display::blank_all();
        update_lights(0);
        display_dirty = true; refresh_display();
        Serial.println("display cleared and redrawn");
    } else if (line == "textoff") {
        panel_display::clear_text();
        Serial.println("text line off");
    } else if (line.startsWith("text ")) {
        panel_display::set_text(line.c_str() + 5);
        Serial.printf("text = \"%.9s\"\n", line.c_str() + 5);
    } else if (line.startsWith("set ")) {
        // set <group> <index> <hex value>: raw display byte, for mapping the panel.
        int g = -1, i = -1; unsigned v = 0;
        if (sscanf(line.c_str() + 4, "%d %d %x", &g, &i, &v) == 3 &&
            pico_spi_slave_set_display_byte((uint8_t)g, (uint8_t)i, (uint8_t)v)) {
            Serial.printf("group %d byte %d = %02X\n", g, i, v);
        } else {
            Serial.println("set <group 0..5> <index 1..17> <hex>");
        }
    } else if (line == "status") {
        if (!wd_resets) {
            Serial.println("no watchdog resets since power-up");
        } else {
            const uint32_t st = wd_last_stage < sizeof(STAGE_NAMES) / sizeof(STAGE_NAMES[0]) ? wd_last_stage : 0;
            Serial.printf("watchdog resets: %lu, last one %s, hung in: %s%s\n",
                          (unsigned long)wd_resets, wd_reset ? "this boot" : "earlier",
                          STAGE_NAMES[st], wd_in_irq ? " (inside the transport timer interrupt)" : "");
        }
    } else if (line == "jogmon") {
        jogmon = !jogmon; jogmon_b3 = jogmon_b12 = 0xFF;
        Serial.println(jogmon ? "jog monitor on" : "jog monitor off");
    } else if (line.length()) {
        Serial.println("commands: bpm <value> | track <n> | lamp | clear | status | text <s> | textoff | set <g> <i> <hex> | jogmon");
    }
}

void setup() {
    // Power the level shifter first so the SPI lines are live before init.
    pinMode(PIN_SHIFTER_VA, OUTPUT);
    digitalWrite(PIN_SHIFTER_VA, HIGH);
    delay(10);
    pinMode(PIN_STATUS_LED, OUTPUT);

    if (!TinyUSBDevice.isInitialized()) TinyUSBDevice.begin(0);
    TinyUSBDevice.setManufacturerDescriptor("Pioneer DJ");
    TinyUSBDevice.setProductDescriptor("PIONEER CDJ-850");
    usb_midi.setStringDescriptor("PIONEER CDJ-850 MIDI");
    // MIDI channel saved by the channel menu (DELETE).
    EEPROM.begin(256);
    if (EEPROM.read(0) == EEPROM_MAGIC) {
        const uint8_t ch = EEPROM.read(EEPROM_ADDR_CH);
        if (ch >= 1 && ch <= MIDI_CH_MAX) midi_ch = saved_ch = ch;
    }

    MIDI.setHandleControlChange(on_midi_cc);
    MIDI.setHandleNoteOn(on_note_on);
    MIDI.setHandleNoteOff(on_note_off);
    MIDI.begin(MIDI_CHANNEL_OMNI);
    MIDI.turnThruOff();  // don't echo Mixxx's messages back to it
    Serial.begin(115200);
    Serial.setTimeout(50);  // readStringUntil() gives up after 50 ms without '\n'

    // The core starts USB (serial only) before setup(), so the host may have
    // enumerated the old descriptor. Disconnect long enough for a hub to
    // notice (~100 ms debounce), then reconnect so the host reads the full
    // descriptor with MIDI and the CDJ-850 name.
    TinyUSBDevice.detach();
    delay(300);
    TinyUSBDevice.attach();

    // Hang tracing: read what the last watchdog reset left behind.
    if (watchdog_caused_reboot() && (watchdog_hw->scratch[0] & 0xFFFF0000u) == WATCHDOG_MAGIC) {
        wd_reset = true;
        wd_last_stage = watchdog_hw->scratch[0] & 0xFFFFu;
        wd_in_irq = watchdog_hw->scratch[2];
        wd_resets = watchdog_hw->scratch[1] + 1;
    } else {
        wd_resets = 0;
    }
    watchdog_hw->scratch[1] = wd_resets;
    watchdog_hw->scratch[2] = 0;

    pico_spi_slave_init();
    set_jog_ring((uint8_t)jog_ring);
    update_lights(0);
    refresh_display();
    watchdog_enable(1000, true);  // restart if the loop stops for 1 s
}

void loop() {
    watchdog_update();
    stage(STAGE_USB);
#ifdef TINYUSB_NEED_POLLING_TASK
    TinyUSBDevice.task();
#endif
    stage(STAGE_MIDI_READ);
    // Read everything Mixxx has sent, not one message per loop: light and BPM
    // bursts otherwise queue up behind each other. Capped to keep the loop short.
    for (uint8_t n = 0; n < 32 && MIDI.read(); ++n) {}
    const unsigned long now = millis();

    uint8_t frame[BUFFER_LENGTH];
    stage(STAGE_READ_FRAME);
    if (pico_spi_slave_read_frame(frame)) {  // [CHANGED] only valid frames arrive here
        stage(STAGE_HANDLE_PACKET);
        jogmon_frame(frame);
        handle_cdj_packet(StatusMessage::createMessage(frame));
        last_frame_ms = now;
        panel_online = true;
    }

    stage(STAGE_TIMEOUT);
    if (panel_online && now - last_frame_ms > PANEL_TIMEOUT_MS) {
        panel_online = false;
        release_all();
    }

    stage(STAGE_SERIAL);
    poll_serial();

    stage(STAGE_LED);
    // Jog ring turns while Mixxx plays deck 1, like a record.
    if (deck_playing && now - last_ring_step_ms >= JOG_RING_STEP_MS) {
        last_ring_step_ms = now;
        jog_ring = jog_ring % 135 + 1;
        set_jog_ring((uint8_t)jog_ring);
    }

    // Onboard LED: steady when the panel talks to us, slow blink otherwise.
    digitalWrite(PIN_STATUS_LED, panel_online || (now / 500) % 2);
}
