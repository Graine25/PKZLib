#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../BaseUtils/BUImage.h"
#include "../Package/PKPackage.h"
#include "RZFont.h"
#include "RZTexture.h"

// The keys of a letter in the glyph map, besides its box:
//   below    rows under the line that the letters stand on
//   same     looks like this letter
//   from     made from this letter, with mirror, flip or bar
//   picture  a file with only this letter
//   shadow   gets the black edge of the H
//   bold     how much thicker its strokes get
//   tail     how far its shape goes under the line
class RZFontSheet
{
public:
    struct Letter
    {
        uint32_t code = 0;
        float x = 0, y = 0, width = 0, height = 0;
        float below = 0;
        float shownWidth = 0, shownHeight = 0;
        bool isRotated = false;
        bool hasPlace = false;
        uint32_t same = 0;
        std::string picture;
        uint32_t from = 0;
        bool isMirrored = false, isFlipped = false, hasBar = false, hasShadow = false;
        float bold = 0, tail = 0;
    };

    RZFont font;
    std::string atlas;
    float width = 0, height = 0;
    BUImage::Image picture;
    std::vector<Letter> letters;

    static RZFontSheet FromGame(const PKPackage& package, const std::string& font);

    static RZFontSheet Load(const std::filesystem::path& map);
    void Save(const std::filesystem::path& map) const;

    const Letter* Find(uint32_t code) const;
    uint32_t Scale() const;

    RZFont MakeFont() const;
    RZTexture MakeTexture(uint32_t levels = 3) const;
    void AddTo(PKPackage& package) const;

    BUImage::Image Draw(const std::string& text) const;

    std::vector<uint8_t> MakeTrueType(const std::string& name) const;

private:
    struct Edge
    {
        uint32_t left = 0, right = 0, bottom = 0;
        uint32_t shadowLeft = 0, shadowRight = 0, shadowBottom = 0;
        float strength = 0;
    };
    Edge MeasureEdge() const;
    void Place(const std::filesystem::path& folder);
    BUImage::Image MakeShape(const Letter& letter, const std::filesystem::path& folder) const;
};
