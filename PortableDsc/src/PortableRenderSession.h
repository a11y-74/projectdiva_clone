#pragma once
#include "PlaySession.h"
#include "OptionMenu.h"
#include "GameTheme.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include <functional>
#include <cmath>

namespace Comfy::PortableDsc
{
	struct ArcadeHUDData
	{
		std::string_view SongTitle;
		Studio::Editor::Difficulty Difficulty = Studio::Editor::Difficulty::Extreme;
		TimeSpan PlaybackTime;
		TimeSpan Duration;
		i32 Life = 127;
		i32 MaxLife = 255;
		i64 TotalScore = 0;
		f64 CompletionPercent = 0.0;
		f64 ClearBorderPercent = 70.0;
		f64 GreatBorderPercent = 85.0;
		f64 ExcellentBorderPercent = 95.0;
		f64 EvaluatedPercent = 0.0;
		f64 SafetyTimeRemaining = 0.0;
		bool OnClearPace = true;
		bool CannotClear = false;
		i32 LifeBonusAmount = 0;
		f64 LifeBonusElapsed = -1.0;
		bool Autoplay = false;
		bool ClassicControls = false;
		GameModifiers Modifiers {};
		std::array<bool, 4> TouchPadHeld {};
		std::array<f32, 4> TouchPadTapElapsed { -1.0f, -1.0f, -1.0f, -1.0f };
		std::array<f32, 4> TouchPadGlow { 0.0f, 0.0f, 0.0f, 0.0f };
		std::array<f32, 10> ClassicButtonGlow {};
		f32 TapPadOpacity = 1.0f;
		bool DrawTouchControls = true;
		// Adaptive viewport metrics in stage-proportional units (stage is 1920x1080).
		// ScreenLeft/ScreenRight extend symmetrically beyond [0..1920] on ultrawide
		// phones; TopOffset/BottomOffset extend beyond [0..1080] on 4:3/tall tablets.
		// HUD elements anchor to screen edges without distorting sprite proportions.
		f32 ScreenLeft = 0.0f;
		f32 ScreenRight = 1920.0f;
		f32 TopOffset = 0.0f;
		f32 BottomOffset = 0.0f;
		bool ShowTouchPauseButton = false;
		bool PauseDoubleTapArmed = false;
		UiLanguage Language = UiLanguage::English;
		std::string_view CurrentLyric;
		f32 ChanceTimeSlide = 0.0f;
	};

	enum class FrontendMode : u8 { Title, MainMenu, SongSelect, Options, Loading, Customization, ModuleSelect };

	struct ModuleUiEntry
	{
		i32 id = 0;
		i32 cosId = 1;
		std::string chara;
		std::string name;
	};

	struct ModuleUiSlot
	{
		std::string chara;
		i32 cosId = -1;
		i32 moduleId = -1;
		std::string name;
	};

	struct SongSelectorEntry
	{
		std::string displayTitle;
		i32 difficulty = 0;
		i32 noteCount = 0;
		double durationSeconds = 0.0;
		bool hasOgg = false;
		bool hasVocal = false;
		bool hasMp4 = false;
		i32 pvId = -1; // Original PV identity, not the row index.
		std::string artworkRoot; // Empty = base game; otherwise this song's mod rom.
		std::array<bool, 5> availableDifficulties {};
		std::array<f32, 5> ratings { -1, -1, -1, -1, -1 }; // Unknown is not zero stars.
		bool hasRecord = false;
		i64 bestScore = 0;
		double bestPercent = 0.0;
		i32 clearRank = 0; // 0=none, 1=NotClear, 2=Standard, 3=Great, 4=Excellent, 5=Perfect
		bool isFavorite = false;
	};

