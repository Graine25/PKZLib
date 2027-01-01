#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#include "../Package/PKPackage.h"
#include "RZStringTable.h"

// The texts of packages as a file that people can edit and translate, UTF-8 with tabs between the columns. Each line of
// text has a line of its own (RZTextSheet.cpp):
//
//   package  table  name of the table  string  line  CRC of the string  begin  end  text
//
// Only the last column is for people. The others say where the text belongs, and begin and end are the seconds in which a
// part of a subtitle shows. In a text \n is a new line and \\ a backslash, so the button \JUMP\ is \\JUMP\\ there. A line
// that begins with # is a note. It stays over the line that it stands over.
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
        std::vector<std::string> notes = {}; // the lines over it
    };
    // The lines of each string by its CRC. The game only looks for that, whatever package it is in.
    using Texts = std::map<uint32_t, std::vector<std::string>>;
    // Subtitles of voices lie beside the sound and have no CRC of their own. The game knows one by the CRC of its English
    // letters. This leads from there to the string with the same text.
    using Voices = std::map<uint32_t, uint32_t>;

    std::vector<std::string> notes; // at the top of the file
    std::vector<Row> rows;
    std::vector<std::string> lastNotes; // after the last row

    static RZTextSheet Load(const std::filesystem::path& path);
    static RZTextSheet Parse(const std::string& file);
    std::string Write() const;
    void Save(const std::filesystem::path& path) const;

    // The bit of english, french, spanish, italian or german.
    static uint32_t Language(const std::string& name);

    // Adds the texts of a package, or of all packages in a folder by their names.
    void Add(const PKPackage& package, uint32_t languages = 1);
    static RZTextSheet FromGame(const std::filesystem::path& path, uint32_t languages = 1);

    Texts GetTexts() const;

    // All strings as one table. The salt goes into their CRCs, for a game that must not find them by the real ones.
    RZStringTable GetTable(const std::string& name, uint32_t languages, uint32_t salt = 0) const;

    // What a translation has wrong: strings that are missing or too many, another number of lines, and buttons, colors or
    // places for numbers that got lost.
    std::vector<std::string> Compare(const RZTextSheet& original) const;

    // The same texts for Excel and other programs with tables: the place of each one, the original and the translation.
    std::string GetSheet(const RZTextSheet& original) const;
    // Takes the translations out of such a sheet again, as these programs save it: in UTF-8 or UTF-16, with tabs, commas or
    // semicolons. Its rows can have any order, and some can be left out. Changes nothing when it has something wrong.
    struct Import
    {
        std::vector<std::string> changed; // the place, the old and the new text
        size_t missing = 0;               // rows that are not in the sheet
    };
    Import TakeSheet(const std::string& file);

    // Looks for the voices in the folder Data of the game: most are in Streams.dat, others in the packages. This sheet has
    // to be the English one. Gives the number of voices whose text is in no table to the last parameter.
    Voices FindVoices(const std::filesystem::path& data, size_t* unknown = nullptr) const;
    static Voices LoadVoices(const std::filesystem::path& path);
    static void SaveVoices(const Voices& voices, const std::filesystem::path& path);

    // The file that a mod for EdgeOfTimeRecomp's 2.0 update has in its folder text/.
    std::string GetModText(const Voices& voices = {}) const;
};
