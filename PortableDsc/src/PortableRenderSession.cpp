#include "PortableRenderSession.h"
#include "UiText.h"
#include "Editor/Chart/TargetPropertyRules.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace Comfy::PortableDsc
{
	namespace
	{
		Studio::Editor::ButtonType ToEditorButtonType(ButtonType t)
		{
			return static_cast<Studio::Editor::ButtonType>(static_cast<u8>(t));
		}

		Studio::Editor::TargetProperties ToEditorProperties(const GameTarget& g)
		{
			Studio::Editor::TargetProperties p {};
			p.Position = vec2(g.x, g.y);
			p.Angle = g.angle;
			p.Frequency = g.frequency;
			p.Amplitude = g.amplitude;
			p.Distance = g.distance;
			return p;
		}
	}

	ArcadeHUDData MakeArcadeHudData(const PlaySession& session, f32 bottomOffset)
	{
		using namespace Studio::Editor;
		const auto& frame = session.Frame();
		ArcadeHUDData hudData {};
		hudData.SongTitle = frame.hud.songTitle;
		hudData.Difficulty = static_cast<Difficulty>(Clamp<i32>(frame.hud.difficulty, 0, static_cast<i32>(Difficulty::Count) - 1));
		hudData.PlaybackTime = TimeSpan::FromSeconds(frame.hud.playbackTime);
		hudData.Duration = TimeSpan::FromSeconds(frame.hud.duration);
		hudData.Life = frame.hud.life;
		hudData.MaxLife = frame.hud.maxLife;
		hudData.TotalScore = frame.hud.totalScore;
		hudData.CompletionPercent = frame.hud.completionPercent;
		hudData.ClearBorderPercent = frame.hud.clearBorderPercent;
		hudData.GreatBorderPercent = frame.hud.greatBorderPercent;
		hudData.ExcellentBorderPercent = frame.hud.excellentBorderPercent;
		hudData.EvaluatedPercent = frame.hud.evaluatedPercent;
		hudData.SafetyTimeRemaining = frame.hud.safetyTimeRemaining;
		hudData.OnClearPace = frame.hud.onClearPace;
		hudData.CannotClear = frame.hud.cannotClear;
		hudData.LifeBonusAmount = frame.hud.lifeBonusLastAmount;
		hudData.LifeBonusElapsed = frame.hud.lifeBonusElapsed;
		hudData.Autoplay = frame.hud.autoplay;
		hudData.ClassicControls = session.Settings().classicControls;
		hudData.Modifiers = frame.hud.modifiers;
		hudData.TouchPadHeld = frame.hud.touchPadHeld;
		hudData.TouchPadTapElapsed = frame.hud.touchPadTapElapsed;
		hudData.TouchPadGlow = frame.hud.touchPadGlow;
		hudData.ClassicButtonGlow = frame.hud.classicButtonGlow;
		hudData.TapPadOpacity = Clamp(static_cast<f32>(session.Settings().tapPadOpacity) * 0.01f, 0.0f, 1.0f);
		hudData.Language = frame.pauseMenu.settings.language;
		hudData.CurrentLyric = frame.hud.currentLyric;
		hudData.ChanceTimeSlide = frame.chanceTime.slideProgress;
		hudData.BottomOffset = bottomOffset;
		#if defined(_WIN32)
        hudData.ShowTouchPauseButton = false;
#else
        hudData.ShowTouchPauseButton = !frame.pauseMenu.active && !frame.resultMenu.active;
#endif
		return hudData;
	}

	void RenderArcadeHud(const PlaySession& session, Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper, f32 bottomOffset)
	{
		// The host draws this from a second pass with an unshifted camera so
		// the whole HUD stays pinned to the top of the physical screen while
		// the chart/video underneath are vertically centred. Virtual width is
		// always 1920 here, so the original pixel-art HUD is used unchanged.
		const ArcadeHUDData hudData = MakeArcadeHudData(session, bottomOffset);
		DrawArcadeHUD(renderer, renderHelper, hudData);
	}

	void RenderPlaySessionFrame(
		const PlaySession& session,
		Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		Studio::Editor::TargetRenderHelperEx& renderHelperEx,
		bool drawBackground,
		const std::function<void(Render::Renderer2D&)>& drawClassicPads,
		f32 virtualWidth,
		f32 bottomHudOffset,
		bool drawHud,
		bool drawPadsForAllControls)
	{
		using namespace Studio::Editor;
		const auto& frame = session.Frame();
		// Scale chart coordinates, not the sprite quads themselves. The input
		// lane geometry uses the same virtual width.
		const f32 inset = virtualWidth < 1920.0f ? 64.0f : 0.0f;
		const f32 chartScale = (virtualWidth - inset * 2.0f) / 1920.0f;
		auto chartX = [chartScale, inset](f32 x) { return inset + x * chartScale; };

		renderHelper.UpdateAsyncLoading(renderer);
		renderHelper.SetAetSprGetter(renderer);
		const bool useMixUi = frame.hud.modifiers.tapMode || session.Settings().classicControls;
		SetTargetRenderHelperMixMode(renderHelper, renderer, useMixUi);
		SetTargetRenderHelperIconStyle(renderHelper, session.Settings().noteIconStyle);

		// Result screen is a completely separate screen (never an overlay over gameplay video/HUD).
		if (frame.resultMenu.active)
		{
			DrawResultMenu(renderer, renderHelper, frame.resultMenu);
			if (frame.fadeOpacity > 0.0f)
			{
				renderer.Draw(Render::RenderCommand2D(
					vec2(-960.0f, -540.0f), vec2(3840.0f, 2160.0f),
					vec4(0.0f, 0.0f, 0.0f, Clamp(frame.fadeOpacity, 0.0f, 1.0f))));
			}
			return;
		}

		// 1. Background + SyncHoldInfo (PlayTestCore.cpp:474-550)
		if (drawBackground)
		{
			TargetRenderHelper::BackgroundData bg {};
			bg.DrawGrid = true;
			bg.DrawDim = true;
			bg.PlaybackTime = TimeSpan::FromSeconds(frame.hud.playbackTime);
			renderHelper.DrawBackground(renderer, bg);
			// Only draw the dark fallback band below y=1080 when no 3D PV or 2D video is behind it!
			if (bottomHudOffset > 0.0f)
				renderer.Draw(Render::RenderCommand2D(
					vec2(0.0f, 1080.0f), vec2(virtualWidth, bottomHudOffset),
					vec4(0.004f, 0.035f, 0.075f, 1.0f)));
		}

		// Classic pads sit under every flying note and under the pause/result
		// popups. Draw them before queueing targets so the later flush paints
		// notes on top.
		if ((session.Settings().classicControls || drawPadsForAllControls) && drawClassicPads)
			drawClassicPads(renderer);

		if (frame.holdInfo.active)
		{
			const auto markers = renderHelper.GetSyncHoldInfoMarkerData();
			TargetRenderHelper::SyncHoldInfoData syncInfoData {};
			const bool wasAddition = frame.holdInfo.typeAdded;
			const auto markerLoopStart = wasAddition ? markers.LoopStartAdd : markers.LoopStart;
			const auto markerLoopEnd = markers.LoopEnd;
			const auto playbackTime = TimeSpan::FromSeconds(frame.holdInfo.time);
			const auto validTime = TimeSpan::FromSeconds(frame.holdInfo.validEventTime);
			const auto lastTime = TimeSpan::FromSeconds(frame.holdInfo.lastEventTime);

			if (frame.holdInfo.maxOut)
			{
				const auto timeSinceMaxOut = (playbackTime - validTime - MaxTargetHoldDuration);
				const auto loopSpan = (markerLoopEnd - markerLoopStart).TotalSeconds();
				syncInfoData.Time = (timeSinceMaxOut < markers.MaxLoopEnd && loopSpan > 0.0) ?
					markerLoopStart + TimeSpan::FromSeconds(glm::mod((timeSinceMaxOut - markerLoopStart).TotalSeconds(), loopSpan)) :
					markerLoopEnd + (timeSinceMaxOut - markers.MaxLoopEnd);

				TargetRenderHelper::SyncHoldInfoData syncInfoMaxData {};
				syncInfoMaxData.Time = timeSinceMaxOut;
				syncInfoMaxData.HoldScore = frame.holdInfo.maxHoldScore;
				renderHelper.DrawSyncHoldInfoMax(renderer, syncInfoMaxData);
			}
			else if (frame.holdInfo.canceled)
			{
				const auto timeSinceCancel = (playbackTime - lastTime);
				syncInfoData.Time = markerLoopEnd + timeSinceCancel;
			}
			else
			{
				const auto timeSinceUpdate = (playbackTime - validTime);
				const auto loopSpan = (markerLoopEnd - markerLoopStart).TotalSeconds();
				syncInfoData.Time = (timeSinceUpdate > markerLoopStart && loopSpan > 0.0) ?
					markerLoopStart + TimeSpan::FromSeconds(glm::mod((timeSinceUpdate - markerLoopStart).TotalSeconds(), loopSpan)) :
					timeSinceUpdate;
			}

			syncInfoData.TypeFlags = static_cast<ButtonTypeFlags>(frame.holdInfo.types);
			syncInfoData.TypeAdded = wasAddition;
			syncInfoData.HoldScore = frame.holdInfo.holdScore;
			renderHelper.DrawSyncHoldInfo(renderer, syncInfoData);
		}

		// 2. Targets, buttons, trails, sync lines, hits (PlayTestCore.cpp:678-759)
		for (const auto& t : frame.trails)
		{
			auto& out = renderHelperEx.EmplaceButtonTrail();
			out.Type = ToEditorButtonType(t.type);
			out.Chance = t.chance;
			out.Properties = ToEditorProperties(t.properties);
			out.Properties.Position.x = chartX(out.Properties.Position.x);
			out.Properties.Distance *= chartScale;
			out.Properties.Amplitude *= chartScale;
			out.Progress = t.progress;
			out.ProgressStart = t.progressStart;
			out.ProgressEnd = t.progressEnd;
			out.ProgressMax = t.progressMax;
			out.Opacity = t.opacity;
		}

		for (const auto& s : frame.syncLines)
		{
			auto& out = renderHelperEx.EmplaceSyncLine();
			out.SyncPairCount = s.syncPairCount;
			out.Progress = s.progress;
			out.Scale = s.scale;
			out.Opacity = s.opacity;
			for (u32 i = 0; i < s.syncPairCount && i < 4; ++i)
			{
				out.TargetPositions[i] = vec2(chartX(s.targetX[i]), s.targetY[i]);
				out.ButtonPositions[i] = vec2(chartX(s.buttonX[i]), s.buttonY[i]);
			}
		}

		for (const auto& item : frame.targets)
		{
			auto& out = renderHelperEx.EmplaceTarget();
			out.Type = ToEditorButtonType(item.target.type);
			out.NoHand = false;
			out.NoScale = false;
			out.Sync = item.target.sync;
			out.HoldText = item.target.holdText;
			out.Chain = item.target.chain;
			out.ChainStart = item.target.chainStart;
			out.ChainHit = item.target.chainHit;
			out.Chance = item.target.chance;
			out.Double = item.target.isDouble;
			out.Long = item.target.isLong;
			out.Link = item.target.isLink;
			out.Rush = item.target.isRush;
			out.ChanceGold = item.target.chanceGold;
			out.Position = vec2(chartX(item.target.x), item.target.y);
			out.Progress = item.target.progress;
			out.Scale = item.target.scale;
			out.Opacity = item.target.opacity;

			if (item.appear.has_value())
			{
				auto& app = renderHelperEx.EmplaceTargetAppear();
				app.Position = vec2(chartX(item.appear->x), item.appear->y);
				app.Time = TimeSpan::FromSeconds(item.appear->time);
			}
		}

		for (const auto& h : frame.targetHits)
		{
			auto& out = renderHelperEx.EmplaceTargetHit();
			out.Position = vec2(chartX(h.x), h.y);
			out.Time = TimeSpan::FromSeconds(h.time);
			out.SlideL = h.slideL;
			out.SlideR = h.slideR;
			out.Chain = h.chain;
			out.CoolHit = h.cool;
			out.FineHit = h.fine;
			out.SafeHit = h.safe;
			out.SadHit = h.sad;
		}

		for (const auto& b : frame.buttons)
		{
			auto& out = renderHelperEx.EmplaceButton();
			out.Type = ToEditorButtonType(b.type);
			out.Shadow = b.shadow ? TargetRenderHelper::ButtonShadowType::Black : TargetRenderHelper::ButtonShadowType::None;
			out.Sync = b.sync;
			out.Chain = b.chain;
			out.ChainStart = b.chainStart;
			out.Chance = b.chance;
			out.Double = b.isDouble;
			out.Long = b.isLong;
			out.Link = b.isLink;
			out.Rush = b.isRush;
			out.ChanceGold = b.chanceGold;
			out.Position = vec2(chartX(b.x), b.y);
			out.Progress = b.progress;
			out.Scale = b.scale;
		}

		// In Tap Mode the four large pad sprites belong behind the chart,
		// not on top of authored targets/buttons/trails.
		if (!useMixUi)
		{
			DrawNewClassicsUnderlay(renderer, renderHelper, frame, chartScale, inset);
			renderHelperEx.Flush(renderer, renderHelper);
		}

		// 3. Original Arcade / Future Tone HUD (Life, Clear Gauge %, Score, LevelInfo without Practice bar)
		// drawHud=false lets the host draw the HUD in a separate top-pinned pass
		// while this pass keeps the chart/video vertically centred.
		ArcadeHUDData hudData = MakeArcadeHudData(session, bottomHudOffset);
		if (drawHud)
		{
			if (virtualWidth > 1920.0f)
			{
				const f32 extra = (virtualWidth - 1920.0f) * 0.5f;
				hudData.ScreenLeft = -extra;
				hudData.ScreenRight = 1920.0f + extra;
			}
			DrawNewClassicsChanceFrame(renderer, renderHelper, frame);
			DrawArcadeHUD(renderer, renderHelper, hudData);
		}
		if (useMixUi)
		{
			DrawNewClassicsUnderlay(renderer, renderHelper, frame, chartScale, inset);
			renderHelperEx.Flush(renderer, renderHelper);
		}

		// 4. Score text (PlayTestCore.cpp:775-830)
		if (frame.hasChainText)
		{
			TargetRenderHelper::ChainSlidePointTextData slidePointText {};
			slidePointText.Position = vec2(chartX(frame.chainText.x), frame.chainText.y);
			slidePointText.Time = TimeSpan::FromSeconds(frame.chainText.time);
			slidePointText.Points = frame.chainText.points;
			slidePointText.Max = frame.chainText.max;
			renderHelper.DrawChainSlidePointText(renderer, slidePointText);
		}
		if (frame.hasComboText)
		{
			TargetRenderHelper::TargetComboTextData comboTextData {};
			comboTextData.Position = vec2(chartX(frame.comboText.x), frame.comboText.y);
			comboTextData.Time = TimeSpan::FromSeconds(frame.comboText.time);
			comboTextData.ComboCount = frame.comboText.comboCount;
			comboTextData.Evaluation = frame.comboText.evaluation;
			comboTextData.Precision = frame.comboText.precision;
			renderHelper.DrawTargetComboText(renderer, comboTextData);
		}
		if (frame.chanceSuccessElapsed >= 0.0f)
			DrawChanceSuccessBanner(renderer, renderHelper, frame.chanceSuccessElapsed);
		if (drawHud)
			DrawNewClassicsOverlay(renderer, renderHelper, frame, chartScale, inset);

		// 5. Pause toggle fade & Pause Menu (PlayTestCore.cpp:837-869).
		// When drawHud=false the host draws DrawArcadeHUD right after this pass,
		// so the host calls RenderPlaySessionPauseOverlay AFTER DrawArcadeHUD to
		// guarantee the Pause Menu always renders strictly on top of HUD & Tap Mode pads.
		if (drawHud)
		{
			if (frame.pauseFadeOpacity > 0.0f)
			{
				renderer.Draw(Render::RenderCommand2D(
					vec2(0.0f), Rules::PlacementAreaSize,
					vec4(0.0f, 0.0f, 0.0f, Clamp(frame.pauseFadeOpacity, 0.0f, 1.0f))));
			}

			if (frame.pauseMenu.active)
				DrawPauseMenu(renderer, renderHelper, frame.pauseMenu);
		}

		if (frame.resultMenu.active)
			DrawResultMenu(renderer, renderHelper, frame.resultMenu);

		// 6. Overlay text (PlayTestCore.cpp:871-893)
		if (!frame.overlayText.empty())
		{
			renderHelper.WithFont36([&](const Graphics::BitmapFont& font)
			{
				constexpr vec2 rightAlignedTextPosition = vec2(16.0f, 112.0f + 10.0f);
				constexpr f32 textWidth = 180.0f;
				const vec2 textPosition = vec2(Rules::PlacementAreaSize.x - (textWidth + rightAlignedTextPosition.x), rightAlignedTextPosition.y);
				renderer.Font().DrawBorder(font, frame.overlayText, Graphics::Transform2D(textPosition));
			});
		}

		// 7. Fade in/out (PlayTestCore.cpp:949-971)
		if (drawHud && frame.fadeOpacity > 0.0f)
		{
			renderer.Draw(Render::RenderCommand2D(
				vec2(0.0f), Rules::PlacementAreaSize,
				vec4(0.0f, 0.0f, 0.0f, Clamp(frame.fadeOpacity, 0.0f, 1.0f))));
		}
	}

	void RenderPlaySessionPauseOverlay(
		const PlaySession& session,
		Render::Renderer2D& renderer,
		Studio::Editor::TargetRenderHelper& renderHelper,
		const AdaptiveViewport& vp)
	{
		const auto& frame = session.Frame();
		const vec2 fullPos(vp.left - 8.0f, vp.top - 8.0f);
		const vec2 fullSize(vp.width() + 16.0f, vp.height() + 16.0f);

		if (!frame.resultMenu.active && frame.pauseFadeOpacity > 0.0f)
		{
			renderer.Draw(Render::RenderCommand2D(
				fullPos, fullSize,
				vec4(0.0f, 0.0f, 0.0f, Clamp(frame.pauseFadeOpacity, 0.0f, 1.0f))));
		}

		if (frame.pauseMenu.active)
			DrawPauseMenu(renderer, renderHelper, frame.pauseMenu);

		if (frame.fadeOpacity > 0.0f)
		{
			renderer.Draw(Render::RenderCommand2D(
				fullPos, fullSize,
				vec4(0.0f, 0.0f, 0.0f, Clamp(frame.fadeOpacity, 0.0f, 1.0f))));
		}
	}
}