	struct RenderFrontendData
	{
		FrontendMode mode = FrontendMode::Title;
		Studio::Editor::GameTheme theme = Studio::Editor::GameTheme::PS4FutureTone;
		UiLanguage language = UiLanguage::English;
		i32 titleCursor = 0;
		i32 mainMenuCursor = 0;
		i32 songCursor = 0;
		i32 optionCursor = OptionMenu::Sound;
        bool rendererOptions = false;
        bool enable3d = true;
        i32 quality3d = 1; // Crisp Balanced default (900p 3D PV)
        i32 textureQuality = 1; // 0=Low(512), 1=Medium(1024), 2=High(2048), 3=Max(4096)
        int videoScaling = 1;
		i32 renderHeight = -1;
		i32 windowHeight = 720;
		std::string optionSlot10Label;
		std::string optionSlot10Value;
		i32 FirstModRow() const { return 0; }
		i32 OptionIndex(i32 row) const { return OptionMenu::For(optionCursor).ids[row]; }
        std::vector<std::string> mountLabels;
		// Direct drag-and-drop Mod Priority UI state (active when optionCursor == OptionMenu::ModsList)
		i32 modDragIndex = -1;
		i32 modDragTarget = -1;
		f32 modDragCursorY = 0.0f;
		f32 modDragGrabOffsetY = 0.0f;
		i32 modScrollOffset = 0;
		i32 modSelectedIndex = 0;
		struct ModListLayout
		{
			static constexpr f32 kLeftX = 110.0f;
			static constexpr f32 kWidth = 960.0f;
			static constexpr f32 kTopY = 176.0f;
			static constexpr f32 kCardH = 74.0f;
			static constexpr f32 kStride = 86.0f;
			static constexpr i32 kVisibleRows = 9;
			static f32 RowCenterY(i32 visibleRow) { return kTopY + static_cast<f32>(visibleRow) * kStride + kCardH * 0.5f; }
			static i32 ClampScroll(i32 scroll, i32 totalCount)
			{
				const i32 maxScroll = std::max<i32>(0, totalCount - kVisibleRows);
				return std::clamp(scroll, 0, maxScroll);
			}
			static i32 TargetIndexForY(f32 worldY, i32 scrollOffset, i32 totalCount)
			{
				if (totalCount <= 0) return -1;
				const i32 rel = static_cast<i32>(std::floor((worldY - kTopY) / kStride));
				return std::clamp(scrollOffset + rel, 0, totalCount - 1);
			}
		};
		i32 customCursor = 0;
        float moduleOffset = 0;
        float customReveal = 1;
        float customFocus[14] = {};
        float fxFocus[3] = {};
        int customPage = 0;
        bool canImportSound = false;
        int soundCategory = 0;
        int soundCursor = 0;
        std::vector<std::string> soundChoices;
        int SoundPageStart() const { return (soundCursor / 7) * 7; }
		i32 sortMode = 0; // 0 = Name, 1 = Difficulty, 2 = Chart
		i32 selectedDifficulty = 3;
		bool autoplay = false;
		bool showDebugOverlay = false;
		GameModifiers modifiers {};
		PauseSettings settings {};
		struct OptionEntry { std::string title, val; };
        OptionEntry OptionAt(int row) const {
            using Studio::Editor::GameTheme;
            constexpr const char* names[] = {"Arcade ver. A", "Arcade ver. B", "Future Tone"};
            constexpr const char* textures[] = {"Low (512)", "Medium (1024)", "High (2048)", "Max (4096)"};
            switch (OptionIndex(row)) {
            case OptionMenu::Sound: return {"Sound Config", ""};
            case OptionMenu::Display: return {"Display Config", ""};
            case OptionMenu::Graphics: return {"Graphic Settings", ""};
            case OptionMenu::Visual: return {"Visual Settings", settings.megaMix ? "Mega Mix" : "Future Tone"};
            case OptionMenu::Mods: return {"Mod Priority", mountLabels.empty() ? "None" : (std::to_string(mountLabels.size()) + " mods")};
            case OptionMenu::ModsList: return {"Mod Priority", ""};
            case OptionMenu::SoundTheme: return {"Sound Theme", names[settings.soundTheme]};
            case OptionMenu::Fullscreen: return {"Fullscreen",settings.fullscreen?"On":"Off"};
            case OptionMenu::AntiAliasing: {
                static constexpr const char* modes[]={"Auto","Off","FXAA","MLAA"};
                return {"3D anti-aliasing",modes[settings.antiAliasing]};
            }
            case OptionMenu::FrameRate: return {"FPS limit", settings.fpsLimit ? std::to_string(settings.fpsLimit) : "Auto"};
            case 0: return {"Texture quality", textures[textureQuality]};
            case 1: return {"Control mode", !settings.tapMode ? "Standard" : settings.classicControls ? "Classic" : "Tap mode"};
            case 2: return {"Menu theme", theme == GameTheme::PS4FutureTone ? "Future Tone" : theme == GameTheme::PS4FutureSound ? "Future Sound" : "Colorful Tone"};
            case 3: return {"BGM volume", std::to_string(settings.bgmVolume) + "%"};
            case 4: return {"Button SFX", std::to_string(settings.buttonVolume) + "%"};
            case 5: return {"System SFX", std::to_string(settings.seVolume) + "%"};
            case 6: return {"Timing offset", std::to_string(settings.timingCommonMs) + " ms"};
            case 7: return {"3D renderer", enable3d ? "On" : "Off"};
            case 8: return {"3D quality", quality3d == 0 ? "Fast" : quality3d == 1 ? "Balanced" : "High"};
            case 9: return {"3D resolution", renderHeight < 0 ? "Auto" : renderHeight ? std::to_string(renderHeight) + "p" : "Native"};
            case 10: return optionSlot10Label.empty() ? OptionEntry{"Window size", windowHeight ? std::to_string(windowHeight*16/9) + " x " + std::to_string(windowHeight) : "Maximized"} : OptionEntry{optionSlot10Label, optionSlot10Value};
            case 11: return {"Video scaling", videoScaling == 0 ? "Fit (16:9)" : videoScaling == 1 ? "Fill" : "Stretch"};
            default: return {};
            }
        }
		std::string hitSoundLabel;
		std::string slideSoundLabel;
		std::string chainSlideSoundLabel;
		char alphabetCategory = '#';
		i32 alphabetGroup = 0; // 0=ALL, 1..10=A/B..1-9, 11=favorites
		bool showAlphabetTabs = false;
		bool selectedFavorite = false;
		double animElapsed = 0.0;
		double selectionElapsed = 0.0;
		i32 selectionDirection = 0;
		bool exiting = false;
		double exitElapsed = 0.0;
		i32 loadingPvId = -1;
		std::string loadingArtworkRoot;
		std::string loadingSongTitle;
        i32 loadingDifficulty = 3;
        std::string alternateSongLabel;
		double loadingProgress = 0.0;
		// Adaptive viewport bounds in stage-proportional coordinates (0..1920, 0..1080).
		f32 viewportLeft = 0.0f;
		f32 viewportRight = 1920.0f;
		f32 viewportTop = 0.0f;
		f32 viewportBottom = 1080.0f;
		bool showMobileNav = false;
		bool modifiersOpen = false;
		f32 modifiersOpenAnim = 0.0f; // 0 = closed, 1 = opened (smoothly animated)
		std::array<bool, 3> availablePlayStyles { true, false, false }; // Arcade, Console, Mixed
		bool playStyleToggleable = false;
		double playStyleElapsed = 1.0;
		bool gamepadActive = false;
		std::vector<SongSelectorEntry> songs;
		// Module Selection state (backed by gm_module_tbl.farc + spr_sel_mdNNNcmn.farc)
		std::vector<ModuleUiEntry> moduleCatalog;
		std::vector<i32> filteredModuleIndices;
		i32 moduleCharaFilter = 0;   // 0=ALL, 1=MIK, 2=RIN, 3=LEN, 4=LUK, 5=KAI, 6=MEI, 7=EXTRA
		i32 modulePerformerSlot = 0; // 0=Vocal 1, 1=Vocal 2, 2=Vocal 3
		i32 moduleCursor = 0;        // 0=Recommended (PV Default), 1..N=filteredModuleIndices[cursor-1]
		i32 modulePerformerCount = 1;
		std::string moduleSongTitle;
		std::array<ModuleUiSlot, 6> selectedModules {};
		std::array<ModuleUiSlot, 6> recommendedModules {};
		std::array<bool, 6> moduleCustomFlags {};
		std::vector<std::string> moduleRomRoots;
	};

