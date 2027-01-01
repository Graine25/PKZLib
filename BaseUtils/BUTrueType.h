#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace BUTrueType
{
    struct Point
    {
        int16_t x = 0, y = 0;
    };

    struct Glyph
    {
        std::vector<uint32_t> codes;
        uint16_t advance = 0;
        // With the clock, holes against it.
        std::vector<std::vector<Point>> outlines;
    };

    struct Font
    {
        std::u16string name;
        uint16_t unitsPerEm = 1024;
        int16_t ascent = 0, descent = 0;
        std::vector<Glyph> glyphs;
    };

    std::vector<uint8_t> Write(const Font& font);
}
