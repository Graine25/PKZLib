#include "RZCutsceneEdit.h"
#include "../BaseUtils/BUCRC.h"
#include "../Package/PKChunkBuilders.h"
#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace
{
constexpr uint32_t kSceneType = 11, kAnimationType = 5;
constexpr uint32_t kAllLanguages = 0x1F;
constexpr uint32_t kSettingsClass = 0xA2DD97BD; // CutsceneDataSM2011
constexpr uint32_t kActorClass = 0x253C4F29;    // CutsceneObject
constexpr uint32_t kChunkHeader = 12;

std::array<uint8_t, 4> ToBytes(float value)
{
    uint32_t bits;
    std::memcpy(&bits, &value, sizeof(bits));
    return {uint8_t(bits >> 24), uint8_t(bits >> 16), uint8_t(bits >> 8), uint8_t(bits)};
}

// One frame with the last value of everything, which the game takes when somebody skips the scene.
CMChunk BuildLastPose(const RZAnimEdit& animation, float length)
{
    RZAnimEdit pose = animation;
    const float interval = pose.clip.info.interval;
    pose.clip.info.duration = interval;
    for (RZHAnim::Track& track : pose.clip.tracks)
        for (auto* keys : {&track.translation, &track.rotation, &track.scale})
            if (!keys->empty())
            {
                const RZHAnim::Segment last = keys->back();
                const ANValue value = last.interpolate ? last.to : last.from;
                *keys = {{0, interval, value, value, false}};
            }
    for (RZHAnim::MorphTrack& track : pose.clip.morphTracks)
        if (!track.weights.empty())
        {
            const RZHAnim::Segment last = track.weights.back();
            const ANValue value = last.interpolate ? last.to : last.from;
            track.weights = {{0, interval, value, value, false}};
        }
    if (!pose.bounds.empty())
        pose.bounds = {{0, length, pose.bounds.back().to, pose.bounds.back().to}};
    if (!pose.camera.empty())
    {
        // Behind the first word, each curve is a value, the next one and the time of that.
        std::vector<uint8_t> lens = pose.camera.back().second;
        const std::array<uint8_t, 4> end = ToBytes(length);
        for (size_t at = 4; at + 12 <= lens.size(); at += 12)
        {
            std::copy_n(lens.begin() + at + 4, 4, lens.begin() + at);
            std::copy(end.begin(), end.end(), lens.begin() + at + 8);
        }
        pose.camera = {{0.f, std::move(lens)}};
    }
    CMChunk skip = CMChunk::Leaf(HAnim_Skip, 5, pose.BuildKeyframes().data);
    // The time of the frame, and that of the mark at the end.
    const std::array<uint8_t, 4> end = ToBytes(length);
    std::copy(end.begin(), end.end(), skip.data.begin());
    std::copy(end.begin(), end.end(), skip.data.end() - 12);
    return skip;
}
} // namespace

uint32_t RZCutsceneEdit::Name(const std::string& name) { return BUCRC().Generate(name); }

uint32_t RZCutsceneEdit::Object(const std::string& name, const std::string& package, Kind kind)
{
    return Name(name + package + std::to_string(static_cast<int>(kind)));
}

std::vector<CMChunk> RZCutsceneEdit::BuildAnimations() const
{
    std::vector<CMChunk> out;
    for (const Actor& actor : actors)
        out.push_back(actor.animation.BuildForCutscene());
    return out;
}

CMChunk RZCutsceneEdit::BuildSettings() const
{
    constexpr uint32_t kFixedSize = 0x6C, kActorSize = 0x24;
    std::vector<const Actor*> listed; // the others stay where they were last, and as they were before
    for (const Actor& actor : actors)
        if (actor.atEnd != Actor::kAsBefore || !actor.keepsPlace)
            listed.push_back(&actor);
    const uint32_t count = static_cast<uint32_t>(listed.size()), size = kFixedSize + count * kActorSize;

    CMChunk block = CMChunk::Leaf(GenSub_ParamBlock, 6, {});
    const auto number = [&](uint32_t value) { block.Append<uint32_t>(value); };
    const auto real = [&](float value) { block.Append<float>(value); };
    // A list says how far it is away from its own place, and how many are in it.
    const auto list = [&](uint32_t at, uint32_t to, uint32_t items) { number((to - at) << 16 | items); };
    number(Name(name + "#Settings")); // a number that no other block has
    number(kFixedSize);
    number(kSettingsClass);
    number(size);
    list(0x0C, kFixedSize, count);
    list(0x10, size, 0);
    number(settings.owner);
    number(settings.fadeBefore);
    number(settings.fadeAfter);
    number(settings.takesControl);
    number(settings.canSkip);
    number(settings.lowersMusic);
    number(settings.loops);
    real(settings.blendTime);
    number(settings.camera);
    number(settings.hidesOthers);
    real(settings.musicVolume);
    real(settings.musicVolume);
    number(settings.stopsDialogs);
    real(.5f);
    real(.5f);
    number(settings.holdsCamera);
    number(7); // how important its music is
    number(0);
    number(0);
    number(0);
    number(2); // for the hero who plays
    number(0);
    for (const Actor* actor : listed)
    {
        number(kActorSize);
        number(kActorClass);
        number(0);
        number(actor->object);
        number(0);
        number(0);
        number(actor->keepsPlace);
        number(actor->atEnd);
        number(kNone);
    }
    return block;
}

