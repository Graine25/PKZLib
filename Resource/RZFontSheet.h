#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "../BaseUtils/BUImage.h"
#include "../Package/PKPackage.h"
#include "RZFont.h"
#include "RZTexture.h"

// A font of the game as a picture with all letters, the atlas, and a glyph map that says where each one is. Both are files
// that people can edit, so a font can get new letters. The game reads the result like its own font (RZFontSheet.cpp).
//
//   {
//     "font": "TempusGothic",
//     "texture": "TempusGothic.png",
//     "atlasWidth": 448, "atlasHeight": 512,
//     "letterSpacing": 1, "spaceAdvance": 8, "lineHeight": 32, "info": [0, 1, 127],
//     "below": 2,
//     "glyphs": {
//       "A": {"x": 315, "y": 97, "width": 13, "height": 24},
//       "Щ": {"x": 184, "y": 441, "width": 16, "height": 27, "below": 5},
//       "А": {"same": "A"},
//       "Я": {"from": "R", "mirror": true},
//       "Ц": {"picture": "letters/tse.png", "shadow": true, "height": 25, "tail": 2}
//     }
//   }
//
// The boxes count in pixels of an atlas with this width and height. The picture may be 2, 3 or 4 times as large, and the
// letters are that much sharper then. The game has no other sizes than that of the box: the next letter stands right behind
// it, with the spacing of the font between them.
//
//   below    how many rows of the box hang under the line that the letters stand on. Without it that of the whole font,
//            which is for letters like H: the black line around them
//   same     looks like this letter and needs no room
//   from     made from the shape of this letter. mirror turns left and right, flip turns it upside down, and bar puts a
//            stroke into its middle
//   picture  a file with only this letter
//
//   shadow   puts the black edge around it that the H of the font has, for letters that are only drawn in white
//   bold     how much thicker its strokes get. It does not get higher by that
//   tail     how far its shape goes under the line. That is added to "below"
//
// Letters with from or picture have no x and y. They get a place under the others, and a height scales them. It counts
// without the shadow. A letter that stands for itself is its own name, all others are written like "U+0300".
class RZFontSheet
{
public:
    struct Letter
    {
        uint32_t code = 0;
        float x = 0, y = 0, width = 0, height = 0;
        float below = 0;
        float shownWidth = 0, shownHeight = 0; // when the game shows it in another size than the box
        bool isRotated = false;
        bool hasPlace = false;
        uint32_t same = 0;
        std::string picture;
        uint32_t from = 0;
        bool isMirrored = false, isFlipped = false, hasBar = false, hasShadow = false;
        float bold = 0, tail = 0;
    };

    RZFont font;       // without its letters
    std::string atlas; // the name of its texture
    float width = 0, height = 0;
    BUImage::Image picture;
    std::vector<Letter> letters;

    // From the package of the game that has the font, such as Main.pkz.
    static RZFontSheet FromGame(const PKPackage& package, const std::string& font);

    // The glyph map with its picture, and with all letters in their places.
    static RZFontSheet Load(const std::filesystem::path& map);
    // Writes the map and beside it the picture as .png.
    void Save(const std::filesystem::path& map) const;

    const Letter* Find(uint32_t code) const;
    // How many pixels of the picture are one of the atlas.
    uint32_t Scale() const;

    RZFont MakeFont() const;
    RZTexture MakeTexture(uint32_t levels = 3) const;
    // Puts both into a package, for a mod for EdgeOfTimeRecomp's 2.0 update for example.
    void AddTo(PKPackage& package) const;

    // A text as the game would show it, in the size of the picture. Letters that the font does not have are red boxes.
    BUImage::Image Draw(const std::string& text) const;

    // A TrueType font with the outlines of the letters, for programs that draw letters. Buttons and icons, which are much
    // higher than an H, are not in it.
    std::vector<uint8_t> MakeTrueType(const std::string& name) const;

private:
    // What is around the white of a letter, in pixels of the picture.
    struct Edge
    {
        uint32_t left = 0, right = 0, bottom = 0;                   // all of it
        uint32_t shadowLeft = 0, shadowRight = 0, shadowBottom = 0; // the black part
        float strength = 0;
    };
    Edge MeasureEdge() const;
    void Place(const std::filesystem::path& folder);
    BUImage::Image MakeShape(const Letter& letter, const std::filesystem::path& folder) const;
};
