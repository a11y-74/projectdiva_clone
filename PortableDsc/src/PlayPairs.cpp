#include "PlayPairs.h"
#include <algorithm>

namespace Comfy::PortableDsc
{
    bool BuildPlayPairs(const ImportedGameChart& chart, std::vector<PlayPair>& out, std::string& error)
    {
        error.clear();
        std::vector<PlayPair> pairs;
        pairs.reserve(chart.targets.size());
        for (std::size_t index = 0; index < chart.targets.size();)
        {
            const auto& first = chart.targets[index];
            const std::size_t count = std::min<std::size_t>(first.Flags.SyncPairCount, 4);
            if (count == 0 || index + count > chart.targets.size())
            {
                error = "Invalid sync pair in imported chart";
                return false;
            }
            auto& pair = pairs.emplace_back();
            pair.targetCount = static_cast<u8>(count);
            for (std::size_t i = 0; i < count; ++i)
            {
                const auto& target = chart.targets[index + i];
                auto& dest = pair.targets[i];
                dest.flags = target.Flags;
                dest.game = chart.playable[index + i];
                pair.centerX += dest.game.x;
                pair.centerY += dest.game.y;
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                auto& slide = pair.targets[i];
                if (!slide.flags.IsSync || !Studio::Editor::IsSlideButtonType(chart.targets[index + i].Type))
                    continue;
                const auto& other = pair.targets[i == 0 ? 1 : 0];
                slide.slidePosition = (slide.game.x <= other.game.x) ? SlidePosition::Left : SlidePosition::Right;
            }
            const auto spawn = chart.tempo.GetTargetSpawnTimes(first);
            pair.targetTime = std::max(spawn.TargetTime.TotalSeconds(), 0.0);
            pair.buttonTime = spawn.ButtonTime.TotalSeconds();
            pair.flyingTime = spawn.FlyingTime.TotalSeconds();
            pair.centerX /= pair.targetCount;
            pair.centerY /= pair.targetCount;
            index += first.Flags.SyncPairCount;
        }
        out = std::move(pairs);
        return true;
    }
}
