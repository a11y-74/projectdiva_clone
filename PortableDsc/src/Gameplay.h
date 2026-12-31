#pragma once
#include "Dsc.h"
// The original evaluation enum and thresholds, not a second set of timing constants.
#include "Editor/Chart/HitEvaluation.h"

namespace Comfy::PortableDsc
{
    enum class PlayStyleMode : u8 { Arcade = 0, Console = 1, Mixed = 2 };

    enum class ButtonType : u8 { Triangle, Square, Cross, Circle, SlideL, SlideR, Star };
    struct GameTarget
    {
        double spawnSeconds;
        double hitSeconds;
        ButtonType button;
        bool hold = false;
        bool chain = false;
        bool chance = false;
        bool isDouble = false;
        bool isLong = false;
        bool isLongEnd = false;
        bool isLink = false;
        bool isLinkStart = false;
        bool isLinkEnd = false;
        bool isRush = false;
        double longDurationSeconds = 0.0;
        // The original PVScriptImportWindow.cpp:84-89 fixed-point conversions.
        float x, y, angle, frequency, amplitude, distance;
    };
    PlayStyleMode DetectChartStyle(const Chart& chart);
    struct Hit
    {
        Studio::Editor::HitEvaluation evaluation;
        Studio::Editor::HitPrecision precision;
        bool successful;
    };
    // See PVScriptImportWindow.cpp:59-89. False for target types the original importer omits.
    bool ImportTarget(const Note& note, GameTarget& out);
    // Timing window helpers: authentic PDAFT 60Hz symmetric thresholds for Standard/Gamepad
    // (COOL +/-30ms, FINE +/-70ms, SAFE +/-100ms, SAD +/-130ms, WORST < -130ms;
    //  Slide COOL +/-45ms, FINE +/-130ms; Star COOL +/-30ms, FINE +/-120ms, SAD +/-130ms),
    // and slightly more forgiving symmetric windows for touchscreen Tap Mode and Classic Mode.
    inline double SadWindowSeconds(bool touchForgiving)
    {
        return touchForgiving ? 0.150 : Studio::Editor::HitThreshold::Sad.TotalSeconds();
    }
    inline double WorstWindowSeconds(bool touchForgiving)
    {
        // Symmetric late timeout matching original PDAFT (-130ms) & nc-main NormalWindow[3] = 0.13s.
        return touchForgiving ? 0.150 : Studio::Editor::HitThreshold::Sad.TotalSeconds();
    }
    // Exact PDAFT / New Classics timing evaluation. No score/hold logic here.
    Hit EvaluateHit(double remainingSeconds, bool slide, bool matchingType, bool touchForgiving = false, bool star = false);
}
