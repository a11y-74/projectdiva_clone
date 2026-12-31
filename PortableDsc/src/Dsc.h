#pragma once
#include "Script/PVScript.h" // Original command IDs, parameter counts and TARGET layout.
#include <cstddef>
#include <string>
#include <vector>

namespace Comfy::PortableDsc
{
    struct Note
    {
        double targetSeconds;
        double buttonSeconds;
        i32 flyingMilliseconds;
        PVCommandLayout::Target target;
        double longLengthSeconds = 0.0;
        bool isLongEnd = false;
    };
    struct Chart
    {
        u32 version = 0;
        std::vector<PVCommand> commands;
        std::vector<Note> notes;
    };
    // Returns false without exposing partial data. No alignment assumptions or OOB reads.
    bool Parse(const u8* bytes, std::size_t size, Chart& out, std::string& error);
    bool LoadFile(const std::string& path, Chart& out, std::string& error);
    void MergeBaseTimingIntoNcChart(Chart& ncChart, const Chart& baseChart);
}
