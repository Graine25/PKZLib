#include "BUTrueType.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

namespace
{
using BUTrueType::Font;
using BUTrueType::Glyph;
using BUTrueType::Point;

// A table of the file. All numbers are big-endian.
class Table
{
public:
    std::vector<uint8_t> bytes;

    Table& U16(uint32_t value)
    {
        bytes.push_back(static_cast<uint8_t>(value >> 8));
        bytes.push_back(static_cast<uint8_t>(value));
        return *this;
    }
    Table& U32(uint32_t value) { return U16(value >> 16).U16(value); }
    Table& S16(int value) { return U16(static_cast<uint16_t>(value)); }
    Table& Zeros(size_t count)
    {
        bytes.insert(bytes.end(), count, 0);
        return *this;
    }
    Table& Add(const Table& other)
    {
        bytes.insert(bytes.end(), other.bytes.begin(), other.bytes.end());
        return *this;
    }
    void Align() { Zeros((4 - bytes.size() % 4) % 4); }
};

struct Bounds
{
    int left = 0, bottom = 0, right = 0, top = 0;
};

Bounds BoundsOf(const Glyph& glyph)
{
    Bounds bounds{INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN};
    for (const std::vector<Point>& outline : glyph.outlines)
        for (const Point& point : outline)
        {
            bounds.left = std::min<int>(bounds.left, point.x);
            bounds.bottom = std::min<int>(bounds.bottom, point.y);
            bounds.right = std::max<int>(bounds.right, point.x);
            bounds.top = std::max<int>(bounds.top, point.y);
        }
    return glyph.outlines.empty() ? Bounds{} : bounds;
}

Table MakeGlyph(const Glyph& glyph)
{
    Table table;
    if (glyph.outlines.empty())
        return table;
    const Bounds bounds = BoundsOf(glyph);
    table.S16(static_cast<int>(glyph.outlines.size()));
    table.S16(bounds.left).S16(bounds.bottom).S16(bounds.right).S16(bounds.top);
    size_t count = 0;
    for (const auto& outline : glyph.outlines)
        table.U16(static_cast<uint32_t>((count += outline.size()) - 1));
    table.U16(0);                                   // no instructions
    table.bytes.insert(table.bytes.end(), count, 1); // every point is a corner, with both distances in 16 bits
    for (const bool isX : {true, false})
    {
        int last = 0;
        for (const auto& outline : glyph.outlines)
            for (const Point& point : outline)
            {
                const int value = isX ? point.x : point.y;
                table.S16(value - last);
                last = value;
            }
    }
    table.Align();
    return table;
}

// Runs of letters whose glyphs follow each other too.
Table MakeCharacterMap(const std::map<uint32_t, uint32_t>& glyphOf)
{
    struct Run
    {
        uint32_t first, last, glyph;
    };
    std::vector<Run> runs;
    for (const auto& [code, glyph] : glyphOf)
    {
        if (!runs.empty() && runs.back().last + 1 == code && runs.back().glyph + (code - runs.back().first) == glyph)
            runs.back().last = code;
        else
            runs.push_back({code, code, glyph});
    }
    runs.push_back({0xFFFF, 0xFFFF, 0});
    const auto count = static_cast<uint32_t>(runs.size());
    uint32_t power = 1, log = 0;
    while (power * 2 <= count)
        power *= 2, ++log;

    Table table;
    table.U16(0).U16(1).U16(3).U16(1).U32(12); // one map, for Windows with Unicode
    table.U16(4).U16(16 + 8 * count).U16(0).U16(2 * count);
    table.U16(2 * power).U16(log).U16(2 * (count - power));
    for (const Run& run : runs)
        table.U16(run.last);
    table.U16(0);
    for (const Run& run : runs)
        table.U16(run.first);
    for (const Run& run : runs)
        table.U16(run.glyph - run.first);
    table.Zeros(size_t(count) * 2);
    return table;
}

Table MakeNames(const std::u16string& name)
{
    std::u16string plain; // for PostScript, which only takes some letters
    for (const char16_t c : name)
        if (c > u' ' && c < 0x7F && std::u16string(u"[](){}<>/%").find(c) == std::u16string::npos)
            plain += c;
    if (plain.empty())
        plain = u"Font";
    const std::pair<uint32_t, std::u16string> names[] = {
        {1, name}, {2, u"Regular"}, {3, plain + u" 1.0"}, {4, name}, {5, u"Version 1.0"}, {6, plain}};
    Table records, text;
    for (const auto& [id, value] : names)
    {
        records.U16(3).U16(1).U16(0x409).U16(id).U16(static_cast<uint32_t>(value.size() * 2));
        records.U16(static_cast<uint32_t>(text.bytes.size()));
        for (const char16_t c : value)
            text.U16(c);
    }
    Table table;
    table.U16(0).U16(6).U16(6 + 6 * 12);
    return table.Add(records).Add(text);
}

// Windows asks with these bits which scripts a font has.
struct Scripts
{
    uint32_t ranges[4] = {};
    uint32_t pages = 1; // Latin 1
};

Scripts ScriptsOf(const std::map<uint32_t, uint32_t>& glyphOf)
{
    struct Range
    {
        uint32_t first, last, bit;
    };
    static constexpr Range kRanges[] = {{0x20, 0x7E, 0},     {0xA0, 0xFF, 1},      {0x100, 0x17F, 2},
                                        {0x370, 0x3FF, 7},   {0x400, 0x52F, 9},    {0x2000, 0x206F, 31},
                                        {0x20A0, 0x20CF, 33}, {0x2100, 0x214F, 35}};
    struct Page
    {
        uint32_t letters[3], bit;
    };
    static constexpr Page kPages[] = {{{0x104, 0x10C, 0x158}, 1},   // Ą, Č and Ř: Latin 2
                                      {{0x410, 0x42F, 0x416}, 2},   // А, Я and Ж: Cyrillic
                                      {{0x391, 0x3A9, 0x3A8}, 3},   // Α, Ω and Ψ: Greek
                                      {{0x11E, 0x130, 0x15E}, 4}};  // Ğ, İ and Ş: Turkish
    Scripts scripts;
    for (const Range& range : kRanges)
        if (const auto found = glyphOf.lower_bound(range.first); found != glyphOf.end() && found->first <= range.last)
            scripts.ranges[range.bit / 32] |= 1u << range.bit % 32;
    for (const Page& page : kPages)
        if (std::all_of(std::begin(page.letters), std::end(page.letters), [&](uint32_t c) { return glyphOf.count(c); }))
            scripts.pages |= 1u << page.bit;
    return scripts;
}

uint32_t SumOf(const std::vector<uint8_t>& bytes)
{
    uint32_t sum = 0;
    for (size_t i = 0; i < bytes.size(); ++i)
        sum += uint32_t(bytes[i]) << 8 * (3 - i % 4);
    return sum;
}
}

