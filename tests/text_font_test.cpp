// Texts as a table and fonts as a picture with a glyph map, both there and back.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

#include "../BaseUtils/BUPng.h"
#include "../Package/PKChunkBuilders.h"
#include "../Package/PKPackageBuilder.h"
#include "../Resource/RZFontSheet.h"
#include "../Resource/RZTextSheet.h"

namespace
{
namespace fs = std::filesystem;

int failures = 0;

void Check(bool isTrue, const char* what)
{
    if (!isTrue)
    {
        std::printf("FAILED: %s\n", what);
        ++failures;
    }
}

template <class Function>
bool Throws(Function&& function)
{
    try
    {
        function();
    }
    catch (const std::exception&)
    {
        return true;
    }
    return false;
}

const std::string kTable = "# two notes\n# at the top\n"
                           "7\t0\tMenu\t0\t0\t0000000A\t0\t-1\tPress \\\\JUMP\\\\ now\\nor %d\n"
                           "# over the second string\n"
                           "7\t0\tMenu\t1\t0\t0000000B\t0\t1.5\tOne,\n"
                           "7\t0\tMenu\t1\t1\t0000000B\t1.5\t-1\t two \"three\"\n"
                           "# at the end\n";

void TestTable()
{
    const RZTextSheet sheet = RZTextSheet::Parse(kTable);
    Check(sheet.Write() == kTable, "a table comes back as it was, with its notes in their places");
    Check(sheet.rows.size() == 3 && sheet.rows[0].text == "Press \\JUMP\\ now\nor %d", "a text has its signs");
    Check(RZTextSheet::Parse("\xEF\xBB\xBF" + kTable).rows.size() == 3, "a mark at the start of the file does not matter");
    Check(Throws([] { RZTextSheet::Parse("7\t0\tMenu\t0\t0\tA\t0\ttoo few\n"); }), "a row with a missing column is refused");
    Check(Throws([] { RZTextSheet::Parse("7\t0\tMenu\t0\t1\tA\t0\t-1\tx\n"); }), "a second line without the first is refused");

    PKPackageBuilder builder;
    builder.packageId = 7;
    builder.packageName = "Texts";
    builder.stringTables.push_back(sheet.GetTable("Menu", 1));
    RZTextSheet back;
    back.Add(builder.Build());
    back.notes = sheet.notes;
    for (size_t i = 0; i < std::min(back.rows.size(), sheet.rows.size()); ++i)
        back.rows[i].notes = sheet.rows[i].notes;
    back.lastNotes = sheet.lastNotes;
    Check(back.Write() == kTable, "a package gives the table that it was made from");

    RZTextSheet translation = sheet;
    Check(translation.Compare(sheet).empty(), "the same table has no problems");
    translation.rows[0].text = "Jump, %d";
    translation.rows.pop_back();
    Check(translation.Compare(sheet).size() == 2, "a lost button and a lost line are found");

    const std::string mod = sheet.GetModText({{0xC, 0xB}, {0xD, 0xE}});
    Check(mod == "0x0000000A = \"Press \\\\JUMP\\\\ now\\nor %d\"\n"
                 "0x0000000B = [\"One,\", \" two \\\"three\\\"\"]\n"
                 "0x0000000C = [\"One,\", \" two \\\"three\\\"\"]\n",
          "a mod gets each string, and a voice the string with its text");
}

// Takes a sheet into a copy of the table. Gives the number of changed rows, or -1 when the sheet is refused.
int TakeSheet(RZTextSheet& sheet, const std::string& file)
{
    try
    {
        return int(sheet.TakeSheet(file).changed.size());
    }
    catch (const std::runtime_error&)
    {
        return -1;
    }
}

std::string ToUtf16(const std::string& utf8)
{
    std::string out = "\xFF\xFE";
    for (const char16_t letter : RZStringTable::FromUtf8(utf8))
        out += {char(letter & 0xFF), char(letter >> 8)};
    return out;
}

void TestSheet()
{
    const std::string rows = "1\t0\tT\t0\t0\t12345678\t0\t-1\t\"Hi\"\n"
                             "1\t0\tT\t1\t0\t0000000B\t0\t-1\tOne, \\\\JUMP\\\\\\ntwo\n"
                             "1\t0\tT\t2\t0\t0000000C\t0\t-1\t\"Open\n"
                             "2\t0\tT\t0\t0\t0000000B\t0\t-1\tOne, \\\\JUMP\\\\\\ntwo\n";
    const RZTextSheet sheet = RZTextSheet::Parse(rows);
    const std::string file = sheet.GetSheet(sheet);
    Check(file.find("\nx12345678.0\t\"\"\"Hi\"\"\"\t\"\"\"Hi\"\"\"\n") != std::string::npos, "a sheet has its quotes twice");
    Check(file.find("x0000000B.0") == file.rfind("x0000000B.0"), "a string in two packages is there once");
    RZTextSheet mine = sheet;
    Check(TakeSheet(mine, file) == 0 && mine.Write() == rows, "a sheet that nobody edited changes nothing");

    // As Excel saves it: commas get quotes too, the lines end with \r\n, and it is UTF-16 or has commas between the cells.
    const std::string excel = "# a note\r\nplace\toriginal\ttranslation\r\nx12345678.0\t\"\"\"Hi\"\"\"\t\"\"\"Hi\"\"\"\r\n"
                              "x0000000B.0\tOne\t\"\xD0\x94\xD0\xB0, \\\\JUMP\\\\\"\r\nx0000000C.0\t\"\"\"Open\"\t\"\"\"Open\"\r\n\t\t\r\n";
    for (const std::string& saved : {excel, "\xEF\xBB\xBF" + excel, ToUtf16(excel)})
    {
        mine = sheet;
        Check(TakeSheet(mine, saved) == 2 && mine.rows[1].text == "\xD0\x94\xD0\xB0, \\JUMP\\" &&
                  mine.rows[3].text == mine.rows[1].text && mine.rows[0].text == "\"Hi\"",
              "a sheet of Excel changes the one text, in both packages");
    }
    mine = sheet;
    Check(TakeSheet(mine, "place;original;translation\nx0000000C.0;x;\"a;\nb\"") == 1 && mine.rows[2].text == "a;\nb",
          "semicolons work too, and a new line inside of a cell");

    mine = sheet;
    Check(TakeSheet(mine, "\tplace\toriginal\tnotes\ttranslation\r\tx0000000C.0\tx\t\xF0\x9F\x98\x80\ty\r") == 1 && mine.rows[2].text == "y",
          "columns are found by their names, and lines can end with \\r alone");
    RZTextSheet empty = sheet;
    empty.rows[2].text.clear();
    Check(TakeSheet(empty, "place\toriginal\ttranslation\nx0000000C.0\tx\n") == 0, "an empty last cell can be left out");

    const std::string head = "place\toriginal\ttranslation\n";
    for (const std::string& bad : {std::string("x0000000C.0\tx\ty\n"), head + "x0000000C.0\tx\t\xC4\xE0\n", head + "x0000000C.0\tx\t\"y\n",
                                   head + "x0000000C.0\tx\t\"y\" z\n", head + "x0000000C.0\tx\t#NAME?\n", head + "x0000000C.0\tx\n",
                                   head + "x0000000C.0\tx\t#\xD0\x98\xD0\x9C\xD0\xAF?\n", head + "x0000000C.0\tx\tErr:508\n",
                                   head + "x0000000C.0\tx\t\xF0\x9F\x98\x80\n", head + "x0000000D.0\tx\ty\n",
                                   std::string("place\toriginal\tnotes\nx0000000C.0\tx\ty\n"),
                                   head + "12345678\tx\ty\n", head + "x0000000C.0\tx\ty\nx0000000C.0\tx\tz\n"})
    {
        mine = sheet;
        Check(TakeSheet(mine, bad) == -1 && mine.Write() == rows, ("a broken sheet changes nothing: " + bad).c_str());
    }

    Check(Throws([] { RZTextSheet::Parse("7\t0\tMenu\t0\t0\tA\t0\t-1\t\xC4\xE0\n"); }), "a table in another encoding is refused");
    Check(Throws([] { RZTextSheet::Parse("7\t0\tMenu\t0\t0\tA\t0\t-1\t\xF0\x9F\x98\x80\n"); }), "so is a letter with more than 16 bits");
    Check(RZTextSheet::Parse("# \xF0\x9F\x98\x80\n").notes.size() == 1, "but not in a note");
    mine = sheet;
    mine.rows[1].text = "Other \\JUMP\\";
    Check(mine.Compare(sheet).size() == 1, "two copies of a string that differ are found");
}

// A voice in front of its sound: for each language the place and the size of a block, then the blocks.
std::string MakeVoice(const std::vector<std::u16string>& lines)
{
    const auto number = [](size_t value)
    { return std::string{char(value >> 24), char(value >> 16), char(value >> 8), char(value)}; };
    std::string block = number(lines.size()), letters, list, blocks;
    for (const std::u16string& line : lines)
    {
        block += number(letters.size() / 2) + number(0) + number(0);
        for (const char16_t letter : line + u'\0')
            letters += {char(letter >> 8), char(letter)};
    }
    block += letters;
    block.resize((block.size() + 3) / 4 * 4);
    for (size_t i = 0; i < 5; ++i)
    {
        list += number(blocks.size()) + number(block.size());
        blocks += block;
    }
    return list + blocks;
}

void TestVoices(const fs::path& folder)
{
    std::ofstream(folder / "Streams.dat", std::ios::binary)
        << std::string(8, '\1') << MakeVoice({u"One, ", u"two"}) << MakeVoice({u"Three"}) << MakeVoice({u"Nobody"});
    const RZTextSheet sheet = RZTextSheet::Parse("1\t0\tT\t0\t0\tA\t0\t-1\tOne, two\n1\t0\tT\t1\t0\tB\t0\t1\tOne, \n"
                                                 "1\t0\tT\t1\t1\tB\t1\t-1\ttwo\n1\t0\tT\t2\t0\tC\t0\t-1\tThree\n");
    size_t unknown = 0;
    const RZTextSheet::Voices voices = sheet.FindVoices(folder, &unknown);
    Check(voices.size() == 2 && unknown == 1, "voices with a text in the table are found");
    bool hasLines = false, hasWrong = false;
    for (const auto& [voice, crc] : voices)
    {
        hasLines = hasLines || crc == 0xB;
        hasWrong = hasWrong || crc == 0xA;
    }
    Check(hasLines && !hasWrong, "a voice gets the string with the same lines, not only the same letters");
}

// ---- Fonts ----

void Fill(BUImage::Image& image, uint32_t x, uint32_t y, uint32_t width, uint32_t height, uint8_t light, uint8_t alpha)
{
    for (uint32_t row = y; row < y + height; ++row)
        for (uint32_t column = x; column < x + width; ++column)
        {
            uint8_t* const pixel = &image.rgba[(size_t(row) * image.width + column) * 4];
            std::fill_n(pixel, 3, light);
            pixel[3] = alpha;
        }
}

void Save(const fs::path& path, const BUImage::Image& image)
{
    const std::vector<uint8_t> png = BUPng::EncodeRGBA8(image.rgba.data(), image.width, image.height);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), std::streamsize(png.size()));
}

