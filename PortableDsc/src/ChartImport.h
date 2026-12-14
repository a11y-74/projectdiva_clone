#pragma once
#include "Gameplay.h"
#include "Editor/Chart/Chart.h"
#include "Editor/Chart/SortedTempoMap.h"
#include <optional>

namespace Comfy::PortableDsc
{
    struct LyricCue
    {
        double time = 0.0;
        i32 index = 0;
        i32 mode = 0;
    };

    // Data actually consumed by PlayTestCore's ChartToPlayTestTargets:
    // original timeline, sync/chain flags, target spawn times and song offset.
    struct ImportedGameChart
    {
        Studio::Editor::SortedTempoMap tempo;
        Studio::Editor::SortedTargetList targets;
        TimeSpan targetOffset = TimeSpan::Zero();
        TimeSpan songOffset = TimeSpan::Zero();
        TimeSpan movieOffset = TimeSpan::Zero();
        TimeSpan duration = TimeSpan::Zero();
        std::vector<GameTarget> playable;
        std::vector<LyricCue> lyrics;
    };

    struct ScriptNameInfo
    {
        std::string title;
        std::string displayTitle;
        i32 pvId = -1;
        Studio::Editor::Difficulty difficulty = Studio::Editor::Difficulty::Hard;
    };

    ScriptNameInfo DecomposeScriptFileName(std::string_view fileNameOrPath);

    // Replicates the non-UI import pipeline in PVScriptUtil.cpp:25-92 and
    // PVScriptImportWindow.cpp:14-125, 127-144, 631-640.
    bool ImportChart(const Chart& script, ImportedGameChart& out, std::string& error);
}
