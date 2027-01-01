#include "RZFontSheet.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <stdexcept>
#include <utility>

#include "../BaseUtils/BUCRC.h"
#include "../BaseUtils/BUJson.h"
#include "../BaseUtils/BUPng.h"
#include "../BaseUtils/BUTrueType.h"
#include "../Package/PKChunkBuilders.h"
#include "RZStringTable.h"

namespace
{
namespace fs = std::filesystem;
using Letter = RZFontSheet::Letter;

// The game has the sizes of letters as parts of a screen with 640 x 480 pixels. One of these is one of the atlas.
constexpr float kScreenWidth = 640.0f;
constexpr float kScreenHeight = 480.0f;

// Buttons and icons, where Unicode has accents that the game does not use.
constexpr uint32_t kFirstButton = 0x300, kLastButton = 0x36F;

constexpr uint32_t kRotated = 1;

std::string NameOf(uint32_t code)
{
    const bool isPlain = (code > 0x20 && code < 0x7F) || (code > 0xA0 && code < kFirstButton && code != 0xAD) ||
                         (code > kLastButton && code < 0xD800);
    if (isPlain)
        return RZStringTable::ToUtf8(std::u16string(1, static_cast<char16_t>(code)));
    char text[16];
    std::snprintf(text, sizeof(text), "U+%04X", code);
    return text;
}

uint32_t CodeOf(const std::string& name)
{
    const std::u16string letters = RZStringTable::FromUtf8(name);
    if (letters.size() == 1)
        return letters[0];
    if (name.size() == 6 && name.rfind("U+", 0) == 0 &&
        name.find_first_not_of("0123456789ABCDEFabcdef", 2) == std::string::npos)
        return static_cast<uint32_t>(std::stoul(name.substr(2), nullptr, 16));
    throw std::runtime_error("\"" + name + "\" is no letter. One letter stands for itself, others are written like U+0300");
}

// The sizes of the game have a few digits too many.
float Round(float value)
{
    return std::round(value * 1000.0f) / 1000.0f;
}

uint32_t ToPixels(float size, uint32_t scale)
{
    return static_cast<uint32_t>(std::lround(size * static_cast<float>(scale)));
}

std::string Hex(uint32_t number)
{
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08X", number);
    return text;
}

// The box of a letter in the pixels of the picture.
struct PixelBox
{
    uint32_t x, y, width, height;
};

PixelBox BoxOf(const Letter& letter, uint32_t scale)
{
    const uint32_t left = ToPixels(letter.x, scale), top = ToPixels(letter.y, scale);
    return {left, top, ToPixels(letter.x + letter.width, scale) - left, ToPixels(letter.y + letter.height, scale) - top};
}

// The picture of a letter in the size in which the game shows it.
BUImage::Image CutOut(const BUImage::Image& picture, const Letter& letter, uint32_t scale)
{
    const PixelBox box = BoxOf(letter, scale);
    const BUImage::Image shape = BUImage::Crop(picture, box.x, box.y, box.width, box.height);
    if (letter.shownWidth == letter.width && letter.shownHeight == letter.height)
        return shape;
    return BUImage::Resize(shape, std::max(1u, ToPixels(letter.shownWidth, scale)),
                           std::max(1u, ToPixels(letter.shownHeight, scale)));
}

// A font with a sharp picture has boxes that are 2, 3 or 4 times as large as its letters.
uint32_t SharpnessOf(const std::vector<Letter>& letters)
{
    constexpr float kMost = 0.05f;
    for (const uint32_t times : {4u, 3u, 2u})
        if (!letters.empty() && std::all_of(letters.begin(), letters.end(), [&](const Letter& l)
            {
                return l.width > 0 && std::abs(l.width - l.shownWidth * float(times)) < kMost &&
                       std::abs(l.height - l.shownHeight * float(times)) < kMost;
            }))
            return times;
    return 1;
}

uint8_t* PixelAt(BUImage::Image& image, uint32_t x, uint32_t y)
{
    return &image.rgba[(size_t(y) * image.width + x) * 4];
}

const uint8_t* PixelAt(const BUImage::Image& image, uint32_t x, uint32_t y)
{
    return &image.rgba[(size_t(y) * image.width + x) * 4];
}

BUImage::Image Turn(const BUImage::Image& image, bool isMirrored, bool isFlipped)
{
    BUImage::Image out = BUImage::New(image.width, image.height);
    for (uint32_t y = 0; y < image.height; ++y)
        for (uint32_t x = 0; x < image.width; ++x)
            std::copy_n(PixelAt(image, isMirrored ? image.width - 1 - x : x, isFlipped ? image.height - 1 - y : y), 4,
                        PixelAt(out, x, y));
    return out;
}

// A stroke from the right edge to the middle, as thick and as shaded as the one at the top. It makes an Э of a turned C.
BUImage::Image AddBar(const BUImage::Image& image)
{
    constexpr int kSeen = 40;
    BUImage::Image out = image;
    uint32_t thick = 0;
    for (; thick < image.height; ++thick)
    {
        uint32_t seen = 0;
        for (uint32_t x = 0; x < image.width; ++x)
            seen += PixelAt(image, x, thick)[3] > kSeen;
        if (seen * 2 < image.width)
            break;
    }
    thick = std::min(std::max(thick, 2u), image.height);
    const uint32_t top = (image.height - thick) / 2;
    for (uint32_t y = 0; y < thick; ++y)
        for (uint32_t x = image.width * 2 / 5; x < image.width; ++x)
            if (PixelAt(image, x, y)[3] > PixelAt(image, x, top + y)[3])
                std::copy_n(PixelAt(image, x, y), 4, PixelAt(out, x, top + y));
    return out;
}

Letter ReadLetter(const RZFontSheet& sheet, const std::string& name, const BUJson& glyph, float below)
{
    const auto number = [&](const char* key, float otherwise)
    {
        const BUJson* const value = glyph.Find(key);
        return value ? value->AsFloat() : otherwise;
    };
    const auto codeIn = [&](const char* key)
    {
        const BUJson* const value = glyph.Find(key);
        return value ? CodeOf(value->AsString()) : 0;
    };
    const auto isSet = [&](const char* key)
    {
        const BUJson* const value = glyph.Find(key);
        return value && value->AsBool();
    };
    Letter letter;
    letter.code = CodeOf(name);
    if (sheet.Find(letter.code))
        throw std::runtime_error("it is there twice");
    letter.same = codeIn("same");
    letter.from = codeIn("from");
    if (const BUJson* const value = glyph.Find("picture"))
        letter.picture = value->AsString();
    letter.hasPlace = glyph.Find("x") && glyph.Find("y");
    if (int(letter.hasPlace) + bool(letter.same) + bool(letter.from) + !letter.picture.empty() != 1)
        throw std::runtime_error("it needs either x and y, or one of same, from and picture");
    letter.x = number("x", 0);
    letter.y = number("y", 0);
    letter.width = number("width", 0);
    letter.height = number("height", 0);
    letter.below = number("below", below);
    letter.shownWidth = number("shownWidth", letter.width);
    letter.shownHeight = number("shownHeight", letter.height);
    letter.isRotated = isSet("rotated");
    letter.isMirrored = isSet("mirror");
    letter.isFlipped = isSet("flip");
    letter.hasBar = isSet("bar");
    letter.hasShadow = isSet("shadow");
    letter.bold = number("bold", 0);
    letter.tail = number("tail", 0);
    if (letter.hasPlace && (letter.width <= 0 || letter.height <= 0 || letter.x < 0 || letter.y < 0 ||
                            letter.x + letter.width > sheet.width || letter.y + letter.height > sheet.height))
        throw std::runtime_error("its box is not inside of the picture");
    return letter;
}

// How bright a pixel is, from 0 to 1. The black around a letter is not.
float BrightnessOf(const uint8_t* pixel)
{
    return float(std::max({pixel[0], pixel[1], pixel[2]})) * float(pixel[3]) / (255.0f * 255.0f);
}

// Makes the strokes thicker to all sides, and the black around them goes outwards by as much.
BUImage::Image Grow(const BUImage::Image& image, float radius)
{
    static const uint8_t kNothing[4] = {};
    const int reach = static_cast<int>(std::ceil(radius));
    const int width = static_cast<int>(image.width), height = static_cast<int>(image.height);
    BUImage::Image out = BUImage::New(image.width + uint32_t(2 * reach), image.height + uint32_t(2 * reach));
    const auto at = [&](int x, int y)
    { return x < 0 || y < 0 || x >= width || y >= height ? kNothing : PixelAt(image, uint32_t(x), uint32_t(y)); };
    for (int y = -reach; y < height + reach; ++y)
        for (int x = -reach; x < width + reach; ++x)
        {
            const uint8_t *const own = at(x, y), *colour = own;
            const float light = BrightnessOf(own), cover = float(own[3]) / 255.0f;
            float nearLight = 0, nearCover = 0, brightest = light;
            for (int dy = -reach; dy <= reach; ++dy)
                for (int dx = -reach; dx <= reach; ++dx)
                {
                    const float part = std::min(1.0f, radius + 1 - std::hypot(float(dx), float(dy)));
                    if (part <= 0 || (!dx && !dy))
                        continue;
                    const uint8_t* const near = at(x + dx, y + dy);
                    nearCover = std::max(nearCover, float(near[3]) / 255.0f * part);
                    brightest = std::max(brightest, BrightnessOf(near));
                    if (BrightnessOf(near) * part > nearLight)
                    {
                        nearLight = BrightnessOf(near) * part;
                        colour = nearLight > light ? near : own;
                    }
                }
            const float newCover = cover + (1 - cover) * nearCover;
            const float newLight = std::min(light + (1 - light) * nearLight, brightest);
            const float strongest = float(std::max({colour[0], colour[1], colour[2]}));
            uint8_t* const pixel = PixelAt(out, uint32_t(x + reach), uint32_t(y + reach));
            for (int i = 0; i < 3 && strongest > 0 && newCover > 0; ++i)
                pixel[i] = static_cast<uint8_t>(std::lround(std::min(1.0f, newLight / newCover) * 255 * float(colour[i]) / strongest));
            pixel[3] = static_cast<uint8_t>(std::lround(newCover * 255));
        }
    return out;
}

// ---- Outlines ----

struct Corner
{
    float x = 0, y = 0;
};
using Outline = std::vector<Corner>;

// How bright each pixel is, with an empty border around them.
class Brightness
{
public:
    Brightness(const BUImage::Image& image, uint32_t left, uint32_t top, uint32_t width, uint32_t height)
        : width_(int(width)), height_(int(height)), values_(size_t(width) * height)
    {
        for (uint32_t y = 0; y < height; ++y)
            for (uint32_t x = 0; x < width; ++x)
                values_[size_t(y) * width + x] = BrightnessOf(PixelAt(image, left + x, top + y));
    }

