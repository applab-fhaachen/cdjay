#pragma once
#include <stdint.h>

// Font for the CDJ-800 text line: plain block letters, 5 dots wide, 7 rows.
// Drawn for this project. Uppercase only (lowercase is shown as uppercase);
// characters without a glyph are shown as '?'. Each glyph is drawn as text,
// '#' = dot on, so it can be edited directly in PanelFont.cpp.
namespace panel_font {

constexpr uint8_t WIDTH = 5;
constexpr uint8_t HEIGHT = 7;

struct Glyph {
    char ch;
    const char *rows[HEIGHT];  // top to bottom, each WIDTH chars, left to right
};

/** Glyph for a character (lowercase -> uppercase, unknown -> '?'). */
const Glyph &glyph(char c);

/** True if the dot at row r (0 = top), column col (0 = left) is on. */
inline bool dot(const Glyph &g, uint8_t r, uint8_t col) { return g.rows[r][col] == '#'; }

} // namespace panel_font
