#pragma once
#include "RZAnimEdit.h"
#include <string>
#include <vector>

// A new cutscene for Spider-Man: Edge of Time. It is one resource that says which objects of a level move, which sounds
// come when, and what the game does meanwhile. An object of the class CutscenePlayer plays it.
//
//   RZCutsceneEdit scene;
//   scene.name = "MyScene";
//   scene.length = 5;
//   scene.actors.push_back({RZCameraPath::Object(), path.Build("MyScene#Camera", 5)});
//   for (const CMChunk& animation : scene.BuildAnimations())
//       Library(package, Gen_HAnimLibrary).insert(animation);
//   Library(package, Gen_CutSceneLibrary).insert(scene.Build());
class RZCutsceneEdit
{
public:
    static constexpr uint32_t kNone = 0xFFFFFFFF;

    // The number of an object, by its name, its package and what kind it is.
    enum Kind
    {
        kPlain,
        kModel,
        kEmitter,
        kLight,
        kCamera,
        kZone,
        kSpline
    };
    static uint32_t Object(const std::string& name, const std::string& package, Kind kind = kModel);
    // The number of anything else, such as a sound cue or a bone.
    static uint32_t Name(const std::string& name);

    // An object that moves: the camera, a character, a prop. Its bones have the places that the animation says, from
    // the origin of the world or from a bone of another object.
    struct Actor
    {
        uint32_t object = 0;
        RZAnimEdit animation;
        uint32_t parent = kNone, parentBone = kNone;
        // What becomes of it when the scene is over.
        enum AtEnd
        {
            kStays,
            kGoes,
            kAsBefore
        } atEnd = kAsBefore;
        bool keepsPlace = true; // where it was last
    };

    // A sound cue of a package that is there, at an object or everywhere.
    struct Sound
    {
        float time = 0;
        uint32_t cue = 0, object = kNone, bone = kNone;
    };

    // What the game does while the scene plays.
    struct Settings
    {
        uint32_t camera = Object("CameraCutscene", "Common", kPlain); // shows what the actor RZCameraPath::Object() sees
        uint32_t owner = kNone;                         // an object that is told of the start and the end
        uint32_t fadeBefore = kNone, fadeAfter = kNone; // blocks of parameters for a fade
        bool takesControl = true;                       // the player can't move, and the display is gone
        bool canSkip = true;
        bool hidesOthers = false; // characters that are no actors
        bool stopsDialogs = true;
        bool loops = false;
        bool holdsCamera = true; // it stays where it ended until the player moves
        float blendTime = 0;     // seconds until the camera is at the start, 0 for a cut
        bool lowersMusic = false;
        float musicVolume = .5f;
    };

    std::string name;
    float length = 0;
    std::vector<Actor> actors;
    std::vector<Sound> sounds;
    Settings settings;

    // For Gen_HAnimLibrary: the bones and the events of each actor. The keys are in the scene itself.
    std::vector<CMChunk> BuildAnimations() const;
    // For Gen_CutSceneLibrary.
    CMChunk Build() const;

private:
    CMChunk BuildSettings() const;
};