	bool ReloadTargetRenderHelperAssets(
		Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer);
	void SetTargetRenderHelperMixMode(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer,
		bool enabled);
	void SetTargetRenderHelperIconStyle(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		NoteIconStyle style);
	void DrawChanceSuccessBanner(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		f32 elapsedSeconds);
	struct AdaptiveViewport;
	void DrawNewClassicsChanceFrame(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		const AdaptiveViewport* vp = nullptr);
	void DrawNewClassicsUnderlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		f32 chartScale,
		f32 inset);
	void DrawNewClassicsOverlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		f32 chartScale,
		f32 inset,
		const AdaptiveViewport* vp = nullptr,
		bool isMixUi = false);
	double GetFrontendExitDuration(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data);
	enum class FrontendHitKind { None, Menu, Song, Difficulty, Option, OptionPage, Sort, Start, AlternateSong, Category, Back, Favorite, CustomOption, ModifiersToggle, ModifierAutoplay, ModifierNoFail, ModuleCard, ModuleCharaTab, ModuleSlotTab, ModuleRow, ModuleScroll, ModuleConfirm, PlayStyle, ModItem, ModScroll };
	struct FrontendHit { FrontendHitKind kind = FrontendHitKind::None; i32 index = -1; i32 direction = 1; };
    // Per-runtime touch state. Keyboard and controller navigation bypass this gate.
    struct MenuTouchState {
        int group=-1;
        float position=0;

        void Update(RenderFrontendData& f, double dt) {
            const float follow=float(1-std::exp(-22*dt));
            const int focus=f.soundCategory?f.soundCursor%7:f.customCursor;
            for(int n=0;n<14;n++)
                f.customFocus[n]+=((f.mode==FrontendMode::Customization && focus==n?1.f:0.f)-f.customFocus[n])*follow;
            for(int n=0;n<3;n++)
                f.fxFocus[n]+=((f.soundCategory==n+1?1.f:0.f)-f.fxFocus[n])*follow;
            if(f.mode!=FrontendMode::ModuleSelect) { group=-1; f.moduleOffset=0; return; }
            const int next=f.moduleCharaFilter+8*f.modulePerformerSlot;
            if(group!=next || std::abs(position-f.moduleCursor)>6) position=float(f.moduleCursor);
            group=next;
            position+=(f.moduleCursor-position)*follow;
            f.moduleOffset=f.moduleCursor-position;
        }

        // Only large menu rows have a separate focus step. Arrows and actions
        // operate immediately, even when another row was previously focused.
        static bool Activate(RenderFrontendData& f, FrontendHit hit) {
            using K=FrontendHitKind;
            int* cursor = nullptr;
            int index = hit.index;
            if (hit.kind == K::Menu) cursor = &f.mainMenuCursor;
            else if (hit.kind == K::Option && (OptionMenu::Group(index) || hit.direction == 0))
                cursor = &f.optionCursor;
            else if (hit.kind == K::CustomOption) {
                if (f.customPage == 0 && (index == 0 || index == 1))
                    cursor = &f.customCursor;
                else if (f.customPage == 1 && index >= 1000) {
                    index -= 1000;
                    if (index >= int(f.soundChoices.size())) return false;
                    cursor = &f.soundCursor;
                } else if (f.customPage == 1 && !f.soundCategory && index >= 30 && index <= 32) {
                    index -= 30;
                    cursor = &f.customCursor;
                } else if (f.customPage == 2 && index >= 0 && index < 14 && hit.direction == 0)
                    cursor = &f.customCursor;
            }
            if (!cursor || *cursor == index) return true;
            *cursor = index;
            f.selectionElapsed=0;
            return false;
        }
    };

	FrontendHit HitTestFrontendUI(const Studio::Editor::TargetRenderHelper& helper,
		const RenderFrontendData& data, vec2 point);

	// Computes full-bleed stage-proportional viewport bounds for any physical framebuffer.
	// Keeps 1:1 sprite aspect ratio; stage [0..1920]x[0..1080] fits inside and extra
	// horizontal (ultrawide phone) or vertical (4:3 tablet) space extends cleanly.
	struct AdaptiveViewport
	{
		f32 left = 0.0f;
		f32 right = 1920.0f;
		f32 top = 0.0f;
		f32 bottom = 1080.0f;
		f32 width() const { return right - left; }
		f32 height() const { return bottom - top; }
		static AdaptiveViewport FromFramebuffer(i32 fbW, i32 fbH)
		{
			AdaptiveViewport v;
			if (fbW <= 0 || fbH <= 0) return v;
			const f32 aspect = static_cast<f32>(fbW) / static_cast<f32>(fbH);
			constexpr f32 baseAspect = 1920.0f / 1080.0f;
			if (aspect >= baseAspect)
			{
				const f32 w = 1080.0f * aspect;
				const f32 extra = (w - 1920.0f) * 0.5f;
				v.left = -extra;
				v.right = 1920.0f + extra;
				v.top = 0.0f;
				v.bottom = 1080.0f;
			}
			else
			{
				const f32 h = 1920.0f / aspect;
				const f32 extra = (h - 1080.0f) * 0.5f;
				v.left = 0.0f;
				v.right = 1920.0f;
				v.top = -extra;
				v.bottom = 1080.0f + extra;
			}
			return v;
		}
	};

	inline bool HitTestTopCenterPauseButton(const AdaptiveViewport& vp, vec2 worldPt)
	{
		const f32 cx = (vp.left + vp.right) * 0.5f;
		return worldPt.x >= (cx - 102.0f) && worldPt.x <= (cx + 102.0f) &&
			worldPt.y >= vp.top && worldPt.y <= (vp.top + 65.0f);
	}

	inline i32 AlphabetGroupForTitle(std::string_view title)
	{
		for (unsigned char ch : title)
		{
			if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 'a' + 'A');
			if (ch >= 'A' && ch <= 'B') return 1;
			if (ch >= 'C' && ch <= 'D') return 2;
			if (ch >= 'E' && ch <= 'H') return 3;
			if (ch >= 'I' && ch <= 'L') return 4;
			if (ch >= 'M' && ch <= 'N') return 5;
			if (ch >= 'O' && ch <= 'R') return 6;
			if (ch == 'S') return 7;
			if (ch == 'T') return 8;
			if (ch >= 'U' && ch <= 'Z') return 9;
			if (ch >= '0' && ch <= '9') return 10;
		}
		return 10;
	}

	// Shared Tap Mode geometry (4 gapless lanes spanning full screen width without
	// stretching icons). Integrated directly into the engine for PC, Android, and iOS.
	struct TapModeLayout
	{
		static constexpr i32 LaneCount = 4;
		f32 left = 0.0f;
		f32 right = 1920.0f;
		f32 laneTopY = 432.0f;    // 40% down the 1080 stage (top of overlap + button lanes)
		f32 overlapBottomY = 594.0f; // 55% down the 1080 stage (bottom of slide-overlap band)
		f32 laneBottomY = 1080.0f;
		f32 padCenterY = 930.0f;
		f32 laneWidth() const { return (right - left) / static_cast<f32>(LaneCount); }
		f32 laneCenterX(i32 lane) const { return left + laneWidth() * (static_cast<f32>(lane) + 0.5f); }
		bool isSlideZone(f32 x, f32 y) const
		{
			return x >= left && x <= right && y < overlapBottomY;
		}
		i32 hitTestLane(f32 x, f32 y) const
		{
			if (y < laneTopY || y > laneBottomY || x < left || x > right) return -1;
			const f32 lw = laneWidth();
			if (lw <= 1.0f) return -1;
			const i32 idx = static_cast<i32>((x - left) / lw);
			return (idx >= 0 && idx < LaneCount) ? idx : -1;
		}
		static TapModeLayout FromViewport(const AdaptiveViewport& vp)
		{
			TapModeLayout t;
			t.left = vp.left;
			t.right = vp.right;
			t.laneTopY = 432.0f;
			t.overlapBottomY = 594.0f;
			t.laneBottomY = vp.bottom;
			t.padCenterY = vp.bottom - 140.0f;
			return t;
		}
	};

	// Shared Classic Gamepad layout (dual diamond clusters + 4 diagonal 2-note combo zones
	// per side + 2 corner QUAD buttons + upper/center-dip slide zone). Proportional across
	// ultrawide phones, 16:9 desktops, and 4:3 tablets.
	struct ClassicGamepadLayout
	{
		struct PadButton { vec2 center; f32 radius; u8 flags; i32 iconIndex; }; // iconIndex: 0..3 single, 4=quad
		struct ComboZone { vec2 center; f32 halfSize; u8 flags; u16 classicMask; };
		struct HitResult { u8 noteFlags = 0; u16 classicMask = 0; };
		std::array<PadButton, 10> buttons {}; // 0..3 left diamond, 4..7 right diamond, 8 left quad, 9 right quad
		std::array<ComboZone, 8> combos {};   // 0..3 left diagonals, 4..7 right diagonals
		f32 slideUpperBottomY = 432.0f;
		f32 centerDipLeftX = 560.0f;
		f32 centerDipRightX = 1360.0f;
		f32 centerDipBottomY = 640.0f;

		bool isSlideZone(f32 x, f32 y) const
		{
			if (y <= slideUpperBottomY) return true;
			return (x >= centerDipLeftX && x <= centerDipRightX && y <= centerDipBottomY);
		}

		// Returns note bitmask (bits 0..3) AND physical button bitmask (bits 0..9) so left & right
		// clusters highlight independently when pressed!
		// Multi-hit combo zones (diagonal 2-note seams & corner QUAD) are ONLY active when
		// allowCombos is true (i.e. when a sync/combo note is currently visible on screen).
		HitResult hitTest(f32 x, f32 y, bool allowCombos = true) const
		{
			// 1. Diagonal combo zones take priority ONLY while combo/sync notes are on screen
			if (allowCombos)
			{
				for (const auto& c : combos)
				{
					if (std::abs(x - c.center.x) <= c.halfSize && std::abs(y - c.center.y) <= c.halfSize)
						return { c.flags, c.classicMask };
				}
			}
			// 2. Main face buttons & (when allowCombos) corner QUAD buttons
			HitResult best {};
			f32 bestD2 = 1e9f;
			for (size_t i = 0; i < buttons.size(); ++i)
			{
				const auto& b = buttons[i];
				if (!allowCombos && b.iconIndex == 4) continue;
				const f32 dx = x - b.center.x;
				const f32 dy = y - b.center.y;
				const f32 d2 = dx * dx + dy * dy;
				const f32 hitR = b.radius * 1.15f;
				if (d2 <= hitR * hitR && d2 < bestD2)
				{
					bestD2 = d2;
					best.noteFlags = b.flags;
					best.classicMask = static_cast<u16>(1u << i);
				}
			}
			return best;
		}

		u8 hitTestFlags(f32 x, f32 y, bool allowCombos = true) const
		{
			return hitTest(x, y, allowCombos).noteFlags;
		}

		static ClassicGamepadLayout FromViewport(const AdaptiveViewport& vp)
		{
			ClassicGamepadLayout g {};
			const f32 s = std::clamp(std::min(vp.width() / 1920.0f, vp.height() / 1080.0f), 0.85f, 1.15f);
			const f32 d = 184.0f * s;      // wider diamond offset for larger, easier-to-hit buttons
			const f32 btnR = 112.0f * s;   // enlarged face button visual/hit radius (+70% touch area!)
			const f32 quadR = 76.0f * s;   // enlarged corner QUAD button radius
			const f32 comboOff = 108.0f * s;
			const f32 comboHalf = 42.0f * s; // tighter multi-hit zones between adjacent buttons
			const vec2 leftC(vp.left + 355.0f * s, vp.bottom - 305.0f * s);
			const vec2 rightC(vp.right - 355.0f * s, vp.bottom - 305.0f * s);

			auto fillCluster = [&](vec2 c, size_t baseBtn, size_t baseCombo)
			{
				// 0=Triangle (top), 1=Square (left), 2=Cross (bottom), 3=Circle (right)
				g.buttons[baseBtn + 0] = { vec2(c.x,     c.y - d), btnR, static_cast<u8>(1u << 0), 0 };
				g.buttons[baseBtn + 1] = { vec2(c.x - d, c.y),     btnR, static_cast<u8>(1u << 1), 1 };
				g.buttons[baseBtn + 2] = { vec2(c.x,     c.y + d), btnR, static_cast<u8>(1u << 2), 2 };
				g.buttons[baseBtn + 3] = { vec2(c.x + d, c.y),     btnR, static_cast<u8>(1u << 3), 3 };

				// 4 diagonal combo zones (blue squares in reference), each lighting ONLY its own side's 2 buttons!
				const u16 bTri = static_cast<u16>(1u << (baseBtn + 0));
				const u16 bSq  = static_cast<u16>(1u << (baseBtn + 1));
				const u16 bCr  = static_cast<u16>(1u << (baseBtn + 2));
				const u16 bCir = static_cast<u16>(1u << (baseBtn + 3));
				g.combos[baseCombo + 0] = { vec2(c.x - comboOff, c.y - comboOff), comboHalf, static_cast<u8>((1u << 0) | (1u << 1)), static_cast<u16>(bTri | bSq) };
				g.combos[baseCombo + 1] = { vec2(c.x + comboOff, c.y - comboOff), comboHalf, static_cast<u8>((1u << 0) | (1u << 3)), static_cast<u16>(bTri | bCir) };
				g.combos[baseCombo + 2] = { vec2(c.x - comboOff, c.y + comboOff), comboHalf, static_cast<u8>((1u << 1) | (1u << 2)), static_cast<u16>(bSq  | bCr) };
				g.combos[baseCombo + 3] = { vec2(c.x + comboOff, c.y + comboOff), comboHalf, static_cast<u8>((1u << 3) | (1u << 2)), static_cast<u16>(bCir | bCr) };
			};
			fillCluster(leftC, 0, 0);
			fillCluster(rightC, 4, 4);
			// Corner QUAD (all 4 notes) buttons matching top-left & top-right small circles
			g.buttons[8] = { vec2(leftC.x - 245.0f * s,  leftC.y - 218.0f * s),  quadR, 0x0Fu, 4 };
			g.buttons[9] = { vec2(rightC.x + 245.0f * s, rightC.y - 218.0f * s), quadR, 0x0Fu, 4 };

			g.slideUpperBottomY = vp.bottom - 565.0f * s;
			g.centerDipLeftX = leftC.x + 265.0f * s;
			g.centerDipRightX = rightC.x - 265.0f * s;
			g.centerDipBottomY = vp.bottom - 260.0f * s;
			return g;
		}
	};

	void DrawTapModeOverlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const AdaptiveViewport& vp,
		const std::array<bool, 4>& lanePressed);

	void DrawGameplayTouchControls(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud);

	void DrawArcadeHUD(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud);

	// Builds the same HUD state RenderPlaySessionFrame uses. Exposed so a host
	// can draw the HUD in a separate pass pinned to the top of the physical
	// screen while the chart stays centred on a 4:3 display.
	ArcadeHUDData MakeArcadeHudData(const PlaySession& session, f32 bottomOffset = 0.0f);
	void RenderArcadeHud(const PlaySession& session, Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper, f32 bottomOffset = 0.0f);

	void DrawPauseMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderPauseMenu& menu);

	// Draws the full-viewport pause fade, Pause Menu, and screen fade strictly on top
	// of gameplay AND HUD/Tap Mode overlays when RenderPlaySessionFrame used drawHud=false.
	void RenderPlaySessionPauseOverlay(
		const PlaySession& session,
		Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		const AdaptiveViewport& vp);

	void DrawResultMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderResultMenu& menu);

	void DrawFrontendUI(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrontendData& data);

	void RenderPlaySessionFrame(
		const PlaySession& session,
		Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		Studio::Editor::TargetRenderHelperEx& renderHelperEx,
		bool drawBackground = false,
		const std::function<void(Render::Renderer2D&)>& drawClassicPads = {},
		f32 virtualWidth = 1920.0f,
		f32 bottomHudOffset = 0.0f,
		bool drawHud = true,
		bool drawPadsForAllControls = false);
}