    int Width() const { return width_; }
    int Height() const { return height_; }
    float At(int x, int y) const
    {
        return x < 0 || y < 0 || x >= width_ || y >= height_ ? 0.0f : values_[size_t(y) * size_t(width_) + size_t(x)];
    }

private:
    int width_, height_;
    std::vector<float> values_;
};

// Follows the lines between bright and dark, with the bright side at the right hand.
std::vector<Outline> Trace(const Brightness& field, float level)
{
    enum Edge
    {
        kTop,
        kRight,
        kBottom,
        kLeft
    };
    // For each of the 16 ways in which the corners of a cell can be bright: from which edge to which one. The bits are
    // those of the corners at the top left, top right, bottom right and bottom left.
    static const std::vector<std::pair<Edge, Edge>> kWays[16] = {
        {},
        {{kTop, kLeft}},
        {{kRight, kTop}},
        {{kRight, kLeft}},
        {{kBottom, kRight}},
        {{kTop, kLeft}, {kBottom, kRight}},
        {{kBottom, kTop}},
        {{kBottom, kLeft}},
        {{kLeft, kBottom}},
        {{kTop, kBottom}},
        {{kRight, kTop}, {kLeft, kBottom}},
        {{kRight, kBottom}},
        {{kLeft, kRight}},
        {{kTop, kRight}},
        {{kLeft, kTop}},
        {},
    };
    static const std::vector<std::pair<Edge, Edge>> kJoined[2] = {
        {{kTop, kRight}, {kBottom, kLeft}},  // top left and bottom right, with a bright middle
        {{kLeft, kTop}, {kRight, kBottom}}}; // the other two
    const int stride = field.Width() + 2;
    std::map<int, std::pair<int, Corner>> next; // from a place on an edge to the following one
    for (int y = -1; y < field.Height(); ++y)
        for (int x = -1; x < field.Width(); ++x)
        {
            const std::array<float, 4> corners = {field.At(x, y), field.At(x + 1, y), field.At(x + 1, y + 1),
                                                  field.At(x, y + 1)};
            int bits = 0;
            for (int i = 0; i < 4; ++i)
                bits |= (corners[size_t(i)] >= level) << i;
            const bool isJoined = corners[0] + corners[1] + corners[2] + corners[3] >= 4 * level;
            const auto& ways = bits == 5 && isJoined ? kJoined[0] : bits == 10 && isJoined ? kJoined[1] : kWays[bits];
            const auto numberOf = [&](Edge edge)
            {
                const int column = x + 1 + (edge == kRight), row = y + 1 + (edge == kBottom);
                return 2 * (row * stride + column) + (edge == kLeft || edge == kRight);
            };
            const auto placeOf = [&](Edge edge)
            {
                const auto share = [level](float a, float b) { return (level - a) / (b - a); };
                const float left = float(x) + 0.5f, top = float(y) + 0.5f; // the middle of a pixel
                switch (edge)
                {
                case kTop: return Corner{left + share(corners[0], corners[1]), top};
                case kRight: return Corner{left + 1, top + share(corners[1], corners[2])};
                case kBottom: return Corner{left + share(corners[3], corners[2]), top + 1};
                default: return Corner{left, top + share(corners[0], corners[3])};
                }
            };
            for (const auto& [from, to] : ways)
                next[numberOf(from)] = {numberOf(to), placeOf(from)};
        }
    std::vector<Outline> outlines;
    while (!next.empty())
    {
        Outline outline;
        int number = next.begin()->first;
        for (auto at = next.begin(); at != next.end(); at = next.find(number))
        {
            outline.push_back(at->second.second);
            number = at->second.first;
            next.erase(at);
        }
        outlines.push_back(std::move(outline));
    }
    return outlines;
}

// Leaves out the corners that lie on a straight line, as far as `most` allows.
void Simplify(const Outline& all, size_t first, size_t last, float most, Outline& out)
{
    const Corner &a = all[first % all.size()], &b = all[last % all.size()];
    const float length = std::hypot(b.x - a.x, b.y - a.y);
    float farthest = most;
    size_t found = 0;
    for (size_t i = first + 1; i < last; ++i)
    {
        const Corner& c = all[i % all.size()];
        const float away = length > 0 ? std::abs((b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x)) / length
                                      : std::hypot(c.x - a.x, c.y - a.y);
        if (away > farthest)
            farthest = away, found = i;
    }
    if (found)
    {
        Simplify(all, first, found, most, out);
        Simplify(all, found, last, most, out);
    }
    else
        out.push_back(a);
}

Outline Simplify(const Outline& outline, float most)
{
    const auto farFrom = [&](const Corner& from)
    {
        return size_t(std::max_element(outline.begin(), outline.end(), [&](const Corner& a, const Corner& b)
        {
            return std::hypot(a.x - from.x, a.y - from.y) < std::hypot(b.x - from.x, b.y - from.y);
        }) - outline.begin());
    };
    size_t first = farFrom(outline.front()), last = farFrom(outline[first]);
    if (last < first)
        std::swap(first, last);
    Outline out;
    Simplify(outline, first, last, most, out);
    Simplify(outline, last, first + outline.size(), most, out);
    return out;
}
}