// An H in a box of 22 x 28 pixels: white with 4 pixels of shadow at the right and below.
BUImage::Image DrawAtlas()
{
    BUImage::Image image = BUImage::New(128, 64);
    for (const uint32_t shift : {4u, 0u})
    {
        const uint8_t light = shift ? 0 : 255;
        Fill(image, 8 + shift, 8 + shift, 6, 24, light, 255);
        Fill(image, 20 + shift, 8 + shift, 6, 24, light, 255);
        Fill(image, 8 + shift, 18 + shift, 18, 4, light, 255);
    }
    return image;
}

std::string MakeMap(const std::string& more)
{
    return "{\"font\": \"Test\", \"texture\": \"Test.png\", \"atlasWidth\": 64, \"atlasHeight\": 32,"
           "\"letterSpacing\": 1, \"spaceAdvance\": 5, \"lineHeight\": 20, \"info\": [0, 1, 127], \"below\": 2,"
           "\"glyphs\": {\"H\": {\"x\": 4, \"y\": 4, \"width\": 11, \"height\": 14}" +
           more + "}}";
}

RZFontSheet LoadMap(const fs::path& folder, const std::string& more)
{
    std::ofstream(folder / "Test.json", std::ios::binary) << MakeMap(more);
    return RZFontSheet::Load(folder / "Test.json");
}

