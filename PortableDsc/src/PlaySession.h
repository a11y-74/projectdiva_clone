#pragma once
#include "PlayPairs.h"
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace Comfy::PortableDsc
{
    using ButtonFlags = u8;

    struct InputBinding
    {
        int id;                 // Stable identity for this held physical/touch input.
        ButtonFlags types;      // Original ButtonTypeFlags bit positions.
        SlidePosition position = SlidePosition::None;
        u16 classicMask = 0;    // Optional 10-bit mask of physical Classic pads (0..3 left, 4..7 right, 8 L-QUAD, 9 R-QUAD).
    };

    enum class HoldEventType : u8 { Start, Addition, Cancel, MaxOut };

    struct HoldEvent
    {
        HoldEventType type;
        ButtonFlags types;
        double time;
        std::size_t pair;
    };

    enum class PlayScoreField : u8 { Combo, ChainSlide };
    struct PlayScore
    {
        i32 comboCount = 0;
        i32 maxCombo = 0;
        i32 chainSlideScore = 0;
        i32 slideBonusTotal = 0;
        i32 holdBonusTotal = 0;
        i32 lifeBonusTotal = 0;
        i32 coolCount = 0;
        i32 fineCount = 0;
        i32 safeCount = 0;
        i32 sadCount = 0;
        i32 worstCount = 0;
        i32 wrongCount = 0;
        i64 totalScore = 0;
        i32 life = 127;
        i32 maxLife = 255;
        f64 completionPercent = 0.0;
        f64 clearBorderPercent = 70.0;
        f64 greatBorderPercent = 85.0;
        f64 excellentBorderPercent = 95.0;
        f64 evaluatedPercent = 0.0;
        f64 safetyTimeRemaining = 0.0;
        bool onClearPace = true;
        bool cannotClear = false;
        i32 lifeBonusLastAmount = 0;
        double lifeBonusElapsed = -1.0;
        bool failed = false;
        bool completed = false;
    };

    enum class ChainSoundSlot : u8 { Left, Right, Count };

    enum class SoundEventType : u8
    {
        Button,
        Slide,
        ChainStart,
        ChainSuccess,
        ChainFailure,
        ChainFadeOut,
        SliderTouch,
        OneShot,
        Preview, // Replaces the menu preview. Empty name stops it.
    };

    // Every audio trigger from PlayTestCore, in the exact order the source
    // issues it. The backend applies ButtonSoundController.cpp's volume timing.
    struct SoundEvent
    {
        SoundEventType type;
        ChainSoundSlot slot = ChainSoundSlot::Left;
        i32 sliderTouchIndex = 0;
        f32 volume = 1.0f;
        double time = 0.0;          // Playback time when the source issued it.
        std::string oneShotName;    // Only for OneShot.
    };

    enum class SessionCommandType : u8
    {
        ToggleSong,
        SetSongPlaying,
        SeekSong,
        SeekMovie,
        SetMoviePlaying,
    };

    // Host requests produced by pause/restart/practice handling. The platform
    // applies them to its audio / movie clocks before the next Update().
    struct SessionCommand
    {
        SessionCommandType type;
        bool flag = false;
        double time = 0.0;
    };

    enum class PlayExitRequest : u8 { None, ReturnCurrentTime, ReturnPrePlayTest };

    enum class UiLanguage : u8 { English = 0, Japanese = 1, Russian = 2 };
    enum class NoteIconStyle : u8 { PlayStation = 0, SwitchABXY = 1, Arrows = 2, ArrowsColor = 3, Count = 4 };

    enum class TriggerBind : u8
    {
        SlideLeft = 0,
        SlideRight = 1,
        Quad = 2,
        TriSquare = 3,
        TriCircle = 4,
        SquareCross = 5,
        CrossCircle = 6,
        TriCross = 7,
        SquareCircle = 8,
        Triangle = 9,
        Square = 10,
        Cross = 11,
        Circle = 12,
        None = 13,
        Count = 14
    };

    inline const char* TriggerBindLabel(TriggerBind b)
    {
        switch (b)
        {
        case TriggerBind::SlideLeft:    return "Slide left";
        case TriggerBind::SlideRight:   return "Slide right";
        case TriggerBind::Quad:         return "Quad (all 4)";
        case TriggerBind::TriSquare:    return "Tri + sq";
        case TriggerBind::TriCircle:    return "Tri + cir";
        case TriggerBind::SquareCross:  return "Sq + cross";
        case TriggerBind::CrossCircle:  return "Cross + cir";
        case TriggerBind::TriCross:     return "Tri + cross";
        case TriggerBind::SquareCircle: return "Sq + cir";
        case TriggerBind::Triangle:     return "Triangle";
        case TriggerBind::Square:       return "Square";
        case TriggerBind::Cross:        return "Cross";
        case TriggerBind::Circle:       return "Circle";
        case TriggerBind::None:
        default:                        return "Off";
        }
    }

    inline bool ResolveTriggerBind(
        TriggerBind b,
        ButtonFlags& outFlags,
        SlidePosition& outSlide,
        u16& outClassicMask,
        bool rightSide = false)
    {
        outFlags = 0;
        outSlide = SlidePosition::None;
        outClassicMask = 0;
        const int shift = rightSide ? 4 : 0;
        switch (b)
        {
        case TriggerBind::SlideLeft:
            outFlags = static_cast<u8>(1 << 4);
            outSlide = SlidePosition::Left;
            return true;
        case TriggerBind::SlideRight:
            outFlags = static_cast<u8>(1 << 5);
            outSlide = SlidePosition::Right;
            return true;
        case TriggerBind::Quad:
            outFlags = 0x0Fu;
            outClassicMask = static_cast<u16>(rightSide ? (1u << 9) : (1u << 8));
            return true;
        case TriggerBind::TriSquare:
            outFlags = static_cast<u8>((1 << 0) | (1 << 1));
            outClassicMask = static_cast<u16>((1u << (0 + shift)) | (1u << (1 + shift)));
            return true;
        case TriggerBind::TriCircle:
            outFlags = static_cast<u8>((1 << 0) | (1 << 3));
            outClassicMask = static_cast<u16>((1u << (0 + shift)) | (1u << (3 + shift)));
            return true;
        case TriggerBind::SquareCross:
            outFlags = static_cast<u8>((1 << 1) | (1 << 2));
            outClassicMask = static_cast<u16>((1u << (1 + shift)) | (1u << (2 + shift)));
            return true;
        case TriggerBind::CrossCircle:
            outFlags = static_cast<u8>((1 << 2) | (1 << 3));
            outClassicMask = static_cast<u16>((1u << (2 + shift)) | (1u << (3 + shift)));
            return true;
        case TriggerBind::TriCross:
            outFlags = static_cast<u8>((1 << 0) | (1 << 2));
            outClassicMask = static_cast<u16>((1u << (0 + shift)) | (1u << (2 + shift)));
            return true;
        case TriggerBind::SquareCircle:
            outFlags = static_cast<u8>((1 << 1) | (1 << 3));
            outClassicMask = static_cast<u16>((1u << (1 + shift)) | (1u << (3 + shift)));
            return true;
        case TriggerBind::Triangle:
            outFlags = static_cast<u8>(1 << 0);
            outClassicMask = static_cast<u16>(1u << (0 + shift));
            return true;
        case TriggerBind::Square:
            outFlags = static_cast<u8>(1 << 1);
            outClassicMask = static_cast<u16>(1u << (1 + shift));
            return true;
        case TriggerBind::Cross:
            outFlags = static_cast<u8>(1 << 2);
            outClassicMask = static_cast<u16>(1u << (2 + shift));
            return true;
        case TriggerBind::Circle:
            outFlags = static_cast<u8>(1 << 3);
            outClassicMask = static_cast<u16>(1u << (3 + shift));
            return true;
        case TriggerBind::None:
        default:
            return false;
        }
    }

    enum class PauseScreen : u8 { Main, Options };
    enum class PauseMainItem : u8 { Resume, Retry, Option, Exit, Count };
    enum class PauseOptionItem : u8
    {
        BgmVolume,
        ButtonVolume,
        SeVolume,
        Vibration,
        Speaker,
        ClassicControls,
        TimingCommon,
        TimingSong,
        Back,
        Count
    };

    struct PauseSettings
    {
        i32 soundTheme = 0;
        i32 fpsLimit = 0;
        i32 antiAliasing = 0; // Auto, Off, FXAA, MLAA
        bool fullscreen = false;
        inline static constexpr int fpsOptions[] = {0,30,45,60,75,90,120,144,165,240};
        bool megaMix = false;
        i32 bgmVolume = 100;         // 0..100
        i32 buttonVolume = 100;      // 0..100
        i32 hitSoundIndex = 0;
        i32 slideSoundIndex = 0;
        i32 chainSlideSoundIndex = 0;
        NoteIconStyle noteIconStyle = NoteIconStyle::PlayStation;
        i32 seVolume = 100;          // 0..100
        bool vibration = true;
        bool controllerSpeaker = false;
        // Classic presentation: the original circle/cross/square/triangle pad
        // set instead of the Future Tone HUD. There is no touch/tap scheme.
        bool tapMode = true;
        bool classicControls = false;
        i32 tapPadOpacity = 100;     // 0..100 (%)
        UiLanguage language = UiLanguage::English;
        i32 timingCommonMs = 0;      // -50..+50
        i32 timingSongMs = 0;        // -50..+50
        TriggerBind padButtons[8] = {
            TriggerBind::Triangle, TriggerBind::Square, TriggerBind::Cross, TriggerBind::Circle,
            TriggerBind::Triangle, TriggerBind::Square, TriggerBind::Cross, TriggerBind::Circle
        };
        TriggerBind bindL1 = TriggerBind::SlideLeft;
        TriggerBind bindR1 = TriggerBind::SlideRight;
        TriggerBind bindL2 = TriggerBind::Quad;
        TriggerBind bindR2 = TriggerBind::Quad;
    };

    struct GameModifiers
    {
        bool hiSpeed = false;
        bool hidden = false;
        bool sudden = false;
        bool tapMode = true;
        bool noFail = false;
    };

    enum class ResultMenuItem : u8 { Retry, Back, Count };

    struct RenderResultMenu
    {
        bool active = false;
        bool failed = false;
        bool cleared = false;
        i32 cursor = 0;
        double animElapsed = 0.0;
        std::string songTitle;
        i32 difficulty = 0;
        i32 pvId = -1;
        std::string artworkRoot;
        GameModifiers modifiers {};
        PlayScore score {};
    };

    struct RenderPauseMenu
    {
        bool active = false;
        PauseScreen screen = PauseScreen::Main;
        i32 mainCursor = 0;
        i32 optionCursor = 0;
        double animElapsed = 0.0;
        PauseSettings settings {};
    };

    // ---- Render data mirrors TargetRenderHelper's public data structs -------

    struct RenderTarget
    {
        ButtonType type;
        bool sync = false;
        bool holdText = false;
        bool chain = false;
        bool chainStart = false;
        bool chainHit = false;
        bool chance = false;
        f32 x = 0.0f, y = 0.0f;
        f32 progress = 0.0f;
        f32 scale = 1.0f;
        f32 opacity = 1.0f;
    };
    struct RenderTargetAppear
    {
        f32 x = 0.0f, y = 0.0f;
        double time = 0.0;
    };
    struct RenderTargetItem
    {
        RenderTarget target;
        std::optional<RenderTargetAppear> appear;
    };
    struct RenderTargetHit
    {
        f32 x = 0.0f, y = 0.0f;
        double time = 0.0;
        bool slideL = false, slideR = false, chain = false;
        bool cool = false, fine = false, safe = false, sad = false;
    };
    struct RenderButton
    {
        ButtonType type;
        bool sync = false, chain = false, chainStart = false;
        bool shadow = true; // ButtonShadowType::Black in the original game path.
        f32 x = 0.0f, y = 0.0f;
        f32 progress = 0.0f;
        f32 scale = 1.0f;
    };
    struct RenderTrail
    {
        ButtonType type;
        bool chance = false;
        GameTarget properties {};
        f32 progress = 0.0f;
        f32 progressStart = 0.0f, progressEnd = 0.0f, progressMax = 1.0f;
        f32 opacity = 1.0f;
    };
    struct RenderSyncLine
    {
        u32 syncPairCount = 0;
        f32 progress = 0.0f, scale = 1.0f, opacity = 1.0f;
        std::array<f32, 4> targetX {}, targetY {};
        std::array<f32, 4> buttonX {}, buttonY {};
    };
    struct RenderComboText
    {
        f32 x = 0.0f, y = 0.0f;
        double time = 0.0;
        i32 comboCount = 0;
        Studio::Editor::HitEvaluation evaluation = Studio::Editor::HitEvaluation::None;
        Studio::Editor::HitPrecision precision = Studio::Editor::HitPrecision::Just;
    };
    struct RenderChainText
    {
        f32 x = 0.0f, y = 0.0f;
        double time = 0.0;
        i32 points = 0;
        bool max = false;
    };
    struct RenderHoldInfo
    {
        bool active = false;
        bool maxOut = false;
        bool canceled = false;
        bool typeAdded = false;
        double time = 0.0;
        double validEventTime = 0.0;
        double lastEventTime = 0.0;
        ButtonFlags types = 0;
        i32 holdScore = 0;
        i32 maxHoldScore = 0;
    };
    struct RenderHUD
    {
        std::string songTitle;
        i32 difficulty = 0;
        double playbackTime = 0.0;
        double restartTime = 0.0;
        double duration = 0.0;
        bool drawPracticeInfo = false;
        i32 life = 127;
        i32 maxLife = 255;
        i64 totalScore = 0;
        double completionPercent = 0.0;
        double clearBorderPercent = 70.0;
        double greatBorderPercent = 85.0;
        double excellentBorderPercent = 95.0;
        double evaluatedPercent = 0.0;
        double safetyTimeRemaining = 0.0;
        bool onClearPace = true;
        bool cannotClear = false;
        i32 lifeBonusLastAmount = 0;
        double lifeBonusElapsed = -1.0;
        bool failed = false;
        bool completed = false;
        bool autoplay = false;
        GameModifiers modifiers {};
        std::array<bool, 4> touchPadHeld {};
        std::array<f32, 4> touchPadTapElapsed { -1.0f, -1.0f, -1.0f, -1.0f };
        std::array<f32, 4> touchPadGlow { 0.0f, 0.0f, 0.0f, 0.0f };
        std::array<f32, 10> classicButtonGlow {};
        std::string currentLyric;
    };

    struct RenderFrame
    {
        // Flush order matches TargetRenderHelperEx::Flush:
        // trails, sync lines, button shadows, targets (+appear), target hits,
        // buttons, then HUD / score text / fades drawn by PlayTestCore.
        std::vector<RenderTrail> trails;
        std::vector<RenderSyncLine> syncLines;
        std::vector<RenderButton> buttons;
        std::vector<RenderTargetItem> targets;
        std::vector<RenderTargetHit> targetHits;

        RenderHUD hud;
        f32 chanceSuccessElapsed = -1.0f;
        bool hasComboText = false;
        RenderComboText comboText;
        bool hasChainText = false;
        RenderChainText chainText;
        RenderHoldInfo holdInfo;

        i32 comboCount = 0;
        i32 chainSlideScore = 0;
        bool paused = false;
        bool autoplay = false;
        RenderPauseMenu pauseMenu {};
        RenderResultMenu resultMenu {};
        f32 pauseFadeOpacity = 0.0f; // Black quad before overlay text.
        f32 fadeOpacity = 0.0f;      // Fade-in/out quad drawn last.
        std::string overlayText;     // "PAUSED", "AUTOPLAY" or both, '\n' separated.
    };

    // Audio position (minus the chart song offset) is supplied by the platform
    // host. No wall-clock approximation is used for judgement.
    class PlaySession
    {
    public:
        explicit PlaySession(std::vector<PlayPair> pairs,
                             std::string songTitle = {},
                             i32 difficulty = 0,
                             double durationSeconds = 0.0);

        // PlayTestCore::Restart sets the practice reset point and restarts.
        void Restart(double startTime = 0.0);
        void RestartFromResetPoint();
        void MoveResetPointBackward();
        void MoveResetPointToPlaybackTime();
        void TogglePause();
        void PauseMenuUp();
        void PauseMenuDown();
        void PauseMenuLeft();
        void PauseMenuRight();
        void PauseMenuConfirm();
        void PauseMenuCancel();
        bool ClickPauseMenu(f32 worldX, f32 worldY);
        void ResultMenuUp();
        void ResultMenuDown();
        void ResultMenuConfirm();
        void ResultMenuCancel();
        bool ClickResultMenu(f32 worldX, f32 worldY);
        const PauseSettings& Settings() const { return pauseSettings; }
        void SetSettings(const PauseSettings& value) { pauseSettings = value; modifiers.tapMode = value.tapMode; }
        void SetArtworkInfo(i32 songPvId, std::string root = {}) { pvId = songPvId; artworkRoot = std::move(root); }
        void SetModifiers(const GameModifiers& value) { modifiers = value; pauseSettings.tapMode = value.tapMode; }
        const GameModifiers& Modifiers() const { return modifiers; }
        void SetSongAudioDuration(double endChartTimeSeconds) { songAudioEndTime = endChartTimeSeconds; }
        void SetLyrics(std::vector<std::pair<double, std::string>> timedLyrics) { lyrics = std::move(timedLyrics); }
        // PlayTestCore::FadeOutThenExit.
        void FadeOutThenExit(PlayExitRequest request);

        // Host reports the song voice state; drives pause fade and autoplay.
        void SetPlaying(bool value);
        bool IsPlaying() const { return playing; }

        // deltaSeconds is the real frame delta (Gui::GetIO().DeltaTime in the
        // source) used by the autoplay threshold, slider speed and fades.
        void Update(double playbackTime, double deltaSeconds);

        void Press(InputBinding binding, double playbackTime);
        void Release(int bindingID, double playbackTime);

        void SetAutoplay(bool enabled);
        bool Autoplay() const { return autoplay; }

        const PlayScore& Score() const { return score; }
        i32 HoldScore(double playbackTime) const;
        i32 MaxHoldScore() const;
        const std::vector<PlayPair>& Pairs() const { return pairs; }
        const std::vector<HoldEvent>& HoldHistory() const { return holdHistory; }
        ButtonFlags HeldTypes() const { return heldTypes; }

        // Frame is replaced by Update. Events/commands are retained until
        // consumed: input and transport can arrive between Update calls.
        const RenderFrame& Frame() const { return frame; }
        bool HasActiveComboNoteOnScreen() const
        {
            if (!frame.syncLines.empty()) return true;
            for (const auto& item : frame.targets)
                if (item.target.sync) return true;
            return false;
        }
        const std::vector<SoundEvent>& SoundEvents() const { return soundEvents; }
        std::vector<SoundEvent> TakeSoundEvents()
        {
            std::vector<SoundEvent> result;
            result.swap(soundEvents);
            return result;
        }
        const std::vector<SessionCommand>& Commands() const { return commands; }
        void ClearCommands() { commands.clear(); }

        PlayExitRequest TakeExitRequest();
        double ResetPoint() const { return resetPoint; }
        double PlaybackTime() const { return lastPlaybackTime; }

    private:
        void InitializeChart(double startTime, bool resetScore);
        void RecordEvaluation(Studio::Editor::HitEvaluation evaluation, double playbackTime);
        void UpdateCompletionRate(double playbackTime);
        void AllocateOnScreenPairs(double playbackTime);
        void UpdateAutoplayInput(double playbackTime, double deltaSeconds);
        void UpdateChainSlideDirection(ButtonType direction, f32 strength, double playbackTime, double deltaSeconds);
        void CheckUpdateHoldStateMaxOut(double playbackTime);
        void ProcessHoldForPair(std::size_t pairIndex, double time);
        void CancelHold(double time);
        bool AllHit(const PlayPair& pair) const;
        bool AllPlayerHit(const PlayPair& pair) const;
        void EmitSound(SoundEventType type, double time,
                       ChainSoundSlot slot = ChainSoundSlot::Left,
                       i32 sliderTouchIndex = 0, f32 volume = 1.0f);
        void EmitOneShot(std::string name, double time, f32 volume = 1.0f);
        void BuildFrame(double playbackTime);

        std::vector<PlayPair> initialPairs;
        std::vector<PlayPair> pairs;
        PlayScore score {};
        double referenceNoteScore = 500.0;
        std::vector<double> cumulativeRefScore;
        std::size_t evaluatedTargetCount = 0;
        double evaluatedReferenceScore = 0.0;
        double accumulatedNoteScore = 0.0;
        i64 completedHoldScore = 0;
        double lifeBonusPoints = 0.0;
        double lastLifeBonusTime = -1.0;
        i32 lastLifeBonusAmount = 0;
        ButtonFlags heldTypes = 0;
        std::vector<HoldEvent> holdHistory;
        std::vector<InputBinding> down;
        std::array<std::vector<int>, 6> perTypeHoldBindings;
        double wallTime = 0.0;
        double lastSlideAction = -1.0;
        std::array<float, 2> sliderPosition { 0.5f, 0.5f };
        bool autoplay = false;
        bool playing = true;
        PauseScreen pauseScreen = PauseScreen::Main;
        i32 pauseMainCursor = 0;
        i32 pauseOptionCursor = 0;
        double pauseMenuElapsed = 0.0;
        f32 chanceSuccessElapsed = -1.0f;
        PauseSettings pauseSettings {};
        GameModifiers modifiers {};
        i32 resultCursor = 0;
        double endAnimElapsed = 0.0;
        std::vector<std::pair<double, std::string>> lyrics;

        double resetPoint = 0.0;
        double chartDuration = 60.0;
        double songAudioEndTime = -1.0;
        double lastPlaybackTime = 0.0;
        std::string songTitle;
        i32 difficulty = 0;
        i32 pvId = -1;
        std::string artworkRoot;

        // Presentation state (PlayTestCore.cpp:1480-1530).
        bool pausePlaybackLastFrame = false;
        f32 pauseInElapsed = -1.0f, pauseOutElapsed = -1.0f;
        f32 fadeInElapsed = -1.0f, fadeOutElapsed = -1.0f;
        PlayExitRequest fadeOutType = PlayExitRequest::None;
        PlayExitRequest exitRequest = PlayExitRequest::None;
        std::array<double, 2> sliderSoundElapsed { 0.0, 0.0 };
        std::array<f32, 4> touchPadTapElapsed { -1.0f, -1.0f, -1.0f, -1.0f };
        std::array<f32, 4> touchPadGlow { 0.0f, 0.0f, 0.0f, 0.0f };
        std::array<f32, 10> classicButtonGlow {};

        RenderFrame frame;
        std::vector<SoundEvent> soundEvents;
        std::vector<SessionCommand> commands;
    };
}