// ---- The sheet ----

const Letter* RZFontSheet::Find(uint32_t code) const
{
    const auto found = std::find_if(letters.begin(), letters.end(), [&](const Letter& l) { return l.code == code; });
    return found == letters.end() ? nullptr : &*found;
}

uint32_t RZFontSheet::Scale() const
{
    const auto scale = static_cast<uint32_t>(float(picture.width) / width);
    if (!scale || float(scale) * width != float(picture.width) || float(scale) * height != float(picture.height))
        throw std::runtime_error("the picture of " + font.name + " has " + std::to_string(picture.width) + " x " +
                                 std::to_string(picture.height) + " pixels. It has to be 1, 2, 3 or 4 times as large as " +
                                 "atlasWidth and atlasHeight");
    return scale;
}

RZFontSheet RZFontSheet::FromGame(const PKPackage& package, const std::string& name)
{
    RZFontSheet sheet;
    for (RZFont& found : RZFont::All(package))
        if (found.name == name)
            sheet.font = std::move(found);
    if (sheet.font.name.empty())
        throw std::runtime_error("the package has no font " + name);
    for (const CMChunkResourceHeader& header : RZTexture::Headers(package))
        if (header.GetCRC() == sheet.font.textureCRC)
        {
            const RZTexture texture = RZTexture::Load(package, header);
            sheet.atlas = header.GetName();
            sheet.picture.width = texture.desc.width;
            sheet.picture.height = texture.desc.height;
            sheet.picture.rgba = texture.DecodeLevel0();
        }
    if (sheet.atlas.empty() || sheet.font.info1 != 1)
        throw std::runtime_error("the font " + name + " does not have one picture in this package");
    sheet.width = float(sheet.picture.width);
    sheet.height = float(sheet.picture.height);
    for (const RZFont::Glyph& glyph : std::exchange(sheet.font.glyphs, {}))
    {
        if (glyph.flags & ~kRotated)
            throw std::runtime_error("the font " + name + " has a letter of an unknown kind");
        Letter letter;
        letter.code = glyph.codePoint;
        letter.hasPlace = true;
        letter.isRotated = glyph.flags & kRotated;
        letter.x = Round(glyph.u0 * sheet.width);
        letter.y = Round(glyph.v0 * sheet.height);
        letter.width = Round(glyph.u1 * sheet.width) - letter.x;
        letter.height = Round(glyph.v1 * sheet.height) - letter.y;
        // The names in RZFont do not fit what the game does with them: this is the height over the line, the width and
        // the height.
        const float top = Round(glyph.advance * kScreenHeight);
        letter.shownWidth = Round(glyph.height * kScreenWidth);
        letter.shownHeight = Round(glyph.width * kScreenHeight);
        letter.below = letter.shownHeight - top;
        sheet.letters.push_back(letter);
    }
    if (const auto times = float(SharpnessOf(sheet.letters)); times > 1)
    {
        sheet.width /= times;
        sheet.height /= times;
        for (Letter& letter : sheet.letters)
        {
            letter.x = Round(letter.x / times);
            letter.y = Round(letter.y / times);
            letter.width = letter.shownWidth;
            letter.height = letter.shownHeight;
        }
    }
    return sheet;
}