std::vector<uint8_t> BUTrueType::Write(const Font& font)
{
    // The first glyph stands for all letters that the font does not have.
    std::vector<Glyph> glyphs(1);
    const auto box = static_cast<int16_t>(font.unitsPerEm / 2), edge = static_cast<int16_t>(font.unitsPerEm / 16);
    const auto far = static_cast<int16_t>(box - edge);
    glyphs[0].advance = static_cast<uint16_t>(box + edge);
    glyphs[0].outlines = {{{0, 0}, {0, box}, {box, box}, {box, 0}},
                          {{edge, edge}, {far, edge}, {far, far}, {edge, far}}};
    glyphs.insert(glyphs.end(), font.glyphs.begin(), font.glyphs.end());
    if (glyphs.size() > 0xFFFF)
        throw std::runtime_error("a font can not have more than 65535 glyphs");

    std::map<uint32_t, uint32_t> glyphOf;
    Table outlines, places, widths;
    Bounds all{INT16_MAX, INT16_MAX, INT16_MIN, INT16_MIN};
    uint32_t mostPoints = 0, mostOutlines = 0, widest = 0, sumOfWidths = 0;
    for (size_t i = 0; i < glyphs.size(); ++i)
    {
        for (const uint32_t code : glyphs[i].codes)
            if (code < 0xFFFF)
                glyphOf[code] = static_cast<uint32_t>(i);
        uint32_t points = 0;
        for (const auto& outline : glyphs[i].outlines)
            points += static_cast<uint32_t>(outline.size());
        const Bounds bounds = BoundsOf(glyphs[i]);
        all = {std::min(all.left, bounds.left), std::min(all.bottom, bounds.bottom), std::max(all.right, bounds.right),
               std::max(all.top, bounds.top)};
        mostPoints = std::max(mostPoints, points);
        mostOutlines = std::max(mostOutlines, static_cast<uint32_t>(glyphs[i].outlines.size()));
        widest = std::max<uint32_t>(widest, glyphs[i].advance);
        sumOfWidths += glyphs[i].advance;
        places.U32(static_cast<uint32_t>(outlines.bytes.size()));
        widths.U16(glyphs[i].advance).S16(bounds.left);
        outlines.Add(MakeGlyph(glyphs[i]));
    }
    places.U32(static_cast<uint32_t>(outlines.bytes.size()));
    const auto count = static_cast<uint32_t>(glyphs.size());
    const uint32_t firstCode = glyphOf.empty() ? 0 : glyphOf.begin()->first;
    const uint32_t lastCode = glyphOf.empty() ? 0 : glyphOf.rbegin()->first;

    std::map<std::string, Table> tables; // the file has them in the order of their names
    tables["cmap"] = MakeCharacterMap(glyphOf);
    tables["glyf"] = outlines;
    tables["hmtx"] = widths;
    tables["loca"] = places;
    tables["name"] = MakeNames(font.name);
    tables["post"].U32(0x30000).Zeros(28);
    tables["maxp"].U32(0x10000).U16(count).U16(mostPoints).U16(mostOutlines).U16(0).U16(0).U16(2).Zeros(16);
    tables["head"].U32(0x10000).U32(0x10000).U32(0).U32(0x5F0F3CF5).U16(3).U16(font.unitsPerEm).Zeros(16);
    tables["head"].S16(all.left).S16(all.bottom).S16(all.right).S16(all.top).U16(0).U16(8).S16(2).S16(1).S16(0);
    tables["hhea"].U32(0x10000).S16(font.ascent).S16(font.descent).S16(0).U16(widest).S16(all.left).S16(0);
    tables["hhea"].S16(all.right).S16(1).S16(0).S16(0).Zeros(10).U16(count);
    const int em = font.unitsPerEm;
    tables["OS/2"].U16(3).S16(static_cast<int>(sumOfWidths / count)).U16(400).U16(5).U16(0);
    for (const int size : {em * 2 / 3, em * 2 / 3, 0, em / 8, em * 2 / 3, em * 2 / 3, 0, em / 2, em / 20, em / 4})
        tables["OS/2"].S16(size); // small letters above and below, and a line through
    const Scripts scripts = ScriptsOf(glyphOf);
    tables["OS/2"].S16(0).Zeros(10);
    for (const uint32_t range : scripts.ranges)
        tables["OS/2"].U32(range);
    tables["OS/2"].U32(0).U16(0x40).U16(std::min(firstCode, 0xFFFFu));
    tables["OS/2"].U16(std::min(lastCode, 0xFFFFu)).S16(font.ascent).S16(font.descent).S16(0);
    tables["OS/2"].U16(static_cast<uint32_t>(std::max(0, int(font.ascent))));
    tables["OS/2"].U16(static_cast<uint32_t>(std::max(0, -int(font.descent))));
    tables["OS/2"].U32(scripts.pages).U32(0).S16(0).S16(0).U16(0).U16(' ').U16(0);

    const auto tableCount = static_cast<uint32_t>(tables.size());
    uint32_t power = 1, log = 0;
    while (power * 2 <= tableCount)
        power *= 2, ++log;
    Table file, content;
    file.U32(0x10000).U16(tableCount).U16(16 * power).U16(log).U16(16 * (tableCount - power));
    const size_t begin = file.bytes.size() + 16 * tables.size();
    size_t headAt = 0;
    for (auto& [name, table] : tables)
    {
        const size_t size = table.bytes.size(), at = begin + content.bytes.size();
        if (name == "head")
            headAt = at;
        file.bytes.insert(file.bytes.end(), name.begin(), name.end());
        file.U32(SumOf(table.bytes)).U32(static_cast<uint32_t>(at)).U32(static_cast<uint32_t>(size));
        table.Align();
        content.Add(table);
    }
    file.Add(content);
    Table sum;
    sum.U32(0xB1B0AFBAu - SumOf(file.bytes));
    std::copy(sum.bytes.begin(), sum.bytes.end(), file.bytes.begin() + static_cast<std::ptrdiff_t>(headAt + 8));
    return std::move(file.bytes);
}
