#pragma once

#include <cstdint>
#include <string>
#include <vector>

// Writes TrueType fonts (BUTrueType.cpp).
namespace BUTrueType
{
    struct Point
    {
        int16_t x = 0, y = 0;
    };

    struct Glyph
    {
        std::vector<uint32_t> codes; // the letters that look like this, up to U+FFFF
        uint16_t advance = 0;
        // Corners with straight lines between them. The outer lines go around with the clock, those of holes against it.
        std::vector<std::vector<Point>> outlines;
    };

    struct Font
    {
        std::u16string name;
        uint16_t unitsPerEm = 1024;
        int16_t ascent = 0, descent = 0; // over and under the line, the second one is negative
        std::vector<Glyph> glyphs;
    };

    std::vector<uint8_t> Write(const Font& font);
}