RZFontSheet RZFontSheet::Load(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file)
        throw std::runtime_error("cannot open " + path.u8string());
    const BUJson map = BUJson::Parse({std::istreambuf_iterator<char>(file), {}});
    const auto number = [](const BUJson& json, const char* name, float otherwise)
    {
        const BUJson* const value = json.Find(name);
        return value && !value->IsNull() ? value->AsFloat() : otherwise;
    };
    RZFontSheet sheet;
    sheet.font.name = map["font"].AsString();
    const BUJson* const crc = map.Find("crc");
    sheet.font.nameCRC = crc ? static_cast<uint32_t>(std::stoul(crc->AsString(), nullptr, 16))
                             : BUCRC().Generate(sheet.font.name);
    const BUJson* const atlas = map.Find("atlas");
    sheet.atlas = atlas ? atlas->AsString() : sheet.font.name + "_texture_0";
    sheet.font.textureCRC = BUCRC().Generate(sheet.atlas);
    sheet.font.info1 = 1;
    sheet.font.info2 = map["letterSpacing"].AsFloat() / kScreenWidth;
    sheet.font.info3 = map["spaceAdvance"].AsFloat() / kScreenWidth;
    sheet.font.info4 = map["lineHeight"].AsFloat() / kScreenHeight;
    const std::vector<BUJson>& info = map["info"].Items();
    if (info.size() != 3)
        throw std::runtime_error("\"info\" has to be three numbers");
    sheet.font.info5 = info[0].AsIndex();
    sheet.font.info6 = info[1].AsIndex();
    sheet.font.info7 = info[2].AsIndex();
    sheet.width = map["atlasWidth"].AsFloat();
    sheet.height = map["atlasHeight"].AsFloat();
    sheet.picture = BUImage::Load(path.parent_path() / fs::u8path(map["texture"].AsString()));
    sheet.Scale();
    const float below = number(map, "below", 0);
    for (const auto& [name, glyph] : map["glyphs"].Members())
    {
        try
        {
            sheet.letters.push_back(ReadLetter(sheet, name, glyph, below));
        }
        catch (const std::runtime_error& error)
        {
            throw std::runtime_error(path.filename().u8string() + ", " + name + ": " + error.what());
        }
    }
    for (Letter& letter : sheet.letters)
        for (uint32_t* const other : {&letter.same, &letter.from})
        {
            // A letter can look like one that looks like another.
            const Letter* found = *other ? sheet.Find(*other) : nullptr;
            for (size_t steps = 0; found && found->same && steps < sheet.letters.size(); ++steps)
                found = sheet.Find(found->same);
            if (*other && (!found || found->same))
                throw std::runtime_error(path.filename().u8string() + ", " + NameOf(letter.code) + ": " + NameOf(*other) +
                                         " is no letter with a box");
            *other = found ? found->code : 0;
        }
    sheet.Place(path.parent_path());
    return sheet;
}

