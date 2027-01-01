#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "../Package/PKPackage.h"
#include "RZStringTable.h"

// Rows: package, table, name of the table, string, line, CRC, begin, end and text, with tabs between them.
class RZTextSheet
{
public:
    struct Row
    {
        uint32_t package = 0, table = 0;
        std::string tableName;
        uint32_t string = 0, line = 0, crc = 0;
        float begin = 0.0f, end = -1.0f;
        std::string text;
        std::vector<std::string> notes = {};
    };
    using Texts = std::map<uint32_t, std::vector<std::string>>;
    // From the CRC of the English letters of a subtitle to the string with the same text.
    using Voices = std::map<uint32_t, uint32_t>;

    std::vector<std::string> notes;
    std::vector<Row> rows;
    std::vector<std::string> lastNotes;

    static RZTextSheet Load(const std::filesystem::path& path);
    static RZTextSheet Parse(const std::string& file);
    std::string Write() const;
    void Save(const std::filesystem::path& path) const;

    static uint32_t Language(const std::string& name);

    void Add(const PKPackage& package, uint32_t languages = 1);
    static RZTextSheet FromGame(const std::filesystem::path& path, uint32_t languages = 1);

    Texts GetTexts() const;

    RZStringTable GetTable(const std::string& name, uint32_t languages, uint32_t salt = 0) const;

    std::vector<std::string> Compare(const RZTextSheet& original) const;

    std::string GetSheet(const RZTextSheet& original) const;
    struct Import
    {
        std::vector<std::string> changed;
        size_t missing = 0;
    };
    Import TakeSheet(const std::string& file);

    Voices FindVoices(const std::filesystem::path& data, size_t* unknown = nullptr) const;
    static Voices LoadVoices(const std::filesystem::path& path);
    static void SaveVoices(const Voices& voices, const std::filesystem::path& path);

    std::string GetModText(const Voices& voices = {}) const;
};
