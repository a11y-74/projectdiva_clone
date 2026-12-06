#include "PlayPairs.h"
#include <iomanip>
#include <iostream>

int main(int argc, char** argv)
{
    if (argc != 2)
    {
        std::cerr << "Usage: dsc-inspect <existing-chart.dsc>\n";
        return 2;
    }
    Comfy::PortableDsc::Chart chart;
    std::string error;
    if (!Comfy::PortableDsc::LoadFile(argv[1], chart, error))
    {
        std::cerr << error << '\n';
        return 1;
    }
    Comfy::PortableDsc::ImportedGameChart imported;
    if (!Comfy::PortableDsc::ImportChart(chart, imported, error))
    {
        std::cerr << error << '\n';
        return 1;
    }
    std::vector<Comfy::PortableDsc::PlayPair> pairs;
    if (!Comfy::PortableDsc::BuildPlayPairs(imported, pairs, error))
    {
        std::cerr << error << '\n';
        return 1;
    }
    std::size_t syncTargets = 0, chainStarts = 0, chainEnds = 0;
    for (const auto& target : imported.targets)
    {
        syncTargets += target.Flags.IsSync;
        chainStarts += target.Flags.IsChainStart;
        chainEnds += target.Flags.IsChainEnd;
    }
    std::cout << "version=0x" << std::hex << chart.version << std::dec
              << " commands=" << chart.commands.size() << " targets=" << chart.notes.size()
              << " imported=" << imported.playable.size() << " sync=" << syncTargets
              << " pairs=" << pairs.size()
              << " chain_starts=" << chainStarts << " chain_ends=" << chainEnds
              << " offset=" << imported.targetOffset.TotalSeconds() << '\n';
    std::cout << std::fixed << std::setprecision(5);
    for (const auto& note : chart.notes)
        std::cout << "TARGET type=" << static_cast<i32>(note.target.Type)
                  << " spawn=" << note.targetSeconds << " hit=" << note.buttonSeconds
                  << " x=" << note.target.PositionX << " y=" << note.target.PositionY
                  << " angle=" << note.target.Angle << " distance=" << note.target.Distance
                  << " amplitude=" << note.target.Amplitude << " frequency=" << note.target.Frequency << '\n';
}