uint8_t AlphaAt(const BUImage::Image& image, float x, float y)
{
    return image.rgba[(size_t(y) * image.width + size_t(x)) * 4 + 3];
}

void TestFont(const fs::path& folder)
{
    Save(folder / "Test.png", DrawAtlas());
    BUImage::Image drawn = BUImage::New(20, 40); // a plain white stroke with a tail, and nothing around it
    Fill(drawn, 5, 5, 8, 26, 255, 255);
    Save(folder / "letter.png", drawn);

    const RZFontSheet sheet = LoadMap(folder, ", \"\xD0\x9D\": {\"same\": \"H\"}, \"\xD0\xBD\": {\"same\": \"\xD0\x9D\"},"
                                              "\"U+0300\": {\"x\": 40, \"y\": 4, \"width\": 8, \"height\": 8, \"rotated\": true},"
                                              "\"\xD0\xA6\": {\"picture\": \"letter.png\", \"shadow\": true, \"tail\": 1}");
    Check(sheet.Scale() == 2 && sheet.letters.size() == 5, "the map has all letters");
    const RZFontSheet::Letter* const letter = sheet.Find(0x426);
    Check(letter && letter->hasPlace && letter->y >= 32 && sheet.height > 32, "a letter with a picture gets a place below");
    // 8 white pixels and 4 of shadow are 6 in the atlas. 26, and 4 below, are 15.
    Check(letter && letter->width == 6 && letter->height == 15 && letter->below == 3, "it gets the shadow of the H and its tail");
    Check(letter && AlphaAt(sheet.picture, letter->x * 2 + 10, letter->y * 2 + 20) == 255, "the shadow is at its right");

    const RZFont font = sheet.MakeFont();
    const RZFont::Glyph *capital = font.Find('H'), *twin = font.Find(0x43D), *button = font.Find(0x300);
    Check(capital && capital->u0 == 4.0f / 64 && capital->v1 == 18.0f / sheet.height, "a box counts in parts of the atlas");
    Check(capital && capital->advance == 12.0f / 480 && capital->height == 11.0f / 640 && capital->width == 14.0f / 480,
          "its sizes are those of a screen with 640 x 480 pixels");
    Check(twin && capital && twin->u0 == capital->u0 && twin->codePoint == 0x43D, "a letter can look like another one");
    Check(button && button->flags == 1, "a turned picture stays one");

    PKPackage package;
    package.insert(PKChunkBuilders::PackageRoot(0, "Test"));
    sheet.AddTo(package);
    PKChunkBuilders::Link(package);
    PKPackage read;
    read.ReadFromMemory(package.Serialize());
    const RZFontSheet back = RZFontSheet::FromGame(read, "Test");
    Check(back.letters.size() == sheet.letters.size() && back.width == 64 && back.Scale() == 2,
          "a package has the font with its sharp picture");
    Check(back.Find('H')->width == 11 && back.Draw("HH").width == sheet.Draw("HH").width, "and its letters have their size");
    const RZFont again = back.MakeFont();
    bool isSame = again.glyphs.size() == font.glyphs.size();
    for (size_t i = 0; isSame && i < font.glyphs.size(); ++i)
    {
        const RZFont::Glyph &a = font.glyphs[i], &b = again.glyphs[i];
        isSame = a.codePoint == b.codePoint && a.u0 == b.u0 && a.v0 == b.v0 && a.u1 == b.u1 && a.v1 == b.v1 &&
                 a.advance == b.advance && a.height == b.height && a.width == b.width && a.flags == b.flags;
    }
    Check(isSame, "the letters come back exactly");

    sheet.Save(folder / "Saved.json");
    const RZFontSheet saved = RZFontSheet::Load(folder / "Saved.json");
    Check(saved.picture.rgba == sheet.picture.rgba && saved.height == sheet.height && saved.Find(0x426)->below == 3,
          "a saved map is the same sheet");

    Check(Throws([&] { LoadMap(folder, ", \"A\": {\"same\": \"B\"}"); }), "a letter that looks like none is refused");
    Check(Throws([&] { LoadMap(folder, ", \"A\": {\"same\": \"B\"}, \"B\": {\"same\": \"A\"}"); }), "so is a circle of them");
    Check(Throws([&] { LoadMap(folder, ", \"A\": {\"x\": 60, \"y\": 0, \"width\": 9, \"height\": 9}"); }),
          "and a box that is not inside of the picture");
    Check(Throws([&] { LoadMap(folder, ", \"AB\": {\"same\": \"H\"}"); }), "and a name with two letters");

    // Bold letters keep their height. The H has 24 white rows and 4 of shadow in the large picture.
    const RZFontSheet bold = LoadMap(folder, ", \"B\": {\"from\": \"H\", \"bold\": 1.5, \"height\": 14},"
                                             "\"C\": {\"from\": \"H\", \"bold\": 1}");
    Check(bold.Find('B')->height == 14 && bold.Find('C')->height == 14, "a bold letter does not get higher");
    Check(Throws([&] { LoadMap(folder, ", \"B\": {\"from\": \"H\", \"bold\": 9, \"height\": 8}"); }), "bold has a limit");
    float before = 0;
    for (const char* const much : {"0", "0.5", "1", "1.5", "2"})
    {
        const RZFontSheet sharp = LoadMap(folder, std::string(", \"B\": {\"from\": \"H\", \"height\": 14, \"bold\": ") + much + "}");
        const RZFontSheet::Letter& b = *sharp.Find('B');
        float all = 0;
        for (size_t y = size_t(b.y) * 2; y < size_t(b.y + b.height) * 2; ++y)
            for (size_t x = size_t(b.x) * 2; x < size_t(b.x + b.width) * 2; ++x)
                all += float(sharp.picture.rgba[(y * sharp.picture.width + x) * 4]) / 255;
        Check(all > before, "more bold is more white, also over a black edge");
        before = all;
    }

    // Half pixels at the edge, a letter that is higher than the line, one that is missing, and a space without width.
    RZFontSheet odd = LoadMap(folder, ", \"A\": {\"x\": 50.25, \"y\": 18.25, \"width\": 13.75, \"height\": 13.75},"
                                      "\"I\": {\"x\": 4, \"y\": 0, \"width\": 4, \"height\": 32, \"below\": 8}");
    odd.font.info3 = 0;
    const BUImage::Image text = odd.Draw("?IA\nH");
    size_t white = 0;
    for (size_t i = 0; i < text.rgba.size(); i += 4)
        white += text.rgba[i] == 255 && text.rgba[i + 1] == 255 && text.rgba[i + 3] == 255;
    Check(text.height >= (32 + 20) * 2 && white > 2 * 6 * 24, "a text shows letters that are higher than its line");
    Check(!odd.MakeTrueType("Odd").empty(), "a box with half pixels ends inside of the picture");

    const fs::path other = folder / fs::u8path("\xD1\x88\xD1\x80\xD0\xB8\xD1\x84\xD1\x82");
    fs::create_directories(other);
    sheet.Save(other / fs::u8path("\xD0\xA6.json"));
    Check(RZFontSheet::Load(other / fs::u8path("\xD0\xA6.json")).letters.size() == 5, "files can have Russian names");
    package.WriteToFile(other / fs::u8path("\xD0\xA6.pkz"), true);
    Check(fs::exists(other / fs::u8path("\xD0\xA6.pkz")), "packages too");
}