// Puts the letters that have no place yet into rows under the picture, from the left to the right.
void RZFontSheet::Place(const fs::path& folder)
{
    constexpr uint32_t kGap = 1, kStep = 16;
    const uint32_t scale = Scale();
    const auto columns = static_cast<uint32_t>(width);
    uint32_t x = kGap, y = static_cast<uint32_t>(std::ceil(height)) + kGap, row = 0;
    std::vector<std::pair<Letter*, BUImage::Image>> added;
    for (Letter& letter : letters)
    {
        if (letter.hasPlace || letter.same)
            continue;
        const BUImage::Image shape = MakeShape(letter, folder);
        letter.below += std::ceil(letter.tail);
        const uint32_t w = (shape.width + scale - 1) / scale, h = (shape.height + scale - 1) / scale;
        if (w + 2 * kGap > columns)
            throw std::runtime_error(NameOf(letter.code) + " is wider than the whole picture");
        if (x + w + kGap > columns)
        {
            x = kGap;
            y += row + kGap;
            row = 0;
        }
        letter.x = float(x);
        letter.y = float(y);
        letter.width = letter.shownWidth = float(w);
        letter.height = letter.shownHeight = float(h);
        x += w + kGap;
        row = std::max(row, h);
        added.emplace_back(&letter, shape);
    }
    if (added.empty())
        return;
    const uint32_t rows = (y + row + kGap + kStep - 1) / kStep * kStep;
    BUImage::Image larger = BUImage::New(picture.width, rows * scale);
    std::copy(picture.rgba.begin(), picture.rgba.end(), larger.rgba.begin());
    for (const auto& [letter, shape] : added) // the lower edges fit, so that all stand on the line
    {
        BUImage::Paste(larger, shape, ToPixels(letter->x, scale),
                       ToPixels(letter->y + letter->height, scale) - shape.height);
        letter->hasPlace = true;
    }
    picture = std::move(larger);
    height = float(rows);
}

