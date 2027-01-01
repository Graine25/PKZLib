// Takes the texts out of packages into a table that people can translate, and checks a translation.
#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include "../Resource/RZTextSheet.h"

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace
{
namespace fs = std::filesystem;

constexpr const char* kUsage =
    "pkztext - texts of Edge of Time as a table to translate\n"
    "\n"
    "  dump <in> <out.tsv> [<language>]\n"
    "      all texts of a package, or of all packages in a folder. Languages: english, french, spanish, italian, german\n"
    "  check <translation.tsv> <original>\n"
    "      finds texts that are missing, and buttons, colors or numbers that got lost\n"
    "  sheet <translation.tsv> <original> <out.tsv>\n"
    "      puts the original text beside each translation, for a program with tables\n"
    "  import <sheet.tsv> <translation.tsv>\n"
    "      takes the translations out of such a sheet again\n"
    "  voices <Data> <out.tsv>\n"
    "      finds the texts that are subtitles of voices. The game looks for those by another number\n"
    "\n"
    "An original is a package, the folder Data of the game or a table. Resource/RZTextSheet.h explains the table.\n";

RZTextSheet LoadOriginal(const std::string& path)
{
    const fs::path file = fs::u8path(path);
    return file.extension() == ".tsv" ? RZTextSheet::Load(file) : RZTextSheet::FromGame(file);
}

int Check(const std::vector<std::string>& words)
{
    const RZTextSheet mine = RZTextSheet::Load(fs::u8path(words[1])), original = LoadOriginal(words[2]);
    const std::vector<std::string> problems = mine.Compare(original);
    for (const std::string& problem : problems)
        std::printf("%s\n", problem.c_str());
    size_t same = 0;
    const RZTextSheet::Texts others = original.GetTexts(), texts = mine.GetTexts();
    for (const auto& [crc, lines] : texts)
    {
        const auto found = others.find(crc);
        same += found != others.end() && found->second == lines;
    }
    std::printf("%zu problems. %zu of %zu texts are as in the original\n", problems.size(), same, texts.size());
    return problems.empty() ? 0 : 1;
}

int Sheet(const std::vector<std::string>& words)
{
    const RZTextSheet mine = RZTextSheet::Load(fs::u8path(words[1]));
    const std::string sheet = mine.GetSheet(LoadOriginal(words[2]));
    std::ofstream file(fs::u8path(words[3]), std::ios::binary | std::ios::trunc);
    file << sheet;
    if (!file.flush())
        throw std::runtime_error("cannot write " + words[3]);
    std::printf("%s: %zu lines. Do not give it to others, the originals belong to the owner of the game\n",
                words[3].c_str(), mine.rows.size());
    return 0;
}

int Import(const std::vector<std::string>& words)
{
    constexpr size_t kShown = 30;
    std::ifstream file(fs::u8path(words[1]), std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open " + words[1]);
    RZTextSheet mine = RZTextSheet::Load(fs::u8path(words[2]));
    const RZTextSheet::Import result = mine.TakeSheet({std::istreambuf_iterator<char>(file), {}});
    mine.Save(fs::u8path(words[2]));
    for (size_t i = 0; i < std::min(result.changed.size(), kShown); ++i)
        std::printf("%s\n", result.changed[i].c_str());
    if (result.changed.size() > kShown)
        std::printf("and %zu more\n", result.changed.size() - kShown);
    std::printf("%s: %zu lines changed, %zu are not in the sheet\n", words[2].c_str(), result.changed.size(), result.missing);
    return 0;
}

int Run(const std::vector<std::string>& words)
{
    const std::string command = words.empty() ? "" : words[0];
    try
    {
        if (command == "dump" && (words.size() == 3 || words.size() == 4))
        {
            RZTextSheet sheet = RZTextSheet::FromGame(fs::u8path(words[1]),
                                                      RZTextSheet::Language(words.size() == 4 ? words[3] : "english"));
            sheet.notes = {"# package\ttable\ttableName\tstring\tline\tcrc\tbegin\tend\ttext"};
            sheet.Save(fs::u8path(words[2]));
            std::printf("%s: %zu lines\n", words[2].c_str(), sheet.rows.size());
            return 0;
        }
        if (command == "check" && words.size() == 3)
            return Check(words);
        if (command == "sheet" && words.size() == 4)
            return Sheet(words);
        if (command == "import" && words.size() == 3)
            return Import(words);
        if (command == "voices" && words.size() == 3)
        {
            const fs::path data = fs::u8path(words[1]);
            size_t unknown = 0;
            const RZTextSheet::Voices voices = RZTextSheet::FromGame(data).FindVoices(data, &unknown);
            RZTextSheet::SaveVoices(voices, fs::u8path(words[2]));
            std::printf("%s: %zu voices. %zu more have a text that is in no table\n", words[2].c_str(), voices.size(),
                        unknown);
            return 0;
        }
    }
    catch (const std::exception& error)
    {
        std::fprintf(stderr, "pkztext: %s\n", error.what());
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
