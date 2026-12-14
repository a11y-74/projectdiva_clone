#pragma once
#include "ChartImport.h"
#include <array>

namespace Comfy::PortableDsc
{
    enum class SlidePosition : u8 { None, Left, Right };
    struct PlayTarget
    {
        GameTarget game;
        Studio::Editor::TargetFlags flags {};
        SlidePosition slidePosition = SlidePosition::None;
        bool hit = false;
        bool chainHit = false;
        bool anyChainFragmentFailed = false;
        bool anyChainHitAttempt = false;
        bool anyChainStartHit = false;
        bool causedChainFailure = false;
        bool timedOut = false;
        bool wrongTypeOnTimeout = false;
        Studio::Editor::HitEvaluation evaluation = Studio::Editor::HitEvaluation::None;
        Studio::Editor::HitPrecision precision = Studio::Editor::HitPrecision::Just;
        double remainingOnHit = 0.0;
    };
    struct PlayPair
    {
        std::array<PlayTarget, 4> targets; // Rules::MaxSyncPairCount in TargetPropertyRules.h:43
        u8 targetCount = 0;
        double targetTime = 0.0, buttonTime = 0.0, flyingTime = 0.0;
        float centerX = 0.0f, centerY = 0.0f;
        bool added = false, invalid = false;
    };
    // ChartToPlayTestTargets, PlayTestCore.cpp:192-234.
    bool BuildPlayPairs(const ImportedGameChart& chart, std::vector<PlayPair>& out, std::string& error);
}