// The picture of a letter that has no place yet, in the size of the large one.
BUImage::Image RZFontSheet::MakeShape(const Letter& letter, const fs::path& folder) const
{
    const uint32_t scale = Scale();
    BUImage::Image shape;
    if (letter.from)
    {
        const Letter& from = *Find(letter.from);
        if (!from.hasPlace)
            throw std::runtime_error(NameOf(letter.code) + ": " + NameOf(from.code) + " has no place in the picture either");
        shape = CutOut(picture, from, scale);
    }
    else
        shape = BUImage::Load(folder / fs::u8path(letter.picture));
    shape = Turn(BUImage::Trim(shape), letter.isMirrored, letter.isFlipped);
    if (letter.hasBar)
        shape = AddBar(shape);
    const float bold = letter.bold * float(scale);
    if (letter.height > 0 || letter.width > 0 || bold > 0)
    {
        const float grown = 2 * std::ceil(bold / 2); // the pixels that Grow adds
        const bool isScaled = letter.height > 0 || letter.width > 0;
        const float rows = isScaled ? letter.height * float(scale) : float(shape.height);
        const float columns = letter.width * float(scale);
        if ((rows > 0 && rows <= grown) || (columns > 0 && columns <= grown))
            throw std::runtime_error(NameOf(letter.code) + ": bold is larger than the letter");
        const float byHeight = rows > 0 ? (rows - grown) / float(shape.height) : 0;
        const float byWidth = columns > 0 ? (columns - grown) / float(shape.width) : 0;
        const float wide = byWidth > 0 ? byWidth : byHeight, high = byHeight > 0 ? byHeight : byWidth;
        shape = BUImage::Resize(shape, std::max(1u, ToPixels(float(shape.width) * wide, 1)),
                                std::max(1u, ToPixels(float(shape.height) * high, 1)));
    }
    if (bold > 0)
        shape = BUImage::Trim(Grow(shape, bold / 2));
    const Edge edge = letter.hasShadow ? MeasureEdge() : Edge{};
    const uint32_t under = edge.bottom + ToPixels(std::ceil(letter.tail) - letter.tail, scale);
    BUImage::Image out = BUImage::New(edge.left + shape.width + edge.right, shape.height + under);
    for (uint32_t y = 0; y < shape.height; ++y)
        for (uint32_t x = 0; x < shape.width; ++x)
        {
            const uint8_t alpha = static_cast<uint8_t>(std::lround(float(PixelAt(shape, x, y)[3]) * edge.strength));
            for (uint32_t down = 0; alpha && down <= edge.shadowBottom; ++down)
                for (uint32_t px = edge.left + x - edge.shadowLeft; px <= edge.left + x + edge.shadowRight; ++px)
                    if (uint8_t& there = PixelAt(out, px, y + down)[3]; there < alpha)
                        there = alpha;
        }
    for (uint32_t y = 0; y < shape.height; ++y) // the letter over its shadow
        for (uint32_t x = 0; x < shape.width; ++x)
        {
            const uint8_t* const over = PixelAt(shape, x, y);
            uint8_t* const pixel = PixelAt(out, edge.left + x, y);
            const float part = float(over[3]) / 255.0f, all = part + float(pixel[3]) / 255.0f * (1 - part);
            for (int i = 0; i < 3 && all > 0; ++i)
                pixel[i] = static_cast<uint8_t>(std::lround(float(over[i]) * part / all));
            pixel[3] = static_cast<uint8_t>(std::lround(all * 255));
        }
    return out;
}

// Looks at the left stroke of the H and at its right one, where no other line is near.
RZFontSheet::Edge RZFontSheet::MeasureEdge() const
{
    constexpr float kWhite = 0.4f;
    const Letter* const capital = Find('H');
    if (!capital || !capital->hasPlace)
        throw std::runtime_error("the font needs an H with a box to take the shadow from");
    const uint32_t scale = Scale();
    const BUImage::Image shape = CutOut(picture, *capital, scale);
    const uint32_t row = shape.height / 4;
    const auto isWhite = [&](uint32_t x, uint32_t y) { return BrightnessOf(PixelAt(shape, x, y)) >= kWhite; };
    Edge edge;
    while (edge.left < shape.width && !isWhite(edge.left, row))
        ++edge.left;
    while (edge.right < shape.width && !isWhite(shape.width - 1 - edge.right, row))
        ++edge.right;
    uint32_t end = edge.left;
    while (end < shape.width && isWhite(end, row))
        ++end;
    // Near the right side of the left stroke: a shadow that lies to the right is not below its left side.
    const uint32_t column = end > edge.left + scale ? end - 1 - scale / 2 : std::min(edge.left, shape.width - 1);
    while (edge.bottom < shape.height && !isWhite(column, shape.height - 1 - edge.bottom))
        ++edge.bottom;
    if (edge.left == shape.width || edge.bottom == shape.height)
        throw std::runtime_error("the H of the font is not white, so it has no shadow to take");
    uint8_t strongest = 0;
    for (uint32_t i = 0; i < edge.bottom; ++i)
        strongest = std::max(strongest, PixelAt(shape, column, shape.height - 1 - i)[3]);
    edge.strength = float(strongest) / 255.0f;
    const auto isShadow = [&](uint32_t x, uint32_t y)
    { return strongest && PixelAt(shape, x, y)[3] * 2 > strongest && !isWhite(x, y); };
    for (uint32_t x = 0; x < edge.left; ++x)
        edge.shadowLeft += isShadow(x, row);
    for (uint32_t x = shape.width - edge.right; x < shape.width; ++x)
        edge.shadowRight += isShadow(x, row);
    for (uint32_t y = shape.height - edge.bottom; y < shape.height; ++y)
        edge.shadowBottom += isShadow(column, y);
    return edge;
}

