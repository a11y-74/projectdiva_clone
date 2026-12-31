#include "PlaySession.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace Comfy::PortableDsc
{
    namespace
    {
        constexpr ButtonFlags TypeFlag(ButtonType type) { return static_cast<ButtonFlags>(1u << static_cast<u8>(type)); }
        bool IsSlide(ButtonType type) { return type == ButtonType::SlideL || type == ButtonType::SlideR; }
        bool IsStar(ButtonType type) { return type == ButtonType::Star; }
        bool IsSlideOrStar(ButtonType type) { return IsSlide(type) || IsStar(type); }

        bool IsDown(const std::vector<InputBinding>& down, int id)
        {
            return std::any_of(down.begin(), down.end(), [id](const auto& b) { return b.id == id; });
        }

        ButtonFlags PairTypes(const PlayPair& pair, bool holdsOnly = false)
        {
            ButtonFlags flags = 0;
            for (std::size_t i = 0; i < pair.targetCount; ++i)
                if (!holdsOnly || pair.targets[i].flags.IsHold)
                    flags |= TypeFlag(pair.targets[i].game.button);
            return flags;
        }

        // PlayTestCore.cpp:252-287.
        PlayTarget* NextTarget(PlayPair& pair, ButtonType type, SlidePosition position)
        {
            if (IsSlideOrStar(type))
            {
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                {
                    auto& t = pair.targets[i];
                    if (!t.hit && !t.timedOut && !t.flags.IsChain &&
                        (t.game.button == type || IsStar(t.game.button)) && t.slidePosition == position)
                        return &t;
                }
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                {
                    auto& t = pair.targets[i];
                    if (!t.hit && !t.timedOut && !t.flags.IsChain && (t.game.button == type || IsStar(t.game.button)))
                        return &t;
                }
            }
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                auto& t = pair.targets[i];
                if (!t.hit && !t.timedOut && !t.flags.IsChain && t.game.button == type)
                    return &t;
            }
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                auto& t = pair.targets[i];
                if (!t.hit && !t.timedOut && !t.flags.IsChain)
                    return &t;
            }
            return nullptr;
        }

        // TargetPropertyRules.h:7-26.
        void ButtonPathPoint(float progress, const GameTarget& properties, float& outX, float& outY)
        {
            if (properties.distance == 0.0f)
            {
                outX = properties.x;
                outY = properties.y;
                return;
            }
            float frequency = properties.frequency;
            if (static_cast<int>(frequency) % 2 != 0)
                frequency *= -1.0f;
            if (properties.distance < 0.0f)
                frequency *= -1.0f;
            const float reverse = 1.0f - progress;
            const float localX = reverse * properties.distance;
            const float localY = std::sin(reverse * 3.14159265358979323846f * frequency) / 12.5f * properties.amplitude;
            const float radians = (properties.angle - 90.0f) * 3.14159265358979323846f / 180.0f;
            outX = localX * std::cos(radians) - localY * std::sin(radians) + properties.x;
            outY = localX * std::sin(radians) + localY * std::cos(radians) + properties.y;
        }

        float ConvertRange(float inMin, float inMax, float outMin, float outMax, float value)
        {
            if (inMax == inMin)
                return outMin;
            return outMin + (outMax - outMin) * ((value - inMin) / (inMax - inMin));
        }

        ChainSoundSlot SlotOf(ButtonType type)
        {
            return type == ButtonType::SlideL ? ChainSoundSlot::Left : ChainSoundSlot::Right;
        }

        double ClearBorderForDifficulty(i32 difficulty)
        {
            switch (difficulty)
            {
            case 0: return 30.0; // Easy
            case 1: return 50.0; // Normal
            case 2: return 60.0; // Hard
            default: return 70.0; // Extreme / ExExtreme
            }
        }

        double GreatBorderForDifficulty(i32 difficulty)
        {
            switch (difficulty)
            {
            case 0: return 65.0;
            case 1: return 75.0;
            case 2: return 80.0;
            default: return 85.0;
            }
        }

        double ExcellentBorderForDifficulty(i32 difficulty)
        {
            switch (difficulty)
            {
            case 0: return 80.0;
            case 1: return 85.0;
            case 2: return 90.0;
            default: return 95.0;
            }
        }

        double SafetyDurationForDifficulty(i32 difficulty)
        {
            switch (difficulty)
            {
            case 0: return 50.0; // Easy
            case 1: return 40.0; // Normal
            case 2: return 30.0; // Hard
            default: return 20.0; // Extreme / ExExtreme
            }
        }

        constexpr i32 kSafetyMinLife = 64; // Lower ~25% of 255 protected during Safety

        bool IsTouchForgivingTiming(const PauseSettings& settings)
        {
#if defined(__ANDROID__)
            return settings.tapMode || settings.classicControls;
#else
            (void)settings;
            return false; // Desktop PC always uses exact authentic PDAFT 60Hz timing windows (+/-30/70/100/130ms)
#endif
        }

        i32 LifeDeltaForEvaluation(Studio::Editor::HitEvaluation evaluation, i32 difficulty)
        {
            using Eval = Studio::Editor::HitEvaluation;
            const i32 d = std::clamp(difficulty, 0, 3); // 0=Easy, 1=Normal, 2=Hard, 3=Extreme/ExExtreme
            static constexpr i32 kSad[4]       = { -5,  -8,  -10, -12 };
            static constexpr i32 kWorst[4]     = { -10, -14, -18, -22 };
            static constexpr i32 kWrongCool[4] = { -2,  -3,  -4,  -5  };
            static constexpr i32 kWrongFine[4] = { -4,  -6,  -8,  -10 };
            static constexpr i32 kWrongSafe[4] = { -6,  -9,  -12, -14 };
            static constexpr i32 kWrongSad[4]  = { -8,  -12, -15, -18 };
            switch (evaluation)
            {
            case Eval::Cool:       return +2;
            case Eval::Fine:       return +1;
            case Eval::Safe:       return 0;
            case Eval::Sad:        return kSad[d];
            case Eval::Worst:      return kWorst[d];
            case Eval::WrongCool:
            case Eval::AlmostCool: return kWrongCool[d];
            case Eval::WrongFine:
            case Eval::AlmostFine: return kWrongFine[d];
            case Eval::WrongSafe:
            case Eval::AlmostSafe: return kWrongSafe[d];
            case Eval::WrongSad:
            case Eval::AlmostSad:  return kWrongSad[d];
            default:               return 0;
            }
        }

        i32 EvaluationSeverity(Studio::Editor::HitEvaluation e)
        {
            using Eval = Studio::Editor::HitEvaluation;
            switch (e)
            {
            case Eval::Cool:       return 0;
            case Eval::Fine:       return 1;
            case Eval::Safe:       return 2;
            case Eval::Sad:        return 3;
            case Eval::AlmostCool: return 4;
            case Eval::WrongCool:  return 5;
            case Eval::AlmostFine: return 6;
            case Eval::WrongFine:  return 7;
            case Eval::AlmostSafe: return 8;
            case Eval::WrongSafe:  return 9;
            case Eval::AlmostSad:  return 10;
            case Eval::WrongSad:   return 11;
            case Eval::Worst:      return 12;
            default:               return 12;
            }
        }
    }

    PlaySession::PlaySession(std::vector<PlayPair> source, std::string title, i32 difficultyValue, double durationSeconds)
        : initialPairs(std::move(source)),
          chartDuration(durationSeconds > 0.0 ? durationSeconds : (initialPairs.empty() ? 60.0 : std::max(60.0, initialPairs.back().buttonTime + 1.5))),
          songTitle(std::move(title)), difficulty(difficultyValue)
    {
        resetPoint = 0.0;
        fadeInElapsed = 0.0f;
        InitializeChart(0.0, true);
        soundEvents.clear();
    }

    void PlaySession::Restart(double startTime)
    {
        resetPoint = startTime;
        fadeInElapsed = 0.0f;
        InitializeChart(startTime, true);
    }

    void PlaySession::InitializeChart(double startTime, bool resetScore)
    {
        if (playing)
        {
            EmitSound(SoundEventType::ChainFadeOut, startTime, ChainSoundSlot::Left);
            EmitSound(SoundEventType::ChainFadeOut, startTime, ChainSoundSlot::Right);
            EmitSound(SoundEventType::LongFadeOut, startTime);
            EmitSound(SoundEventType::LinkEnd, startTime);
            EmitSound(SoundEventType::RushEnd, startTime);
        }

        heldTypes = 0;
        activeLongSustain = false;
        holdHistory.clear();
        down.clear();
        for (auto& held : perTypeHoldBindings) held.clear();

        lastPlaybackTime = startTime;
        chanceSuccessElapsed = -1.0f;
        playing = true;

        commands.push_back({ SessionCommandType::SeekSong, false, startTime });
        commands.push_back({ SessionCommandType::SeekMovie, false, startTime });
        commands.push_back({ SessionCommandType::SetSongPlaying, true, startTime });
        commands.push_back({ SessionCommandType::SetMoviePlaying, true, startTime });

        pairs = initialPairs;
        for (auto& pair : pairs)
        {
            pair.added = false;
            pair.invalid = pair.targetTime < startTime;
        }

        // PlayTestCore.cpp:1048-1067. Mark every chain that straddles the
        // restart point invalid so a chain never begins without its start.
        for (std::size_t i = 0; i < pairs.size(); ++i)
        {
            if (!pairs[i].invalid) continue;
            for (std::size_t t = 0; t < pairs[i].targetCount; ++t)
            {
                const auto& start = pairs[i].targets[t];
                if (!start.flags.IsChain) continue;
                for (std::size_t p = i; p < pairs.size(); ++p)
                {
                    bool end = false;
                    for (std::size_t n = 0; n < pairs[p].targetCount; ++n)
                    {
                        const auto& fragment = pairs[p].targets[n];
                        if (fragment.flags.IsChain && fragment.game.button == start.game.button)
                        {
                            pairs[p].invalid = true;
                            end |= fragment.flags.IsChainEnd;
                        }
                    }
                    if (end) break;
                }
            }
        }

        if (resetScore)
        {
            score = {};
            score.clearBorderPercent = ClearBorderForDifficulty(difficulty);
            score.greatBorderPercent = GreatBorderForDifficulty(difficulty);
            score.excellentBorderPercent = ExcellentBorderForDifficulty(difficulty);
            score.safetyTimeRemaining = autoplay ? 0.0 : std::max(0.0, SafetyDurationForDifficulty(difficulty) - startTime);
            score.onClearPace = true;
            score.cannotClear = false;
            accumulatedNoteScore = 0.0;
            evaluatedReferenceScore = 0.0;
            totalJudgedNotePairs = 0;
            completedHoldScore = 0;
            lifeBonusPoints = 0.0;
            lastLifeBonusTime = -1.0;
            lastLifeBonusAmount = 0;
            endAnimElapsed = 0.0;
            resultCursor = 0;

            // Authentic PDAFT Reference Score (all notes hit COOL with unbroken combo; no Hold or Life Bonus):
            // - Regular single/multi pair of N notes: ++simCombo FIRST, then (500 * N + comboBonus).
            // - Chain slide start: ++simCombo FIRST, then (500 + comboBonus).
            // - Chain slide non-start fragment: +10 pts each; Chain end: +1000 MAX SLIDE bonus.
            cumulativeRefScore.assign(pairs.size(), 0.0);
            pairRefEvaluated.assign(pairs.size(), 0);
            i32 simCombo = 0;
            double refSum = 0.0;
            for (std::size_t p = 0; p < pairs.size(); ++p)
            {
                const auto& pair = pairs[p];
                if (pair.invalid) continue;
                i32 judgedTargetCount = 0;
                double pairRef = 0.0;
                for (std::size_t t = 0; t < pair.targetCount; ++t)
                {
                    const auto& tg = pair.targets[t];
                    if (tg.flags.IsChain && !tg.flags.IsChainStart)
                    {
                        pairRef += 10.0;
                        if (tg.flags.IsChainEnd)
                            pairRef += 1000.0;
                    }
                    else
                    {
                        ++judgedTargetCount;
                    }
                }
                if (judgedTargetCount > 0)
                {
                    ++simCombo;
                    ++totalJudgedNotePairs;
                    const i64 cb = std::min<i64>(250, (simCombo / 10) * 50);
                    pairRef += static_cast<double>(500 * judgedTargetCount + cb);
                }
                cumulativeRefScore[p] = pairRef;
                refSum += pairRef;
            }
            referenceNoteScore = std::max(1.0, refSum);
            ResetNewClassicsRuntime();
        }
    }

    void PlaySession::ConfigureNewClassics(const ImportedGameChart& chart, PlayStyleMode style)
    {
        ncStyle = style;
        challengeTimeSections = chart.challengeTimes;
        if (ncStyle == PlayStyleMode::Arcade)
        {
            // Authentic Future Tone / Arcade mode ignores leftover Console Technical Zones and Console Chance Time.
            ncChanceSection = {};
            ncTechZoneSections.clear();
        }
        else
        {
            ncChanceSection = chart.chanceTime;
            ncTechZoneSections = chart.techZones;
        }
        forcedClassicForConsole = false;
        EnforceConsoleControlRules();
        ResetNewClassicsRuntime();
    }

    void PlaySession::ResetNewClassicsRuntime()
    {
        ncChance = {};
        ncTechZones.clear();
        ncActiveTechZone = 0;
        ncTzBannerElapsed = -1.0f;
        ncTzBannerKind = 0;
        ncCtBannerElapsed = -1.0f;
        ncCtBannerKind = 0;
        ncCtScoreBonus = 0;
        ncMaxCtScoreBonus = 0;
        ncDoubleTapBonus = 0;
        ncMaxDoubleTapBonus = 0;
        ncSustainBonus = 0;
        ncMaxSustainBonus = 0;
        ncLinkBonus = 0;
        ncRushBonus = 0;
        ncTargetMaxRate = 1.0;
        ncWrongJudgeCount.fill(0);
        ncLastPressTime.fill(-10.0);
        ncLastPressId.fill(-1);
        ncAutoRushAccum = 0.0;
        ncChanceSlide = 0.0f;
        ncChanceDisplayFill = 0;
        ncRushEffects.clear();

        auto mapSectionPairs = [&](const ModeSection& sec, i32& outFirst, i32& outLast, i32& outCount) {
            outFirst = -1;
            outLast = -1;
            outCount = 0;
            if (!sec.valid) return;
            for (std::size_t p = 0; p < pairs.size(); ++p)
            {
                if (pairs[p].invalid) continue;
                const double bt = pairs[p].buttonTime;
                if (bt >= sec.startTime - 0.02 && bt <= sec.endTime + 0.02)
                {
                    if (outFirst < 0) outFirst = static_cast<i32>(p);
                    outLast = static_cast<i32>(p);
                    ++outCount;
                }
            }
        };

        if (ncChanceSection.valid)
        {
            ncChance.startTime = ncChanceSection.startTime;
            ncChance.endTime = ncChanceSection.endTime;
            mapSectionPairs(ncChanceSection, ncChance.firstPair, ncChance.lastPair, ncChance.totalPairs);
            // Exclude the final ChanceStar itself from the fill target count if it's the last pair
            if (ncChance.firstPair >= 0 && ncChance.lastPair > ncChance.firstPair)
            {
                const auto& lp = pairs[static_cast<std::size_t>(ncChance.lastPair)];
                for (u8 s = 0; s < lp.targetCount; ++s)
                {
                    if (lp.targets[s].game.button == ButtonType::Star && lp.targets[s].flags.IsChance)
                    {
                        ncChance.chanceStarPair = ncChance.lastPair;
                        --ncChance.lastPair;
                        if (ncChance.totalPairs > 0) --ncChance.totalPairs;
                        break;
                    }
                }
            }
            // Also scan slightly past endTime in case ChanceStar sits right after MODE_SELECT(5)
            if (ncChance.chanceStarPair < 0 && ncChance.lastPair >= 0)
            {
                for (std::size_t p = static_cast<std::size_t>(ncChance.lastPair); p < pairs.size(); ++p)
                {
                    if (pairs[p].buttonTime > ncChance.endTime + 1.5) break;
                    for (u8 s = 0; s < pairs[p].targetCount; ++s)
                    {
                        if (pairs[p].targets[s].game.button == ButtonType::Star && pairs[p].targets[s].flags.IsChance)
                        {
                            ncChance.chanceStarPair = static_cast<i32>(p);
                            break;
                        }
                    }
                    if (ncChance.chanceStarPair >= 0) break;
                }
            }
            ncChance.valid = (ncChance.totalPairs > 0);
        }

        for (const auto& sec : ncTechZoneSections)
        {
            NcTechZoneRuntime tz {};
            tz.startTime = sec.startTime;
            tz.endTime = sec.endTime;
            mapSectionPairs(sec, tz.firstPair, tz.lastPair, tz.totalPairs);
            if (tz.Total() > 0)
                ncTechZones.push_back(tz);
        }

        if (ncChance.valid)
            ncTargetMaxRate -= 0.05;
        ncTargetMaxRate -= 0.03 * static_cast<double>(ncTechZones.size());
        ncTargetMaxRate = std::max(0.10, ncTargetMaxRate);

        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            if (pairs[p].invalid) continue;
            if (ncChance.InRange(static_cast<i32>(p)))
                ncMaxCtScoreBonus += 1000;
            for (u8 s = 0; s < pairs[p].targetCount; ++s)
            {
                const auto& tg = pairs[p].targets[s];
                if (tg.game.isDouble && !IsStar(tg.game.button))
                    ncMaxDoubleTapBonus += 200;
                if (tg.game.isLong && !tg.game.isLongEnd && tg.game.longDurationSeconds > 0.0)
                    ncMaxSustainBonus += static_cast<i32>(tg.game.longDurationSeconds / 0.1) * 20;
            }
        }
    }

    void PlaySession::RecordNewClassicsPairResult(std::size_t pairIndex, Studio::Editor::HitEvaluation eval, double time)
    {
        using Eval = Studio::Editor::HitEvaluation;
        const bool isGreat = (eval == Eval::Cool || eval == Eval::Fine);
        const bool isCorrect = (eval == Eval::Cool || eval == Eval::Fine || eval == Eval::Safe || eval == Eval::Sad);
        const i32 pIdx = static_cast<i32>(pairIndex);

        if (ncChance.InRange(pIdx))
        {
            if (isGreat)
                ++ncChance.hits;
            if (isCorrect)
            {
                static constexpr i32 kCtBonus[4] = { 1000, 600, 200, 60 };
                const int jIdx = (eval == Eval::Cool) ? 0 : (eval == Eval::Fine ? 1 : (eval == Eval::Safe ? 2 : 3));
                const i32 bonus = kCtBonus[jIdx];
                ncCtScoreBonus += bonus;
                score.totalScore += bonus;
            }
        }

        for (auto& tz : ncTechZones)
        {
            if (tz.firstPair >= 0 && pIdx >= tz.firstPair && pIdx <= tz.lastPair)
            {
                if (isGreat && !tz.failed)
                    ++tz.hits;
                else
                    tz.failed = true;
            }
        }
        (void)time;
    }

    void PlaySession::UpdateNewClassicsRuntime(double playbackTime, double deltaSeconds)
    {
        if (ncTzBannerElapsed >= 0.0f)
        {
            ncTzBannerElapsed += static_cast<f32>(deltaSeconds);
            if (ncTzBannerElapsed > 2.2f) { ncTzBannerElapsed = -1.0f; ncTzBannerKind = 0; }
        }
        if (ncCtBannerElapsed >= 0.0f)
        {
            ncCtBannerElapsed += static_cast<f32>(deltaSeconds);
            // Full 180-frame (3.0s) animation for chance_start_txt / chance_result_success_txt / chance_end_txt
            if (ncCtBannerElapsed > 3.05f) { ncCtBannerElapsed = -1.0f; ncCtBannerKind = 0; }
        }

        // Chance Time start/end transitions
        if (ncChance.valid)
        {
            if (ncChance.active)
            {
                ncChance.activeElapsed += static_cast<f32>(deltaSeconds);
                ncChanceDisplayFill = ncChance.FillRate();
            }
            // Smooth 0.55s slide-in / slide-out for Chance Time top/bottom frames & Star Gauge (nc-main chance_time.cpp)
            constexpr f32 kSlideSpeed = 1.0f / 0.55f;
            if (ncChance.active)
                ncChanceSlide = std::min(1.0f, ncChanceSlide + static_cast<f32>(deltaSeconds) * kSlideSpeed);
            else if (ncChanceSlide > 0.0f)
                ncChanceSlide = std::max(0.0f, ncChanceSlide - static_cast<f32>(deltaSeconds) * kSlideSpeed);

            if (!ncChance.active && !ncChance.ended && playbackTime >= ncChance.startTime)
            {
                ncChance.active = true;
                ncChance.activeElapsed = 0.0f;
                ncCtBannerKind = 1; // Start
                ncCtBannerElapsed = 0.0f;
            }
            else if (ncChance.active && !ncChance.ended && playbackTime >= ncChance.endTime)
            {
                // Do not prematurely fail Chance Time if the final ChanceStar is still inside its late hit window!
                const bool ctForgiving = IsTouchForgivingTiming(Settings());
                bool waitingForChanceStar = false;
                if (ncChance.chanceStarPair >= 0 && static_cast<std::size_t>(ncChance.chanceStarPair) < pairs.size())
                {
                    const auto& csPair = pairs[static_cast<std::size_t>(ncChance.chanceStarPair)];
                    if (!AllHit(csPair) && playbackTime < csPair.buttonTime + WorstWindowSeconds(ctForgiving) + 0.05)
                        waitingForChanceStar = true;
                }
                if (!waitingForChanceStar)
                {
                    ncChance.active = false;
                    ncChance.ended = true;
                    if (ncChance.successful && ncStyle == PlayStyleMode::Console)
                        score.totalScore += 50000;
                    ncCtBannerKind = ncChance.successful ? 2 : 3; // Success or End
                    ncCtBannerElapsed = 0.0f;
                }
            }
        }

        // Technical Zone start/end transitions
        const bool tzForgiving = IsTouchForgivingTiming(Settings());
        const double tzLateGrace = WorstWindowSeconds(tzForgiving) + 0.05;
        for (std::size_t idx = 0; idx < ncTechZones.size(); ++idx)
        {
            auto& tz = ncTechZones[idx];
            if (!tz.started && playbackTime >= tz.startTime)
            {
                tz.started = true;
                ncActiveTechZone = idx;
                ncTzBannerKind = 1; // Start
                ncTzBannerElapsed = 0.0f;
            }
            if (tz.started && !tz.ended)
            {
                const bool allCleared = (!tz.failed && tz.Remaining() == 0);
                const bool pastEndGrace = (playbackTime >= tz.endTime + tzLateGrace);
                if (allCleared || pastEndGrace)
                {
                    tz.ended = true;
                    if (allCleared)
                    {
                        tz.completed = true;
                        if (ncStyle != PlayStyleMode::Arcade)
                            score.totalScore += 5000;
                        ncTzBannerKind = 2; // Complete
                    }
                    else
                    {
                        tz.failed = true;
                        ncTzBannerKind = 3; // End / Failed
                    }
                    ncTzBannerElapsed = 0.0f;
                }
            }
        }

        if (!playing || score.failed || score.completed) return;

        const bool touchForgiving = IsTouchForgivingTiming(Settings());
        const double sadWindow = SadWindowSeconds(touchForgiving);
        const double worstWindow = WorstWindowSeconds(touchForgiving);

        // Update active Long Note sustains & active Rush Notes
        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            auto& pair = pairs[p];
            if (!pair.added) continue;
            for (u8 s = 0; s < pair.targetCount; ++s)
            {
                auto& tg = pair.targets[s];
                // Update ChanceStar gold transformation when Chance Time gauge reaches max (15)
                if (tg.game.button == ButtonType::Star && tg.flags.IsChance && !tg.hit)
                {
                    if (!ncChance.valid || ncChance.FillRate() >= 15)
                        tg.ncChanceStarGold = true;
                }

                // Active Long Note start sustain
                if (tg.game.isLong && !tg.game.isLongEnd && tg.ncLongHolding)
                {
                    tg.ncSustainTimer += deltaSeconds;
                    while (tg.ncSustainTimer >= 0.1)
                    {
                        tg.ncSustainTimer -= 0.1;
                        const i32 bonus = (tg.evaluation == Studio::Editor::HitEvaluation::Cool) ? 20 : 10;
                        tg.ncScoreBonus += bonus;
                        ncSustainBonus += bonus;
                        score.totalScore += bonus;
                    }
                    if (!autoplay && tg.ncLongBindingId >= 0 && !IsDown(down, tg.ncLongBindingId))
                    {
                        bool endInWindow = false;
                        if (tg.longPartnerPair >= 0 && static_cast<std::size_t>(tg.longPartnerPair) < pairs.size())
                        {
                            const double rem = pairs[static_cast<std::size_t>(tg.longPartnerPair)].buttonTime - playbackTime;
                            endInWindow = (rem >= -worstWindow && rem <= sadWindow);
                        }
                        if (!endInWindow)
                        {
                            tg.ncLongHolding = false;
                            activeLongSustain = false;
                            EmitSound(SoundEventType::LongFail, playbackTime);
                            if (tg.longPartnerPair >= 0 && static_cast<std::size_t>(tg.longPartnerPair) < pairs.size())
                            {
                                auto& endTg = pairs[static_cast<std::size_t>(tg.longPartnerPair)].targets[static_cast<std::size_t>(tg.longPartnerSub)];
                                endTg.ncForceWorst = true;
                            }
                        }
                    }
                }

                // Active Rush Note countdown + autoplay mashing
                if (tg.game.isRush && tg.ncRushActive)
                {
                    tg.ncRushElapsed += deltaSeconds;
                    tg.ncRushRemaining -= deltaSeconds;
                    if (autoplay)
                    {
                        ncAutoRushAccum += deltaSeconds;
                        while (ncAutoRushAccum >= 0.09 && tg.ncRushHitCount < tg.ncRushMaxHits)
                        {
                            ncAutoRushAccum -= 0.09;
                            ++tg.ncRushHitCount;
                            tg.ncScoreBonus += 30;
                            ncRushBonus += 30;
                            score.totalScore += 30;
                            const f32 balScale = std::clamp(static_cast<f32>(tg.ncRushHitCount) / static_cast<f32>(std::max(1, tg.ncRushMaxHits)), 0.0f, 1.0f);
                            PushRushEffect(tg.game.x, tg.game.y, 0.6f * (1.0f + balScale), false);
                            EmitSound(IsStar(tg.game.button) ? SoundEventType::Star : SoundEventType::RushPop, playbackTime);
                        }
                    }
                    if (tg.ncRushRemaining <= 0.0)
                    {
                        tg.ncRushActive = false;
                        tg.ncRushRemaining = 0.0;
                        if (tg.ncRushHitCount >= tg.ncRushMaxHits)
                        {
                            const f32 balScale = std::clamp(static_cast<f32>(tg.ncRushHitCount) / static_cast<f32>(std::max(1, tg.ncRushMaxHits)), 0.0f, 1.0f);
                            PushRushEffect(tg.game.x, tg.game.y, 1.0f + balScale, true);
                        }
                        EmitSound(SoundEventType::RushEnd, playbackTime);
                    }
                }
            }
        }

        // Advance and prune active Rush Note hit/pop effects (hit_eff00: 1.0s, bal_hit_eff: 0.75s)
        for (auto it = ncRushEffects.begin(); it != ncRushEffects.end();)
        {
            it->elapsed += deltaSeconds;
            const double maxDur = it->pop ? 0.75 : 1.0;
            if (it->elapsed >= maxDur)
                it = ncRushEffects.erase(it);
            else
                ++it;
        }
    }

    void PlaySession::PushRushEffect(f32 x, f32 y, f32 scale, bool pop)
    {
        const std::size_t maxKeep = pop ? 4u : 2u;
        auto sameSlot = [&](const RenderRushEffect& ef) {
            return ef.pop == pop && std::abs(ef.x - x) < 4.0f && std::abs(ef.y - y) < 4.0f;
        };
        std::size_t count = 0;
        for (const auto& ef : ncRushEffects)
            if (sameSlot(ef)) ++count;
        while (count >= maxKeep)
        {
            bool removed = false;
            for (auto it = ncRushEffects.begin(); it != ncRushEffects.end(); ++it)
            {
                if (sameSlot(*it))
                {
                    ncRushEffects.erase(it);
                    --count;
                    removed = true;
                    break;
                }
            }
            if (!removed) break;
        }
        RenderRushEffect ef {};
        ef.x = x;
        ef.y = y;
        ef.scale = scale;
        ef.elapsed = 0.0;
        ef.pop = pop;
        ncRushEffects.push_back(ef);
    }

    void PlaySession::AdvanceEvaluatedReference(std::size_t pairIndex)
    {
        if (pairIndex < pairRefEvaluated.size() && !pairRefEvaluated[pairIndex])
        {
            pairRefEvaluated[pairIndex] = 1;
            if (pairIndex < cumulativeRefScore.size())
                evaluatedReferenceScore = std::min(referenceNoteScore, evaluatedReferenceScore + cumulativeRefScore[pairIndex]);
        }
    }

    void PlaySession::RecordTargetBaseScoreAndLife(Studio::Editor::HitEvaluation evaluation, double playbackTime)
    {
        if (score.failed || score.completed)
            return;
        using Eval = Studio::Editor::HitEvaluation;
        i64 notePts = 0;
        switch (evaluation)
        {
        case Eval::Cool:       notePts = 500; break;
        case Eval::Fine:       notePts = 300; break;
        case Eval::Safe:       notePts = 100; break;
        case Eval::Sad:        notePts = 50;  break;
        case Eval::Worst:      notePts = 0;   break;
        case Eval::WrongCool:
        case Eval::AlmostCool: notePts = 250; break;
        case Eval::WrongFine:
        case Eval::AlmostFine: notePts = 150; break;
        case Eval::WrongSafe:
        case Eval::AlmostSafe: notePts = 50;  break;
        case Eval::WrongSad:
        case Eval::AlmostSad:  notePts = 30;  break;
        default: break;
        }

        // Authentic PDAFT Life Bonus: triggers ONLY at FULL life (255) on COOL (+10 per note, added to totalScore!).
        if (score.life >= score.maxLife && evaluation == Eval::Cool)
        {
            lifeBonusPoints += 10.0;
            score.lifeBonusTotal += 10;
            score.totalScore += 10;
            if (lastLifeBonusTime >= 0.0 && std::abs(playbackTime - lastLifeBonusTime) < 0.025)
                lastLifeBonusAmount += 10;
            else
                lastLifeBonusAmount = 10;
            lastLifeBonusTime = playbackTime;
            score.lifeBonusLastAmount = lastLifeBonusAmount;
            score.lifeBonusElapsed = 0.0;
        }

        i32 lifeDelta = LifeDeltaForEvaluation(evaluation, difficulty);
        // Authentic PDAFT / New Classics: life cannot decrease during Chance Time.
        if (ncChance.active && lifeDelta < 0)
            lifeDelta = 0;

        const bool inSafety = (!autoplay && playbackTime < SafetyDurationForDifficulty(difficulty)) || ncChance.active;
        const i32 minLife = autoplay ? 1 : (inSafety ? kSafetyMinLife : 0);
        score.life = std::clamp(score.life + lifeDelta, minLife, score.maxLife);
        score.totalScore += notePts;
        accumulatedNoteScore += static_cast<double>(notePts);

        if (!autoplay && !modifiers.noFail && !inSafety && score.life <= 0)
        {
            score.life = 0;
            score.failed = true;
            playing = false;
            endAnimElapsed = 0.0;
            resultCursor = 0;
            commands.push_back({ SessionCommandType::SetSongPlaying, false, playbackTime });
            commands.push_back({ SessionCommandType::SetMoviePlaying, false, playbackTime });
            EmitSound(SoundEventType::ChainFadeOut, playbackTime, ChainSoundSlot::Left);
            EmitSound(SoundEventType::ChainFadeOut, playbackTime, ChainSoundSlot::Right);
            EmitOneShot("se_ft_sys_ng_01", playbackTime);
        }
    }

    void PlaySession::FinalizeEvaluatedPair(std::size_t pairIndex, double playbackTime)
    {
        if (pairIndex >= pairs.size()) return;
        AdvanceEvaluatedReference(pairIndex);
        if (score.failed || score.completed) return;

        using Eval = Studio::Editor::HitEvaluation;
        const auto& pair = pairs[pairIndex];
        if (pair.targetCount == 0) return;

        // Compute the pair's single PDAFT judgement (worst sub-target evaluation in the sync group).
        Eval pairEval = pair.targets[0].evaluation;
        for (std::size_t i = 1; i < pair.targetCount; ++i)
        {
            if (EvaluationSeverity(pair.targets[i].evaluation) > EvaluationSeverity(pairEval))
                pairEval = pair.targets[i].evaluation;
        }

        switch (pairEval)
        {
        case Eval::Cool:       ++score.coolCount; break;
        case Eval::Fine:       ++score.fineCount; break;
        case Eval::Safe:       ++score.safeCount; break;
        case Eval::Sad:        ++score.sadCount; break;
        case Eval::Worst:      ++score.worstCount; break;
        case Eval::WrongCool:
        case Eval::AlmostCool: ++score.wrongCount; ++ncWrongJudgeCount[0]; break;
        case Eval::WrongFine:
        case Eval::AlmostFine: ++score.wrongCount; ++ncWrongJudgeCount[1]; break;
        case Eval::WrongSafe:
        case Eval::AlmostSafe: ++score.wrongCount; ++ncWrongJudgeCount[2]; break;
        case Eval::WrongSad:
        case Eval::AlmostSad:  ++score.wrongCount; ++ncWrongJudgeCount[3]; break;
        default: break;
        }

        const bool comboSuccess = (pairEval == Eval::Cool || pairEval == Eval::Fine);
        if (comboSuccess)
        {
            // Authentic PDAFT: increment combo FIRST, then award comboBonus ONCE per note pair
            // (10..19 -> +50, 20..29 -> +100, 30..39 -> +150, 40..49 -> +200, 50+ -> +250).
            ++score.comboCount;
            score.maxCombo = std::max(score.maxCombo, score.comboCount);
            const i64 comboBonus = std::min<i64>(250, (score.comboCount / 10) * 50);
            score.totalScore += comboBonus;
            accumulatedNoteScore += static_cast<double>(comboBonus);
        }
        else
        {
            score.comboCount = 0;
        }

        RecordNewClassicsPairResult(pairIndex, pairEval, playbackTime);

        if (comboSuccess && std::any_of(pair.targets.begin(), pair.targets.begin() + pair.targetCount,
            [](const auto& t) { return t.flags.IsChance; }))
        {
            const bool isChanceStar = std::any_of(pair.targets.begin(), pair.targets.begin() + pair.targetCount,
                [](const auto& t) { return t.flags.IsChance && IsStar(t.game.button); });
            if (!isChanceStar)
            {
                // Arcade rainbow-outlined Chance Time finisher note: always trigger SUCCESS banner + chime.
                chanceSuccessElapsed = 0.0f;
                if (ncChance.valid && ncChance.active && ncChance.chanceStarPair < 0)
                    ncChance.successful = true;
                EmitOneShot("se_ft_game_chance_success_01", playbackTime);
            }
            else if (!ncChance.valid || ncChance.FillRate() >= 15)
            {
                if (ncChance.valid)
                    ncChance.successful = true;
                else
                    chanceSuccessElapsed = 0.0f;
                EmitOneShot("se_ft_game_chance_success_01", playbackTime);
            }
        }
    }

    void PlaySession::RecordChainFragmentScore(std::size_t pairIndex, bool hit, bool isEnd, double /*playbackTime*/)
    {
        AdvanceEvaluatedReference(pairIndex);
        if (!hit || score.failed || score.completed) return;
        const i64 pts = isEnd ? 1010 : 10;
        score.chainSlideScore += static_cast<i32>(pts);
        score.slideBonusTotal += static_cast<i32>(pts);
        score.totalScore += pts;
        accumulatedNoteScore += static_cast<double>(pts);
    }

    void PlaySession::UpdateCompletionRate(double playbackTime)
    {
        const double safetyDuration = SafetyDurationForDifficulty(difficulty);
        score.safetyTimeRemaining = (!autoplay && !score.failed && playbackTime < safetyDuration)
            ? std::max(0.0, safetyDuration - playbackTime)
            : 0.0;
        score.lifeBonusElapsed = (lastLifeBonusTime >= 0.0 && playbackTime >= lastLifeBonusTime)
            ? (playbackTime - lastLifeBonusTime)
            : -1.0;

        score.clearBorderPercent = ClearBorderForDifficulty(difficulty);
        score.greatBorderPercent = GreatBorderForDifficulty(difficulty);
        score.excellentBorderPercent = ExcellentBorderForDifficulty(difficulty);
        const double holdDiffMod = (difficulty <= 1) ? 1.0 : (difficulty == 2 ? 0.5 : 0.2);
        // Only add live HoldScore(playbackTime) while buttons are actively held; Cancel/MaxOut already committed it.
        const i32 activeHold = heldTypes ? HoldScore(playbackTime) : 0;
        const i32 currentHold = static_cast<i32>(completedHoldScore + activeHold);
        score.holdBonusTotal = currentHold;
        const double totalHold = static_cast<double>(currentHold);
        const double basePct = (accumulatedNoteScore / referenceNoteScore) * 100.0;
        const double holdPct = std::min(5.0, (totalHold * holdDiffMod / referenceNoteScore) * 100.0);
        const double lifePct = std::min(2.0, (lifeBonusPoints / referenceNoteScore) * 100.0);
        if (ncStyle == PlayStyleMode::Console && !pairs.empty())
        {
            // Authentic New Classics Console / F2nd percentage & pace formula (nc-main/src/game/score.cpp:129-184, 239-291):
            // - COOL and FINE both earn 100% of note rate (no unfair FINE penalty when combo is unbroken).
            // - Technical Zones (+3% each) and Chance Time Star (+5%) reserve their share of 100%,
            //   AND score.evaluatedPercent (driving Silver/Gold/Clear pace markers) uses the EXACT same
            //   CalcReferenceScoreConsole schedule so hitting COOL/FINE tracks 100% flush with Silver/Gold!
            const double noteCount = static_cast<double>(std::max<std::size_t>(1, totalJudgedNotePairs > 0 ? totalJudgedNotePairs : pairs.size()));
            double pct = (static_cast<double>(score.coolCount + score.fineCount) / noteCount) * ncTargetMaxRate;
            if (ncChance.valid && ncChance.successful)
                pct += 0.05;
            for (const auto& tz : ncTechZones)
                if (tz.completed) pct += 0.03;
            score.completionPercent = std::max(0.0, pct * 100.0);

            std::size_t evaluatedPairs = 0;
            for (std::size_t p = 0; p < pairs.size() && p < pairRefEvaluated.size(); ++p)
                if (pairRefEvaluated[p]) ++evaluatedPairs;
            double evalPct = (static_cast<double>(evaluatedPairs) / noteCount) * ncTargetMaxRate;
            const i32 ctEndPair = (ncChance.chanceStarPair >= 0) ? ncChance.chanceStarPair : ncChance.lastPair;
            if (ncChance.valid && (ncChance.ended || (ctEndPair >= 0 && static_cast<std::size_t>(ctEndPair) < pairRefEvaluated.size() && pairRefEvaluated[static_cast<std::size_t>(ctEndPair)])))
                evalPct += 0.05;
            for (const auto& tz : ncTechZones)
            {
                if (tz.ended || (tz.lastPair >= 0 && static_cast<std::size_t>(tz.lastPair) < pairRefEvaluated.size() && pairRefEvaluated[static_cast<std::size_t>(tz.lastPair)]))
                    evalPct += 0.03;
            }
            score.evaluatedPercent = std::clamp(evalPct * 100.0, 0.0, 100.0);

            const double pacePct = (score.evaluatedPercent > 0.01)
                ? (score.completionPercent / score.evaluatedPercent) * 100.0
                : 100.0;
            score.onClearPace = (score.completionPercent >= score.clearBorderPercent) ||
                                (pacePct >= score.clearBorderPercent);
            const double remainingNotesPct = std::max(0.0, (noteCount - static_cast<double>(evaluatedPairs)) / noteCount) * ncTargetMaxRate * 100.0;
            double remainingEventPct = 0.0;
            if (ncChance.valid && !ncChance.ended && !ncChance.successful) remainingEventPct += 5.0;
            for (const auto& tz : ncTechZones)
                if (!tz.ended && !tz.failed && !tz.completed) remainingEventPct += 3.0;
            score.cannotClear = (score.completionPercent + remainingNotesPct + remainingEventPct < score.clearBorderPercent);
        }
        else
        {
            score.evaluatedPercent = std::clamp((evaluatedReferenceScore / referenceNoteScore) * 100.0, 0.0, 100.0);
            score.completionPercent = std::max(0.0, basePct + holdPct + lifePct);

            const double paceBasePct = (evaluatedReferenceScore > 0.0)
                ? (accumulatedNoteScore / evaluatedReferenceScore) * 100.0
                : 100.0;
            const double paceTotalPct = paceBasePct + holdPct + lifePct;
            score.onClearPace = (score.completionPercent >= score.clearBorderPercent) ||
                                (paceTotalPct >= score.clearBorderPercent);

            const double remainingMaxBase = std::max(0.0, referenceNoteScore - evaluatedReferenceScore);
            const double maxPossiblePct = ((accumulatedNoteScore + remainingMaxBase) / referenceNoteScore) * 100.0 + 5.0 + 2.0;
            score.cannotClear = (maxPossiblePct < score.clearBorderPercent);
        }
    }

    void PlaySession::RestartFromResetPoint()
    {
        if (fadeInElapsed >= 0.0f)
            return;
        fadeInElapsed = 0.0f;
        EmitOneShot("se_ft_practice_restart_01", lastPlaybackTime);
        InitializeChart(resetPoint, true);
    }

    void PlaySession::MoveResetPointBackward()
    {
        EmitOneShot("se_ft_practice_cursor_01", lastPlaybackTime);
        resetPoint = std::clamp(std::floor(resetPoint - 10.0), 0.0, chartDuration);
    }

    void PlaySession::MoveResetPointToPlaybackTime()
    {
        EmitOneShot("se_ft_practice_cursor_01", lastPlaybackTime);
        resetPoint = std::clamp(std::floor(lastPlaybackTime), 0.0, chartDuration);
    }

    void PlaySession::TogglePause()
    {
        if (score.failed)
            return;
        const bool isPlaying = playing;
        EmitOneShot(isPlaying ? "se_ft_sys_dialog_open" : "se_ft_sys_dialog_close", lastPlaybackTime);
        playing = !isPlaying;
        if (!playing)
        {
            pauseScreen = PauseScreen::Main;
            pauseMainCursor = 0;
            pauseOptionCursor = 0;
            pauseMenuElapsed = 0.0;
        }
        commands.push_back({ SessionCommandType::SetSongPlaying, playing, lastPlaybackTime });
        commands.push_back({ SessionCommandType::SetMoviePlaying, playing, lastPlaybackTime });
        if (isPlaying)
        {
            EmitSound(SoundEventType::ChainFadeOut, lastPlaybackTime, ChainSoundSlot::Left);
            EmitSound(SoundEventType::ChainFadeOut, lastPlaybackTime, ChainSoundSlot::Right);
        }
    }

    void PlaySession::PauseMenuUp()
    {
        if (playing || score.failed || score.completed) return;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
        if (pauseScreen == PauseScreen::Main)
        {
            constexpr i32 count = static_cast<i32>(PauseMainItem::Count);
            pauseMainCursor = (pauseMainCursor - 1 + count) % count;
        }
        else
        {
            constexpr i32 count = static_cast<i32>(PauseOptionItem::Count);
            pauseOptionCursor = (pauseOptionCursor - 1 + count) % count;
        }
    }

    void PlaySession::PauseMenuDown()
    {
        if (playing || score.failed || score.completed) return;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
        if (pauseScreen == PauseScreen::Main)
        {
            constexpr i32 count = static_cast<i32>(PauseMainItem::Count);
            pauseMainCursor = (pauseMainCursor + 1) % count;
        }
        else
        {
            constexpr i32 count = static_cast<i32>(PauseOptionItem::Count);
            pauseOptionCursor = (pauseOptionCursor + 1) % count;
        }
    }

    namespace
    {
        void AdjustOptionItem(PauseSettings& s, PauseOptionItem item, i32 dir, bool forbidTapMode)
        {
            switch (item)
            {
            case PauseOptionItem::BgmVolume: s.bgmVolume = std::clamp(s.bgmVolume + dir * 10, 0, 100); break;
            case PauseOptionItem::ButtonVolume: s.buttonVolume = std::clamp(s.buttonVolume + dir * 10, 0, 100); break;
            case PauseOptionItem::SeVolume: s.seVolume = std::clamp(s.seVolume + dir * 10, 0, 100); break;
            case PauseOptionItem::Vibration: s.vibration = !s.vibration; break;
            case PauseOptionItem::Speaker: s.controllerSpeaker = !s.controllerSpeaker; break;
            case PauseOptionItem::ClassicControls:
            {
                if (forbidTapMode)
                {
                    // Console charts disallow Tap Mode: cycle only Standard (0) <-> Classic (2).
                    const bool toClassic = !s.classicControls;
                    s.tapMode = toClassic;
                    s.classicControls = toClassic;
                }
                else
                {
                    // 3-way cycle: 0 = Standard (PS4 FT), 1 = Tap Mode, 2 = Classic Pads
                    int mode = !s.tapMode ? 0 : (s.classicControls ? 2 : 1);
                    mode = (mode + (dir < 0 ? 2 : 1)) % 3;
                    s.tapMode = (mode != 0);
                    s.classicControls = (mode == 2);
                }
                break;
            }
            case PauseOptionItem::TimingCommon: s.timingCommonMs = std::clamp(s.timingCommonMs + dir, -50, 50); break;
            case PauseOptionItem::TimingSong: s.timingSongMs = std::clamp(s.timingSongMs + dir, -50, 50); break;
            default: break;
            }
        }
    }

    void PlaySession::PauseMenuLeft()
    {
        if (playing || score.failed || score.completed || pauseScreen != PauseScreen::Options) return;
        const auto item = static_cast<PauseOptionItem>(pauseOptionCursor);
        if (item == PauseOptionItem::Back) return;
        AdjustOptionItem(pauseSettings, item, -1, ncStyle == PlayStyleMode::Console);
        modifiers.tapMode = pauseSettings.tapMode;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::PauseMenuRight()
    {
        if (playing || score.failed || score.completed || pauseScreen != PauseScreen::Options) return;
        const auto item = static_cast<PauseOptionItem>(pauseOptionCursor);
        if (item == PauseOptionItem::Back) return;
        AdjustOptionItem(pauseSettings, item, 1, ncStyle == PlayStyleMode::Console);
        modifiers.tapMode = pauseSettings.tapMode;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::PauseMenuConfirm()
    {
        if (playing || score.failed || score.completed) return;
        if (pauseScreen == PauseScreen::Main)
        {
            switch (static_cast<PauseMainItem>(pauseMainCursor))
            {
            case PauseMainItem::Resume:
                TogglePause();
                break;
            case PauseMainItem::Retry:
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
                Restart(0.0);
                break;
            case PauseMainItem::Option:
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
                pauseScreen = PauseScreen::Options;
                pauseOptionCursor = 0;
                pauseMenuElapsed = 0.0;
                break;
            case PauseMainItem::Exit:
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
                exitRequest = PlayExitRequest::ReturnCurrentTime;
                break;
            default: break;
            }
        }
        else
        {
            const auto item = static_cast<PauseOptionItem>(pauseOptionCursor);
            if (item == PauseOptionItem::Back)
            {
                EmitOneShot("se_ft_sys_cansel_01", lastPlaybackTime);
                pauseScreen = PauseScreen::Main;
                pauseMenuElapsed = 0.0;
            }
            else
            {
                AdjustOptionItem(pauseSettings, item, 1, ncStyle == PlayStyleMode::Console);
                modifiers.tapMode = pauseSettings.tapMode;
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
            }
        }
    }

    void PlaySession::PauseMenuCancel()
    {
        if (playing || score.failed || score.completed) return;
        if (pauseScreen == PauseScreen::Options)
        {
            EmitOneShot("se_ft_sys_cansel_01", lastPlaybackTime);
            pauseScreen = PauseScreen::Main;
            pauseMenuElapsed = 0.0;
        }
        else
        {
            TogglePause();
        }
    }

    bool PlaySession::ClickPauseMenu(f32 worldX, f32 worldY)
    {
        if (playing || score.failed || score.completed) return false;
        if (pauseScreen == PauseScreen::Main)
        {
            if (worldX >= 720.0f && worldX <= 1200.0f)
            {
                constexpr std::array<f32, 4> btnY = { 375.0f, 485.0f, 595.0f, 705.0f };
                for (size_t i = 0; i < btnY.size(); ++i)
                {
                    if (std::abs(worldY - btnY[i]) <= 52.0f)
                    {
                        pauseMainCursor = static_cast<i32>(i);
                        PauseMenuConfirm();
                        return true;
                    }
                }
            }
            return true;
        }
        else
        {
            if (worldX >= 720.0f && worldX <= 1200.0f && std::abs(worldY - 895.0f) <= 52.0f)
            {
                pauseOptionCursor = static_cast<i32>(PauseOptionItem::Back);
                PauseMenuConfirm();
                return true;
            }
            if (worldX >= 554.0f && worldX <= 1366.0f)
            {
                if (std::abs(worldY - 72.0f) <= 38.0f)
                {
                    pauseOptionCursor = static_cast<i32>(PauseOptionItem::ClassicControls);
                    PauseMenuConfirm();
                    return true;
                }
                constexpr std::array<f32, 5> rowY = { 183.0f, 283.0f, 383.0f, 483.0f, 583.0f };
                for (size_t i = 0; i < rowY.size(); ++i)
                {
                    if (std::abs(worldY - rowY[i]) <= 48.0f)
                    {
                        pauseOptionCursor = static_cast<i32>(i);
                        if (worldX < 1163.0f) PauseMenuLeft();
                        else PauseMenuRight();
                        return true;
                    }
                }
                if (worldY >= 645.0f && worldY <= 738.0f)
                {
                    pauseOptionCursor = static_cast<i32>(PauseOptionItem::TimingCommon);
                    if (worldX < 1163.0f) PauseMenuLeft();
                    else PauseMenuRight();
                    return true;
                }
                if (worldY > 738.0f && worldY <= 845.0f)
                {
                    pauseOptionCursor = static_cast<i32>(PauseOptionItem::TimingSong);
                    if (worldX < 1163.0f) PauseMenuLeft();
                    else PauseMenuRight();
                    return true;
                }
            }
            return true;
        }
    }

    void PlaySession::ResultMenuUp()
    {
        if (!score.failed && !score.completed) return;
        constexpr i32 count = static_cast<i32>(ResultMenuItem::Count);
        resultCursor = (resultCursor - 1 + count) % count;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::ResultMenuDown()
    {
        if (!score.failed && !score.completed) return;
        constexpr i32 count = static_cast<i32>(ResultMenuItem::Count);
        resultCursor = (resultCursor + 1) % count;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::ResultMenuConfirm()
    {
        if (!score.failed && !score.completed) return;
        EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
        if (resultCursor == 0)
            Restart(0.0);
        else
            exitRequest = PlayExitRequest::ReturnCurrentTime;
    }

    void PlaySession::ResultMenuCancel()
    {
        if (!score.failed && !score.completed) return;
        EmitOneShot("se_ft_sys_cansel_01", lastPlaybackTime);
        exitRequest = PlayExitRequest::ReturnCurrentTime;
    }

    bool PlaySession::ClickResultMenu(f32 worldX, f32 worldY)
    {
        if (!score.failed && !score.completed) return false;
        if (std::abs(worldY - 1005.0f) <= 45.0f)
        {
            if (std::abs(worldX - 380.0f) <= 155.0f) resultCursor = 0;
            else if (std::abs(worldX - 740.0f) <= 155.0f) resultCursor = 1;
            else return true;
            ResultMenuConfirm();
        }
        return true;
    }

    void PlaySession::SetPlaying(bool value)
    {
        playing = value;
    }

    void PlaySession::FadeOutThenExit(PlayExitRequest request)
    {
        if (fadeOutElapsed < 0.0f)
        {
            fadeOutElapsed = 0.0f;
            fadeOutType = request;
        }
    }

    PlayExitRequest PlaySession::TakeExitRequest()
    {
        const auto request = exitRequest;
        exitRequest = PlayExitRequest::None;
        return request;
    }

    void PlaySession::SetAutoplay(bool enabled)
    {
        autoplay = enabled;
        if (!enabled)
        {
            heldTypes = 0;
            holdHistory.clear();
            for (auto& held : perTypeHoldBindings) held.clear();
        }
    }

    bool PlaySession::AllHit(const PlayPair& pair) const
    {
        for (std::size_t i = 0; i < pair.targetCount; ++i)
            if (!pair.targets[i].hit) return false;
        return true;
    }

    bool PlaySession::AllPlayerHit(const PlayPair& pair) const
    {
        for (std::size_t i = 0; i < pair.targetCount; ++i)
            if (!pair.targets[i].hit || pair.targets[i].timedOut) return false;
        return true;
    }

    i32 PlaySession::HoldScore(double time) const
    {
        if (holdHistory.empty()) return 0;
        std::size_t start = holdHistory.size();
        while (start > 0)
        {
            --start;
            if (holdHistory[start].type == HoldEventType::Start) break;
        }
        const auto eventTime = [&](const HoldEvent& event) -> double
        {
            return event.pair < pairs.size() ? pairs[event.pair].buttonTime : event.time;
        };
        i32 total = 0;
        for (std::size_t i = start; i < holdHistory.size(); ++i)
        {
            if (holdHistory[i].type == HoldEventType::MaxOut) break;
            const double end = i + 1 == holdHistory.size() ? time : eventTime(holdHistory[i + 1]);
            int count = 0;
            for (u8 bit = 0; bit < 6; ++bit)
                count += (holdHistory[i].types & (1u << bit)) != 0;
            total += count * 10 * static_cast<i32>(std::round((end - eventTime(holdHistory[i])) * 60.0));
        }
        return total;
    }

    i32 PlaySession::MaxHoldScore() const
    {
        if (holdHistory.empty() || holdHistory.back().type != HoldEventType::MaxOut) return 0;
        const auto valid = std::find_if(holdHistory.rbegin(), holdHistory.rend(), [](const HoldEvent& event)
        {
            return event.type == HoldEventType::Start || event.type == HoldEventType::Addition;
        });
        if (valid == holdHistory.rend()) return 0;
        int count = 0;
        for (u8 bit = 0; bit < 6; ++bit)
            count += (valid->types & (1u << bit)) != 0;
        return count * (6000 / 4); // PlayTestCore.cpp:508
    }

    void PlaySession::CancelHold(double time)
    {
        if (heldTypes)
        {
            const i32 earned = HoldScore(time);
            completedHoldScore += earned;
            score.totalScore += earned;
        }
        if (activeLongSustain)
        {
            activeLongSustain = false;
            EmitSound(SoundEventType::LongEnd, time);
        }
        heldTypes = 0;
        holdHistory.push_back({ HoldEventType::Cancel, heldTypes, time, std::numeric_limits<std::size_t>::max() });
        for (auto& held : perTypeHoldBindings) held.clear();
    }

    void PlaySession::ProcessHoldForPair(std::size_t index, double time)
    {
        auto& pair = pairs[index];
        const auto holdTypes = PairTypes(pair, true);
        const auto allTypes = PairTypes(pair);
        const bool typeAlreadyHeld = (heldTypes & allTypes) != 0;
        // PlayTestCore.cpp:1416-1461, including its documented hold bug.
        if (holdTypes && AllPlayerHit(pair))
        {
            if (typeAlreadyHeld || !heldTypes)
            {
                if (heldTypes)
                {
                    const i32 earned = HoldScore(time);
                    completedHoldScore += earned;
                    score.totalScore += earned;
                }
                heldTypes = holdTypes;
                holdHistory.push_back({ HoldEventType::Start, heldTypes, time, index });
                if (holdTypes == allTypes)
                    for (auto& held : perTypeHoldBindings) held.clear();
            }
            else
            {
                heldTypes |= holdTypes;
                holdHistory.push_back({ HoldEventType::Addition, heldTypes, time, index });
            }
        }
        else if (typeAlreadyHeld && AllPlayerHit(pair))
            CancelHold(time);
    }

    void PlaySession::CheckUpdateHoldStateMaxOut(double time)
    {
        if (heldTypes && !holdHistory.empty() &&
            (holdHistory.back().type == HoldEventType::Start || holdHistory.back().type == HoldEventType::Addition))
        {
            const double maxTime = holdHistory.back().time + Studio::Editor::MaxTargetHoldDuration.TotalSeconds();
            if (time >= maxTime)
            {
                // Authentic PDAFT: commit EXACTLY 5.0s hold ticks (3000*N) + MAX HOLD BONUS (1500*N),
                // independent of frame delta!
                const i32 tickEarned = HoldScore(maxTime);
                holdHistory.push_back({ HoldEventType::MaxOut, heldTypes, maxTime, std::numeric_limits<std::size_t>::max() });
                const i32 maxBonus = MaxHoldScore();
                completedHoldScore += static_cast<i64>(tickEarned + maxBonus);
                score.totalScore += static_cast<i64>(tickEarned + maxBonus);
                if (activeLongSustain)
                {
                    activeLongSustain = false;
                    EmitSound(SoundEventType::LongEnd, maxTime);
                }
                heldTypes = 0;
                for (auto& held : perTypeHoldBindings) held.clear();
            }
        }
    }

    void PlaySession::Press(InputBinding binding, double time)
    {
        if (binding.types == 0) return;
        if (IsDown(down, binding.id)) return; // IsPressed(..., false), no repeats.
        if (binding.types & TypeFlag(ButtonType::Triangle)) { touchPadTapElapsed[0] = 0.0f; touchPadGlow[0] = 1.0f; }
        if (binding.types & TypeFlag(ButtonType::Square))   { touchPadTapElapsed[1] = 0.0f; touchPadGlow[1] = 1.0f; }
        if (binding.types & TypeFlag(ButtonType::Cross))    { touchPadTapElapsed[2] = 0.0f; touchPadGlow[2] = 1.0f; }
        if (binding.types & TypeFlag(ButtonType::Circle))   { touchPadTapElapsed[3] = 0.0f; touchPadGlow[3] = 1.0f; }
        down.push_back(binding);
        if (autoplay || !playing || fadeOutElapsed >= 0.0f) return;

        // First check if this press pops an active Rush Note!
        bool poppedActiveRush = false;
        for (auto& pair : pairs)
        {
            if (!pair.added) continue;
            for (u8 s = 0; s < pair.targetCount; ++s)
            {
                auto& tg = pair.targets[s];
                if (!tg.game.isRush || !tg.ncRushActive) continue;
                const bool matchRush = IsStar(tg.game.button)
                    ? ((binding.types & (TypeFlag(ButtonType::SlideL) | TypeFlag(ButtonType::SlideR) | TypeFlag(ButtonType::Star))) != 0)
                    : ((binding.types & TypeFlag(tg.game.button)) != 0);
                if (matchRush)
                {
                    ++tg.ncRushHitCount;
                    tg.ncScoreBonus += 30;
                    ncRushBonus += 30;
                    score.totalScore += 30;
                    const f32 balScale = std::clamp(static_cast<f32>(tg.ncRushHitCount) / static_cast<f32>(std::max(1, tg.ncRushMaxHits)), 0.0f, 1.0f);
                    PushRushEffect(tg.game.x, tg.game.y, 0.6f * (1.0f + balScale), false);
                    EmitSound(IsStar(tg.game.button) ? SoundEventType::Star : SoundEventType::RushPop, time);
                    poppedActiveRush = true;
                }
            }
        }
        // Track recent press timestamps per button type for W-Note (double-tap) detection
        std::array<bool, 7> wasDoubleTap {};
        for (u8 bIdx = 0; bIdx < 7; ++bIdx)
        {
            const ButtonFlags bFlag = static_cast<ButtonFlags>(1u << bIdx);
            if (!(binding.types & bFlag)) continue;
            int heldCount = 0;
            for (const auto& d : down)
                if (d.types & bFlag) ++heldCount;
            if (heldCount >= 2 || (ncLastPressId[bIdx] != binding.id && (time - ncLastPressTime[bIdx]) <= 0.08))
                wasDoubleTap[bIdx] = true;
            ncLastPressTime[bIdx] = time;
            ncLastPressId[bIdx] = binding.id;
        }
        const bool isStarDualTap = [&]() {
            const ButtonFlags starMask = TypeFlag(ButtonType::SlideL) | TypeFlag(ButtonType::SlideR) | TypeFlag(ButtonType::Star);
            if (!(binding.types & starMask)) return false;
            int starHeld = 0;
            for (const auto& d : down)
                if (d.types & starMask) ++starHeld;
            if (starHeld >= 2) return true;
            for (int k : { 4, 5, 6 })
                if (ncLastPressId[k] != binding.id && (time - ncLastPressTime[k]) <= 0.08) return true;
            return false;
        }();
        if (poppedActiveRush)
        {
            // Still allow normal note judgment if another note is inside window; skip redundant default button SFX.
        }

        // O(log N) lookup into the active hit window [time - Worst .. time + Sad].
        // Also ensures a slide input isn't blocked by an overlapping unhit button pair (and vice versa).
        const bool touchForgiving = IsTouchForgivingTiming(Settings());
        const double worstWindow = WorstWindowSeconds(touchForgiving);
        const double sadWindow = SadWindowSeconds(touchForgiving);
        const bool inputHasSlide = (binding.types & (TypeFlag(ButtonType::SlideL) | TypeFlag(ButtonType::SlideR) | TypeFlag(ButtonType::Star))) != 0;
        const bool inputHasFace = (binding.types & 0x0Fu) != 0;

        auto firstIt = std::lower_bound(pairs.begin(), pairs.end(), time - worstWindow,
            [](const PlayPair& p, double t) { return p.buttonTime < t; });
        std::size_t pairIndex = pairs.size();
        for (std::size_t i = static_cast<std::size_t>(firstIt - pairs.begin()); i < pairs.size(); ++i)
        {
            auto& pair = pairs[i];
            const double remaining = pair.buttonTime - time;
            if (remaining > sadWindow)
                break;
            if (!pair.added || pair.invalid || AllHit(pair))
                continue;
            if (remaining < -worstWindow)
                continue;

            bool hasCompatibleTarget = false;
            for (std::size_t t = 0; t < pair.targetCount; ++t)
            {
                const auto& tg = pair.targets[t];
                if (tg.hit || tg.timedOut || tg.flags.IsChain || tg.game.isLongEnd) continue;
                const bool targetSlide = IsSlideOrStar(tg.game.button);
                if ((targetSlide && inputHasSlide) || (!targetSlide && inputHasFace))
                {
                    hasCompatibleTarget = true;
                    break;
                }
            }
            if (hasCompatibleTarget)
            {
                pairIndex = i;
                break;
            }
        }

        bool anyHit = false;
        bool customHitSound = false;
        bool armedDoubleNote = false;
        if (pairIndex != pairs.size())
        {
            auto& pair = pairs[pairIndex];
            for (u8 typeIndex = 0; typeIndex < 7; ++typeIndex)
            {
                const auto inputType = static_cast<ButtonType>(typeIndex);
                const auto inputFlag = TypeFlag(inputType);
                if (!(binding.types & inputFlag)) continue;

                const double remaining = pair.buttonTime - time;
                PlayTarget* next = NextTarget(pair, inputType, binding.position);
                if (!next || next->game.isLongEnd) continue;
                if (IsSlideOrStar(next->game.button) != IsSlideOrStar(inputType)) continue;
                if (IsSlide(next->game.button) && !IsStar(next->game.button) && next->game.button != inputType)
                {
                    next->wrongTypeOnTimeout = true;
                    break;
                }

                // New Classics W-Note (Double Note): in Standard/Gamepad/Classic dual-cluster mode,
                // wait for the second simultaneous press of the same button rather than consuming on 1st press
                // (while single-lane Tap Mode allows single-finger playability).
                const bool singleLaneTap = (Settings().tapMode && !Settings().classicControls);
                if ((next->flags.IsDouble || next->game.isDouble) && !singleLaneTap)
                {
                    const bool isTargetStar = IsStar(next->game.button);
                    const bool matchesBtn = isTargetStar ? IsSlideOrStar(inputType) : (next->game.button == inputType);
                    if (matchesBtn)
                    {
                        const bool dualSatisfied = isTargetStar ? isStarDualTap : wasDoubleTap[static_cast<std::size_t>(next->game.button)];
                        if (!dualSatisfied)
                        {
                            // First half of a W-Note press: stay armed for the second button press
                            // without playing a normal Button hit sound over the upcoming W-Note SFX!
                            armedDoubleNote = true;
                            continue;
                        }
                        next->ncDoubleTapped = true;
                    }
                }

                anyHit = true;

                // PlayTestCore.cpp:1210-1236.
                if (!IsSlideOrStar(inputType) && pair.targetCount > 1)
                {
                    bool alreadyHit = false;
                    for (std::size_t i = 0; i < pair.targetCount; ++i)
                    {
                        const auto& target = pair.targets[i];
                        if (target.game.button == inputType && target.hit)
                        {
                            if (i + 1 < pair.targetCount && pair.targets[i + 1].game.button == inputType)
                                alreadyHit = pair.targets[i + 1].hit;
                            else
                                alreadyHit = true;
                        }
                    }
                    if (alreadyHit) continue;
                }

                bool inputMatchesAny = false;
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                    inputMatchesAny |= (pair.targets[i].game.button == inputType) || (IsStar(pair.targets[i].game.button) && IsSlideOrStar(inputType));

                bool matching = inputMatchesAny || next->game.button == inputType || (IsStar(next->game.button) && IsSlideOrStar(inputType));
                if (inputFlag != binding.types &&
                    (PairTypes(pair) & binding.types) != binding.types)
                {
                    inputMatchesAny = false;
                    matching = false;
                }

                if (matching && (next->flags.IsLong || next->game.isLong))
                {
                    if (!next->game.isLongEnd)
                    {
                        EmitSound(SoundEventType::LongStart, time);
                        activeLongSustain = true;
                        next->ncLongHolding = true;
                        next->ncLongBindingId = binding.id;
                    }
                    customHitSound = true;
                }
                else if (matching && (next->flags.IsRush || next->game.isRush))
                {
                    next->ncRushActive = true;
                    next->ncRushRemaining = next->game.longDurationSeconds > 0.05 ? next->game.longDurationSeconds : 1.25;
                    next->ncRushMaxHits = std::max(5, static_cast<i32>(std::ceil(next->ncRushRemaining * 10.0)));
                    next->ncRushHitCount = 0;
                    next->ncRushElapsed = 0.0;
                    next->ncScoreBonus = 0;
                    EmitSound(IsStar(next->game.button) ? SoundEventType::Star : SoundEventType::Button, time);
                    EmitSound(SoundEventType::RushStart, time);
                    if (IsStar(next->game.button)) lastSlideAction = wallTime;
                    customHitSound = true;
                }
                else if (matching && (next->flags.IsLink || next->game.isLink))
                {
                    if (next->game.isLinkStart)
                        EmitSound(SoundEventType::LinkStart, time);
                    EmitSound(SoundEventType::Star, time);
                    if (next->game.isLinkEnd)
                        EmitSound(SoundEventType::LinkEnd, time);
                    lastSlideAction = wallTime;
                    customHitSound = true;
                }
                else if (matching && (next->flags.IsDouble || next->game.isDouble))
                {
                    EmitSound(IsStar(next->game.button) ? SoundEventType::StarW : SoundEventType::NormalW, time);
                    if (IsStar(next->game.button)) lastSlideAction = wallTime;
                    customHitSound = true;
                }
                else if (matching && IsStar(next->game.button))
                {
                    if (next->flags.IsChance && (!ncChance.valid || ncChance.FillRate() >= 15))
                        EmitSound(SoundEventType::Chance, time);
                    else
                        EmitSound(SoundEventType::Star, time);
                    lastSlideAction = wallTime;
                    customHitSound = true;
                }
                else if (matching && IsSlide(next->game.button))
                {
                    EmitSound(SoundEventType::Slide, time);
                    lastSlideAction = wallTime;
                    customHitSound = true;
                }

                // Exact PDAFT (or New Classics Star) timing evaluation
                const Hit judgement = EvaluateHit(
                    remaining,
                    IsSlide(next->game.button), matching, touchForgiving, IsStar(next->game.button));
                next->hit = true;
                next->remainingOnHit = remaining;
                next->evaluation = judgement.evaluation;
                next->precision = judgement.precision;

                // Propagate wrong/missed LongStart to its paired LongEnd
                if (!matching && (next->flags.IsLong || next->game.isLong) && !next->game.isLongEnd)
                {
                    next->ncLongHolding = false;
                    if (next->longPartnerPair >= 0 && static_cast<std::size_t>(next->longPartnerPair) < pairs.size())
                        pairs[static_cast<std::size_t>(next->longPartnerPair)].targets[static_cast<std::size_t>(next->longPartnerSub)].ncForceWorst = true;
                }

                // Award New Classics per-note bonuses (Double Tap +200, Link +200/+100)
                if (matching && (judgement.evaluation == Studio::Editor::HitEvaluation::Cool ||
                    judgement.evaluation == Studio::Editor::HitEvaluation::Fine ||
                    judgement.evaluation == Studio::Editor::HitEvaluation::Safe ||
                    judgement.evaluation == Studio::Editor::HitEvaluation::Sad))
                {
                    if ((next->flags.IsDouble || next->game.isDouble) && (next->ncDoubleTapped || singleLaneTap))
                    {
                        next->ncScoreBonus += 200;
                        ncDoubleTapBonus += 200;
                        score.totalScore += 200;
                    }
                    if (next->flags.IsLink || next->game.isLink)
                    {
                        const i32 lBonus = (judgement.evaluation == Studio::Editor::HitEvaluation::Cool) ? 200
                            : (judgement.evaluation == Studio::Editor::HitEvaluation::Fine ? 100 : 0);
                        next->ncScoreBonus += lBonus;
                        ncLinkBonus += lBonus;
                        score.totalScore += lBonus;
                    }
                }

                if (!inputMatchesAny)
                {
                    for (std::size_t i = 0; i < pair.targetCount; ++i)
                    {
                        auto& target = pair.targets[i];
                        if (target.hit && &target != next) continue;
                        target.hit = true;
                        target.remainingOnHit = remaining;
                        target.evaluation = judgement.evaluation;
                        target.precision = judgement.precision;
                        RecordTargetBaseScoreAndLife(target.evaluation, time);
                    }
                }
                else
                {
                    RecordTargetBaseScoreAndLife(next->evaluation, time);
                }

                if (AllHit(pair))
                {
                    FinalizeEvaluatedPair(pairIndex, time);
                }
                else if (!inputMatchesAny || !judgement.successful)
                {
                    score.comboCount = 0;
                }

                if (inputMatchesAny)
                {
                    if (AllHit(pair)) ProcessHoldForPair(pairIndex, time);
                    if (next->flags.IsHold)
                        perTypeHoldBindings[static_cast<std::size_t>(next->game.button)].push_back(binding.id);
                }
                else if (heldTypes & binding.types)
                {
                    CancelHold(time);
                }
            }
        }

        if (binding.position == SlidePosition::None)
        {
            if (!anyHit)
            {
                for (std::size_t i = 0; i < perTypeHoldBindings.size(); ++i)
                {
                    auto& held = perTypeHoldBindings[i];
                    if (held.empty()) continue;
                    if (binding.types & (1u << i))
                        if (std::find(held.begin(), held.end(), binding.id) == held.end())
                            held.push_back(binding.id);
                }
            }

            const bool allBindingTypesAreHeldDown = ((heldTypes & binding.types) == binding.types);
            if (!customHitSound && !poppedActiveRush && !armedDoubleNote && (anyHit || !allBindingTypesAreHeldDown))
                EmitSound(SoundEventType::Button, time);
        }
    }

    void PlaySession::Release(int bindingID, double time)
    {
        down.erase(std::remove_if(down.begin(), down.end(),
            [bindingID](const auto& b) { return b.id == bindingID; }), down.end());
        if (!playing || autoplay) return;

        // Check New Classics Long Note release!
        const bool touchForgiving = IsTouchForgivingTiming(Settings());
        const double sadWindow = SadWindowSeconds(touchForgiving);
        const double worstWindow = WorstWindowSeconds(touchForgiving);
        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            auto& pair = pairs[p];
            if (!pair.added) continue;
            for (u8 s = 0; s < pair.targetCount; ++s)
            {
                auto& tg = pair.targets[s];
                if (!tg.game.isLong || tg.game.isLongEnd || !tg.ncLongHolding) continue;
                if (tg.ncLongBindingId != bindingID) continue;

                tg.ncLongHolding = false;
                activeLongSustain = false;
                if (tg.longPartnerPair >= 0 && static_cast<std::size_t>(tg.longPartnerPair) < pairs.size())
                {
                    auto& endPair = pairs[static_cast<std::size_t>(tg.longPartnerPair)];
                    auto& endTg = endPair.targets[static_cast<std::size_t>(tg.longPartnerSub)];
                    if (!endTg.hit && !endTg.timedOut)
                    {
                        const double rem = endPair.buttonTime - time;
                        if (rem >= -worstWindow && rem <= sadWindow)
                        {
                            const Hit j = EvaluateHit(rem, false, true, touchForgiving, IsStar(endTg.game.button));
                            endTg.hit = true;
                            endTg.remainingOnHit = rem;
                            endTg.evaluation = j.evaluation;
                            endTg.precision = j.precision;
                            endTg.ncScoreBonus = tg.ncScoreBonus;
                            EmitSound(SoundEventType::LongEnd, time);
                            RecordTargetBaseScoreAndLife(endTg.evaluation, time);
                            if (AllHit(endPair))
                                FinalizeEvaluatedPair(static_cast<std::size_t>(tg.longPartnerPair), time);
                        }
                        else
                        {
                            // Released too early -> fail the end note
                            endTg.ncForceWorst = true;
                            EmitSound(SoundEventType::LongFail, time);
                        }
                    }
                }
            }
        }

        if (!heldTypes) return;
        for (auto& held : perTypeHoldBindings)
        {
            if (held.empty()) continue;
            held.erase(std::remove_if(held.begin(), held.end(),
                [&](int id) { return !IsDown(down, id); }), held.end());
            if (held.empty())
            {
                CancelHold(time);
                if (!heldTypes) break;
            }
        }
    }

    void PlaySession::UpdateAutoplayInput(double playbackTime, double deltaSeconds)
    {
        // PlayTestCore.cpp:1074-1139.
        const double threshold = deltaSeconds * 0.5;
        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            auto& pair = pairs[p];
            if (!pair.added || pair.invalid || AllHit(pair)) continue;
            if (pair.buttonTime - playbackTime <= threshold)
            {
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                {
                    auto& target = pair.targets[i];
                    if (target.hit || target.flags.IsChain) continue;

                    if (target.flags.IsLong || target.game.isLong)
                    {
                        if (target.game.isLongEnd)
                        {
                            if (target.longPartnerPair >= 0 && static_cast<std::size_t>(target.longPartnerPair) < pairs.size())
                                pairs[static_cast<std::size_t>(target.longPartnerPair)].targets[static_cast<std::size_t>(target.longPartnerSub)].ncLongHolding = false;
                            activeLongSustain = false;
                            EmitSound(SoundEventType::LongEnd, playbackTime);
                        }
                        else
                        {
                            target.ncLongHolding = true;
                            activeLongSustain = true;
                            EmitSound(SoundEventType::LongStart, playbackTime);
                        }
                    }
                    else if (target.flags.IsRush || target.game.isRush)
                    {
                        target.ncRushActive = true;
                        target.ncRushRemaining = target.game.longDurationSeconds > 0.05 ? target.game.longDurationSeconds : 1.25;
                        target.ncRushMaxHits = std::max(5, static_cast<i32>(std::ceil(target.ncRushRemaining * 10.0)));
                        target.ncRushHitCount = 0;
                        target.ncRushElapsed = 0.0;
                        target.ncScoreBonus = 0;
                        EmitSound(IsStar(target.game.button) ? SoundEventType::Star : SoundEventType::Button, playbackTime);
                        EmitSound(SoundEventType::RushStart, playbackTime);
                    }
                    else if (target.flags.IsLink || target.game.isLink)
                    {
                        if (target.game.isLinkStart) EmitSound(SoundEventType::LinkStart, playbackTime);
                        EmitSound(SoundEventType::Star, playbackTime);
                        if (target.game.isLinkEnd) EmitSound(SoundEventType::LinkEnd, playbackTime);
                        ncLinkBonus += 200;
                        score.totalScore += 200;
                    }
                    else if (target.flags.IsDouble || target.game.isDouble)
                    {
                        EmitSound(IsStar(target.game.button) ? SoundEventType::StarW : SoundEventType::NormalW, playbackTime);
                        ncDoubleTapBonus += 200;
                        score.totalScore += 200;
                    }
                    else if (IsStar(target.game.button))
                    {
                        if (target.flags.IsChance && (!ncChance.valid || ncChance.FillRate() >= 15))
                            EmitSound(SoundEventType::Chance, playbackTime);
                        else
                            EmitSound(SoundEventType::Star, playbackTime);
                    }
                    else if (IsSlide(target.game.button))
                        EmitSound(SoundEventType::Slide, playbackTime);
                    else
                        EmitSound(SoundEventType::Button, playbackTime);
                    if (target.game.button == ButtonType::Triangle) { touchPadTapElapsed[0] = 0.0f; touchPadGlow[0] = 1.0f; }
                    else if (target.game.button == ButtonType::Square) { touchPadTapElapsed[1] = 0.0f; touchPadGlow[1] = 1.0f; }
                    else if (target.game.button == ButtonType::Cross) { touchPadTapElapsed[2] = 0.0f; touchPadGlow[2] = 1.0f; }
                    else if (target.game.button == ButtonType::Circle) { touchPadTapElapsed[3] = 0.0f; touchPadGlow[3] = 1.0f; }
                    target.remainingOnHit = 0.0;
                    target.hit = true;
                    target.evaluation = Studio::Editor::HitEvaluation::Cool;
                    target.precision = Studio::Editor::HitPrecision::Just;
                    RecordTargetBaseScoreAndLife(target.evaluation, playbackTime);

                    if (AllHit(pair))
                    {
                        FinalizeEvaluatedPair(p, playbackTime);
                        ProcessHoldForPair(p, playbackTime);
                    }
                }
            }
        }

        for (auto& pair : pairs)
        {
            if (!pair.added || pair.invalid || AllHit(pair)) continue;
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                auto& target = pair.targets[i];
                if (!target.flags.IsChain || target.chainHit) continue;
                if (!target.anyChainStartHit)
                {
                    if (pair.buttonTime - playbackTime <= threshold)
                        target.chainHit = true;
                }
                else if ((playbackTime - pair.targetTime) / (pair.buttonTime - pair.targetTime) >=
                         Studio::Editor::HitThreshold::ChainSlidePreHitProgress)
                {
                    target.chainHit = true;
                }
            }
        }
    }

    void PlaySession::UpdateChainSlideDirection(ButtonType direction, f32 strength, double playbackTime, double deltaSeconds)
    {
        const bool recentSlideAction = lastSlideAction >= 0.0 && wallTime - lastSlideAction < 1.0;
        auto& slider = sliderPosition[direction == ButtonType::SlideL ? 0 : 1];
        auto& soundElapsed = sliderSoundElapsed[direction == ButtonType::SlideL ? 0 : 1];

        if (recentSlideAction)
        {
            slider = 0.5f;
        }
        else
        {
            const f32 sign = direction == ButtonType::SlideL ? -1.0f : 1.0f;
            slider = std::clamp(slider + sign * 3.5f * strength * static_cast<f32>(deltaSeconds), 0.0f, 1.0f);
            if (soundElapsed > 0.05)
            {
                const i32 index = std::clamp(static_cast<i32>(std::round(slider * 32.0f)), 0, 31);
                EmitSound(SoundEventType::SliderTouch, playbackTime, SlotOf(direction), index, 0.5f);
                soundElapsed = 0.0;
            }
        }

        // PlayTestCore.cpp:1368-1403.
        for (auto& pair : pairs)
        {
            if (!pair.added || pair.invalid) continue;
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                auto& target = pair.targets[i];
                if (target.flags.IsChain)
                {
                    if (target.game.button != direction && !IsStar(target.game.button)) continue;
                    const double progress = (playbackTime - pair.targetTime) / (pair.buttonTime - pair.targetTime);
                    const double progressThreshold = Studio::Editor::HitThreshold::ChainSlidePreHitProgress / strength;
                    if (progress >= progressThreshold)
                    {
                        target.chainHit = true;
                        if (target.flags.IsChainEnd && !target.hit)
                            return;
                    }
                }
                else if (!target.hit)
                {
                    return;
                }
            }
        }
    }

    void PlaySession::AllocateOnScreenPairs(double playbackTime)
    {
        for (auto& pair : pairs)
            if (!pair.added && pair.targetTime <= playbackTime)
                pair.added = true;
    }

    void PlaySession::EmitSound(SoundEventType type, double time, ChainSoundSlot slot, i32 sliderTouchIndex, f32 volume)
    {
        SoundEvent event {};
        event.type = type;
        event.slot = slot;
        event.sliderTouchIndex = sliderTouchIndex;
        event.volume = volume;
        event.time = time;
        soundEvents.push_back(std::move(event));
    }

    void PlaySession::EmitOneShot(std::string name, double time, f32 volume)
    {
        SoundEvent event {};
        event.type = SoundEventType::OneShot;
        event.volume = volume;
        event.time = time;
        event.oneShotName = std::move(name);
        soundEvents.push_back(std::move(event));
    }

    void PlaySession::BuildFrame(double playbackTime)
    {
        auto& hud = frame.hud;
        hud.songTitle = songTitle;
        hud.difficulty = difficulty;
        hud.playbackTime = playbackTime;
        hud.restartTime = resetPoint;
        hud.duration = chartDuration;
        hud.drawPracticeInfo = false;
        hud.life = score.life;
        hud.maxLife = score.maxLife;
        hud.totalScore = score.totalScore;
        hud.completionPercent = score.completionPercent;
        hud.clearBorderPercent = score.clearBorderPercent;
        hud.greatBorderPercent = score.greatBorderPercent;
        hud.excellentBorderPercent = score.excellentBorderPercent;
        hud.evaluatedPercent = score.evaluatedPercent;
        hud.safetyTimeRemaining = score.safetyTimeRemaining;
        hud.onClearPace = score.onClearPace;
        hud.cannotClear = score.cannotClear;
        hud.lifeBonusLastAmount = score.lifeBonusLastAmount;
        hud.lifeBonusElapsed = score.lifeBonusElapsed;
        hud.failed = score.failed;
        hud.completed = score.completed;
        hud.autoplay = autoplay;
        hud.modifiers = modifiers;
        hud.touchPadTapElapsed = touchPadTapElapsed;
        hud.touchPadGlow = touchPadGlow;
        hud.classicButtonGlow = classicButtonGlow;
        hud.touchPadHeld.fill(false);
        for (const auto& b : down)
        {
            if (b.types & TypeFlag(ButtonType::Triangle)) hud.touchPadHeld[0] = true;
            if (b.types & TypeFlag(ButtonType::Square))   hud.touchPadHeld[1] = true;
            if (b.types & TypeFlag(ButtonType::Cross))    hud.touchPadHeld[2] = true;
            if (b.types & TypeFlag(ButtonType::Circle))   hud.touchPadHeld[3] = true;
        }
        for (const auto& lyr : lyrics)
        {
            if (lyr.first <= playbackTime)
                hud.currentLyric = lyr.second;
            else
                break;
        }

        for (std::size_t p = 0; p < pairs.size(); ++p)
        {
            auto& pair = pairs[p];
            if (!pair.added || pair.invalid) continue;

            const double flyingDiv = modifiers.hiSpeed ? 1.45 : 1.0;
            const double effectiveFlying = std::max(0.05, (pair.buttonTime - pair.targetTime) / flyingDiv);
            const double effectiveTargetTime = pair.buttonTime - effectiveFlying;
            const double elapsed = playbackTime - effectiveTargetTime;
            const double remaining = pair.buttonTime - playbackTime;
            const f32 progressUnbound = static_cast<f32>(
                (effectiveFlying == 0.0) ? 0.0 :
                (playbackTime - effectiveTargetTime) / effectiveFlying);
            const f32 progress = std::clamp(progressUnbound, 0.0f, 1.0f);

            bool keepPairAlive = false;
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                if (pair.targets[i].ncRushActive || pair.targets[i].ncLongHolding)
                    keepPairAlive = true;
            }
            constexpr double maxPostHitAnimationDuration = 2.0;
            if (!keepPairAlive && remaining < -maxPostHitAnimationDuration)
                pair.invalid = true;

            const f32 hitMissProgress = std::clamp(
                ConvertRange(0.0f, static_cast<f32>(-WorstWindowSeconds(IsTouchForgivingTiming(Settings()))),
                             1.0f, 0.0f, static_cast<f32>(remaining)), 0.0f, 1.0f);

            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                auto& target = pair.targets[i];
                const auto slot = SlotOf(target.game.button);

                if (target.flags.IsChain)
                {
                    if (!target.hit && target.chainHit && !target.anyChainFragmentFailed && remaining <= 0.0)
                    {
                        for (std::size_t q = p; q < pairs.size(); ++q)
                        {
                            bool end = false;
                            if (!pairs[q].added) continue;
                            for (std::size_t n = 0; n < pairs[q].targetCount; ++n)
                            {
                                auto& fragment = pairs[q].targets[n];
                                if (fragment.flags.IsChain && fragment.game.button == target.game.button)
                                {
                                    fragment.anyChainHitAttempt = true;
                                    end |= fragment.flags.IsChainEnd;
                                }
                            }
                            if (end) break;
                        }

                        target.hit = true;
                        target.remainingOnHit = 0.0;
                        target.evaluation = Studio::Editor::HitEvaluation::Cool;

                        if (target.flags.IsChainStart)
                        {
                            EmitSound(SoundEventType::ChainStart, playbackTime, slot);
                            score.chainSlideScore = 0;
                            RecordTargetBaseScoreAndLife(target.evaluation, playbackTime);
                            if (AllHit(pair))
                                FinalizeEvaluatedPair(p, playbackTime);
                            for (std::size_t q = p; q < pairs.size(); ++q)
                            {
                                bool end = false;
                                if (!pairs[q].added) continue;
                                for (std::size_t n = 0; n < pairs[q].targetCount; ++n)
                                {
                                    auto& fragment = pairs[q].targets[n];
                                    if (fragment.flags.IsChain && fragment.game.button == target.game.button)
                                    {
                                        fragment.anyChainStartHit = true;
                                        end |= fragment.flags.IsChainEnd;
                                    }
                                }
                                if (end) break;
                            }
                        }
                        else
                        {
                            if (target.flags.IsChainEnd)
                            {
                                EmitSound(SoundEventType::ChainFadeOut, playbackTime, slot);
                                EmitSound(SoundEventType::ChainSuccess, playbackTime, slot);
                            }
                            RecordChainFragmentScore(p, true, target.flags.IsChainEnd, playbackTime);
                            lastSlideAction = wallTime;
                        }
                    }

                    if (!target.hit && !target.chainHit &&
                        remaining < -WorstWindowSeconds(IsTouchForgivingTiming(Settings())))
                    {
                        if (!target.anyChainFragmentFailed)
                        {
                            target.causedChainFailure = true;
                            for (std::size_t q = p; q < pairs.size(); ++q)
                            {
                                bool end = false;
                                if (!pairs[q].added) continue;
                                for (std::size_t n = 0; n < pairs[q].targetCount; ++n)
                                {
                                    auto& fragment = pairs[q].targets[n];
                                    if (fragment.flags.IsChain && fragment.game.button == target.game.button)
                                    {
                                        fragment.anyChainFragmentFailed = true;
                                        end |= fragment.flags.IsChainEnd;
                                    }
                                }
                                if (end) break;
                            }
                            if (target.anyChainHitAttempt)
                            {
                                EmitSound(SoundEventType::ChainFadeOut, playbackTime, slot);
                                EmitSound(SoundEventType::ChainFailure, playbackTime, slot);
                            }
                            score.chainSlideScore = 0;
                        }

                        target.hit = true;
                        target.remainingOnHit = remaining;
                        target.timedOut = true;
                        target.evaluation = target.wrongTypeOnTimeout ?
                            Studio::Editor::HitEvaluation::WrongCool : Studio::Editor::HitEvaluation::Worst;
                        target.precision = Studio::Editor::HitPrecision::Late;
                        // Authentic PDAFT: missing Chain Start = WORST (breaks combo & drains life).
                        // Dropping a middle/end fragment after hitting Start only forfeits remaining slide points!
                        if (target.flags.IsChainStart)
                        {
                            RecordTargetBaseScoreAndLife(target.evaluation, playbackTime);
                            if (AllHit(pair))
                                FinalizeEvaluatedPair(p, playbackTime);
                            else
                                score.comboCount = 0;
                        }
                        else
                        {
                            RecordChainFragmentScore(p, false, target.flags.IsChainEnd, playbackTime);
                        }
                    }
                }
                else if (!target.hit && (target.ncForceWorst || remaining < -WorstWindowSeconds(IsTouchForgivingTiming(Settings()))))
                {
                    target.hit = true;
                    target.remainingOnHit = remaining;
                    target.timedOut = true;
                    target.evaluation = target.wrongTypeOnTimeout ?
                        Studio::Editor::HitEvaluation::WrongCool : Studio::Editor::HitEvaluation::Worst;
                    target.precision = Studio::Editor::HitPrecision::Late;
                    RecordTargetBaseScoreAndLife(target.evaluation, playbackTime);
                    if (target.game.isLong && !target.game.isLongEnd && target.longPartnerPair >= 0 &&
                        static_cast<std::size_t>(target.longPartnerPair) < pairs.size())
                    {
                        pairs[static_cast<std::size_t>(target.longPartnerPair)].targets[static_cast<std::size_t>(target.longPartnerSub)].ncForceWorst = true;
                    }
                    if (target.game.isLong && target.game.isLongEnd && target.longPartnerPair >= 0 &&
                        static_cast<std::size_t>(target.longPartnerPair) < pairs.size())
                    {
                        auto& stTg = pairs[static_cast<std::size_t>(target.longPartnerPair)].targets[static_cast<std::size_t>(target.longPartnerSub)];
                        if (stTg.ncLongHolding)
                        {
                            stTg.ncLongHolding = false;
                            activeLongSustain = false;
                            EmitSound(SoundEventType::LongFadeOut, playbackTime);
                        }
                    }
                    if (target.game.isLink && target.game.isLinkEnd)
                        EmitSound(SoundEventType::LinkEnd, playbackTime);

                    if (target.wrongTypeOnTimeout && IsSlide(target.game.button))
                        EmitSound(SoundEventType::Slide, playbackTime);

                    if (AllHit(pair))
                    {
                        FinalizeEvaluatedPair(p, playbackTime);
                        ProcessHoldForPair(p, playbackTime);
                    }
                    else
                    {
                        score.comboCount = 0;
                    }
                }

                GameTarget properties = target.game;
                if (target.flags.IsChain && !target.flags.IsChainStart)
                    properties.x += 32.0f * (target.game.button == ButtonType::SlideL ? -1.0f : 1.0f);
                // Touch pads are an input/HUD overlay; they must not compress
                // the authored chart or alter note flight paths.

                const f32 modOpacity = [&]() -> f32
                {
                    f32 op = 1.0f;
                    if (modifiers.hidden)
                        op *= std::clamp(ConvertRange(0.45f, 0.72f, 1.0f, 0.0f, progress), 0.0f, 1.0f);
                    if (modifiers.sudden)
                        op *= std::clamp(ConvertRange(0.45f, 0.72f, 0.0f, 1.0f, progress), 0.0f, 1.0f);
                    return op;
                }();
                const bool visibleWindow = (playbackTime >= effectiveTargetTime);

                // Hide Long Note End target ring while its Start is still unhit at the same position
                // so two clock hands don't overlap; once Start is hit, End's target shows the release timing.
                bool hideLongEndTarget = false;
                if (target.game.isLong && target.game.isLongEnd && target.longPartnerPair >= 0 &&
                    static_cast<std::size_t>(target.longPartnerPair) < pairs.size())
                {
                    const auto& startPair = pairs[static_cast<std::size_t>(target.longPartnerPair)];
                    const auto& startTg = startPair.targets[static_cast<std::size_t>(target.longPartnerSub)];
                    if (!startTg.hit && std::abs(startTg.game.x - properties.x) < 2.0f && std::abs(startTg.game.y - properties.y) < 2.0f)
                        hideLongEndTarget = true;
                }

                if (!target.hit && visibleWindow && !hideLongEndTarget)
                {
                    RenderTargetItem item {};
                    item.target.type = target.game.button;
                    item.target.sync = target.flags.IsSync;
                    item.target.holdText = target.flags.IsHold;
                    item.target.chain = target.flags.IsChain;
                    item.target.chainStart = target.flags.IsChainStart;
                    item.target.chainHit = target.chainHit;
                    item.target.chance = target.flags.IsChance;
                    item.target.isDouble = target.flags.IsDouble || target.game.isDouble;
                    item.target.isLong = target.flags.IsLong || target.game.isLong;
                    item.target.isLongEnd = target.flags.IsLongEnd || target.game.isLongEnd;
                    item.target.isLink = target.flags.IsLink || target.game.isLink;
                    item.target.isLinkStart = target.flags.IsLinkStart || target.game.isLinkStart;
                    item.target.isLinkEnd = target.flags.IsLinkEnd || target.game.isLinkEnd;
                    item.target.isRush = target.flags.IsRush || target.game.isRush;
                    item.target.chanceGold = target.ncChanceStarGold;
                    item.target.x = properties.x;
                    item.target.y = properties.y;
                    item.target.progress = progressUnbound;
                    item.target.scale = hitMissProgress;
                    item.target.opacity = modOpacity;

                    RenderTargetAppear appear {};
                    appear.x = properties.x;
                    appear.y = properties.y;
                    appear.time = elapsed;
                    item.appear = appear;
                    frame.targets.push_back(std::move(item));
                }

                if (target.hit && (!target.timedOut || target.wrongTypeOnTimeout))
                {
                    const double timeOnHit = pair.buttonTime - target.remainingOnHit;
                    RenderTargetHit hitData {};
                    hitData.x = properties.x;
                    hitData.y = properties.y;
                    hitData.time = playbackTime - timeOnHit;
                    if (!target.wrongTypeOnTimeout)
                    {
                        hitData.slideL = target.game.button == ButtonType::SlideL;
                        hitData.slideR = target.game.button == ButtonType::SlideR;
                        hitData.chain = target.flags.IsChain;
                    }
                    hitData.cool = target.evaluation == Studio::Editor::HitEvaluation::Cool;
                    hitData.fine = target.evaluation == Studio::Editor::HitEvaluation::Fine;
                    hitData.safe = target.evaluation == Studio::Editor::HitEvaluation::Safe;
                    hitData.sad = target.evaluation == Studio::Editor::HitEvaluation::Sad;
                    frame.targetHits.push_back(hitData);
                }

                // Emit New Classics Link Star connector lines & traveling star icon
                if (target.game.isLink && visibleWindow && target.linkNextPair >= 0 &&
                    static_cast<std::size_t>(target.linkNextPair) < pairs.size())
                {
                    const auto& nextPair = pairs[static_cast<std::size_t>(target.linkNextPair)];
                    const auto& nextTg = nextPair.targets[static_cast<std::size_t>(target.linkNextSub)];
                    if (nextPair.added && (!nextTg.hit || playbackTime <= nextPair.buttonTime + 0.35))
                    {
                        f32 x0 = properties.x, y0 = properties.y;
                        const f32 x1 = nextTg.game.x, y1 = nextTg.game.y;
                        const bool between = (playbackTime >= pair.buttonTime && playbackTime <= nextPair.buttonTime);
                        if (between && nextPair.buttonTime > pair.buttonTime + 1e-4)
                        {
                            const f32 t = static_cast<f32>(std::clamp((playbackTime - pair.buttonTime) / (nextPair.buttonTime - pair.buttonTime), 0.0, 1.0));
                            x0 = properties.x + (x1 - properties.x) * t;
                            y0 = properties.y + (y1 - properties.y) * t;
                            // Moving link star button travelling from node to node
                            RenderButton linkBtn {};
                            linkBtn.type = ButtonType::Star;
                            linkBtn.isLink = true;
                            linkBtn.isLinkStart = true;
                            linkBtn.shadow = false;
                            linkBtn.x = x0;
                            linkBtn.y = y0;
                            linkBtn.progress = 1.0f;
                            linkBtn.scale = 1.0f;
                            frame.buttons.push_back(linkBtn);
                        }
                        RenderLinkLine line {};
                        line.x0 = x0; line.y0 = y0;
                        line.x1 = x1; line.y1 = y1;
                        line.alpha = nextTg.hit ? std::clamp(static_cast<f32>(1.0 - (playbackTime - nextPair.buttonTime) / 0.35), 0.0f, 1.0f) : 1.0f;
                        line.glow = target.hit && !target.timedOut;
                        frame.linkLines.push_back(line);
                    }
                }

                // Emit New Classics Long Note curved Kiseki ribbon along the note's exact flight trajectory
                if (target.game.isLong && !target.game.isLongEnd && (visibleWindow || target.ncLongHolding) &&
                    target.longPartnerPair >= 0 && static_cast<std::size_t>(target.longPartnerPair) < pairs.size())
                {
                    const auto& endPair = pairs[static_cast<std::size_t>(target.longPartnerPair)];
                    const auto& endTg = endPair.targets[static_cast<std::size_t>(target.longPartnerSub)];
                    if (!endTg.hit && (target.ncLongHolding || !target.hit))
                    {
                        const double endFly = std::max(0.05, (endPair.buttonTime - endPair.targetTime) / flyingDiv);
                        const f32 endProg = static_cast<f32>((playbackTime - (endPair.buttonTime - endFly)) / endFly);
                        const f32 headProg = target.ncLongHolding ? 1.0f : std::clamp(progressUnbound, 0.0f, 1.0f);
                        const f32 tailProg = std::clamp(endProg, 0.0f, headProg);
                        if (headProg > tailProg + 0.001f)
                        {
                            RenderLongRibbon rib {};
                            rib.type = target.game.button;
                            rib.properties = properties;
                            rib.progressHead = headProg;
                            rib.progressTail = tailProg;
                            rib.uvScroll = static_cast<f32>(playbackTime);
                            rib.opacity = target.ncLongHolding ? 1.0f : (hitMissProgress * modOpacity);
                            rib.holding = target.ncLongHolding;
                            frame.longRibbons.push_back(rib);
                        }
                    }
                }

                // Emit active Rush Note balloon overlay
                if (target.game.isRush && target.ncRushActive)
                {
                    RenderRushNote rn {};
                    rn.type = target.game.button;
                    rn.x = properties.x;
                    rn.y = properties.y;
                    rn.hits = target.ncRushHitCount;
                    rn.maxHits = std::max(1, target.ncRushMaxHits);
                    rn.scale = std::clamp(static_cast<f32>(rn.hits) / static_cast<f32>(rn.maxHits), 0.0f, 1.0f);
                    const double totalDur = target.game.longDurationSeconds > 0.05 ? target.game.longDurationSeconds : 1.25;
                    rn.progress = std::clamp(static_cast<f32>(1.0 - target.ncRushRemaining / totalDur), 0.0f, 1.0f);
                    rn.elapsed = target.ncRushElapsed;
                    rn.handProgress = (effectiveFlying > 0.01 && target.ncRushRemaining <= effectiveFlying)
                        ? std::clamp(static_cast<f32>((effectiveFlying - target.ncRushRemaining) / effectiveFlying), 0.0f, 1.0f)
                        : -1.0f;
                    rn.scoreBonus = target.ncScoreBonus;
                    rn.active = true;
                    rn.popped = (rn.hits >= rn.maxHits);
                    frame.rushNotes.push_back(rn);
                }

                if (!target.hit && visibleWindow && !(target.game.isLink && !target.game.isLinkStart))
                {
                    RenderButton button {};
                    button.type = target.game.button;
                    button.sync = target.flags.IsSync;
                    button.chain = target.flags.IsChain;
                    button.chainStart = target.flags.IsChainStart;
                    button.chance = target.flags.IsChance;
                    button.isDouble = target.flags.IsDouble || target.game.isDouble;
                    button.isLong = target.flags.IsLong || target.game.isLong;
                    button.isLongEnd = target.flags.IsLongEnd || target.game.isLongEnd;
                    button.isLink = target.flags.IsLink || target.game.isLink;
                    button.isLinkStart = target.flags.IsLinkStart || target.game.isLinkStart;
                    button.isLinkEnd = target.flags.IsLinkEnd || target.game.isLinkEnd;
                    button.isRush = target.flags.IsRush || target.game.isRush;
                    button.chanceGold = target.ncChanceStarGold;
                    button.shadow = true;
                    ButtonPathPoint(progressUnbound, properties, button.x, button.y);
                    button.progress = progress;
                    button.scale = hitMissProgress;
                    frame.buttons.push_back(button);
                }

                if (!target.flags.IsSync && !target.hit && visibleWindow &&
                    !target.game.isLong && !(target.game.isLink && !target.game.isLinkStart))
                {
                    RenderTrail trail {};
                    trail.type = target.game.button;
                    // Rainbow trails only during an active Console/Mixed Chance Time or on explicit Chance finisher notes;
                    // never trigger randomly on Arcade charts without Chance Time.
                    const bool inConsoleChance = (ncStyle != PlayStyleMode::Arcade) &&
                        (ncChance.active || (ncChance.valid && ncChance.InRange(static_cast<i32>(p))));
                    trail.chance = target.flags.IsChance || inConsoleChance;
                    trail.properties = properties;
                    // TargetRenderHelperEx.cpp:88-102.
                    constexpr f32 trailFactor = 2.55f;
                    const f32 flyDuration = static_cast<f32>(effectiveFlying);
                    const f32 pixelLength = (properties.distance / 1000.0f) *
                        (240.0f / (flyDuration > 0.0f ? flyDuration : 1.0f) * trailFactor);
                    const f32 normalizedLength = properties.distance != 0.0f ? pixelLength / properties.distance : 0.0f;
                    trail.progress = flyDuration * progressUnbound;
                    trail.progressStart = progressUnbound;
                    trail.progressEnd = std::max(0.0f, progressUnbound - normalizedLength);
                    trail.progressMax = std::numeric_limits<f32>::max();
                    trail.opacity = hitMissProgress * modOpacity;
                    frame.trails.push_back(trail);
                }
            }

            if (pair.targetCount > 1)
            {
                bool anyHit = false;
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                    anyHit |= pair.targets[i].hit;

                if (!anyHit)
                {
                    RenderSyncLine line {};
                    line.syncPairCount = pair.targetCount;
                    line.progress = progressUnbound;
                    line.scale = hitMissProgress;
                    line.opacity = hitMissProgress;
                    for (std::size_t i = 0; i < pair.targetCount; ++i)
                    {
                        GameTarget sp = pair.targets[i].game;
                        line.targetX[i] = sp.x;
                        line.targetY[i] = sp.y;
                        ButtonPathPoint(progressUnbound, sp, line.buttonX[i], line.buttonY[i]);
                    }
                    frame.syncLines.push_back(line);
                }
            }
        }

        // DrawScoreText (PlayTestCore.cpp:768-820).
        bool comboDrawn = false, chainDrawn = false;
        for (std::size_t index = pairs.size(); index-- > 0;)
        {
            const auto& pair = pairs[index];
            if (!pair.added) continue;
            if (!AllHit(pair)) continue;

            const PlayTarget* latest = &pair.targets[0];
            for (std::size_t i = 1; i < pair.targetCount; ++i)
                if (pair.targets[i].remainingOnHit < latest->remainingOnHit)
                    latest = &pair.targets[i];

            const double timeOnHit = pair.buttonTime - latest->remainingOnHit;
            const double timeSinceHit = playbackTime - timeOnHit;

            if (latest->flags.IsChain && !latest->flags.IsChainStart && !latest->causedChainFailure)
            {
                if (latest->chainHit && !chainDrawn && score.chainSlideScore > 0)
                {
                    chainDrawn = true;
                    frame.hasChainText = true;
                    frame.chainText.x = pair.centerX;
                    frame.chainText.y = pair.centerY;
                    frame.chainText.time = timeSinceHit;
                    frame.chainText.points = score.chainSlideScore;
                    frame.chainText.max = latest->flags.IsChainEnd;
                }
                continue;
            }

            if (!comboDrawn)
            {
                comboDrawn = true;
                frame.hasComboText = true;
                // TargetPropertyRules.h:45,48.
                frame.comboText.x = std::clamp(pair.centerX, 0.0f, 1920.0f);
                frame.comboText.y = std::clamp(pair.centerY, 232.0f, 1080.0f);
                frame.comboText.time = timeSinceHit;
                frame.comboText.comboCount = score.comboCount;
                frame.comboText.evaluation = latest->evaluation;
                frame.comboText.precision = latest->precision;
            }

            if (comboDrawn && chainDrawn)
                break;
        }

        // DrawBackground hold info (PlayTestCore.cpp:472-546).
        if (!holdHistory.empty())
        {
            const auto valid = std::find_if(holdHistory.rbegin(), holdHistory.rend(), [](const HoldEvent& event)
            {
                return event.type == HoldEventType::Start || event.type == HoldEventType::Addition;
            });
            if (valid != holdHistory.rend())
            {
                frame.holdInfo.active = true;
                frame.holdInfo.maxOut = holdHistory.back().type == HoldEventType::MaxOut;
                frame.holdInfo.canceled = holdHistory.back().type == HoldEventType::Cancel;
                frame.holdInfo.typeAdded = valid->type == HoldEventType::Addition;
                frame.holdInfo.time = playbackTime;
                frame.holdInfo.validEventTime = valid->time;
                frame.holdInfo.lastEventTime = holdHistory.back().time;
                frame.holdInfo.types = valid->types;
                frame.holdInfo.holdScore = HoldScore(playbackTime);
                int count = 0;
                for (u8 bit = 0; bit < 6; ++bit)
                    count += (valid->types & (1u << bit)) != 0;
                frame.holdInfo.maxHoldScore = count * (6000 / 4);
            }
        }
    }

    void PlaySession::Update(double playbackTime, double deltaSeconds)
    {
        frame.ResetForFrame();
        deltaSeconds = std::max(0.0, deltaSeconds);
        wallTime += deltaSeconds;
        std::array<bool, 4> curPadHeld {};
        std::array<bool, 10> curClassicHeld {};
        for (const auto& b : down)
        {
            if (b.types & TypeFlag(ButtonType::Triangle)) curPadHeld[0] = true;
            if (b.types & TypeFlag(ButtonType::Square))   curPadHeld[1] = true;
            if (b.types & TypeFlag(ButtonType::Cross))    curPadHeld[2] = true;
            if (b.types & TypeFlag(ButtonType::Circle))   curPadHeld[3] = true;

            if (b.classicMask != 0)
            {
                for (size_t k = 0; k < 10; ++k)
                    if (b.classicMask & (1u << k)) curClassicHeld[k] = true;
            }
            else if (b.types & 0x0Fu)
            {
                // Map keyboard/gamepad bindings to their own side ONLY (never light both clusters at once!)
                const bool rightSide =
                    (b.id == 101 || b.id == 102 || b.id == 104 || b.id == 105 ||
                     b.id == 107 || b.id == 108 || b.id == 110 || b.id == 111 ||
                     (b.id >= 800 && b.id <= 803) || b.id == 30005);
                if ((b.types & 0x0Fu) == 0x0Fu)
                {
                    curClassicHeld[rightSide ? 9 : 8] = true;
                }
                else
                {
                    const size_t base = rightSide ? 4 : 0;
                    if (b.types & TypeFlag(ButtonType::Triangle)) curClassicHeld[base + 0] = true;
                    if (b.types & TypeFlag(ButtonType::Square))   curClassicHeld[base + 1] = true;
                    if (b.types & TypeFlag(ButtonType::Cross))    curClassicHeld[base + 2] = true;
                    if (b.types & TypeFlag(ButtonType::Circle))   curClassicHeld[base + 3] = true;
                }
            }
        }
        // Instant press response; smooth 0.16s linear release so the renderer can apply
        // a true cubic ease-in-out curve from pressed back to idle without any double-image.
        const f32 releaseStep = static_cast<f32>(deltaSeconds) / 0.16f;
        for (size_t i = 0; i < 4; ++i)
        {
            if (touchPadTapElapsed[i] >= 0.0f)
            {
                touchPadTapElapsed[i] += static_cast<f32>(deltaSeconds);
                if (touchPadTapElapsed[i] > 0.35f) touchPadTapElapsed[i] = -1.0f;
            }
            if (curPadHeld[i])
                touchPadGlow[i] = 1.0f;
            else
                touchPadGlow[i] = std::max(0.0f, touchPadGlow[i] - releaseStep);
        }
        for (size_t k = 0; k < 10; ++k)
        {
            if (curClassicHeld[k])
                classicButtonGlow[k] = 1.0f;
            else
                classicButtonGlow[k] = std::max(0.0f, classicButtonGlow[k] - releaseStep);
        }
        if (chanceSuccessElapsed >= 0.0f) {
            chanceSuccessElapsed += static_cast<f32>(deltaSeconds);
            if (chanceSuccessElapsed > 3.0f) chanceSuccessElapsed = -1.0f;
        }
        for (auto& elapsed : sliderSoundElapsed) elapsed += deltaSeconds;
        // Commands stay queued until the host consumes them with
        // ClearCommands()/gameCommands(), so a restart issued between frames
        // can never be dropped.
        lastPlaybackTime = playbackTime;

        const bool playbackThisFrame = playing;
        if (pausePlaybackLastFrame && !playbackThisFrame) pauseInElapsed = 0.0f;
        if (!pausePlaybackLastFrame && playbackThisFrame) pauseOutElapsed = 0.0f;
        pausePlaybackLastFrame = playbackThisFrame;

        if (heldTypes && !autoplay && playing)
        {
            for (auto& held : perTypeHoldBindings)
            {
                if (held.empty()) continue;
                held.erase(std::remove_if(held.begin(), held.end(),
                    [&](int id) { return !IsDown(down, id); }), held.end());
                if (held.empty())
                {
                    CancelHold(playbackTime);
                    if (!heldTypes) break;
                }
            }
        }

        if (playing)
        {
            if (autoplay)
            {
                UpdateAutoplayInput(playbackTime, deltaSeconds);
            }
            else
            {
                i32 left = 0, right = 0;
                for (const auto& binding : down)
                {
                    left += (binding.types & TypeFlag(ButtonType::SlideL)) != 0;
                    right += (binding.types & TypeFlag(ButtonType::SlideR)) != 0;
                }
                if (left > 0) UpdateChainSlideDirection(ButtonType::SlideL, static_cast<f32>(left), playbackTime, deltaSeconds);
                else sliderPosition[0] = 0.5f;
                if (right > 0) UpdateChainSlideDirection(ButtonType::SlideR, static_cast<f32>(right), playbackTime, deltaSeconds);
                else sliderPosition[1] = 0.5f;
            }
        }

        CheckUpdateHoldStateMaxOut(playbackTime);
        AllocateOnScreenPairs(playbackTime);
        UpdateNewClassicsRuntime(playbackTime, deltaSeconds);
        UpdateCompletionRate(playbackTime);

        // Strictly orient song completion on the real song audio end when audio is loaded.
        // Fall back to chartDuration only in chart-only mode (no song audio).
        const double lastNote = initialPairs.empty() ? chartDuration : initialPairs.back().buttonTime;
        const double finishAt = (songAudioEndTime > 0.0)
            ? songAudioEndTime
            : (chartDuration > 0.0 ? chartDuration : (lastNote + 1.25));
        if (playing && !score.failed && !score.completed && finishAt > 0.0 && playbackTime >= finishAt)
        {
            score.completed = true;
            playing = false;
            endAnimElapsed = 0.0;
            resultCursor = 0;
            commands.push_back({ SessionCommandType::SetSongPlaying, false, playbackTime });
            commands.push_back({ SessionCommandType::SetMoviePlaying, false, playbackTime });
            EmitSound(SoundEventType::ChainFadeOut, playbackTime, ChainSoundSlot::Left);
            EmitSound(SoundEventType::ChainFadeOut, playbackTime, ChainSoundSlot::Right);
            const bool cleared = (score.completionPercent >= score.clearBorderPercent);
            EmitOneShot(cleared ? "se_ft_result_rankgage_up_01" : "se_ft_sys_dialog_open", playbackTime);
        }

        BuildFrame(playbackTime);
        frame.chanceSuccessElapsed = chanceSuccessElapsed;
        // Populate New Classics Tech Zone & Chance Time HUD state
        if (ncActiveTechZone < ncTechZones.size())
        {
            const auto& tz = ncTechZones[ncActiveTechZone];
            frame.techZone.active = tz.started && !tz.ended;
            frame.techZone.failed = tz.failed;
            frame.techZone.completed = tz.completed;
            frame.techZone.remaining = tz.Remaining();
            frame.techZone.total = tz.Total();
        }
        frame.techZone.bannerElapsed = ncTzBannerElapsed;
        frame.techZone.bannerKind = ncTzBannerKind;
        frame.chanceTime.active = ncChance.active;
        frame.chanceTime.successful = ncChance.successful;
        frame.chanceTime.fillRate = ncChance.active ? ncChance.FillRate() : ncChanceDisplayFill;
        frame.chanceTime.activeElapsed = ncChance.activeElapsed;
        frame.chanceTime.slideProgress = ncChanceSlide;
        frame.chanceTime.bannerElapsed = ncCtBannerElapsed;
        frame.chanceTime.bannerKind = ncCtBannerKind;
        frame.rushEffects = ncRushEffects;

        // DrawPauseToggleFade (PlayTestCore.cpp:836-868).
        if (pauseInElapsed >= 0.0f)
        {
            pauseInElapsed += static_cast<f32>(deltaSeconds);
            frame.pauseFadeOpacity = std::clamp(ConvertRange(0.0f, 0.095f, 0.0f, 0.5f, pauseInElapsed), 0.0f, 0.5f);
            if (pauseInElapsed > 0.095f) pauseInElapsed = -1.0f;
        }
        else if (!playing)
        {
            frame.pauseFadeOpacity = 0.5f;
        }
        if (pauseOutElapsed >= 0.0f)
        {
            pauseOutElapsed += static_cast<f32>(deltaSeconds);
            const auto outOpacity = std::clamp(ConvertRange(0.0f, 0.095f, 0.5f, 0.0f, pauseOutElapsed), 0.0f, 0.5f);
            frame.pauseFadeOpacity = 1.0f - (1.0f - frame.pauseFadeOpacity) * (1.0f - outOpacity);
            if (pauseOutElapsed > 0.095f) pauseOutElapsed = -1.0f;
        }

        // DrawOverlayText (PlayTestCore.cpp:871-897).
        frame.paused = !playing;
        frame.autoplay = autoplay;
        if (!playing && !score.failed && !score.completed)
        {
            pauseMenuElapsed += deltaSeconds;
            frame.pauseMenu.active = true;
            frame.pauseMenu.screen = pauseScreen;
            frame.pauseMenu.mainCursor = pauseMainCursor;
            frame.pauseMenu.optionCursor = pauseOptionCursor;
            frame.pauseMenu.animElapsed = pauseMenuElapsed;
            frame.pauseMenu.settings = pauseSettings;
        }
        if (score.failed || score.completed)
        {
            endAnimElapsed += deltaSeconds;
            frame.pauseFadeOpacity = 0.0f;
            frame.resultMenu.active = true;
            frame.resultMenu.failed = score.failed;
            frame.resultMenu.cleared = (!score.failed && score.completionPercent >= score.clearBorderPercent);
            frame.resultMenu.cursor = resultCursor;
            frame.resultMenu.animElapsed = endAnimElapsed;
            frame.resultMenu.songTitle = songTitle;
            frame.resultMenu.difficulty = difficulty;
            frame.resultMenu.pvId = pvId;
            frame.resultMenu.artworkRoot = artworkRoot;
            frame.resultMenu.modifiers = modifiers;
            frame.resultMenu.score = score;
        }

        // DrawFadeInFadeOut (PlayTestCore.cpp:949-970).
        if (fadeInElapsed >= 0.0f)
        {
            fadeInElapsed += static_cast<f32>(deltaSeconds);
            frame.fadeOpacity = ConvertRange(0.0f, 0.75f, 1.0f, 0.0f, fadeInElapsed);
            if (fadeInElapsed > 0.75f) fadeInElapsed = -1.0f;
        }
        if (fadeOutElapsed >= 0.0f)
        {
            fadeOutElapsed += static_cast<f32>(deltaSeconds);
            frame.fadeOpacity = ConvertRange(0.0f, 0.20f, 0.0f, 1.0f, fadeOutElapsed);
            if (fadeOutElapsed > 0.20f)
            {
                exitRequest = fadeOutType;
                fadeOutElapsed = -1.0f;
            }
        }

        frame.comboCount = score.comboCount;
        frame.chainSlideScore = score.chainSlideScore;
        frame.pauseFadeOpacity = std::clamp(frame.pauseFadeOpacity, 0.0f, 1.0f);
        frame.fadeOpacity = std::clamp(frame.fadeOpacity, 0.0f, 1.0f);

        // TargetRenderHelperEx::Flush's four stable target passes.
        if (std::any_of(frame.targets.begin(), frame.targets.end(),
                        [](const auto& item) { return item.target.chain; }))
        {
            const auto order = [](const RenderTargetItem& item)
            {
                return (item.target.chainStart ? 1 : 0) + (item.target.chainHit ? 2 : 0);
            };
            std::stable_sort(frame.targets.begin(), frame.targets.end(),
                [&](const auto& a, const auto& b) { return order(a) < order(b); });
        }
    }
}
