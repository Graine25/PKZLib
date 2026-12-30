#include "../Package/PKChunkBuilders.h"
#include "../Resource/RZCameraPath.h"
#include "../Resource/RZCutscene.h"
#include "../Resource/RZCutsceneEdit.h"
#include <cmath>
#include <cstdio>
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