void RZFontSheet::Save(const fs::path& path) const
{
    fs::path pictureName = path.filename();
    pictureName.replace_extension(".png");
    BUJson map = BUJson::Object();
    map.Set("font", font.name);
    if (font.nameCRC != BUCRC().Generate(font.name))
        map.Set("crc", Hex(font.nameCRC));
    if (atlas != font.name + "_texture_0")
        map.Set("atlas", atlas);
    map.Set("texture", pictureName.u8string()).Set("atlasWidth", width).Set("atlasHeight", height);
    map.Set("letterSpacing", Round(font.info2 * kScreenWidth)).Set("spaceAdvance", Round(font.info3 * kScreenWidth));
    map.Set("lineHeight", Round(font.info4 * kScreenHeight));
    map.Set("info", BUJson::Array({font.info5, font.info6, font.info7}));
    const Letter* const capital = Find('H');
    const float below = capital ? capital->below : 0;
    map.Set("below", below);
    BUJson glyphs = BUJson::Object();
    for (const Letter& letter : letters)
    {
        BUJson glyph = BUJson::Object();
        if (letter.same)
            glyph.Set("same", NameOf(letter.same));
        else
        {
            glyph.Set("x", letter.x).Set("y", letter.y).Set("width", letter.width).Set("height", letter.height);
            if (letter.below != below)
                glyph.Set("below", letter.below);
            if (letter.shownWidth != letter.width)
                glyph.Set("shownWidth", letter.shownWidth);
            if (letter.shownHeight != letter.height)
                glyph.Set("shownHeight", letter.shownHeight);
            if (letter.isRotated)
                glyph.Set("rotated", true);
        }
        glyphs.Set(NameOf(letter.code), std::move(glyph));
    }
    map.Set("glyphs", std::move(glyphs));
    const std::string text = map.Write(true);
    const std::vector<uint8_t> png = BUPng::EncodeRGBA8(picture.rgba.data(), picture.width, picture.height);
    std::ofstream mapFile(path, std::ios::binary | std::ios::trunc);
    mapFile.write(text.data(), static_cast<std::streamsize>(text.size()));
    std::ofstream pictureFile(path.parent_path() / pictureName, std::ios::binary | std::ios::trunc);
    pictureFile.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    if (!mapFile.flush() || !pictureFile.flush())
        throw std::runtime_error("cannot write " + path.u8string());
}

RZFont RZFontSheet::MakeFont() const
{
    RZFont out = font;
    for (const Letter& letter : letters)
    {
        const Letter& box = letter.same ? *Find(letter.same) : letter;
        RZFont::Glyph glyph;
        glyph.flags = box.isRotated ? kRotated : 0;
        glyph.codePoint = letter.code;
        glyph.u0 = box.x / width;
        glyph.v0 = box.y / height;
        glyph.u1 = (box.x + box.width) / width;
        glyph.v1 = (box.y + box.height) / height;
        glyph.advance = (box.shownHeight - box.below) / kScreenHeight;
        glyph.height = box.shownWidth / kScreenWidth;
        glyph.width = box.shownHeight / kScreenHeight;
        out.glyphs.push_back(glyph);
    }
    out.glyphCount = static_cast<uint32_t>(out.glyphs.size());
    return out;
}

RZTexture RZFontSheet::MakeTexture(uint32_t levels) const
{
    RZTexture texture = RZTexture::FromImage(atlas, picture, BUDds::kDXT5, levels);
    texture.nameCRC = font.textureCRC;
    texture.languageMask = font.languageMask;
    return texture;
}

void RZFontSheet::AddTo(PKPackage& package) const
{
    PKChunkBuilders::Library(package, Gen_TextureLibrary).insert(MakeTexture().Build());
    PKChunkBuilders::Library(package, Gen_FontLibrary).insert(MakeFont().BuildLibraryResource());
}

