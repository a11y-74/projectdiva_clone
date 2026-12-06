#pragma once
#include "PlaySession.h"
#include "GameTheme.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include <functional>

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
		// Extra vertical room below the 1080 stage on tablets. Bottom HUD
		// elements (energy gauge, percentage digits, touch pads) are shifted
		// down by this amount instead of being stretched.
		f32 BottomOffset = 0.0f;
		// Allow tablet hosts to paint touch pads beneath notes and popups,
		// while keeping the rest of the HUD in a separate top-pinned pass.
		bool PadsOnly = false;
		bool DrawPads = true;
		std::array<bool, 4> TouchPadHeld {};
		std::array<f32, 4> TouchPadTapElapsed { -1.0f, -1.0f, -1.0f, -1.0f };
		UiLanguage Language = UiLanguage::English;
		std::string_view CurrentLyric;
	};

	enum class FrontendMode : u8 { Title, MainMenu, SongSelect, Options, Loading };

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
	};

	struct RenderFrontendData
	{
		FrontendMode mode = FrontendMode::Title;
		Studio::Editor::GameTheme theme = Studio::Editor::GameTheme::PS4FutureTone;
		UiLanguage language = UiLanguage::English;
		i32 titleCursor = 0;
		i32 mainMenuCursor = 0;
		i32 songCursor = 0;
		i32 optionCursor = 0;
		i32 sortMode = 0; // 0 = Name, 1 = Difficulty, 2 = Chart
		i32 selectedDifficulty = 3;
		bool autoplay = false;
		bool showDebugOverlay = false;
		GameModifiers modifiers {};
		PauseSettings settings {};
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
		std::vector<SongSelectorEntry> songs;
	};

	bool ReloadTargetRenderHelperAssets(
		Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer);
	void SetTargetRenderHelperMixMode(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer,
		bool enabled);
	double GetFrontendExitDuration(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data);
	enum class FrontendHitKind { None, Menu, Song, Difficulty, Option, Sort, Start, AlternateSong };
	struct FrontendHit { FrontendHitKind kind = FrontendHitKind::None; i32 index = -1; };
	FrontendHit HitTestFrontendUI(const Studio::Editor::TargetRenderHelper& helper,
		const RenderFrontendData& data, vec2 point);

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
