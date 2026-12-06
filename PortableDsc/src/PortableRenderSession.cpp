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
		hudData.Language = frame.pauseMenu.settings.language;
		hudData.CurrentLyric = frame.hud.currentLyric;
		hudData.BottomOffset = bottomOffset;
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
		bool drawHud)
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
		SetTargetRenderHelperMixMode(renderHelper, renderer, frame.hud.modifiers.tapMode);

		// 1. Background + SyncHoldInfo (PlayTestCore.cpp:474-550)
		if (drawBackground)
		{
			TargetRenderHelper::BackgroundData bg {};
			bg.DrawGrid = true;
			bg.DrawDim = true;
			bg.PlaybackTime = TimeSpan::FromSeconds(frame.hud.playbackTime);
			renderHelper.DrawBackground(renderer, bg);
		}
		// The 4:3 extension below the 1080 stage is a themed band, not a
		// stretched playfield. Bottom HUD elements are anchored inside it.
		if (bottomHudOffset > 0.0f)
			renderer.Draw(Render::RenderCommand2D(
				vec2(0.0f, 1080.0f), vec2(virtualWidth, bottomHudOffset),
				vec4(0.004f, 0.035f, 0.075f, 1.0f)));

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
			out.Position = vec2(chartX(b.x), b.y);
			out.Progress = b.progress;
			out.Scale = b.scale;
		}

		// In Tap Mode the four large pad sprites belong behind the chart,
		// not on top of authored targets/buttons/trails. Input areas do not
		// depend on draw order and remain untouched.
		if (!frame.hud.modifiers.tapMode)
			renderHelperEx.Flush(renderer, renderHelper);

		// 3. Original Arcade / Future Tone HUD (Life, Clear Gauge %, Score, LevelInfo without Practice bar)
		// drawHud=false lets the host draw the HUD in a separate top-pinned pass
		// while this pass keeps the chart/video vertically centred.
		const ArcadeHUDData hudData = MakeArcadeHudData(session, bottomHudOffset);
		if (drawHud)
		{
			if (virtualWidth >= 1919.0f)
				DrawArcadeHUD(renderer, renderHelper, hudData);
			else
			{
				// Tablet HUD: keep text/sprites at their original pixel proportions
				// and anchor the replacement bars to the actual virtual screen.
				const f32 margin = 24.0f;
				const f32 lifeWidth = (virtualWidth - margin * 2.0f) * 0.44f;
				renderer.Draw(Render::RenderCommand2D(
					vec2(margin, 9.0f), vec2(virtualWidth - margin * 2.0f, 115.0f),
					vec4(0.015f, 0.025f, 0.06f, 0.83f)));
				renderer.Draw(Render::RenderCommand2D(
					vec2(margin, 92.0f), vec2(lifeWidth * Clamp(static_cast<f32>(hudData.Life) /
						std::max(1, hudData.MaxLife), 0.0f, 1.0f), 12.0f),
					vec4(0.20f, 0.9f, 0.75f, 0.95f)));
				renderer.Draw(Render::RenderCommand2D(
					vec2(virtualWidth - margin - lifeWidth, 92.0f),
					vec2(lifeWidth * Clamp(static_cast<f32>(hudData.CompletionPercent / 100.0), 0.0f, 1.0f), 12.0f),
					vec4(0.98f, 0.55f, 0.35f, 0.95f)));
				renderHelper.WithFont36([&](const Graphics::BitmapFont& font) {
					char numbers[128];
					std::snprintf(numbers, sizeof(numbers), "SCORE %lld   %.2f%%",
						static_cast<long long>(hudData.TotalScore), hudData.CompletionPercent);
					const std::string title = std::string(hudData.SongTitle).substr(0, 40);
					renderer.Font().DrawBorder(font, title,
						Graphics::Transform2D(vec2(0), vec2(margin, 26), 0, vec2(0.7f), 1));
					renderer.Font().DrawBorder(font, numbers,
						Graphics::Transform2D(vec2(0), vec2(virtualWidth - 420.0f, 26), 0, vec2(0.64f), 1));
				});
			}
		}
		if (frame.hud.modifiers.tapMode)
		{
			// Android's pad art goes here, under the chart's flying notes.
			if (hudData.ClassicControls && drawClassicPads)
				drawClassicPads(renderer);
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
			renderHelper.WithFont36([&](const Graphics::BitmapFont& font)
			{
				const f32 alpha = Clamp((1.2f - frame.chanceSuccessElapsed) * 2.0f, 0.0f, 1.0f);
				renderer.Font().DrawBorder(font, UiText(session.Settings().language, "success"),
					Graphics::Transform2D(vec2(870.0f, 440.0f)),
					vec3(0.25f * alpha, 0.95f * alpha, 0.75f * alpha));
			});

		// 5. Pause toggle fade (PlayTestCore.cpp:837-869)
		if (frame.pauseFadeOpacity > 0.0f)
		{
			renderer.Draw(Render::RenderCommand2D(
				vec2(0.0f), Rules::PlacementAreaSize,
				vec4(0.0f, 0.0f, 0.0f, Clamp(frame.pauseFadeOpacity, 0.0f, 1.0f))));
		}

		if (frame.pauseMenu.active)
			DrawPauseMenu(renderer, renderHelper, frame.pauseMenu);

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
		if (frame.fadeOpacity > 0.0f)
		{
			renderer.Draw(Render::RenderCommand2D(
				vec2(0.0f), Rules::PlacementAreaSize,
				vec4(0.0f, 0.0f, 0.0f, Clamp(frame.fadeOpacity, 0.0f, 1.0f))));
		}
	}
}
