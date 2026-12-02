#include "PanelDisplay.h"
#include "PicoTransport.h"
#include "PanelFont.h"

namespace panel_display {
namespace {

// Bits of one 7-segment digit in a display byte.
//      a
//    f   b
//      g
//    e   c
//      d
enum : uint8_t {
    SEG_A = 0x02, SEG_B = 0x04, SEG_F = 0x08, SEG_G = 0x10,
    SEG_C = 0x20, SEG_E = 0x40, SEG_D = 0x80,
};

const uint8_t DIGIT[10] = {
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F,          // 0
    SEG_B | SEG_C,                                          // 1
    SEG_A | SEG_B | SEG_G | SEG_E | SEG_D,                  // 2
    SEG_A | SEG_B | SEG_G | SEG_C | SEG_D,                  // 3
    SEG_F | SEG_G | SEG_B | SEG_C,                          // 4
    SEG_A | SEG_F | SEG_G | SEG_C | SEG_D,                  // 5
    SEG_A | SEG_F | SEG_G | SEG_E | SEG_C | SEG_D,          // 6
    SEG_A | SEG_B | SEG_C,                                  // 7
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_E | SEG_F | SEG_G,  // 8
    SEG_A | SEG_B | SEG_C | SEG_D | SEG_F | SEG_G,          // 9
};

// Tempo flag byte (group 1, byte 11).
enum : uint8_t {
    TEMPO_PLUS_BAR = 0x01,  // vertical bar; with the minus bar it forms "+"
    TEMPO_MINUS    = 0x02,
    TEMPO_WIDE     = 0x04,
    TEMPO_MT       = 0x08,
    TEMPO_BASE     = 0x90,  // fixed marks of the tempo field ("TEMPO", "%")
    TEMPO_DP_2     = 0x20,  // decimal point before the last two digits: 3.25
    TEMPO_DP_1     = 0x40,  // decimal point before the last digit:      12.5
};

const uint8_t FIELD_FIRST_BYTE = 11; // ones digit; tens = 12, hundreds = 13
const uint8_t TEXT_GROUPS = 5;       // text line: groups 0..4
const uint8_t TEXT_BYTES  = 10;      // bytes 1..10

void put(uint8_t group, uint8_t index, uint8_t value) {
    pico_spi_slave_set_display_byte(group, index, value);
}

// Three-digit field, ones digit at byte 11. Leading zeros are blank unless
// min_digits asks for them (tempo "0.00" needs all three).
void put_number(uint8_t group, uint16_t value, uint8_t min_digits) {
    if (value > 999) value = 999;
    for (uint8_t i = 0; i < 3; ++i) {
        const bool shown = i < min_digits || value > 0;
        put(group, FIELD_FIRST_BYTE + i, shown ? DIGIT[value % 10] : 0);
        value /= 10;
    }
}

void blank_field(uint8_t group) {
    for (uint8_t i = 0; i < 3; ++i) put(group, FIELD_FIRST_BYTE + i, 0);
}

} // namespace

void set_bpm(uint16_t bpm) { put_number(3, bpm > 399 ? 399 : bpm, 1); }
void clear_bpm() { blank_field(3); }

void set_track(uint16_t track) { put_number(4, track, 1); }
void clear_track() { blank_field(4); }

void set_tempo(int16_t hundredths, bool wide, bool master_tempo) {
    uint8_t flags = TEMPO_BASE;
    if (wide) flags |= TEMPO_WIDE;
    if (master_tempo) flags |= TEMPO_MT;
    if (hundredths > 0) flags |= TEMPO_PLUS_BAR | TEMPO_MINUS;
    else if (hundredths < 0) flags |= TEMPO_MINUS;

    // Only three digits: pick the resolution that fits.
    //   normal: 0.00 .. 9.99 in hundredths, 10.0 .. 16.0 in tenths
    //   wide:   0.0 .. 99.9 in tenths, 100 as a whole number
    uint16_t v = (uint16_t)(hundredths < 0 ? -hundredths : hundredths);
    uint8_t min_digits;
    if (!wide && v < 1000) {
        flags |= TEMPO_DP_2; min_digits = 3;              // 3.25
    } else {
        v /= 10;                                          // tenths
        if (v < 1000) { flags |= TEMPO_DP_1; min_digits = 2; }  // 12.5 / 0.5
        else { v /= 10; min_digits = 1; }                 // 100
    }

    put(1, FIELD_FIRST_BYTE, flags);
    put(1, FIELD_FIRST_BYTE + 1, 0);
    put_number(2, v, min_digits);
}

void clear_tempo() {
    put(1, FIELD_FIRST_BYTE, 0);
    put(1, FIELD_FIRST_BYTE + 1, 0);
    blank_field(2);
}

void clear() {
    clear_bpm();
    clear_track();
    clear_tempo();
}

void set_text(const char *text) {
    uint8_t rows[TEXT_GROUPS][TEXT_BYTES] = {};
    bool ended = (text == nullptr);
    for (uint8_t pos = 0; pos < TEXT_CHARS; ++pos) {         // 0 = leftmost
        const char c = ended ? ' ' : text[pos];
        if (c == '\0') ended = true;
        const panel_font::Glyph &g = panel_font::glyph(ended ? ' ' : c);

        const uint8_t from_right = TEXT_CHARS - 1 - pos;     // 0 = rightmost
        const uint8_t group = from_right / 2;
        const uint8_t shift = (from_right % 2) ? 0 : 1;      // left char: even bits
        for (uint8_t r = 0; r < panel_font::HEIGHT; ++r) {   // row 8 stays off
            for (uint8_t col = 0; col < panel_font::WIDTH; ++col) {
                if (!panel_font::dot(g, r, col)) continue;
                // The 40 dots run row by row, left to right, shifted by one:
                // dot n+1 is row n/5, column n%5, and dot 0 is the last
                // (bottom-right) dot. Measured: with a wrap inside each row,
                // the right column showed one row too high.
                const uint8_t dot = (uint8_t)((r * 5 + col + 1) % 40);
                rows[group][dot / 4] |= (uint8_t)(1 << ((dot % 4) * 2 + shift));
            }
        }
    }
    for (uint8_t g = 0; g < TEXT_GROUPS; ++g)
        for (uint8_t i = 0; i < TEXT_BYTES; ++i) put(g, 1 + i, rows[g][i]);
}

void clear_text() { set_text(""); }

void lamp_test() {
    for (uint8_t g = 0; g < DISPLAY_GROUPS; ++g)
        for (uint8_t i = 1; i <= 16; ++i) put(g, i, 0xFF);
}

void blank_all() {
    for (uint8_t g = 0; g < DISPLAY_GROUPS; ++g)
        for (uint8_t i = 1; i <= 16; ++i) put(g, i, 0);
}

} // namespace panel_display
