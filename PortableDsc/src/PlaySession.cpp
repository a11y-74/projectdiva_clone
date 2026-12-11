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
            if (IsSlide(type))
            {
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                {
                    auto& t = pair.targets[i];
                    if (!t.hit && !t.timedOut && !t.flags.IsChain &&
                        t.game.button == type && t.slidePosition == position)
                        return &t;
                }
                for (std::size_t i = 0; i < pair.targetCount; ++i)
                {
                    auto& t = pair.targets[i];
                    if (!t.hit && !t.timedOut && !t.flags.IsChain && t.game.button == type)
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
            const float reverse = 1.0f - progress;
            const float localX = reverse * properties.distance;
            const float localY = std::sin(reverse * 3.14159265358979323846f * frequency) / 12.0f * properties.amplitude;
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
    }

    PlaySession::PlaySession(std::vector<PlayPair> source, std::string title, i32 difficultyValue, double durationSeconds)
        : initialPairs(std::move(source)),
          chartDuration(durationSeconds > 0.0 ? durationSeconds : (initialPairs.empty() ? 60.0 : std::max(60.0, initialPairs.back().buttonTime + 1.5))),
          songTitle(std::move(title)), difficulty(difficultyValue)
    {
        Restart();
    }

    void PlaySession::Restart(double startTime)
    {
        resetPoint = startTime;
        fadeInElapsed = -1.0f;
        RestartFromResetPoint();
    }

    void PlaySession::InitializeChart(double startTime, bool resetScore)
    {
        if (playing)
        {
            EmitSound(SoundEventType::ChainFadeOut, startTime, ChainSoundSlot::Left);
            EmitSound(SoundEventType::ChainFadeOut, startTime, ChainSoundSlot::Right);
        }

        heldTypes = 0;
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
            evaluatedTargetCount = 0;
            completedHoldScore = 0;
            lifeBonusPoints = 0.0;
            lastLifeBonusTime = -1.0;
            lastLifeBonusAmount = 0;
            endAnimElapsed = 0.0;
            resultCursor = 0;

            cumulativeRefScore.clear();
            cumulativeRefScore.push_back(0.0);
            i32 simCombo = 0;
            double refSum = 0.0;
            for (const auto& pair : pairs)
            {
                if (pair.invalid) continue;
                bool hasNonChain = false;
                for (std::size_t t = 0; t < pair.targetCount; ++t)
                {
                    const auto& tg = pair.targets[t];
                    const i64 cb = std::min<i64>(250, (simCombo / 10) * 50);
                    refSum += static_cast<double>(500 + cb);
                    cumulativeRefScore.push_back(refSum);
                    if (tg.flags.IsChain)
                    {
                        if (tg.flags.IsChainStart)
                            ++simCombo;
                    }
                    else
                    {
                        hasNonChain = true;
                    }
                }
                if (hasNonChain)
                    ++simCombo;
            }
            referenceNoteScore = std::max(1.0, cumulativeRefScore.back());
        }
    }

    void PlaySession::RecordEvaluation(Studio::Editor::HitEvaluation evaluation, double playbackTime)
    {
        if (score.failed || score.completed)
            return;
        using Eval = Studio::Editor::HitEvaluation;
        i32 lifeDelta = 0;
        i64 notePts = 0;
        const i64 comboBonus = std::min<i64>(250, (score.comboCount / 10) * 50);

        switch (evaluation)
        {
        case Eval::Cool:
            lifeDelta = 2; notePts = 500 + comboBonus; ++score.coolCount; break;
        case Eval::Fine:
            lifeDelta = 1; notePts = 300 + comboBonus; ++score.fineCount; break;
        case Eval::Safe:
            lifeDelta = 0; notePts = 100; ++score.safeCount; break;
        case Eval::Sad:
            lifeDelta = -10; notePts = 50; ++score.sadCount; break;
        case Eval::Worst:
            lifeDelta = -20; notePts = 0; ++score.worstCount; break;
        case Eval::WrongCool:
        case Eval::AlmostCool:
            lifeDelta = -3; notePts = 250; ++score.wrongCount; break;
        case Eval::WrongFine:
        case Eval::AlmostFine:
            lifeDelta = -6; notePts = 150; ++score.wrongCount; break;
        case Eval::WrongSafe:
        case Eval::AlmostSafe:
            lifeDelta = -9; notePts = 50; ++score.wrongCount; break;
        case Eval::WrongSad:
        case Eval::AlmostSad:
            lifeDelta = -15; notePts = 30; ++score.wrongCount; break;
        default:
            break;
        }

        if (score.life >= score.maxLife && (evaluation == Eval::Cool || evaluation == Eval::Fine))
        {
            lifeBonusPoints += 10.0;
            score.lifeBonusTotal += 10;
            if (lastLifeBonusTime >= 0.0 && std::abs(playbackTime - lastLifeBonusTime) < 0.025)
                lastLifeBonusAmount += 10;
            else
                lastLifeBonusAmount = 10;
            lastLifeBonusTime = playbackTime;
            score.lifeBonusLastAmount = lastLifeBonusAmount;
            score.lifeBonusElapsed = 0.0;
        }

        const bool inSafety = (!autoplay && playbackTime < SafetyDurationForDifficulty(difficulty));
        const i32 minLife = autoplay ? 1 : (inSafety ? kSafetyMinLife : 0);
        score.life = std::clamp(score.life + lifeDelta, minLife, score.maxLife);
        score.totalScore += notePts;
        accumulatedNoteScore += static_cast<double>(notePts);
        ++evaluatedTargetCount;
        if (evaluatedTargetCount < cumulativeRefScore.size())
            evaluatedReferenceScore = cumulativeRefScore[evaluatedTargetCount];
        else
            evaluatedReferenceScore = referenceNoteScore;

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
        score.evaluatedPercent = std::clamp((evaluatedReferenceScore / referenceNoteScore) * 100.0, 0.0, 100.0);
        const double holdDiffMod = (difficulty <= 1) ? 1.0 : (difficulty == 2 ? 0.5 : 0.2);
        const i32 currentHold = static_cast<i32>(completedHoldScore + HoldScore(playbackTime));
        score.holdBonusTotal = currentHold;
        const double totalHold = static_cast<double>(currentHold);
        const double basePct = (accumulatedNoteScore / referenceNoteScore) * 100.0;
        const double holdPct = std::min(5.0, (totalHold * holdDiffMod / referenceNoteScore) * 100.0);
        const double lifePct = std::min(2.0, (lifeBonusPoints / referenceNoteScore) * 100.0);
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
        void AdjustOptionItem(PauseSettings& s, PauseOptionItem item, i32 dir)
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
                // 3-way cycle: 0 = Standard (PS4 FT), 1 = Tap Mode, 2 = Classic Pads
                int mode = !s.tapMode ? 0 : (s.classicControls ? 2 : 1);
                mode = (mode + (dir < 0 ? 2 : 1)) % 3;
                s.tapMode = (mode != 0);
                s.classicControls = (mode == 2);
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
        AdjustOptionItem(pauseSettings, item, -1);
        modifiers.tapMode = pauseSettings.tapMode;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::PauseMenuRight()
    {
        if (playing || score.failed || score.completed || pauseScreen != PauseScreen::Options) return;
        const auto item = static_cast<PauseOptionItem>(pauseOptionCursor);
        if (item == PauseOptionItem::Back) return;
        AdjustOptionItem(pauseSettings, item, 1);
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
                AdjustOptionItem(pauseSettings, item, 1);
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
        const i32 count = score.failed ? 2 : 3;
        resultCursor = (resultCursor - 1 + count) % count;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::ResultMenuDown()
    {
        if (!score.failed && !score.completed) return;
        const i32 count = score.failed ? 2 : 3;
        resultCursor = (resultCursor + 1) % count;
        EmitOneShot("se_ft_sys_select_01", lastPlaybackTime);
    }

    void PlaySession::ResultMenuConfirm()
    {
        if (!score.failed && !score.completed) return;
        if (score.failed)
        {
            if (resultCursor == 0)
            {
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
                Restart(0.0);
            }
            else
            {
                EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
                exitRequest = PlayExitRequest::ReturnCurrentTime;
            }
            return;
        }
        // Clear result: 0 = Next, 1 = Retry, 2 = Back
        EmitOneShot("se_ft_sys_enter_01", lastPlaybackTime);
        if (resultCursor == 0)
            exitRequest = PlayExitRequest::ReturnPrePlayTest;
        else if (resultCursor == 1)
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
        if (score.failed)
        {
            if (std::abs(worldY - 1005.0f) <= 45.0f)
            {
                if (std::abs(worldX - 380.0f) <= 155.0f) { resultCursor = 0; ResultMenuConfirm(); return true; }
                if (std::abs(worldX - 740.0f) <= 155.0f) { resultCursor = 1; ResultMenuConfirm(); return true; }
            }
            if (worldX >= 720.0f && worldX <= 1200.0f)
            {
                if (std::abs(worldY - 480.0f) <= 52.0f) { resultCursor = 0; ResultMenuConfirm(); return true; }
                if (std::abs(worldY - 600.0f) <= 52.0f) { resultCursor = 1; ResultMenuConfirm(); return true; }
            }
            return true;
        }
        if (std::abs(worldY - 1005.0f) <= 45.0f)
        {
            constexpr std::array<f32, 3> btnX = { 260.0f, 570.0f, 880.0f };
            for (i32 i = 0; i < 3; ++i)
            {
                if (std::abs(worldX - btnX[i]) <= 150.0f)
                {
                    resultCursor = i;
                    ResultMenuConfirm();
                    return true;
                }
            }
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
            (holdHistory.back().type == HoldEventType::Start || holdHistory.back().type == HoldEventType::Addition) &&
            time - holdHistory.back().time >= Studio::Editor::MaxTargetHoldDuration.TotalSeconds())
        {
            // Push MaxOut before computing MaxHoldScore() (which inspects holdHistory.back() == MaxOut).
            holdHistory.push_back({ HoldEventType::MaxOut, heldTypes, time, std::numeric_limits<std::size_t>::max() });
            const i32 earned = MaxHoldScore();
            completedHoldScore += earned;
            score.totalScore += earned;
            heldTypes = 0;
            for (auto& held : perTypeHoldBindings) held.clear();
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

        // O(log N) lookup into the active hit window [time - Worst .. time + Sad].
        // Also ensures a slide input isn't blocked by an overlapping unhit button pair (and vice versa).
        const bool touchForgiving = (Settings().tapMode || Settings().classicControls);
        const double worstWindow = WorstWindowSeconds(touchForgiving);
        const double sadWindow = SadWindowSeconds(touchForgiving);
        const bool inputHasSlide = (binding.types & (TypeFlag(ButtonType::SlideL) | TypeFlag(ButtonType::SlideR))) != 0;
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
                if (tg.hit || tg.timedOut || tg.flags.IsChain) continue;
                const bool targetSlide = IsSlide(tg.game.button);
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
        if (pairIndex != pairs.size())
        {
            auto& pair = pairs[pairIndex];
            for (u8 typeIndex = 0; typeIndex < 6; ++typeIndex)
            {
                const auto inputType = static_cast<ButtonType>(typeIndex);
                const auto inputFlag = TypeFlag(inputType);
                if (!(binding.types & inputFlag)) continue;

                const double remaining = pair.buttonTime - time;
                PlayTarget* next = NextTarget(pair, inputType, binding.position);
                if (!next) continue;
                if (IsSlide(next->game.button) != IsSlide(inputType)) continue;
                if (IsSlide(next->game.button) && next->game.button != inputType)
                {
                    next->wrongTypeOnTimeout = true;
                    break;
                }

                anyHit = true;

                // PlayTestCore.cpp:1210-1236.
                if (!IsSlide(inputType) && pair.targetCount > 1)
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
                    inputMatchesAny |= pair.targets[i].game.button == inputType;

                bool matching = inputMatchesAny || next->game.button == inputType;
                if (inputFlag != binding.types &&
                    (PairTypes(pair) & binding.types) != binding.types)
                {
                    inputMatchesAny = false;
                    matching = false;
                }

                if (matching && IsSlide(next->game.button))
                {
                    EmitSound(SoundEventType::Slide, time);
                    lastSlideAction = wallTime;
                }

                // Slightly more forgiving hit windows when playing via touchscreen Tap / Classic Mode.
                const Hit judgement = EvaluateHit(
                    remaining,
                    IsSlide(next->game.button), matching, touchForgiving);
                next->hit = true;
                next->remainingOnHit = remaining;
                next->evaluation = judgement.evaluation;
                next->precision = judgement.precision;

                if (!inputMatchesAny)
                {
                    for (std::size_t i = 0; i < pair.targetCount; ++i)
                    {
                        auto& target = pair.targets[i];
                        target.hit = true;
                        target.remainingOnHit = remaining;
                        target.evaluation = judgement.evaluation;
                        target.precision = judgement.precision;
                        RecordEvaluation(target.evaluation, time);
                    }
                }
                else
                {
                    RecordEvaluation(next->evaluation, time);
                }

                if (inputMatchesAny && judgement.successful)
                {
                    if (AllHit(pair))
                    {
                        ++score.comboCount;
                        score.maxCombo = std::max(score.maxCombo, score.comboCount);
                        if (std::any_of(pair.targets.begin(),
                            pair.targets.begin() + pair.targetCount,
                            [](const auto& t) { return t.flags.IsChance; }))
                        {
                            chanceSuccessElapsed = 0.0f;
                            EmitOneShot("se_ft_game_chance_success_01", time);
                        }
                    }
                }
                else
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
            if (anyHit || !allBindingTypesAreHeldDown)
                EmitSound(SoundEventType::Button, time);
        }
    }

    void PlaySession::Release(int bindingID, double time)
    {
        down.erase(std::remove_if(down.begin(), down.end(),
            [bindingID](const auto& b) { return b.id == bindingID; }), down.end());
        if (!heldTypes || !playing || autoplay) return;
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

                    EmitSound(IsSlide(target.game.button) ? SoundEventType::Slide : SoundEventType::Button, playbackTime);
                    if (target.game.button == ButtonType::Triangle) { touchPadTapElapsed[0] = 0.0f; touchPadGlow[0] = 1.0f; }
                    else if (target.game.button == ButtonType::Square) { touchPadTapElapsed[1] = 0.0f; touchPadGlow[1] = 1.0f; }
                    else if (target.game.button == ButtonType::Cross) { touchPadTapElapsed[2] = 0.0f; touchPadGlow[2] = 1.0f; }
                    else if (target.game.button == ButtonType::Circle) { touchPadTapElapsed[3] = 0.0f; touchPadGlow[3] = 1.0f; }
                    target.remainingOnHit = 0.0;
                    target.hit = true;
                    target.evaluation = Studio::Editor::HitEvaluation::Cool;
                    target.precision = Studio::Editor::HitPrecision::Just;
                    RecordEvaluation(target.evaluation, playbackTime);

                    if (AllHit(pair))
                    {
                        ++score.comboCount;
                        score.maxCombo = std::max(score.maxCombo, score.comboCount);
                        if (std::any_of(pair.targets.begin(),
                            pair.targets.begin() + pair.targetCount,
                            [](const auto& t) { return t.flags.IsChance; }))
                        {
                            chanceSuccessElapsed = 0.0f;
                            EmitOneShot("se_ft_game_chance_success_01", playbackTime);
                        }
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
                    if (target.game.button != direction) continue;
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

            constexpr double maxPostHitAnimationDuration = 2.0;
            if (remaining < -maxPostHitAnimationDuration)
                pair.invalid = true;

            const f32 hitMissProgress = std::clamp(
                ConvertRange(0.0f, static_cast<f32>(-Studio::Editor::HitThreshold::Worst.TotalSeconds()),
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
                        RecordEvaluation(target.evaluation, playbackTime);

                        if (target.flags.IsChainStart)
                        {
                            EmitSound(SoundEventType::ChainStart, playbackTime, slot);
                            ++score.comboCount;
                            score.chainSlideScore = 0;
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
                                score.chainSlideScore += 1000;
                                score.slideBonusTotal += 1000;
                                score.totalScore += 1000;
                            }
                            score.chainSlideScore += 10;
                            score.slideBonusTotal += 10;
                            score.totalScore += 10;
                            lastSlideAction = wallTime;
                        }
                    }

                    if (!target.hit && !target.chainHit &&
                        remaining < -Studio::Editor::HitThreshold::Worst.TotalSeconds())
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
                        RecordEvaluation(target.evaluation, playbackTime);
                        score.comboCount = 0;
                    }
                }
                else if (!target.hit && remaining < -WorstWindowSeconds(Settings().tapMode || Settings().classicControls))
                {
                    target.hit = true;
                    target.remainingOnHit = remaining;
                    target.timedOut = true;
                    target.evaluation = target.wrongTypeOnTimeout ?
                        Studio::Editor::HitEvaluation::WrongCool : Studio::Editor::HitEvaluation::Worst;
                    target.precision = Studio::Editor::HitPrecision::Late;
                    RecordEvaluation(target.evaluation, playbackTime);

                    if (target.wrongTypeOnTimeout && IsSlide(target.game.button))
                        EmitSound(SoundEventType::Slide, playbackTime);

                    if (AllHit(pair))
                        ProcessHoldForPair(p, playbackTime);

                    score.comboCount = 0;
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

                if (!target.hit && visibleWindow)
                {
                    RenderTargetItem item {};
                    item.target.type = target.game.button;
                    item.target.sync = target.flags.IsSync;
                    item.target.holdText = target.flags.IsHold;
                    item.target.chain = target.flags.IsChain;
                    item.target.chainStart = target.flags.IsChainStart;
                    item.target.chainHit = target.chainHit;
                    item.target.chance = target.flags.IsChance;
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

                if (!target.hit && visibleWindow)
                {
                    RenderButton button {};
                    button.type = target.game.button;
                    button.sync = target.flags.IsSync;
                    button.chain = target.flags.IsChain;
                    button.chainStart = target.flags.IsChainStart;
                    button.shadow = true;
                    ButtonPathPoint(progressUnbound, properties, button.x, button.y);
                    button.progress = progress;
                    button.scale = hitMissProgress;
                    frame.buttons.push_back(button);
                }

                if (!target.flags.IsSync && !target.hit && visibleWindow)
                {
                    RenderTrail trail {};
                    trail.type = target.game.button;
                    trail.chance = false;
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
        frame = RenderFrame {};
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
            if (chanceSuccessElapsed > 1.35f) chanceSuccessElapsed = -1.0f;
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
