#pragma once
#include "../BaseUtils/BUMath.h"
#include "RZAnimEdit.h"
#include <string>
#include <vector>

// The flight of a camera through a cutscene of Edge of Time: where it is at some times, what it looks at and how much it
// sees. It goes softly from one to the next. For an actor of RZCutsceneEdit.
class RZCameraPath
{
public:
    struct Key
    {
        float time = 0;
        BUVector3 place, target;
        float angle = 60;   // from the left to the right side of a picture of 16:9, in degrees
        float roll = 0;     // degrees, to the right
        bool isCut = false; // jumps here from the one before
        // What is sharp, in meters from the camera: from, best and to. Without a last one, everything is.
        float nearest = 0, focus = 0, farthest = 0;
        float blur = .75f; // how strong the blur of all the rest is, 0 to 1
    };

    std::vector<Key> keys; // by time

    // The object of the game that stands for the camera in a cutscene.
    static uint32_t Object();

    Key At(float time) const;
    // The movement for that object.
    RZAnimEdit Build(const std::string& name, float length) const;
};
