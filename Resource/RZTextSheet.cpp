#include "RZTextSheet.h"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <set>
#include <stdexcept>
#include <utility>

#include "../BaseUtils/BUCRC.h"
#include "../BaseUtils/BUDecompress.h"

namespace
{
namespace fs = std::filesystem;

constexpr size_t kColumns = 9;

std::string ReadFile(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open " + path.u8string());
    return {std::istreambuf_iterator<char>(file), {}};
}

void WriteFile(const fs::path& path, const std::string& text)
{
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    file.write(text.data(), static_cast<std::streamsize>(text.size()));
    if (!file.flush())
        throw std::runtime_error("cannot write " + path.u8string());
}

// Calls a function with each line and its number.
template <class Function>
void ForEachLine(const std::string& file, Function&& function)
{
    size_t at = file.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    for (size_t number = 1; at < file.size(); ++number)
    {
        const size_t end = std::min(file.find('\n', at), file.size());
        std::string line = file.substr(at, end - at);
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        function(line, number);
        at = end + 1;
    }
}

[[noreturn]] void Fail(size_t line, const std::string& what)
{
    throw std::runtime_error("line " + std::to_string(line) + ": " + what);
}

void CheckUtf8(const std::string& text, size_t line)
{
    for (size_t i = 0; i < text.size();)
    {
        const auto byteAt = [&](size_t at) { return at < text.size() ? static_cast<uint8_t>(text[at]) : uint8_t(0); };
        const uint8_t first = byteAt(i), second = byteAt(i + 1);
        const size_t count = first < 0x80 ? 1 : first < 0xC2 ? 0 : first < 0xE0 ? 2 : first < 0xF0 ? 3 : first < 0xF5 ? 4 : 0;
        bool isLetter = count && !(first == 0xE0 && second < 0xA0) && !(first == 0xED && second >= 0xA0);
        for (size_t k = 1; k < count; ++k)
            isLetter = isLetter && (byteAt(i + k) & 0xC0) == 0x80;
        if (!isLetter)
            Fail(line, "the letters are not UTF-8. Save the file as UTF-8");
        i += count;
    }
}

// The letters of the game have 16 bits.
void CheckLetters(const std::string& text, size_t line)
{
    const auto large = std::find_if(text.begin(), text.end(), [](char c) { return static_cast<uint8_t>(c) >= 0xF0; });
    if (large != text.end())
        Fail(line, "the game can not show " + std::string(large, std::min(large + 4, text.end())));
}

uint32_t ReadNumber(const std::string& word, int base, size_t line)
{
    uint32_t number = 0;
    const char* const end = word.data() + word.size();
    const auto result = std::from_chars(word.data(), end, number, base);
    if (result.ec != std::errc() || result.ptr != end)
        Fail(line, "\"" + word + "\" is no number");
    return number;
}

float ReadSeconds(const std::string& word, size_t line)
{
    char* end = nullptr;
    const float seconds = std::strtof(word.c_str(), &end);
    if (word.empty() || *end)
        Fail(line, "\"" + word + "\" is no time");
    return seconds;
}

std::string Escape(const std::string& text)
{
    std::string out;
    for (const char c : text)
    {
        if (c == '\\')
            out += "\\\\";
        else if (c == '\n')
            out += "\\n";
        else if (c == '\r')
            out += "\\r";
        else if (c == '\t')
            out += "\\t";
        else
            out += c;
    }
    return out;
}

std::string Unescape(const std::string& text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] != '\\' || i + 1 >= text.size())
        {
            out += text[i];
            continue;
        }
        const char c = text[++i];
        out += c == 'n' ? '\n' : c == 't' ? '\t' : c == 'r' ? '\r' : c;
    }
    return out;
}

// Letters with a meaning for the game: colors, sizes and places for values.
bool IsCode(char16_t letter)
{
    return letter >= 0xE000 && letter < 0xF900;
}

