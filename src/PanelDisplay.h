#pragma once
#include <stdint.h>

// CDJ-800 front panel VFD: numeric fields.
//
// The panel shows whatever the main board (the Pico) puts in the six 20-byte
// display groups that PicoTransport sends back on every SPI frame. This
// module knows where the 7-segment fields sit in those groups.
//
// Positions and segment bits come from the protocol notes of
// github.com/AlejandroPerez92/cdj800spi (reverse engineered). This is an
// independent implementation; no code was copied.
//
//   field          group  bytes            digit order
//   BPM            3      11, 12, 13       ones, tens, hundreds
//   track number   4      11, 12, 13       ones, tens, hundreds
//   tempo %        2      11, 12, 13       ones, tens, hundreds
//   tempo flags    1      11 (12 = 0)      sign, decimal point, WIDE, MT
//
// Text line: 9 characters of 5x8 dots, groups 0..4, bytes 1..10. Measured on
// the CDJ-800 panel (2026-12-02):
//   - group 0 = the two rightmost characters, group 4 = the leftmost one;
//     in each group the odd bits are the right character, the even bits
//     the left one (group 4 has only the odd-bit character)
//   - a character is 8 rows of 5 dots; its 40 dots are sent 4 per byte
//     (bytes 1..10), in bit order 1, 3, 5, 7 (right character) or 0, 2, 4, 6
//     (left character)
//   - dot 0 is the bottom-right dot; dots 1..39 are the rest, row by row
//     from the top, each row left to right

namespace panel_display {

/** Blank every numeric field written by this module. */
void clear();

/** Hardware check: every segment of bytes 1..16 in all groups on. */
void lamp_test();
/** Bytes 1..16 of all groups off (byte 17, the jog ring, is left alone). */
void blank_all();

constexpr uint8_t TEXT_CHARS = 9;

/** Show up to 9 characters on the text line (shorter text is padded). */
void set_text(const char *text);
void clear_text();

/** Show a BPM value, 0..399 (saturates). Leading zeros are blank. */
void set_bpm(uint16_t bpm);
void clear_bpm();

/** Show a track number, 0..999 (saturates). Leading zeros are blank. */
void set_track(uint16_t track);
void clear_track();

/**
 * Show the tempo deviation in hundredths of a percent (e.g. -325 = -3.25 %).
 * Normal ranges: up to +-16.00 %. wide = true: up to +-100.0 %, shown with
 * one decimal. master_tempo lights the MT mark next to the tempo field.
 */
void set_tempo(int16_t hundredths, bool wide, bool master_tempo);
void clear_tempo();

} // namespace panel_display