BUImage::Image RZFontSheet::Draw(const std::string& text) const
{
    const uint32_t scale = Scale();
    const float spacing = font.info2 * kScreenWidth, space = font.info3 * kScreenWidth, line = font.info4 * kScreenHeight;
    struct Place
    {
        const Letter* letter;
        float x, y; // of the line that it stands on
    };
    std::vector<Place> places;
    const float missing = std::max(space, 2.0f); // for letters that are not there
    float x = 0, y = line, widest = 1, highest = 0, lowest = 0;
    for (const char16_t code : RZStringTable::FromUtf8(text))
    {
        if (code == u'\n')
        {
            x = 0;
            y += line;
            continue;
        }
        const Letter* letter = code == u' ' ? nullptr : Find(code);
        if (letter && letter->same)
            letter = Find(letter->same);
        if (code != u' ')
            places.push_back({letter, x, y});
        if (letter)
        {
            highest = std::min(highest, y + letter->below - letter->shownHeight);
            lowest = std::max(lowest, y + letter->below);
            widest = std::max(widest, x + letter->shownWidth);
        }
        x += letter ? letter->shownWidth + spacing : code == u' ' ? space : missing;
        widest = std::max(widest, x);
    }
    highest = std::floor(highest); // some are higher than the line, or hang far under it
    lowest = std::max(lowest, y + line / 2);
    BUImage::Image out = BUImage::New(ToPixels(std::ceil(widest + space) + 1, scale),
                                      ToPixels(std::ceil(lowest - highest) + 1, scale));
    for (const Place& place : places)
    {
        if (!place.letter)
        {
            static const uint8_t kRed[] = {255, 0, 0, 255};
            for (uint32_t py = ToPixels(place.y - highest - line / 2, scale); py < ToPixels(place.y - highest, scale); ++py)
                for (uint32_t px = ToPixels(place.x, scale); px < ToPixels(place.x + missing - 1, scale); ++px)
                    std::copy_n(kRed, 4, PixelAt(out, px, py));
            continue;
        }
        const Letter& l = *place.letter;
        const float top = place.y + l.below - l.shownHeight - highest;
        BUImage::Paste(out, CutOut(picture, l, scale), ToPixels(place.x, scale), ToPixels(top, scale));
    }
    return out;
}

std::vector<uint8_t> RZFontSheet::MakeTrueType(const std::string& name) const
{
    constexpr float kLevel = 0.35f; // between the white of a letter and the black line around it
    constexpr float kMost = 0.35f;  // pixels of the picture that an outline may be off
    constexpr size_t kFewest = 3;
    constexpr float kHighest = 1.5f; // of an H. Letters with accents are lower, and icons are higher
    const uint32_t scale = Scale();
    const float line = font.info4 * kScreenHeight, spacing = font.info2 * kScreenWidth;
    BUTrueType::Font out;
    out.name = RZStringTable::FromUtf8(name);
    out.unitsPerEm = 2048;
    const float unit = float(out.unitsPerEm) / line; // for a row of the atlas
    const auto toUnits = [&](float rows) { return static_cast<int16_t>(std::lround(rows * unit)); };
    const Letter* const capital = Find('H');
    const float most = kHighest * (capital ? capital->shownHeight : line);
    std::map<uint32_t, size_t> glyphOf;
    float highest = 0, lowest = 0;
    for (const Letter& letter : letters)
    {
        const bool isPicture = letter.isRotated || letter.shownHeight > most ||
                               (letter.code >= kFirstButton && letter.code <= kLastButton);
        if (letter.same || isPicture || letter.code <= ' ')
            continue;
        BUTrueType::Glyph glyph;
        glyph.codes = {letter.code};
        glyph.advance = static_cast<uint16_t>(toUnits(letter.shownWidth + spacing));
        const float top = letter.shownHeight - letter.below;
        highest = std::max(highest, top);
        lowest = std::min(lowest, -letter.below);
        const PixelBox box = BoxOf(letter, scale);
        const Brightness field(picture, box.x, box.y, box.width, box.height);
        const float wide = letter.shownWidth / float(box.width), high = letter.shownHeight / float(box.height);
        for (const Outline& outline : Trace(field, kLevel))
        {
            std::vector<BUTrueType::Point> points;
            for (const Corner& corner : Simplify(outline, kMost))
                points.push_back({toUnits(corner.x * wide), toUnits(top - corner.y * high)});
            if (points.size() >= kFewest)
                glyph.outlines.push_back(std::move(points));
        }
        glyphOf[letter.code] = out.glyphs.size();
        out.glyphs.push_back(std::move(glyph));
    }
    for (const Letter& letter : letters)
        if (const auto found = glyphOf.find(letter.same); letter.same && found != glyphOf.end())
            out.glyphs[found->second].codes.push_back(letter.code);
    BUTrueType::Glyph space;
    space.codes = {' ', 0xA0};
    space.advance = static_cast<uint16_t>(toUnits(font.info3 * kScreenWidth));
    out.glyphs.insert(out.glyphs.begin(), std::move(space));
    out.ascent = toUnits(highest);
    out.descent = toUnits(lowest);
    return BUTrueType::Write(out);
}