uint32_t ReadBig(const std::vector<uint8_t>& bytes, size_t at, int count)
{
    uint32_t value = 0;
    for (int i = 0; i < count; ++i)
        value = value << 8 | bytes.at(at + size_t(i));
    return value;
}

void TestTrueType(const fs::path& folder)
{
    const std::vector<uint8_t> font =
        LoadMap(folder, ", \"\xD0\x9D\": {\"same\": \"H\"}, \"\xC4\x81\": {\"x\": 4, \"y\": 0, \"width\": 9, \"height\": 32},"
                        "\"\xD0\x90\": {\"same\": \"H\"}, \"\xD0\x96\": {\"same\": \"H\"}, \"\xD0\xAF\": {\"same\": \"H\"}")
            .MakeTrueType("\xD0\xA6");
    uint32_t sum = 0;
    for (size_t at = 0; at < font.size(); at += 4)
        sum += ReadBig(font, at, 4);
    Check(font.size() % 4 == 0 && sum == 0xB1B0AFBA, "the sum over a TrueType font is right");
    std::map<std::string, size_t> tables; // where each one begins
    for (uint32_t i = 0; i < ReadBig(font, 4, 2); ++i)
        tables[{font.begin() + 12 + i * 16, font.begin() + 16 + i * 16}] = ReadBig(font, 12 + i * 16 + 8, 4);
    // Of the letters in the map, H is the third glyph: behind the one for missing letters and the space.
    const size_t glyph = tables["glyf"] + ReadBig(font, tables["loca"] + 2 * 4, 4);
    // Its box is at the numbers 2 to 9. The white is 9 x 12 pixels of the atlas, and a line with 20 of them has 2048 units.
    const int wide = int(ReadBig(font, glyph + 6, 2)) - int(int16_t(ReadBig(font, glyph + 2, 2)));
    const int high = int(ReadBig(font, glyph + 8, 2)) - int(int16_t(ReadBig(font, glyph + 4, 2)));
    Check(ReadBig(font, glyph, 2) == 1, "an H is one line");
    Check(std::abs(wide - 9 * 2048 / 20) < 20 && std::abs(high - 12 * 2048 / 20) < 20, "it is as large as its white part");
    const uint32_t runs = ReadBig(font, tables["cmap"] + 12 + 6, 2) / 2;
    Check(runs == 8, "the font has a space, a hard space, an H and the four that look the same, but no icon");
    Check(ReadBig(font, tables["hhea"] + 4, 2) == 12 * 2048 / 20 + 1, "its height is that of the H");
    Check(ReadBig(font, tables["OS/2"] + 42, 4) == (1u | 1u << 1 | 1u << 9) && ReadBig(font, tables["OS/2"] + 78, 4) == 5,
          "Windows knows that it has Cyrillic letters");
    const size_t names = tables["name"];
    Check(ReadBig(font, names + 6 + 8, 2) == 2 && ReadBig(font, names + ReadBig(font, names + 4, 2), 2) == 0x426,
          "its name can be Russian");
}
}

int main()
{
    const fs::path folder = fs::temp_directory_path() / ("pkzlib_text_font_" + std::to_string(std::rand()) + "_" +
                                                         std::to_string(reinterpret_cast<uintptr_t>(&failures)));
    fs::create_directories(folder);
    try
    {
        TestTable();
        TestSheet();
        TestVoices(folder);
        TestFont(folder);
        TestTrueType(folder);
    }
    catch (const std::exception& error)
    {
        Check(false, error.what());
    }
    fs::remove_all(folder);
    std::printf(failures ? "%d checks failed\n" : "all checks passed\n", failures);
    return failures ? 1 : 0;
}
