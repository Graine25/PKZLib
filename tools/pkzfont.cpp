// Takes fonts out of packages as a picture with a glyph map, and makes fonts for the game from such files.
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "../BaseUtils/BUPng.h"
#include "../Package/PKChunkBuilders.h"
#include "../Resource/RZFontSheet.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace
{
namespace fs = std::filesystem;

constexpr const char* kUsage =
    "pkzfont - fonts of Edge of Time as a picture and a glyph map\n"
    "\n"
    "  list <in.pkz>\n"
    "      the fonts of a package. Those of the game are in Main.pkz\n"
    "  export <in.pkz> <font> <out.json>\n"
    "      writes the glyph map, and beside it the picture with all letters\n"
    "  place <in.json> <out.json>\n"
    "      gives the letters that have a picture of their own a place in the large one\n"
    "  draw <in.json> <text> <out.png>\n"
    "      shows a text. Letters that the font does not have are red\n"
    "  make <in.json>... <out.pkz>\n"
    "      makes a package with these fonts, for the folder fonts/ of a mod\n"
    "  ttf <in.json> <out.ttf>\n"
    "      makes a TrueType font with the outlines of the letters\n"
    "\n"
    "Resource/RZFontSheet.h explains the glyph map.\n";

PKPackage Open(const std::string& path)
{
    std::ifstream file(fs::u8path(path), std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open " + path);
    PKPackage package;
    package.ReadFromMemoryAutoEndian({std::istreambuf_iterator<char>(file), {}});
    return package;
}

void Write(const std::string& path, const std::vector<uint8_t>& bytes)
{
    std::ofstream file(fs::u8path(path), std::ios::binary | std::ios::trunc);
    file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    if (!file.flush())
        throw std::runtime_error("cannot write " + path);
}

void Describe(const std::string& path, const RZFontSheet& sheet)
{
    std::printf("%s: %s, %zu letters, atlas %gx%g, picture %ux%u\n", path.c_str(), sheet.font.name.c_str(),
                sheet.letters.size(), sheet.width, sheet.height, sheet.picture.width, sheet.picture.height);
}

int Make(const std::vector<std::string>& words)
{
    const std::string out = words.back();
    PKPackage package;
    package.insert(PKChunkBuilders::PackageRoot(0, fs::u8path(out).stem().u8string(), "pkzfont"));
    for (size_t i = 1; i + 1 < words.size(); ++i)
    {
        const RZFontSheet sheet = RZFontSheet::Load(fs::u8path(words[i]));
        Describe(words[i], sheet);
        sheet.AddTo(package);
    }
    PKChunkBuilders::Link(package);
    std::vector<uint8_t> bytes = package.Serialize();
    if (fs::u8path(out).extension() == ".pkz")
        bytes = BUCompress::Compress(bytes, BUCompress::Options());
    Write(out, bytes);
    return 0;
}

int Run(const std::vector<std::string>& words)
{
    const std::string command = words.empty() ? "" : words[0];
    try
    {
        if (command == "list" && words.size() == 2)
        {
            for (const RZFont& font : RZFont::All(Open(words[1])))
                std::printf("%-28s %4zu letters\n", font.name.c_str(), font.glyphs.size());
            return 0;
        }
        if (command == "export" && words.size() == 4)
        {
            const RZFontSheet sheet = RZFontSheet::FromGame(Open(words[1]), words[2]);
            sheet.Save(fs::u8path(words[3]));
            Describe(words[3], sheet);
            return 0;
        }
        if (command == "place" && words.size() == 3)
        {
            const RZFontSheet sheet = RZFontSheet::Load(fs::u8path(words[1]));
            sheet.Save(fs::u8path(words[2]));
            Describe(words[2], sheet);
            return 0;
        }
        if (command == "draw" && words.size() == 4)
        {
            const BUImage::Image image = RZFontSheet::Load(fs::u8path(words[1])).Draw(words[2]);
            Write(words[3], BUPng::EncodeRGBA8(image.rgba.data(), image.width, image.height));
            return 0;
        }
        if (command == "make" && words.size() >= 3)
            return Make(words);
        if (command == "ttf" && words.size() == 3)
        {
            Write(words[2], RZFontSheet::Load(fs::u8path(words[1])).MakeTrueType(fs::u8path(words[2]).stem().u8string()));
            return 0;
        }
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "pkzfont: %s\n", error.what());
        return 1;
    }
    std::fputs(kUsage, stderr);
    return 2;
}
}

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> words;
    for (int i = 1; i < argc; ++i)
        words.push_back(fs::path(argv[i]).u8string());
    const UINT before = GetConsoleOutputCP(); // the texts are UTF-8
    SetConsoleOutputCP(CP_UTF8);
    const int result = Run(words);
    std::fflush(stdout);
    SetConsoleOutputCP(before);
    return result;
}
#else
int main(int argc, char** argv) { return Run({argv + 1, argv + argc}); }
#endif
