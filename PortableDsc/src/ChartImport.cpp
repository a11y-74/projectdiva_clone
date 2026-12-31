#include "ChartImport.h"
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace Comfy::PortableDsc
{
    namespace
    {
        using namespace Studio::Editor;
        struct FlyingCommand
        {
            double time;
            f32 bpm;
            TimeSignature signature;
        };
        struct ModeCue
        {
            double time = 0.0;
            i32 difficulty = 0;
            i32 mode = 0;
        };
        struct Decomposed
        {
            std::vector<FlyingCommand> flying;
            std::vector<LyricCue> lyrics;
            std::vector<ModeCue> modes;
            std::optional<double> musicPlay, moviePlay;
            double pvEnd = 0.0;
        };

        Decomposed Decompose(const Chart& script)
        {
            Decomposed result;
            double time = 0.0;
            for (const auto& cmd : script.commands)
            {
                if (cmd.Type == PVCommandType::Time)
                    time = static_cast<i32>(cmd.Param[0]) / 100000.0;
                else if (cmd.Type == PVCommandType::TargetFlyingTime ||
                         cmd.Type == PVCommandType::BarTimeSet)
                {
                    FlyingCommand item {};
                    item.time = time;
                    if (cmd.Type == PVCommandType::TargetFlyingTime)
                    {
                        const auto ms = static_cast<i32>(cmd.Param[0]);
                        item.bpm = static_cast<f32>(std::round(240.0f / (static_cast<f32>(ms) / 1000.0f)));
                        item.signature = TimeSignature(4, 4);
                    }
                    else
                    {
                        item.bpm = static_cast<f32>(static_cast<i32>(cmd.Param[0]));
                        item.signature = TimeSignature(static_cast<i16>(static_cast<i32>(cmd.Param[1]) + 1), 4);
                    }
                    if (result.flying.empty() || item.bpm != result.flying.back().bpm ||
                        item.signature != result.flying.back().signature)
                        result.flying.push_back(item);
                }
                else if (cmd.Type == PVCommandType::Lyric)
                    result.lyrics.push_back({ time, static_cast<i32>(cmd.Param[0]), static_cast<i32>(cmd.Param[1]) });
                else if (cmd.Type == PVCommandType::ModeSelect)
                    result.modes.push_back({ time, static_cast<i32>(cmd.Param[0]), static_cast<i32>(cmd.Param[1]) });
                else if (cmd.Type == PVCommandType::EditModeSelect)
                    result.modes.push_back({ time, -1, static_cast<i32>(cmd.Param[0]) });
                else if (cmd.Type == PVCommandType::MusicPlay && !result.musicPlay)
                    result.musicPlay = time;
                else if (cmd.Type == PVCommandType::MoviePlay && !result.moviePlay)
                    result.moviePlay = time;
                else if (cmd.Type == PVCommandType::PVEnd)
                    result.pvEnd = time;
            }
            return result;
        }

        bool Build(const Chart& script, const Decomposed& decomposed, double offset,
                   ImportedGameChart& out, std::string& error, i32 targetDifficulty)
        {
            out.tempo.Reset();
            out.tempo.RebuildAccelerationStructure();

            Tempo lastTempo = TempoChange::DefaultTempo;
            f32 lastFlyingFactor = TempoChange::DefaultFlyingTimeFactor.Factor;
            TimeSignature lastSignature = TempoChange::DefaultSignature;
            for (const auto& item : decomposed.flying)
            {
                if (item.bpm <= 0.0f || !std::isfinite(item.bpm))
                {
                    error = "Invalid flying time or tempo in DSC";
                    return false;
                }
                const bool first = &item == &decomposed.flying.front();
                const BeatTick tick = first ? BeatTick::Zero() :
                    std::max(out.tempo.TimeToTick(TimeSpan::FromSeconds(item.time + offset)), BeatTick::Zero());
                const Tempo tempo(item.bpm);
                const f32 factor = static_cast<f32>(static_cast<f64>(item.bpm) / static_cast<f64>(item.bpm));
                out.tempo.SetTempoChange(TempoChange(tick,
                    (first || tempo.BeatsPerMinute != lastTempo.BeatsPerMinute) ? std::optional<Tempo>(tempo) : std::nullopt,
                    (std::abs(factor - lastFlyingFactor) > 0.00001f) ? std::optional<FlyingTimeFactor>(FlyingTimeFactor(factor)) : std::nullopt,
                    (first || item.signature != lastSignature) ? std::optional<TimeSignature>(item.signature) : std::nullopt));
                lastTempo = tempo;
                lastFlyingFactor = factor;
                lastSignature = item.signature;
                out.tempo.RebuildAccelerationStructure();
            }

            std::vector<TimelineTarget> timeline;
            std::vector<double> extraDurations;
            timeline.reserve(script.notes.size());
            extraDurations.reserve(script.notes.size());
            for (const auto& note : script.notes)
            {
                GameTarget game {};
                if (!ImportTarget(note, game))
                {
                    error = "DSC contains a TARGET type not mapped by the original importer";
                    return false;
                }
                TimelineTarget target {};
                target.Tick = out.tempo.TimeToTick(TimeSpan::FromSeconds(note.buttonSeconds + offset));
                target.Flags.HasProperties = true;
                target.Type = static_cast<Studio::Editor::ButtonType>(game.button);
                target.Flags.IsHold = game.hold;
                target.Flags.IsChain = game.chain;
                target.Flags.IsChance = game.chance;
                target.Flags.IsDouble = game.isDouble;
                target.Flags.IsLong = game.isLong;
                target.Flags.IsLongEnd = game.isLongEnd;
                target.Flags.IsLink = game.isLink;
                target.Flags.IsLinkEnd = game.isLinkEnd;
                target.Flags.IsRush = game.isRush;
                target.Properties.Position = { game.x, game.y };
                target.Properties.Angle = game.angle;
                target.Properties.Frequency = game.frequency;
                target.Properties.Amplitude = game.amplitude;
                target.Properties.Distance = game.distance;
                timeline.push_back(target);
                extraDurations.push_back(game.longDurationSeconds);
            }
            // Mirror SortedTargetList's exact (Tick, Count - Type) stable sort order to preserve longDurationSeconds
            std::vector<std::size_t> sortOrder(timeline.size());
            for (std::size_t i = 0; i < sortOrder.size(); ++i) sortOrder[i] = i;
            std::stable_sort(sortOrder.begin(), sortOrder.end(), [&](std::size_t a, std::size_t b) {
                const u64 wa = (static_cast<u64>(timeline[a].Tick.Ticks()) << 32) | static_cast<u64>(static_cast<u8>(Studio::Editor::ButtonType::Count) - static_cast<u8>(timeline[a].Type));
                const u64 wb = (static_cast<u64>(timeline[b].Tick.Ticks()) << 32) | static_cast<u64>(static_cast<u8>(Studio::Editor::ButtonType::Count) - static_cast<u8>(timeline[b].Type));
                return wa < wb;
            });
            out.targets.Clear();
            out.targets = std::move(timeline); // Original sort + sync and chain flag generation.
            out.playable.clear();
            out.playable.reserve(out.targets.size());
            bool inLinkChain = false;
            for (std::size_t idx = 0; idx < out.targets.size(); ++idx)
            {
                auto& target = out.targets[idx];
                if (target.Flags.IsChain && !target.Flags.IsChainStart)
                    target.Properties.Position.x -= 32.0f * (target.Type == Studio::Editor::ButtonType::SlideL ? -1.0f : +1.0f);
                if (target.Flags.IsLink)
                {
                    if (!inLinkChain)
                    {
                        target.Flags.IsLinkStart = true;
                        inLinkChain = true;
                    }
                    if (target.Flags.IsLinkEnd)
                        inLinkChain = false;
                }
                const auto times = out.tempo.GetTargetSpawnTimes(target);
                GameTarget game {};
                game.spawnSeconds = std::max(times.TargetTime.TotalSeconds(), 0.0);
                game.hitSeconds = times.ButtonTime.TotalSeconds();
                game.button = static_cast<ButtonType>(target.Type);
                game.hold = target.Flags.IsHold;
                game.chain = target.Flags.IsChain;
                game.chance = target.Flags.IsChance;
                game.isDouble = target.Flags.IsDouble;
                game.isLong = target.Flags.IsLong;
                game.isLongEnd = target.Flags.IsLongEnd;
                game.isLink = target.Flags.IsLink;
                game.isLinkStart = target.Flags.IsLinkStart;
                game.isLinkEnd = target.Flags.IsLinkEnd;
                game.isRush = target.Flags.IsRush;
                game.longDurationSeconds = idx < sortOrder.size() ? extraDurations[sortOrder[idx]] : 0.0;
                game.x = target.Properties.Position.x;
                game.y = target.Properties.Position.y;
                game.angle = target.Properties.Angle;
                game.frequency = target.Properties.Frequency;
                game.amplitude = target.Properties.Amplitude;
                game.distance = target.Properties.Distance;
                out.playable.push_back(game);
            }
            out.targetOffset = TimeSpan::FromSeconds(offset);
            out.songOffset = TimeSpan::FromSeconds(decomposed.musicPlay ? -(*decomposed.musicPlay + offset) : 0.0);
            out.movieOffset = TimeSpan::FromSeconds(decomposed.moviePlay ? -(*decomposed.moviePlay + offset) : 0.0);
            out.duration = TimeSpan::FromSeconds(decomposed.pvEnd > 0.0 ? decomposed.pvEnd + offset : 0.0);
            out.lyrics.clear();
            out.lyrics.reserve(decomposed.lyrics.size());
            for (const auto& lyr : decomposed.lyrics)
                out.lyrics.push_back({ std::max(0.0, lyr.time + offset), lyr.index, lyr.mode });

            // Extract MODE_SELECT sections (filtered by difficulty bitmask 1=Easy..16=ExExtreme when known):
            //  - 1 -> 3: Arcade Challenge Time (rainbow trails only; NOT Console Chance Time!)
            //  - 4 -> 5: New Classics / F / F2nd / X Console Chance Time (Star Gauge + black frames + banners)
            //  - 8 -> 9: Technical Zone
            // Matches nc-main/src/shared.h:21-28 & nc-main/src/mod.cpp:282-309.
            out.detectedStyle = DetectChartStyle(script);
            out.chanceTime = {};
            out.challengeTimes.clear();
            out.techZones.clear();
            const i32 diffBit = (targetDifficulty >= 0 && targetDifficulty <= 4) ? (1 << targetDifficulty) : 0;
            double pendingChallengeStart = -1.0;
            double pendingChanceStart = -1.0;
            double pendingTzStart = -1.0;
            for (const auto& mc : decomposed.modes)
            {
                if (diffBit != 0 && mc.difficulty > 0 && (mc.difficulty & diffBit) == 0)
                    continue;
                const double t = std::max(0.0, mc.time + offset);
                if (mc.mode == 1) // ModeSelect_ChallengeStart (Arcade Challenge Time)
                {
                    if (pendingChallengeStart < 0.0) pendingChallengeStart = t;
                }
                else if (mc.mode == 3) // ModeSelect_ChallengeEnd (Arcade Challenge Time)
                {
                    if (pendingChallengeStart >= 0.0)
                    {
                        out.challengeTimes.push_back({ pendingChallengeStart, t, true });
                        pendingChallengeStart = -1.0;
                    }
                }
                else if (mc.mode == 4) // ModeSelect_ChanceStart (Console Chance Time)
                {
                    if (pendingChanceStart < 0.0) pendingChanceStart = t;
                }
                else if (mc.mode == 5) // ModeSelect_ChanceEnd (Console Chance Time)
                {
                    if (pendingChanceStart >= 0.0 && !out.chanceTime.valid)
                    {
                        out.chanceTime = { pendingChanceStart, t, true };
                        pendingChanceStart = -1.0;
                    }
                }
                else if (mc.mode == 8) // ModeSelect_TechZoneStart
                {
                    if (pendingTzStart < 0.0) pendingTzStart = t;
                }
                else if (mc.mode == 9) // ModeSelect_TechZoneEnd
                {
                    if (pendingTzStart >= 0.0)
                    {
                        out.techZones.push_back({ pendingTzStart, t, true });
                        pendingTzStart = -1.0;
                    }
                }
            }
            if (pendingTzStart >= 0.0)
                out.techZones.push_back({ pendingTzStart, std::max(pendingTzStart + 1.0, out.duration.TotalSeconds()), true });
            return true;
        }
    }

    ScriptNameInfo DecomposeScriptFileName(std::string_view fileNameOrPath)
    {
        ScriptNameInfo info {};
        const size_t slash = fileNameOrPath.find_last_of("/\\");
        std::string_view base = (slash == std::string_view::npos) ? fileNameOrPath : fileNameOrPath.substr(slash + 1);
        const size_t dot = base.find_last_of('.');
        if (dot != std::string_view::npos)
            base = base.substr(0, dot);
        info.title = std::string(base);
        info.displayTitle = info.title;

        // Matches PVScriptUtil.cpp:9-23
        auto iequals = [](std::string_view a, std::string_view b)
        {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
            {
                char ca = (a[i] >= 'A' && a[i] <= 'Z') ? static_cast<char>(a[i] + 32) : a[i];
                char cb = (b[i] >= 'A' && b[i] <= 'Z') ? static_cast<char>(b[i] + 32) : b[i];
                if (ca != cb) return false;
            }
            return true;
        };

        if (base.size() >= 11 && iequals(base.substr(0, 3), "pv_"))
        {
            info.pvId = std::atoi(std::string(base.substr(3, 3)).c_str());
            if (info.pvId == 96)
                info.displayTitle = reinterpret_cast<const char*>(u8"\u521d\u97f3\u30df\u30af\u306e\u6fc0\u5531");
            const std::string_view diff = base.substr(7);
            if (iequals(diff, "easy")) info.difficulty = Studio::Editor::Difficulty::Easy;
            else if (iequals(diff, "normal")) info.difficulty = Studio::Editor::Difficulty::Normal;
            else if (iequals(diff, "hard")) info.difficulty = Studio::Editor::Difficulty::Hard;
            else if (iequals(diff, "extreme")) info.difficulty = Studio::Editor::Difficulty::Extreme;
            else if (iequals(diff, "ex_extreme") || iequals(diff, "extreme_extra")) info.difficulty = Studio::Editor::Difficulty::ExExtreme;
        }
        return info;
    }

    bool ImportChart(const Chart& script, ImportedGameChart& out, std::string& error, i32 targetDifficulty)
    {
        error.clear();
        const auto decomposed = Decompose(script);
        if (!Build(script, decomposed, 0.0, out, error, targetDifficulty))
            return false;
        double alignment = 0.0;
        if (out.targets.size() > 0)
        {
            const auto firstTick = out.targets[0].Tick;
            const auto rounded = BeatTick::FromTicks(static_cast<i32>(
                std::round(static_cast<double>(firstTick.Ticks()) / BeatTick::TicksPerBeat) * BeatTick::TicksPerBeat));
            alignment = (out.tempo.TickToTime(rounded) - out.tempo.TickToTime(firstTick)).TotalSeconds();
        }
        return Build(script, decomposed, alignment, out, error, targetDifficulty);
    }
}
