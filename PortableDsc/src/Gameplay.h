#pragma once
#include "Dsc.h"
// The original evaluation enum and thresholds, not a second set of timing constants.
#include "Editor/Chart/HitEvaluation.h"

namespace Comfy::PortableDsc
{
    enum class ButtonType : u8 { Triangle, Square, Cross, Circle, SlideL, SlideR };
    struct GameTarget
    {
        double spawnSeconds;
        double hitSeconds;
        ButtonType button;
        bool hold = false;
        bool chain = false;
        bool chance = false;
        // The original PVScriptImportWindow.cpp:84-89 fixed-point conversions.
        float x, y, angle, frequency, amplitude, distance;
    };
    struct Hit
    {
        Studio::Editor::HitEvaluation evaluation;
        Studio::Editor::HitPrecision precision;
        bool successful;
    };
    // See PVScriptImportWindow.cpp:59-89. False for target types the original importer omits.
    bool ImportTarget(const Note& note, GameTarget& out);
    // Timing window helpers: authentic arcade thresholds for Standard/Gamepad,
    // slightly more forgiving windows for touchscreen Tap Mode and Classic Mode.
    inline double SadWindowSeconds(bool touchForgiving)
    {
        return touchForgiving ? 0.150 : Studio::Editor::HitThreshold::Sad.TotalSeconds();
    }
    inline double WorstWindowSeconds(bool touchForgiving)
    {
        return touchForgiving ? 0.125 : Studio::Editor::HitThreshold::Worst.TotalSeconds();
    }
    // Exact decision branches from PlayTestCore.cpp:1245-1285. No score/hold logic here.
    Hit EvaluateHit(double remainingSeconds, bool slide, bool matchingType, bool touchForgiving = false);
}