CMChunk RZCutsceneEdit::Build() const
{
    if (name.empty() || !(length > 0) || actors.empty())
        throw std::runtime_error("A cutscene needs a name, a length and an actor.");

    CMChunk needs = CMChunk::Leaf(GenSub_RefResourceArray, 1, {});
    CMChunk cast = CMChunk::Leaf(CutScene_Data, 3, {});
    std::vector<CMChunk> keys;
    uint32_t keySize = 0;
    for (const Actor& actor : actors)
    {
        if (actor.animation.littleEndian)
            throw std::runtime_error(actor.animation.clip.name + " is for another system.");
        if (actor.animation.clip.info.duration > length + actor.animation.clip.info.interval / 2)
            throw std::runtime_error(actor.animation.clip.name + " is longer than the cutscene.");
        needs.Append<uint32_t>(kAnimationType);
        needs.Append<uint32_t>(actor.animation.crc);
        for (const uint32_t crc : {actor.object, actor.animation.crc, actor.parent, actor.parentBone})
            cast.Append<uint32_t>(crc);
        cast.Append<float>(0);
        cast.Append<float>(length);
        keys.push_back(actor.animation.BuildKeyframes());
        keys.back().version = 3;
        keySize += kChunkHeader + static_cast<uint32_t>(keys.back().data.size());
    }

    CMChunk header = CMChunk::Leaf(CutScene_Header, 4, {});
    header.Append<float>(length);
    header.Append<uint32_t>(static_cast<uint32_t>(actors.size()));
    header.Append<uint32_t>(1);
    header.Append<uint32_t>(0); // sound that is in the scene itself
    header.Append<uint32_t>(static_cast<uint32_t>(sounds.size()));
    for (const Sound& sound : sounds)
    {
        header.Append<uint32_t>(0);
        header.Append<uint32_t>(kNone);
        header.Append<float>(sound.time);
        for (const uint32_t crc : {sound.cue, sound.object, sound.bone})
            header.Append<uint32_t>(crc);
    }

    // The keys are one piece for the whole time. An empty piece of sound ends the list, without its last number, as in
    // every scene of the game.
    CMChunk pieces = CMChunk::Leaf(CutScene_PostLoadHeader, 4, {});
    pieces.Append<uint32_t>(2);
    pieces.Append<float>(0);
    pieces.Append<float>(length);
    pieces.Append<uint32_t>(0);
    pieces.Append<uint32_t>(1);
    pieces.Append<float>(0);
    pieces.Append<float>(length);
    pieces.Append<uint32_t>(keySize);

    constexpr uint16_t kStreamed = 3;    // the game does not read the keys of a scene with another version
    CMChunk data = CMChunk::Container(Gen_PostLoadData, kStreamed);
    data.AddChild(std::move(pieces));
    for (const Actor& actor : actors)
        data.AddChild(BuildLastPose(actor.animation, length));
    for (CMChunk& chunk : keys)
        data.AddChild(std::move(chunk));
    data.AddChild(CMChunk::Leaf(CutScene_Audio, 0, {}));
    const CMChunk resource = CMChunkResourceHeader::Build(Name(name), kSceneType, kAllLanguages, 0, 0,
                                                          PKChunkBuilders::DataChecksum(data), name);
    data.children.insert(data.children.begin(), resource);
    data.ComputeLength();

    CMChunk scene = CMChunk::Container(CutScene, 2);
    scene.AddChild(std::move(header));
    scene.AddChild(std::move(cast));
    CMChunk record = CMChunk::Container(GenSub_Resource, 1);
    record.AddChild(resource);
    record.AddChild(std::move(needs));
    record.AddChild(BuildSettings());
    record.AddChild(std::move(scene));
    record.ComputeLength();
    return PKChunkBuilders::Join(std::move(record), std::move(data));
}
