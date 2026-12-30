#include "RZCameraPath.h"
#include "../BaseUtils/BUCRC.h"
#include "RZCutsceneEdit.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace
{
constexpr float kInterval = 1 / 30.f;
constexpr float kDegrees = 3.14159265f / 180;
constexpr float kHalf = .70710678f;

// The bones of the camera that stay where they are. The last two turn the lens around and back.
struct Bone
{
    const char* name;
    ANValue place, turn;
};
const Bone kStillBones[] = {
    {"Bone_FadeToBlack", {0, .0098425f, 0, 0}, {0, 0, 0, 1}},
    {"Helper_Placement_A", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Helper_Placement_B", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Joint_Camera_Holder", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Joint_FarDOF", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Joint_FocusDOF", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Joint_NearDOF", {0, 0, 0, 0}, {0, 0, 0, 1}},
    {"Joint_MaxCam", {0, 0, 0, 0}, {-kHalf, 0, 0, kHalf}},
    {"Joint_GoliathCam", {0, 0, 0, 0}, {kHalf, 0, 0, kHalf}},
};
constexpr const char* kMovingBone = "Char_Camera";

// The game blends between two pictures of the animation, so a cut has to be on one of them.
uint32_t ToStep(float time) { return static_cast<uint32_t>(std::lround(time / kInterval)); }

// The key that has the depth for another one: itself, or the nearest with a depth in the same shot, or any.
const RZCameraPath::Key& FindDepth(const std::vector<RZCameraPath::Key>& keys, size_t at)
{
    size_t first = at, end = at + 1;
    while (first > 0 && !keys[first].isCut)
        --first;
    while (end < keys.size() && !keys[end].isCut)
        ++end;
    for (size_t i = at + 1; i-- > first;)
        if (keys[i].farthest > 0)
            return keys[i];
    for (size_t i = at; i < end; ++i)
        if (keys[i].farthest > 0)
            return keys[i];
    for (const RZCameraPath::Key& key : keys)
        if (key.farthest > 0)
            return key;
    return keys[at];
}

// The numbers of a key in one row, so that all of them move the same way.
constexpr size_t kValues = 12, kFirstOfDepth = 8;
using Values = std::array<float, kValues>;

// A key without a depth has no blur, but the distances of another one. So on the way only the blur changes.
Values Pack(const std::vector<RZCameraPath::Key>& keys, size_t at)
{
    const RZCameraPath::Key &key = keys[at], &depth = FindDepth(keys, at);
    return {key.place.x, key.place.y, key.place.z,   key.target.x, key.target.y,   key.target.z,
            key.angle,   key.roll,    depth.nearest, depth.focus,  depth.farthest, key.farthest > 0 ? key.blur : 0};
}

RZCameraPath::Key Unpack(const Values& v, float time)
{
    return {time, {v[0], v[1], v[2]}, {v[3], v[4], v[5]}, v[6], v[7], false, v[8], v[9], v[10], v[11]};
}

BUVector3 Cross(const BUVector3& a, const BUVector3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
BUVector3 Times(const BUVector3& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
BUVector3 Plus(const BUVector3& a, const BUVector3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }

// The turn that brings z to where the camera looks, and y up.
ANValue LookAt(const RZCameraPath::Key& key)
{
    BUVector3 forward = Plus(key.target, Times(key.place, -1));
    const float distance = forward.Length();
    if (!(distance > 1e-4f))
        throw std::runtime_error("A camera can't look at the place where it is.");
    forward = Times(forward, 1 / distance);
    const BUVector3 level = Cross({0, 1, 0}, forward);
    if (level.Length() < 1e-3f)
        throw std::runtime_error("A camera can't look straight up or down.");
    const BUVector3 side = Times(level, 1 / level.Length()), top = Cross(forward, side);
    const float sine = std::sin(key.roll * kDegrees), cosine = std::cos(key.roll * kDegrees);
    const BUVector3 right = Plus(Times(side, cosine), Times(top, -sine));
    const BUVector3 up = Plus(Times(top, cosine), Times(side, sine));

    const float m[3][3] = {{right.x, up.x, forward.x}, {right.y, up.y, forward.y}, {right.z, up.z, forward.z}};
    const float trace = m[0][0] + m[1][1] + m[2][2];
    if (trace > 0)
    {
        const float s = std::sqrt(trace + 1) * 2;
        return {(m[2][1] - m[1][2]) / s, (m[0][2] - m[2][0]) / s, (m[1][0] - m[0][1]) / s, s / 4};
    }
    const int i = m[0][0] > m[1][1] && m[0][0] > m[2][2] ? 0 : m[1][1] > m[2][2] ? 1 : 2;
    const int j = (i + 1) % 3, k = (i + 2) % 3;
    const float s = std::sqrt(1 + m[i][i] - m[j][j] - m[k][k]) * 2;
    ANValue turn{};
    turn[i] = s / 4;
    turn[j] = (m[j][i] + m[i][j]) / s;
    turn[k] = (m[k][i] + m[i][k]) / s;
    turn[3] = (m[k][j] - m[j][k]) / s;
    return turn;
}

// The curves of the lens for one frame, in the byte order of the game.
std::vector<uint8_t> BuildLens(const RZCameraPath::Key& from, const RZCameraPath::Key& to, float end)
{
    // The game keeps the last value of a curve that is missing, so all frames of a scene have the same ones.
    const bool hasDepth = from.farthest > 0;
    std::vector<uint8_t> out = {0, 0, 0, uint8_t(hasDepth ? 0x1F : 1)};
    const auto add = [&](float a, float b)
    {
        for (const float value : {a, b, end})
        {
            uint32_t bits;
            std::memcpy(&bits, &value, sizeof(bits));
            for (int shift = 24; shift >= 0; shift -= 8)
                out.push_back(uint8_t(bits >> shift));
        }
    };
    // The game has the angle of a picture of 4:3 here, and shows more at the sides.
    const auto angle = [](float degrees) { return 2 * std::atan(.75f * std::tan(degrees * kDegrees / 2)); };
    add(angle(from.angle), angle(to.angle));
    if (hasDepth)
    {
        add(from.blur, to.blur);
        add(from.nearest, to.nearest);
        add(from.focus, to.focus);
        add(from.farthest, to.farthest);
    }
    return out;
}
} // namespace

uint32_t RZCameraPath::Object() { return RZCutsceneEdit::Object("CameraAnim", "Common"); }

RZCameraPath::Key RZCameraPath::At(float time) const
{
    if (keys.empty())
        throw std::runtime_error("The path of the camera has no keys.");
    size_t i = 0;
    for (size_t n = 1; n < keys.size(); ++n)
        if (keys[n].time <= time || (keys[n].isCut && ToStep(keys[n].time) * kInterval <= time))
            i = n;
    if (i + 1 == keys.size() || keys[i + 1].isCut || time <= keys[i].time)
        return Unpack(Pack(keys, i), time);

    // It stands still at the first key, at the last one and around a cut. In between it goes on without a stop.
    const Key &a = keys[i], &b = keys[i + 1];
    const bool comesIn = i > 0 && !a.isCut, goesOn = i + 2 < keys.size() && !keys[i + 2].isCut;
    const size_t before = comesIn ? i - 1 : i, after = goesOn ? i + 2 : i + 1;
    const Values from = Pack(keys, i), to = Pack(keys, i + 1), last = Pack(keys, before), next = Pack(keys, after);
    const float length = b.time - a.time, t = (time - a.time) / length, t2 = t * t, t3 = t2 * t;
    Values out;
    for (size_t n = 0; n < kValues; ++n)
    {
        const float speedIn = comesIn ? (to[n] - last[n]) / (b.time - keys[before].time) * length : 0;
        const float speedOut = goesOn ? (next[n] - from[n]) / (keys[after].time - a.time) * length : 0;
        out[n] = (2 * t3 - 3 * t2 + 1) * from[n] + (t3 - 2 * t2 + t) * speedIn + (3 * t2 - 2 * t3) * to[n] +
                 (t3 - t2) * speedOut;
        // Swinging past a key would make distances and blur that are below 0.
        if (n >= kFirstOfDepth)
            out[n] = std::clamp(out[n], std::min(from[n], to[n]), std::max(from[n], to[n]));
    }
    return Unpack(out, time);
}

RZAnimEdit RZCameraPath::Build(const std::string& name, float length) const
{
    const auto steps = static_cast<uint32_t>(std::lround(length / kInterval));
    if (keys.empty() || steps < 1)
        throw std::runtime_error("A camera needs a key and a length.");
    for (size_t i = 0; i + 1 < keys.size(); ++i)
        if (!(keys[i + 1].time > keys[i].time))
            throw std::runtime_error("The keys of a camera have to be in the order of their times.");

    RZAnimEdit edit;
    edit.Rename(name);
    edit.clip.info.hierarchyCRC = BUCRC().Generate("Camera");
    edit.clip.info.duration = length;
    edit.clip.info.interval = kInterval;

    const ANValue one{1, 1, 1, 0};
    RZHAnim::Track track{BUCRC().Generate(kMovingBone), {}, {}, {{0, length, one, one, false}}};
    const auto isCut = [&](uint32_t step)
    {
        return std::any_of(keys.begin(), keys.end(),
                           [&](const Key& key) { return key.isCut && ToStep(key.time) == step; });
    };
    for (uint32_t start = 0; start < steps;)
    {
        // Until the last picture before a cut, or the game would show a place between the two.
        uint32_t next = start + 1;
        while (next < steps && !isCut(next))
            ++next;
        std::vector<CMTransforms> frames;
        for (uint32_t step = start; step <= (next < steps ? next - 1 : next); ++step)
        {
            const Key key = At(step * kInterval);
            CMTransforms at;
            at.translation = {key.place.x, key.place.y, key.place.z, 0};
            at.rotation = LookAt(key);
            frames.push_back(at);
        }
        RZAnimEdit part;
        part.clip.info = edit.clip.info;
        part.SetSamples(track.boneCRC, frames, true, true, false);
        const auto append = [&](std::vector<RZHAnim::Segment> from, std::vector<RZHAnim::Segment>& to)
        {
            for (RZHAnim::Segment& key : from)
            {
                key.start += start * kInterval;
                key.end += start * kInterval;
                to.push_back(key);
            }
        };
        append(part.clip.tracks.front().translation, track.translation);
        append(part.clip.tracks.front().rotation, track.rotation);
        start = next;
    }
    edit.clip.tracks.push_back(std::move(track));
    for (const Bone& bone : kStillBones)
        edit.clip.tracks.push_back({BUCRC().Generate(bone.name),
                                    {{0, length, bone.place, bone.place, false}},
                                    {{0, length, bone.turn, bone.turn, false}},
                                    {{0, length, one, one, false}}});

    for (uint32_t step = 0; step < steps; ++step)
    {
        const float time = step * kInterval;
        const Key from = At(time), to = isCut(step + 1) ? from : At(time + kInterval);
        // One that stays the same needs no more keys.
        const bool isSame = step > 0 && !isCut(step) &&
                            BuildLens(from, from, 0) == BuildLens(At(time - kInterval), At(time - kInterval), 0) &&
                            BuildLens(from, from, 0) == BuildLens(to, to, 0);
        if (!isSame)
            edit.camera.emplace_back(time, BuildLens(from, to, time + kInterval));
    }
    constexpr ANValue kSmall{0, 0, 0, .007f};
    edit.bounds.push_back({0, length, kSmall, kSmall});
    return edit;
}