// The buttons, codes and places for numbers in a string, sorted. A translation needs the same ones.
std::vector<std::u16string> CodesOf(const std::vector<std::string>& lines)
{
    std::vector<std::u16string> codes;
    for (const std::string& line : lines)
    {
        const std::u16string text = RZStringTable::FromUtf8(line);
        for (size_t i = 0; i < text.size(); ++i)
        {
            if (IsCode(text[i]))
                codes.push_back(text.substr(i, 1));
            else if (text[i] == u'\\')
            {
                const size_t close = text.find(u'\\', i + 1);
                if (close == std::u16string::npos)
                    continue;
                codes.push_back(text.substr(i, close + 1 - i));
                i = close;
            }
            else if (text[i] == u'%')
            {
                const size_t kind = text.find_first_not_of(u"0123456789.", i + 1);
                if (kind == std::u16string::npos || std::u16string(u"dsfux").find(text[kind]) == std::u16string::npos)
                    continue;
                codes.push_back(text.substr(i, kind + 1 - i));
                i = kind;
            }
        }
    }
    std::sort(codes.begin(), codes.end());
    return codes;
}

std::string Hex(uint32_t number)
{
    char text[16];
    std::snprintf(text, sizeof(text), "%08X", number);
    return text;
}

std::string QuoteForToml(const std::string& utf8)
{
    std::string out = "\"";
    for (const char16_t letter : RZStringTable::FromUtf8(utf8))
    {
        if (letter == u'\n')
            out += "\\n";
        else if (letter == u'"' || letter == u'\\')
            out += {'\\', static_cast<char>(letter)};
        else if (letter >= 0xD800 && letter < 0xE000)
            throw std::runtime_error("the game can not show a letter in: " + utf8);
        else if (letter < 0x20 || letter == 0x7F || IsCode(letter))
        {
            char code[8];
            std::snprintf(code, sizeof(code), "\\u%04X", static_cast<unsigned>(letter));
            out += code;
        }
        else
            out += RZStringTable::ToUtf8(std::u16string(1, letter));
    }
    return out + "\"";
}

// ---- Sheets for programs with tables ----

constexpr const char* kSheetNote = "# Only the third column counts. Keep \\\\BUTTONS\\\\ and \\n and %d and the signs that "
                                   "look empty. Save as Unicode Text or as CSV UTF-8.";

// The x is there so that no program takes the place for a number.
std::string PlaceOf(const RZTextSheet::Row& row)
{
    return "x" + Hex(row.crc) + "." + std::to_string(row.line);
}

// As programs with tables write a cell: one with a quote stands in quotes, and those inside are there twice.
std::string MakeCell(const std::string& text)
{
    if (text.find('"') == std::string::npos)
        return text;
    std::string cell = "\"";
    for (const char c : text)
        cell += c == '"' ? std::string("\"\"") : std::string(1, c);
    return cell + "\"";
}

// Gives UTF-8 whose lines end with \n. Excel saves "Unicode Text" as UTF-16 with a mark in front.
std::string ReadEncoding(const std::string& file)
{
    const bool isLittle = file.compare(0, 2, "\xFF\xFE") == 0, isBig = file.compare(0, 2, "\xFE\xFF") == 0;
    std::string utf8;
    if (isLittle || isBig)
    {
        std::u16string text;
        for (size_t i = 2; i + 1 < file.size(); i += 2)
        {
            const auto a = static_cast<uint8_t>(file[i]), b = static_cast<uint8_t>(file[i + 1]);
            text += static_cast<char16_t>(isLittle ? a | b << 8 : a << 8 | b);
        }
        utf8 = RZStringTable::ToUtf8(text);
    }
    else
        utf8 = file.substr(file.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0);
    std::string out;
    for (size_t i = 0; i < utf8.size(); ++i)
        if (utf8[i] != '\r')
            out += utf8[i];
        else if (i + 1 >= utf8.size() || utf8[i + 1] != '\n')
            out += '\n';
    return out;
}

