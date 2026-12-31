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
        // Pair New Classics Long Note starts -> ends and Link Star chain nodes
        std::array<std::pair<i32, i8>, 7> openLongStart;
        openLongStart.fill({ -1, -1 });
        i32 openLinkPrevPair = -1;
        i8 openLinkPrevSub = -1;
        i32 openLinkStartPair = -1;
        i8 openLinkStartSub = -1;
        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            auto& pair = pairs[p];
            for (u8 s = 0; s < pair.targetCount; ++s)
            {
                auto& tg = pair.targets[s];
                if (tg.game.isLong)
                {
                    const auto bIdx = static_cast<std::size_t>(tg.game.button);
                    if (bIdx < openLongStart.size())
                    {
                        if (!tg.game.isLongEnd)
                        {
                            openLongStart[bIdx] = { static_cast<i32>(p), static_cast<i8>(s) };
                        }
                        else if (openLongStart[bIdx].first >= 0)
                        {
                            const i32 sp = openLongStart[bIdx].first;
                            const i8 ss = openLongStart[bIdx].second;
                            pairs[static_cast<std::size_t>(sp)].targets[static_cast<std::size_t>(ss)].longPartnerPair = static_cast<i32>(p);
                            pairs[static_cast<std::size_t>(sp)].targets[static_cast<std::size_t>(ss)].longPartnerSub = static_cast<i8>(s);
                            tg.longPartnerPair = sp;
                            tg.longPartnerSub = ss;
                            if (pairs[static_cast<std::size_t>(sp)].targets[static_cast<std::size_t>(ss)].game.longDurationSeconds <= 0.0)
                                pairs[static_cast<std::size_t>(sp)].targets[static_cast<std::size_t>(ss)].game.longDurationSeconds =
                                    std::max(0.0, pair.buttonTime - pairs[static_cast<std::size_t>(sp)].buttonTime);
                            openLongStart[bIdx] = { -1, -1 };
                        }
                    }
                }
                if (tg.game.isLink)
                {
                    if (tg.game.isLinkStart || openLinkStartPair < 0)
                    {
                        tg.game.isLinkStart = true;
                        openLinkStartPair = static_cast<i32>(p);
                        openLinkStartSub = static_cast<i8>(s);
                        openLinkPrevPair = -1;
                        openLinkPrevSub = -1;
                    }
                    tg.linkChainStartPair = openLinkStartPair;
                    tg.linkChainStartSub = openLinkStartSub;
                    if (openLinkPrevPair >= 0)
                    {
                        tg.linkPrevPair = openLinkPrevPair;
                        tg.linkPrevSub = openLinkPrevSub;
                        auto& prevTg = pairs[static_cast<std::size_t>(openLinkPrevPair)].targets[static_cast<std::size_t>(openLinkPrevSub)];
                        prevTg.linkNextPair = static_cast<i32>(p);
                        prevTg.linkNextSub = static_cast<i8>(s);
                    }
                    if (tg.game.isLinkEnd)
                    {
                        openLinkPrevPair = -1;
                        openLinkPrevSub = -1;
                        openLinkStartPair = -1;
                        openLinkStartSub = -1;
                    }
                    else
                    {
                        openLinkPrevPair = static_cast<i32>(p);
                        openLinkPrevSub = static_cast<i8>(s);
                    }
                }
            }
        }
        out = std::move(pairs);
        return true;
    }
}
