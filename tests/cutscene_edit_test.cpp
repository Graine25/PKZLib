#include "../Package/PKChunkBuilders.h"
#include "../Resource/RZCameraPath.h"
#include "../Resource/RZCutscene.h"
#include "../Resource/RZCutsceneEdit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <stdexcept>

using namespace PKChunkBuilders;

namespace
{
void Check(bool condition, const std::string& message)
{
    if (!condition)
        throw std::runtime_error("wrong: " + message);
}
bool Near(float a, float b, float most = .002f) { return std::abs(a - b) <= most; }
void CheckFails(const std::function<void()>& make, const std::string& what)
{
    try
    {
        make();
    }
    catch (const std::exception&)
    {
        return;
    }
    throw std::runtime_error("no error for " + what);
}

RZCameraPath MakePath()
{
    RZCameraPath path;
    path.keys = {{0, {10, 2, 0}, {10, 2, 5}, 60}, {2, {10, 2, 3}, {10, 2, 5}, 40}};
    RZCameraPath::Key other{3, {0, 5, 0}, {5, 5, 0}, 50};
    other.isCut = true;
    path.keys.push_back(other);
    return path;
}

ANValue At(const std::vector<RZHAnim::Segment>& keys, float time)
{
    RZHAnim::Segment key = keys.front();
    for (const RZHAnim::Segment& next : keys)
        if (next.start <= time + 1e-4f)
            key = next;
    if (!key.interpolate || key.end <= key.start)
        return key.from;
    const float t = std::min((time - key.start) / (key.end - key.start), 1.f);
    ANValue value{};
    for (int i = 0; i < 4; ++i)
        value[i] = key.from[i] + (key.to[i] - key.from[i]) * t;
    return value;
}

const std::vector<RZHAnim::Segment>& Places(const RZAnimEdit& camera)
{
    const uint32_t bone = RZCutsceneEdit::Name("Char_Camera");
    return std::find_if(camera.clip.tracks.begin(), camera.clip.tracks.end(),
                        [&](const RZHAnim::Track& track) { return track.boneCRC == bone; })
        ->translation;
}

enum Curve
{
    kAngle,
    kBlur,
    kNearest,
    kFocus,
    kFarthest
};
// What the game has for a curve of the lens at a time.
float Lens(const RZAnimEdit& camera, Curve curve, float time)
{
    const std::vector<uint8_t>* bytes = nullptr;
    for (const auto& [start, curves] : camera.camera)
        if (start <= time + 1e-4f)
            bytes = &curves;
    const auto number = [&](size_t index)
    {
        uint32_t bits = 0;
        for (size_t i = 0; i < 4; ++i)
            bits = bits << 8 | bytes->at(4 + 12 * curve + 4 * index + i);
        float value;
        std::memcpy(&value, &bits, sizeof(value));
        return value;
    };
    return number(2) > time + 1e-4f ? number(0) : number(1);
}

RZCameraPath MakeDepths(const std::vector<std::array<float, 3>>& depths)
{
    RZCameraPath path;
    for (const std::array<float, 3>& depth : depths)
    {
        RZCameraPath::Key key{float(path.keys.size()), {0, 0, float(path.keys.size())}, {0, 0, 9}};
        key.nearest = depth[0];
        key.focus = depth[1];
        key.farthest = depth[2];
        path.keys.push_back(key);
    }
    return path;
}

void TestDepth()
{
    constexpr std::array<float, 3> kNone{}, kNear{2, 5, 30}, kFar{4, 8, 60};
    const auto everyFrameHas = [](const RZAnimEdit& camera, uint8_t curves)
    {
        return std::all_of(camera.camera.begin(), camera.camera.end(),
                           [&](const auto& frame) { return frame.second.at(3) == curves; });
    };
    Check(everyFrameHas(MakeDepths({kNone, kNone}).Build("a", 1), 1), "only the angle without a depth");

    // The game keeps a curve that a frame leaves out.
    RZCameraPath path = MakeDepths({kNear, kNone, kNone, kFar, kNone});
    path.keys.back().isCut = true;
    const RZAnimEdit camera = path.Build("a", 5);
    Check(everyFrameHas(camera, 0x1F), "all curves in every frame");
    Check(Near(Lens(camera, kBlur, 0), .75f) && Near(Lens(camera, kFocus, 0), 5), "the depth of a key");
    const float half = Lens(camera, kBlur, .5f);
    Check(half > .1f && half < .7f && Near(Lens(camera, kFocus, .5f), 5), "only the blur goes away");
    Check(Lens(camera, kBlur, 1) == 0 && Lens(camera, kBlur, 1.5f) == 0 && Lens(camera, kBlur, 2) == 0, "no blur");
    Check(Lens(camera, kBlur, 2.5f) > .1f && Near(Lens(camera, kFarthest, 3), 60), "the next depth");
    Check(Near(Lens(camera, kBlur, 3.9f), .75f) && Lens(camera, kBlur, 4) == 0 && Lens(camera, kBlur, 5) == 0,
          "a cut to a key without a depth");
    for (int step = 0; step <= 150; ++step)
    {
        const float time = step / 30.f, blur = Lens(camera, kBlur, time);
        Check(blur >= 0 && blur <= .75f && Lens(camera, kNearest, time) >= 2 && Lens(camera, kFarthest, time) >= 30,
              "the lens after " + std::to_string(time) + " s");
    }

    const RZAnimEdit later = MakeDepths({kNone, kFar}).Build("a", 1);
    Check(everyFrameHas(later, 0x1F) && Lens(later, kBlur, 0) == 0 && Near(Lens(later, kFocus, 0), 8) &&
              Near(Lens(later, kBlur, 1), .75f),
          "a depth that comes later");
}

// Between two frames of the animation, the game must not show a place between two shots.
void TestCut()
{
    for (const float cut : {3.f, 3.01f, 3.02f, 2.55f, 2.04f})
    {
        RZCameraPath path = MakePath();
        path.keys[2].time = cut;
        const RZAnimEdit camera = path.Build("a", 4);
        const float start = std::lround(cut / (1 / 30.f)) / 30.f;
        for (int step = 0; step < 480; ++step)
        {
            const float time = step / 120.f;
            const bool isNew = time > start - 1e-3f;
            const std::string when = std::to_string(cut) + " after " + std::to_string(time) + " s";
            Check(Near(At(Places(camera), time)[1], isNew ? 5 : 2), "the place at a cut at " + when);
            if (time > 2)
                Check(Near(Lens(camera, kAngle, time), Lens(camera, kAngle, isNew ? 4 : 2)),
                      "the lens at a cut at " + when);
        }
    }
    // Two keys that are nearer than a frame
    RZCameraPath path = MakePath();
    path.keys[1].time = 3.005f;
    path.keys[2].time = 3.01f;
    const RZAnimEdit camera = path.Build("a", 4);
    Check(Near(At(Places(camera), 2.99f)[1], 2) && Near(At(Places(camera), 3)[1], 5), "a key right before a cut");
}

void TestPath()
{
    const RZCameraPath path = MakePath();
    Check(Near(path.At(1).place.z, 1.5f) && Near(path.At(1).angle, 50), "the middle of a way");
    Check(path.At(.1f).place.z < .05f, "a soft start");
    Check(Near(path.At(2.9f).place.z, 3) && Near(path.At(3).place.y, 5), "a cut");
    Check(Near(path.At(9).place.y, 5), "the end");

    RZCameraPath through;
    through.keys = {{0, {0, 0, 0}, {0, 0, 9}}, {1, {1, 0, 0}, {1, 0, 9}}, {2, {2, 0, 0}, {2, 0, 9}}};
    Check(Near((through.At(1.05f).place.x - through.At(.95f).place.x) / .1f, 1, .1f), "no stop at a key");

    CheckFails([] { RZCameraPath().Build("a", 1); }, "a path without keys");
    CheckFails([] { RZCameraPath{{{0, {1, 1, 1}, {1, 1, 1}}}}.Build("a", 1); }, "a camera that looks at itself");
    CheckFails([] { RZCameraPath{{{0, {1, 1, 1}, {1, 9, 1}}}}.Build("a", 1); }, "a camera that looks up");
    CheckFails([] { RZCameraPath{{{1, {}, {0, 0, 1}}, {0, {}, {0, 0, 1}}}}.Build("a", 1); }, "keys in a wrong order");
}

void TestScene()
{
    RZCutsceneEdit scene;
    scene.name = "TestScene";
    scene.length = 4;
    scene.actors.push_back({RZCameraPath::Object(), MakePath().Build("TestScene#Camera", 4)});
    RZCutsceneEdit::Actor prop{RZCutsceneEdit::Object("Prop", "Room"), scene.actors.front().animation};
    prop.animation.Rename("TestScene#Prop");
    prop.atEnd = RZCutsceneEdit::Actor::kGoes;
    scene.actors.push_back(prop);
    scene.sounds.push_back({1.5f, RZCutsceneEdit::Name("Boom")});

    PKPackage pak;
    pak.insert(PackageRoot(0, "test"));
    for (const CMChunk& animation : scene.BuildAnimations())
        Library(pak, Gen_HAnimLibrary).insert(animation);
    Library(pak, Gen_CutSceneLibrary).insert(scene.Build());
    Link(pak);
    PKPackage read;
    read.ReadFromMemory(pak.Serialize());

    const CMChunk* record = FindResource(read, [](const CMChunkResourceHeader& header)
                                         { return header.GetCRC() == RZCutsceneEdit::Name("TestScene"); });
    Check(record, "the scene is in the package");
    const CMChunk* const stream = read.FindRootAtOffset(
        CMChunkResourceHeader(*record->FindChild(GenSub_ResourceHeader)).GetDataOffset());
    Check(stream && stream->GetVersion() == 3, "the version that all scenes of the game have");
    const RZCutscene back = RZCutscene::Load(read, *record);
    Check(back.name == "TestScene" && back.duration == 4 && back.actors.size() == 2 && back.events.size() == 1,
          "what a scene has");
    Check(back.events[0].time == 1.5f && back.events[0].arguments[0] == RZCutsceneEdit::Name("Boom"), "its sound");
    Check(back.actors[0].objectCRC == 0x27D4B1BB, "the camera of the game"); // CameraAnim of Common
    Check(back.actors[0].animation && back.actors[1].animation, "its animations");

    const RZHAnim& clip = *back.actors[0].animation;
    const uint32_t camera = RZCutsceneEdit::Name("Char_Camera");
    const auto track = std::find_if(clip.tracks.begin(), clip.tracks.end(),
                                    [&](const RZHAnim::Track& bone) { return bone.boneCRC == camera; });
    Check(clip.tracks.size() == 10 && track != clip.tracks.end(), "the bones of the camera");
    const RZCameraPath path = MakePath();
    for (int step = 0; step < 120; ++step)
    {
        const float time = step / 30.f;
        const ANValue place = At(track->translation, time);
        const RZCameraPath::Key key = path.At(time);
        Check(Near(place[0], key.place.x) && Near(place[1], key.place.y) && Near(place[2], key.place.z),
              "the place after " + std::to_string(time) + " s");
    }
    const ANValue ahead = At(track->rotation, 1), left = At(track->rotation, 3.5f);
    Check(Near(std::abs(ahead[3]), 1), "it looks along z");
    Check(Near(left[1], .7071f) && Near(left[3], .7071f), "it looks along x");

    // The animation of an actor, with the keys that are in the scene
    const CMChunk* const own = FindResource(read, [](const CMChunkResourceHeader& header)
                                            { return header.GetCRC() == RZCutsceneEdit::Name("TestScene#Prop"); });
    CheckFails([&] { RZAnimEdit::Load(read, *own); }, "an actor without its scene");
    const RZAnimEdit taken = RZAnimEdit::Load(read, *own, &*back.actors[1].animation);
    Check(taken.clip.name == "TestScene#Prop" && taken.clip.tracks.size() == 10 &&
              Near(At(Places(taken), 1)[2], path.At(1).place.z),
          "the animation of an actor");

    // The pose for a scene that somebody skips, and the parameters with the list of one actor
    const CMChunk* data = DataOf(read, CMChunkResourceHeader(*record->FindChild(GenSub_ResourceHeader)));
    Check(data->FindChildren(HAnim_Skip).size() == 2 && data->FindChildren(HAnim_Resource).size() == 2, "the halves");
    size_t at = 0;
    Check(data->FindChildren(HAnim_Skip)[0]->Read<float>(at) == 4, "the time of the last pose");
    Check(CMChunkResourceHeader(*data->FindChild(GenSub_ResourceHeader)).GetPostLoadDataCRC() == DataChecksum(*data),
          "the checksum");
    Check(record->FindChild(GenSub_ParamBlock)->data.size() == 4 + 0x6C + 0x24, "the parameters");

    CheckFails([] { RZCutsceneEdit().Build(); }, "an empty scene");
    CheckFails([&] { RZCutsceneEdit cut = scene; cut.length = 2; cut.Build(); }, "an animation that is too long");
}
} // namespace

int main()
{
    try
    {
        TestPath();
        TestDepth();
        TestCut();
        TestScene();
        std::puts("cutscene edit: all good");
        return 0;
    }
    catch (const std::exception& error)
    {
        std::puts(error.what());
        return 1;
    }
}