// What Excel and LibreOffice leave of a text that they took for a formula, such as #NAME? or #N/A, in any language.
bool IsBroken(const std::string& text)
{
    return text.rfind("Err:", 0) == 0 ||
           (text.size() > 1 && text[0] == '#' && text.find(' ') == std::string::npos &&
            (text.back() == '!' || text.back() == '?' || text.find('/') != std::string::npos));
}

// Reads a cell in quotes and goes behind it.
std::string ReadQuoted(const std::string& file, char separator, size_t& at, size_t& line)
{
    constexpr const char* kHelp = ". Put the whole text into quotes, and write each one inside twice";
    const size_t first = line;
    std::string cell;
    for (++at; at < file.size(); ++at)
    {
        if (file[at] == '"')
        {
            if (at + 1 >= file.size() || file[at + 1] != '"')
                break;
            ++at;
        }
        line += file[at] == '\n';
        cell += file[at];
    }
    if (at >= file.size())
        Fail(first, std::string("a quote has no end") + kHelp);
    ++at;
    if (at < file.size() && file[at] != separator && file[at] != '\n')
        Fail(first, std::string("a text goes on behind its quote") + kHelp);
    return cell;
}

struct Cells
{
    size_t line;
    std::vector<std::string> texts;
};

std::vector<Cells> ReadCells(const std::string& file)
{
    char separator = 0;
    for (const char c : {'\t', ',', ';'})
        for (const std::string quote : {"", "\""})
            if (file.find(quote + "place" + quote + c + quote + "original" + quote + c) != std::string::npos)
                separator = c;
    if (!separator)
        throw std::runtime_error("the sheet has no line with place, original and translation");
    std::vector<Cells> rows;
    size_t line = 1;
    for (size_t at = 0; at < file.size();)
    {
        Cells row{line, {}};
        for (bool isEnd = false; !isEnd;)
        {
            std::string cell;
            if (at < file.size() && file[at] == '"')
                cell = ReadQuoted(file, separator, at, line);
            else
                while (at < file.size() && file[at] != separator && file[at] != '\n')
                    cell += file[at++];
            CheckUtf8(cell, line);
            row.texts.push_back(std::move(cell));
            isEnd = at >= file.size() || file[at] == '\n';
            line += at < file.size() && file[at] == '\n';
            ++at;
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

// ---- Voices ----

// In front of the sound of a voice stands for each language the place and the size of a block, counted from the end of
// this list, and then the blocks. A block has the number of its lines, for each one the place of its letters, begin and
// end in seconds, and then all letters.
constexpr size_t kLanguages = 5;
constexpr size_t kPlaceSize = 8;
constexpr size_t kListSize = kLanguages * kPlaceSize;
constexpr size_t kLineSize = 12;
constexpr size_t kMostLines = 256;
constexpr size_t kLargestBlock = 0x10000;
constexpr size_t kLargestVoice = kListSize + kLanguages * kLargestBlock;

uint32_t ReadBig(const uint8_t* data)
{
    return uint32_t(data[0]) << 24 | uint32_t(data[1]) << 16 | uint32_t(data[2]) << 8 | data[3];
}

// Returns false when these bytes are no block.
bool ReadBlock(const uint8_t* block, size_t size, std::vector<std::u16string>& lines)
{
    const size_t count = size >= 4 ? ReadBig(block) : 0;
    const size_t first = 4 + count * kLineSize;
    if (!count || count > kMostLines || first >= size || ReadBig(block + 4))
        return false;
    for (size_t i = 0; i < count; ++i)
    {
        std::u16string line;
        for (size_t at = first + size_t(ReadBig(block + 4 + i * kLineSize)) * 2;; at += 2)
        {
            if (at + 2 > size)
                return false;
            const auto letter = static_cast<char16_t>(block[at] << 8 | block[at + 1]);
            if (!letter)
                break;
            line += letter;
        }
        lines.push_back(std::move(line));
    }
    return true;
}

// The letters as they stand in the memory of the game.
std::string BytesOf(const std::vector<std::u16string>& lines)
{
    std::string bytes;
    for (const std::u16string& line : lines)
        for (const char16_t letter : line)
            bytes += {static_cast<char>(letter >> 8), static_cast<char>(letter)};
    return bytes;
}

template <class Function>
void ForEachVoice(const uint8_t* data, size_t size, Function&& function)
{
    for (size_t at = 0; at + kListSize < size; at += 4)
    {
        const uint8_t* const list = data + at;
        size_t end = 0;
        bool isList = true;
        for (size_t i = 0; i < kLanguages && isList; ++i)
        {
            const size_t length = ReadBig(list + i * kPlaceSize + 4);
            isList = ReadBig(list + i * kPlaceSize) == end && length > 0 && length <= kLargestBlock;
            end += length;
        }
        std::vector<std::u16string> english;
        if (!isList || at + kListSize + end > size || !ReadBlock(list + kListSize, ReadBig(list + 4), english))
            continue;
        function(english);
        at += kListSize + end - 4;
    }
}
}

RZTextSheet RZTextSheet::Load(const fs::path& path)
{
    try
    {
        return Parse(ReadFile(path));
    }
    catch (const std::runtime_error& error)
    {
        throw std::runtime_error(path.filename().u8string() + ", " + error.what());
    }
}

RZTextSheet RZTextSheet::Parse(const std::string& file)
{
    RZTextSheet sheet;
    std::vector<std::string> waiting; // notes for the next row
    ForEachLine(file, [&](const std::string& line, size_t number)
    {
        if (line.empty())
            return;
        CheckUtf8(line, number);
        if (line[0] == '#')
        {
            waiting.push_back(line);
            return;
        }
        std::vector<std::string> notes = std::exchange(waiting, {});
        if (sheet.rows.empty())
            sheet.notes = std::exchange(notes, {});
        std::vector<std::string> columns;
        size_t from = 0;
        for (size_t tab; columns.size() + 1 < kColumns && (tab = line.find('\t', from)) != std::string::npos; from = tab + 1)
            columns.push_back(line.substr(from, tab - from));
        columns.push_back(line.substr(from));
        if (columns.size() != kColumns)
            Fail(number, "there are " + std::to_string(columns.size()) + " columns and not 9");
        Row row;
        row.package = ReadNumber(columns[0], 10, number);
        row.table = ReadNumber(columns[1], 10, number);
        row.tableName = columns[2];
        row.string = ReadNumber(columns[3], 10, number);
        row.line = ReadNumber(columns[4], 10, number);
        row.crc = ReadNumber(columns[5], 16, number);
        row.begin = ReadSeconds(columns[6], number);
        row.end = ReadSeconds(columns[7], number);
        CheckLetters(columns[8], number);
        row.text = Unescape(columns[8]);
        row.notes = std::move(notes);
        if (row.line && (sheet.rows.empty() || sheet.rows.back().crc != row.crc || sheet.rows.back().line + 1 != row.line))
            Fail(number, "the line before this part of a string is missing");
        sheet.rows.push_back(std::move(row));
    });
    (sheet.rows.empty() ? sheet.notes : sheet.lastNotes) = std::move(waiting);
    return sheet;
}

std::string RZTextSheet::Write() const
{
    std::string out;
    for (const std::string& note : notes)
        out += note + "\n";
    for (const Row& row : rows)
    {
        for (const std::string& note : row.notes)
            out += note + "\n";
        char times[64];
        std::snprintf(times, sizeof(times), "%g\t%g", row.begin, row.end);
        out += std::to_string(row.package) + "\t" + std::to_string(row.table) + "\t" + row.tableName + "\t" +
               std::to_string(row.string) + "\t" + std::to_string(row.line) + "\t" + Hex(row.crc) + "\t" + times + "\t" +
               Escape(row.text) + "\n";
    }
    for (const std::string& note : lastNotes)
        out += note + "\n";
    return out;
}

void RZTextSheet::Save(const fs::path& path) const
{
    WriteFile(path, Write());
}

uint32_t RZTextSheet::Language(const std::string& name)
{
    static const char* const names[] = {"english", "french", "spanish", "italian", "german"};
    for (uint32_t i = 0; i < 5; ++i)
        if (name == names[i])
            return 1u << i;
    throw std::runtime_error("the game has no language " + name);
}

void RZTextSheet::Add(const PKPackage& package, uint32_t languages)
{
    uint32_t id = 0;
    for (const CMChunk& root : package.rootChunks)
        if (const CMChunk* header = root.FindChild(Gen_LevelHeader))
        {
            size_t at = 0;
            id = header->Read<uint32_t>(at);
            break;
        }
    uint32_t index = 0;
    for (const CMChunk& root : package.rootChunks)
        for (const CMChunk* library : root.FindChildren(Gen_StringTableLibrary))
            for (const RZStringTable& table : RZStringTable::ParseLibrary(*library))
            {
                if (table.languageMask && !(table.languageMask & languages))
                    continue;
                for (size_t i = 0; i < table.entries.size(); ++i)
                    for (size_t line = 0; line < table.entries[i].subs.size(); ++line)
                    {
                        const RZStringTable::SubString& sub = table.entries[i].subs[line];
                        rows.push_back({id, index, table.name, static_cast<uint32_t>(i), static_cast<uint32_t>(line),
                                        table.entries[i].nameCRC, sub.startTime, sub.endTime,
                                        RZStringTable::ToUtf8(sub.text)});
                    }
                ++index;
            }
}

RZTextSheet RZTextSheet::FromGame(const fs::path& path, uint32_t languages)
{
    std::vector<fs::path> files;
    if (fs::is_directory(path))
    {
        for (const auto& entry : fs::directory_iterator(path))
            if (entry.path().extension() == ".pkz" || entry.path().extension() == ".pak")
                files.push_back(entry.path());
        std::sort(files.begin(), files.end(), [](const fs::path& a, const fs::path& b)
                  { return a.filename().u8string() < b.filename().u8string(); });
    }
    else
        files.push_back(path);
    RZTextSheet sheet;
    for (const fs::path& file : files)
    {
        const std::string bytes = ReadFile(file);
        PKPackage package;
        package.ReadFromMemoryAutoEndian({bytes.begin(), bytes.end()});
        sheet.Add(package, languages);
    }
    if (sheet.rows.empty())
        throw std::runtime_error("there are no texts in " + path.u8string());
    return sheet;
}

RZTextSheet::Texts RZTextSheet::GetTexts() const
{
    Texts texts;
    for (const Row& row : rows)
    {
        std::vector<std::string>& lines = texts[row.crc];
        if (!row.line)
            lines.clear(); // some strings are in two packages
        lines.push_back(row.text);
    }
    return texts;
}

RZStringTable RZTextSheet::GetTable(const std::string& name, uint32_t languages, uint32_t salt) const
{
    RZStringTable table;
    table.name = name;
    table.languageMask = languages;
    for (const Row& row : rows)
    {
        if (!row.line)
        {
            table.entries.emplace_back();
            table.entries.back().nameCRC = row.crc ^ salt;
        }
        RZStringTable::SubString sub;
        sub.startTime = row.begin;
        sub.endTime = row.end;
        sub.text = RZStringTable::FromUtf8(row.text);
        table.entries.back().subs.push_back(std::move(sub));
    }
    return table;
}

std::vector<std::string> RZTextSheet::Compare(const RZTextSheet& original) const
{
    std::vector<std::string> problems;
    const Texts mine = GetTexts(), others = original.GetTexts();
    for (const auto& [crc, lines] : others)
    {
        const auto found = mine.find(crc);
        if (found == mine.end())
            problems.push_back(Hex(crc) + " is missing: " + Escape(lines.front()));
        else if (found->second.size() != lines.size())
            problems.push_back(Hex(crc) + " has " + std::to_string(found->second.size()) + " lines and not " +
                               std::to_string(lines.size()));
        else if (CodesOf(found->second) != CodesOf(lines))
            problems.push_back(Hex(crc) + " has other buttons or codes than: " + Escape(lines.front()));
    }
    for (const auto& [crc, lines] : mine)
        if (!others.count(crc))
            problems.push_back(Hex(crc) + " is no text of the original: " + Escape(lines.front()));
    for (const Row& row : rows) // some strings are in two packages
        if (const auto& lines = mine.at(row.crc); row.line >= lines.size() || lines[row.line] != row.text)
            problems.push_back(Hex(row.crc) + " is there twice and not the same: " + Escape(row.text));
    return problems;
}

std::string RZTextSheet::GetSheet(const RZTextSheet& original) const
{
    const Texts mine = GetTexts(), others = original.GetTexts();
    std::string out = std::string("\xEF\xBB\xBF") + kSheetNote + "\nplace\toriginal\ttranslation\n";
    std::set<std::string> places;
    for (const Row& row : rows)
    {
        const std::string place = PlaceOf(row);
        if (!places.insert(place).second)
            continue;
        const auto found = others.find(row.crc);
        const bool isKnown = found != others.end() && row.line < found->second.size();
        out += place + "\t" + MakeCell(Escape(isKnown ? found->second[row.line] : "")) + "\t" +
               MakeCell(Escape(row.line < mine.at(row.crc).size() ? mine.at(row.crc)[row.line] : row.text)) + "\n";
    }
    return out;
}

RZTextSheet::Import RZTextSheet::TakeSheet(const std::string& file)
{
    const std::vector<Cells> sheet = ReadCells(ReadEncoding(file));
    const auto columnOf = [](const Cells& row, const char* name)
    { return size_t(std::find(row.texts.begin(), row.texts.end(), name) - row.texts.begin()); };
    size_t placeAt = 0, textAt = 0;
    for (const Cells& row : sheet)
        if (const size_t at = columnOf(row, "place"); columnOf(row, "original") == at + 1)
        {
            placeAt = at;
            textAt = columnOf(row, "translation");
            if (textAt == row.texts.size())
                Fail(row.line, "there is no column with the name translation");
            break;
        }

    std::map<std::string, const Cells*> cellsOf;
    for (const Cells& row : sheet)
    {
        const std::string place = row.texts.size() > placeAt ? row.texts[placeAt] : "";
        const bool isEmpty = std::all_of(row.texts.begin(), row.texts.end(), [](const std::string& t) { return t.empty(); });
        if (isEmpty || row.texts.front().rfind('#', 0) == 0 || place == "place")
            continue;
        const auto [there, isNew] = cellsOf.emplace(place, &row);
        const std::vector<std::string>& other = there->second->texts;
        if (!isNew && (other.size() <= textAt || row.texts.size() <= textAt || other[textAt] != row.texts[textAt]))
            Fail(row.line, place + " is there twice and not the same");
    }

    Import result;
    std::vector<Row> changed = rows;
    std::set<std::string> known;
    for (Row& row : changed)
    {
        const std::string place = PlaceOf(row);
        const auto found = cellsOf.find(place);
        if (found == cellsOf.end())
        {
            ++result.missing;
            continue;
        }
        known.insert(place);
        const Cells& cells = *found->second;
        // Some programs leave out the last cells of a row when they are empty.
        if (cells.texts.size() <= textAt && !row.text.empty())
            Fail(cells.line, place + " has no translation");
        const std::string cell = cells.texts.size() > textAt ? cells.texts[textAt] : "";
        CheckLetters(cell, cells.line);
        const std::string text = Unescape(cell);
        if (text == row.text)
            continue;
        if (IsBroken(text))
            Fail(cells.line, place + " has become " + text + ". Load the sheet with all columns as text");
        result.changed.push_back(place + ": " + Escape(row.text) + " -> " + Escape(text));
        row.text = text;
    }
    for (const auto& [place, cells] : cellsOf)
        if (!known.count(place))
            Fail(cells->line, "\"" + place + "\" is no place in this table");
    rows = std::move(changed);
    return result;
}

RZTextSheet::Voices RZTextSheet::FindVoices(const fs::path& data, size_t* unknown) const
{
    // Some strings have the same letters in another number of lines, so a voice needs the one with its own lines.
    std::map<std::vector<std::u16string>, uint32_t> known;
    for (const auto& [crc, lines] : GetTexts())
    {
        std::vector<std::u16string> text;
        for (const std::string& line : lines)
            text.push_back(RZStringTable::FromUtf8(line));
        known.emplace(std::move(text), crc);
    }
    Voices voices;
    std::set<uint32_t> others;
    const auto add = [&](const std::vector<std::u16string>& english)
    {
        const std::string bytes = BytesOf(english);
        if (bytes.empty())
            return;
        const auto found = known.find(english);
        if (found != known.end())
            voices[BUCRC().Generate(bytes)] = found->second;
        else
            others.insert(BUCRC().Generate(bytes));
    };
    std::ifstream file(data / "Streams.dat", std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open " + (data / "Streams.dat").u8string());
    constexpr size_t kStep = 64 << 20;
    std::vector<uint8_t> bytes(kStep + kLargestVoice);
    // The steps overlap, so a voice at the end of one is whole in the next.
    for (size_t kept = 0; file;)
    {
        file.read(reinterpret_cast<char*>(bytes.data() + kept), static_cast<std::streamsize>(bytes.size() - kept));
        const size_t size = kept + static_cast<size_t>(file.gcount());
        ForEachVoice(bytes.data(), size, add);
        if (size < bytes.size())
            break;
        std::copy(bytes.end() - kLargestVoice, bytes.end(), bytes.begin());
        kept = kLargestVoice;
    }
    for (const auto& entry : fs::directory_iterator(data))
    {
        if (entry.path().extension() != ".pkz")
            continue;
        const std::string packed = ReadFile(entry.path());
        std::vector<uint8_t> package(packed.begin(), packed.end());
        if (BUDecompress::IsCompressed(package.data(), package.size()))
            package = BUDecompress::Decompress(package);
        ForEachVoice(package.data(), package.size(), add);
    }
    if (unknown)
        *unknown = others.size();
    return voices;
}

RZTextSheet::Voices RZTextSheet::LoadVoices(const fs::path& path)
{
    Voices voices;
    ForEachLine(ReadFile(path), [&](const std::string& line, size_t number)
    {
        if (line.empty() || line[0] == '#')
            return;
        const size_t tab = line.find('\t');
        if (tab == std::string::npos)
            Fail(number, "there are not two numbers");
        voices[ReadNumber(line.substr(0, tab), 16, number)] = ReadNumber(line.substr(tab + 1), 16, number);
    });
    return voices;
}

void RZTextSheet::SaveVoices(const Voices& voices, const fs::path& path)
{
    std::string out = "# The subtitles of voices: the number of each one, and the CRC of the string with the same text.\n";
    for (const auto& [voice, crc] : voices)
        out += Hex(voice) + "\t" + Hex(crc) + "\n";
    WriteFile(path, out);
}

std::string RZTextSheet::GetModText(const Voices& voices) const
{
    const Texts texts = GetTexts();
    std::string out;
    const auto write = [&](uint32_t key, const std::vector<std::string>& lines)
    {
        out += "0x" + Hex(key) + " = ";
        if (lines.size() == 1)
            out += QuoteForToml(lines.front());
        else
            for (size_t i = 0; i < lines.size(); ++i)
                out += (i ? ", " : "[") + QuoteForToml(lines[i]) + (i + 1 == lines.size() ? "]" : "");
        out += "\n";
    };
    for (const auto& [crc, lines] : texts)
        write(crc, lines);
    for (const auto& [voice, crc] : voices)
    {
        const auto found = texts.find(crc);
        if (found != texts.end() && !texts.count(voice))
            write(voice, found->second);
    }
    return out;
}
