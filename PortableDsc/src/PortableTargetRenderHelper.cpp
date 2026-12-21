#include "GameTheme.h"
#include "PortableRenderSession.h"
#include "PortableRenderer2D.h"
#include "PortableTrueTypeFont.h"
#include "PortableChrome.h"
#include "FrontendAet.h"
#include "ModSongPack.h"
#include "UiText.h"
#include "Editor/Chart/TargetPropertyRules.h"
#include "Graphics/Auth2D/Aet/AetSet.h"
#include "Graphics/Auth2D/SprSet.h"
#include "Graphics/Auth2D/Font/FontMap.h"
#include "IO/File.h"
#include "IO/Archive/FArc.h"
#include "IO/Stream/MemoryStream.h"
#include "IO/Stream/Manipulator/StreamReader.h"
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <stack>
#include <unordered_map>
#include <unordered_set>

namespace Comfy
{
	template <typename Future, typename Type>
	bool GetFutureIfReady(Future& inFuture, Type& outValue)
	{
		if (inFuture.valid() && inFuture.wait_for(std::chrono::seconds(0)) == std::future_status::ready)
		{
			outValue = inFuture.get();
			return true;
		}
		return false;
	}
}

namespace Comfy::Studio::Editor
{
	enum class ComboDigitPlace : u8
	{
		Ones,
		Tens,
		Hundreds,
		HundredsExact,
		Thousands,
		Count
	};

	constexpr ComboDigitPlace GetComboDigitPlace(i32 comboCount)
	{
		if (comboCount < 10)
			return ComboDigitPlace::Ones;
		else if (comboCount < 100)
			return ComboDigitPlace::Tens;
		else if (comboCount < 1000)
			return ((comboCount % 100) == 0) ? ComboDigitPlace::HundredsExact : ComboDigitPlace::Hundreds;
		else
			return ComboDigitPlace::Thousands;
	}

	using namespace Graphics;

	struct TargetRenderHelper::Impl
	{
	public:
		bool IsAllLoaded() const
		{
			return aetGameCommon != nullptr && sprGameCommon != nullptr &&
				aetGame != nullptr && sprGame != nullptr &&
				sprFont36 != nullptr && fontMap != nullptr;
		}

		bool WaitUntilLoaded(Render::Renderer2D& renderer)
		{
			auto waitAll = [&]()
			{
				if (aetGameCommonFuture.valid()) aetGameCommonFuture.wait();
				if (sprGameCommonFuture.valid()) sprGameCommonFuture.wait();
				if (aetMixGameCommonFuture.valid()) aetMixGameCommonFuture.wait();
				if (sprMixGameCommonFuture.valid()) sprMixGameCommonFuture.wait();
				if (aetGameFuture.valid()) aetGameFuture.wait();
				if (sprGameFuture.valid()) sprGameFuture.wait();
				if (aetNswGameFuture.valid()) aetNswGameFuture.wait();
				if (sprNswGameFuture.valid()) sprNswGameFuture.wait();
				if (sprFont36Future.valid()) sprFont36Future.wait();
				if (fontMapFuture.valid()) fontMapFuture.wait();
				if (aetAdvFuture.valid()) aetAdvFuture.wait();
				if (sprAdvFuture.valid()) sprAdvFuture.wait();
				if (aetMenuFuture.valid()) aetMenuFuture.wait();
				if (sprMenuFuture.valid()) sprMenuFuture.wait();
				if (aetSongSortFuture.valid()) aetSongSortFuture.wait();
				if (sprSongSortFuture.valid()) sprSongSortFuture.wait();
				if (aetCmnBgFuture.valid()) aetCmnBgFuture.wait();
				if (sprCmnBgFuture.valid()) sprCmnBgFuture.wait();
				if (aetOptFuture.valid()) aetOptFuture.wait();
				if (sprOptFuture.valid()) sprOptFuture.wait();
				if (aetCmnFuture.valid()) aetCmnFuture.wait();
				if (sprCmnFuture.valid()) sprCmnFuture.wait();
				if (aetResultFuture.valid()) aetResultFuture.wait();
				if (sprResultFuture.valid()) sprResultFuture.wait();
				UpdateAsyncLoading(renderer);
			};
			waitAll();
			if (!IsAllLoaded())
				ReloadAssets(renderer, true);
			return IsAllLoaded();
		}

		template <typename T>
		static std::future<std::unique_ptr<T>> LoadOptionalAsync(std::string_view path)
		{
			if (!IO::File::Exists(path))
				return {};
			return IO::File::LoadAsync<T>(path);
		}

		static void PrefixSprites(SprSet& sprSet, std::string_view prefix)
		{
			for (auto& spr : sprSet.Sprites)
			{
				if (spr.Name.rfind(prefix, 0) != 0)
					spr.Name = std::string(prefix) + spr.Name;
			}
		}

		bool ReloadAssets(Render::Renderer2D& renderer, bool reloadCoreIfMissing = false)
		{
			// Backend caches are keyed by Tex*. Release before freeing CPU
			// objects; a newly allocated atlas may reuse exactly the same address.
			for (const auto* set : { ps4Common.spr.get(), mixCommon.spr.get(), sprGame.get(), sprNswGame.get(), sprAdv.get(), sprMenu.get(),
				sprSongSort.get(), sprCmnBg.get(), sprOpt.get(), sprCmn.get(), sprResult.get(), frontendSong.get(), frontendModule.get(), frontendFtOption.get(), frontendCustomSpr.get() })
				ReleaseFrontendTextures(renderer, set);
			for (const auto& entry : modulePortraitLru)
				ReleaseFrontendTextures(renderer, entry.spr.get());
			if (auto backend = PortableDsc::GetRenderer2DBackend(renderer); backend)
			{
				for (const auto* t : { customBackTex.get(), customPauseTex.get(), classicPadCircleTex.get(),
					modClosedTex.get(), modOpenedPanelTex.get(), modAutoOnTex.get(), modAutoOffTex.get(),
					modNoFailOnTex.get(), modNoFailOffTex.get(),
					diffDefaultTex.get(), diffExtraTex.get(), coverPlateTex.get(), creditsTex.get() })
					if (t) backend->FreeTexture(t);
			}
			rodinFont.ReleaseGpu(renderer);
			customBackTex.reset();
			customPauseTex.reset();
			classicPadCircleTex.reset();
			modClosedTex.reset();
			modOpenedPanelTex.reset();
			modAutoOnTex.reset();
			modAutoOffTex.reset();
			modNoFailOnTex.reset();
			modNoFailOffTex.reset();
			diffDefaultTex.reset();
			diffExtraTex.reset();
			coverPlateTex.reset();
			creditsTex.reset();
			customIconsLoaded = false;
			if (auto font = GetFontPracticeNum()) font->Texture.reset();
			frontendSong.reset();
			frontendSongId = -2;
			if (frontendSongFuture.valid()) frontendSongFuture.wait();
			frontendPendingSongId = -2;
			frontendPendingSongRoot.clear();
			frontendModule.reset();
			modulePortraitLru.clear();
			frontendFtOption.reset();
			frontendFtOptionAet.reset();
			frontendCustomSpr.reset();
			frontendCustomAet.reset();
			frontendCustomAttempted = false;
			frontendExtrasLoaded = false;
			layers = {};
			videos = {};
			markers = {};
			sprites = {};
			ps4Common = {};
			mixCommon = {};
			aetGameCommon.reset();
			sprGameCommon.reset();
			appliedMixMode = false;
			hasAppliedCommon = false;
			// layers/sprites above include core gameplay references too. Keeping
			// the old core objects would leave those references empty after a
			// language reload, and their VideoSource sprite caches stale.
			aetGame.reset();
			sprGame.reset();
			aetNswGame.reset();
			sprNswGame.reset();
			aetGameFuture = IO::File::LoadAsync<AetSet>("dev_rom/2d/aet_ps4_game.bin");
			sprGameFuture = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_ps4_game.farc<spr_ps4_game.bin>");
			aetNswGameFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_game.bin");
			sprNswGameFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_game.farc<spr_nswgam_game.bin>");
			if (reloadCoreIfMissing)
			{
				if (!sprFont36) sprFont36Future = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_fnt_36.farc<spr_fnt_36.bin>");
				if (!fontMap) fontMapFuture = IO::File::LoadAsync<FontMap>("dev_rom/fontmap.farc<fontmap.bin>");
			}
			aetAdv.reset();
			sprAdv.reset();
			aetMenu.reset();
			sprMenu.reset();
			aetSongSort.reset();
			sprSongSort.reset();
			aetCmnBg.reset();
			sprCmnBg.reset();
			aetOpt.reset();
			sprOpt.reset();
			aetCmn.reset();
			sprCmn.reset();
			aetResult.reset();
			sprResult.reset();

			aetGameCommonFuture = IO::File::LoadAsync<AetSet>("dev_rom/2d/aet_gam_cmn.bin");
			sprGameCommonFuture = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_gam_cmn.farc<spr_gam_cmn.bin>");
			aetMixGameCommonFuture = LoadOptionalAsync<AetSet>("dev_rom/2d_mix/aet_gam_cmn.bin");
			sprMixGameCommonFuture = LoadOptionalAsync<SprSet>("dev_rom/2d_mix/spr_gam_cmn.farc<spr_gam_cmn.bin>");
			aetAdvFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_adv.bin");
			sprAdvFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_adv.farc<spr_ps4_adv.bin>");
			aetMenuFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_menu.bin");
			sprMenuFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_menu.farc<spr_ps4_menu.bin>");
			aetSongSortFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_songselector.bin");
			sprSongSortFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_songselector.farc<spr_nswgam_songselector.bin>");
			aetCmnBgFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_cmnbg.bin");
			sprCmnBgFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_cmnbg.farc<spr_nswgam_cmnbg.bin>");
			aetOptFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_option.bin");
			sprOptFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_option.farc<spr_nswgam_option.bin>");
			aetCmnFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_cmn.bin");
			sprCmnFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_cmn.farc<spr_ps4_cmn.bin>");
			aetResultFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_result.bin");
			sprResultFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_result.farc<spr_ps4_result.bin>");

			if (aetGameCommonFuture.valid()) aetGameCommonFuture.wait();
			if (sprGameCommonFuture.valid()) sprGameCommonFuture.wait();
			if (aetMixGameCommonFuture.valid()) aetMixGameCommonFuture.wait();
			if (sprMixGameCommonFuture.valid()) sprMixGameCommonFuture.wait();
			if (aetGameFuture.valid()) aetGameFuture.wait();
			if (sprGameFuture.valid()) sprGameFuture.wait();
			if (aetNswGameFuture.valid()) aetNswGameFuture.wait();
			if (sprNswGameFuture.valid()) sprNswGameFuture.wait();
			if (sprFont36Future.valid()) sprFont36Future.wait();
			if (fontMapFuture.valid()) fontMapFuture.wait();
			if (aetAdvFuture.valid()) aetAdvFuture.wait();
			if (sprAdvFuture.valid()) sprAdvFuture.wait();
			if (aetMenuFuture.valid()) aetMenuFuture.wait();
			if (sprMenuFuture.valid()) sprMenuFuture.wait();
			if (aetSongSortFuture.valid()) aetSongSortFuture.wait();
			if (sprSongSortFuture.valid()) sprSongSortFuture.wait();
			if (aetCmnBgFuture.valid()) aetCmnBgFuture.wait();
			if (sprCmnBgFuture.valid()) sprCmnBgFuture.wait();
			if (aetOptFuture.valid()) aetOptFuture.wait();
			if (sprOptFuture.valid()) sprOptFuture.wait();
			if (aetCmnFuture.valid()) aetCmnFuture.wait();
			if (sprCmnFuture.valid()) sprCmnFuture.wait();
			if (aetResultFuture.valid()) aetResultFuture.wait();
			if (sprResultFuture.valid()) sprResultFuture.wait();
			UpdateAsyncLoading(renderer);
			SetAetSprGetter(renderer);
			return IsAllLoaded();
		}

		void ApplyGameCommonMode(bool useMix, Render::Renderer2D* renderer = nullptr) const
		{
			wantMixMode = useMix;
			const bool effectiveMix = (useMix && mixCommon.aetLoaded && mixCommon.sprLoaded);
			if (hasAppliedCommon && appliedMixMode == effectiveMix)
				return;
			const GameCommonBundle& src = effectiveMix ? mixCommon : ps4Common;
			if (!src.aetLoaded || !src.sprLoaded)
				return;
			aetGameCommon = src.aet;
			sprGameCommon = src.spr;
			static_cast<GameCommonLayerCache&>(layers) = src.layers;
			static_cast<GameCommonVideoCache&>(videos) = src.videos;
			markers = src.markers;
			static_cast<GameCommonSpriteCache&>(sprites) = src.sprites;
			appliedMixMode = effectiveMix;
			hasAppliedCommon = true;
			ApplyIconStyle(activeIconStyle);
			if (renderer != nullptr)
				SetAetSprGetter(*renderer);
		}

		void ApplyIconStyle(PortableDsc::NoteIconStyle style) const
		{
			activeIconStyle = style;
			const size_t idx = std::min<size_t>(static_cast<size_t>(style), 3);
			const auto& src = layers.IconSets[idx];
			const auto& mixSrc = mixCommon.aetLoaded ? mixCommon.layers.IconSets[idx] : src;
			const auto& fallback = layers.IconSets[0];
			static constexpr std::array<ButtonType, 4> kFace = {
				ButtonType::Triangle, ButtonType::Square, ButtonType::Cross, ButtonType::Circle
			};
			for (size_t i = 0; i < 4; ++i)
			{
				const size_t b = static_cast<size_t>(kFace[i]);
				auto pick = [&](const auto& a, const auto& m, const auto& fb) { return a ? a : (m ? m : fb); };
				layers.Targets[b] = pick(src.Targets[i], mixSrc.Targets[i], fallback.Targets[i]);
				layers.TargetsSync[b] = pick(src.TargetsSync[i], mixSrc.TargetsSync[i], fallback.TargetsSync[i]);
				layers.TargetsHold[b] = pick(src.TargetsHold[i], mixSrc.TargetsHold[i], fallback.TargetsHold[i]);
				layers.TargetsSyncHold[b] = pick(src.TargetsSyncHold[i], mixSrc.TargetsSyncHold[i], fallback.TargetsSyncHold[i]);
				layers.TargetsChance[b] = pick(src.TargetsChance[i], mixSrc.TargetsChance[i], fallback.TargetsChance[i]);
				layers.TargetsChanceHold[b] = pick(src.TargetsChanceHold[i], mixSrc.TargetsChanceHold[i], fallback.TargetsChanceHold[i]);
				layers.TargetsChanceSync[b] = pick(src.TargetsChanceSync[i], mixSrc.TargetsChanceSync[i], fallback.TargetsChanceSync[i]);
				layers.TargetsChanceSyncHold[b] = pick(src.TargetsChanceSyncHold[i], mixSrc.TargetsChanceSyncHold[i], fallback.TargetsChanceSyncHold[i]);
				layers.Buttons[b] = pick(src.Buttons[i], mixSrc.Buttons[i], fallback.Buttons[i]);
				layers.ButtonsSync[b] = pick(src.ButtonsSync[i], mixSrc.ButtonsSync[i], fallback.ButtonsSync[i]);
				layers.ButtonShadowsBlack[b] = pick(src.ButtonShadowsBlack[i], mixSrc.ButtonShadowsBlack[i], fallback.ButtonShadowsBlack[i]);
				layers.ButtonShadowsWhite[b] = pick(src.ButtonShadowsWhite[i], mixSrc.ButtonShadowsWhite[i], fallback.ButtonShadowsWhite[i]);
				layers.TouchPads[i] = pick(src.TouchPads[i], mixSrc.TouchPads[i], fallback.TouchPads[i]);
			}
		}

		void UpdateAsyncLoading(Render::Renderer2D& renderer)
		{
			auto findLayer = [](AetSet& aetSet, std::string_view layerName, size_t sceneIndex = 0)
			{
				return InBounds(sceneIndex, aetSet.GetScenes()) ? aetSet.GetScenes()[sceneIndex]->FindLayer(layerName) : nullptr;
			};

			auto findVideo = [](AetSet& aetSet, std::string_view videoName, size_t sceneIndex = 0)
			{
				auto found = !InBounds(sceneIndex, aetSet.GetScenes()) ? nullptr : FindIfOrNull(aetSet.GetScenes()[sceneIndex]->Videos, [&](const auto& video)
				{
					return (video->Sources.size() == 1) && (video->Sources.front().Name == videoName);
				});
				return (found != nullptr) ? *found : nullptr;
			};

			auto findSprite = [](SprSet& sprSet, std::string_view spriteName)
			{
				const auto found = FindIfOrNull(sprSet.Sprites, [&](const auto& spr) { return spr.Name == spriteName; });
				return (found != nullptr && InBounds(found->TextureIndex, sprSet.TexSet.Textures)) ? found : nullptr;
			};

			auto populateCommonAet = [&](AetSet& aet, GameCommonBundle& out)
			{
				auto& l = out.layers;
				auto& v = out.videos;
				auto& m = out.markers;
				l.FrameUpFT = findLayer(aet, "frame_up_ft");
				l.FrameUpT = findLayer(aet, "frame_up_t");
				l.FrameUpF = findLayer(aet, "frame_up_f");
				l.FrameBottomFT = findLayer(aet, "frame_bottom_ft");
				l.FrameBottomT = findLayer(aet, "frame_bottom_t");
				l.FrameBottomF = findLayer(aet, "frame_bottom_f");
				l.FrameUpDangerFT = findLayer(aet, "frame_up_danger_ft");
				l.FrameBottomDangerFT = findLayer(aet, "frame_bottom_danger_ft");
				l.LifeGauge = findLayer(aet, "life_gauge");
				l.LifeGaugeFull = findLayer(aet, "life_gauge_full");
				l.LifeGaugeInsurance = findLayer(aet, "life_gauge_insurance");
				l.LifeGaugeStartL = findLayer(aet, "lifegauge_start_l");
				l.LifeGaugeEndR = findLayer(aet, "lifegauge_end_r");
				l.LifeSafeText = findLayer(aet, "life_safe_txt");
				if (l.LifeSafeText != nullptr && l.LifeSafeText->GetCompItem() != nullptr)
				{
					l.LifeSafeNum10 = l.LifeSafeText->GetCompItem()->FindLayer("p_life_safe_num_10_c");
					l.LifeSafeNum01 = l.LifeSafeText->GetCompItem()->FindLayer("p_life_safe_num_01_c");
					auto copySafeOverride = [](auto& layer) { if (layer != nullptr && layer->LayerVideo != nullptr) layer->RenderOverride.LayerVideo = *layer->LayerVideo; };
					copySafeOverride(l.LifeSafeNum10);
					copySafeOverride(l.LifeSafeNum01);
				}
				l.LifeBonus = findLayer(aet, "life_bonus");
				if (l.LifeBonus != nullptr && l.LifeBonus->GetCompItem() != nullptr)
				{
					l.LifeBonusNum3 = l.LifeBonus->GetCompItem()->FindLayer("p_life_bonus_num3_c");
					l.LifeBonusNum2 = l.LifeBonus->GetCompItem()->FindLayer("p_life_bonus_num2_c");
					l.LifeBonusNum1 = l.LifeBonus->GetCompItem()->FindLayer("p_life_bonus_num1_c");
					auto copyBonusOverride = [](auto& layer) { if (layer != nullptr && layer->LayerVideo != nullptr) layer->RenderOverride.LayerVideo = *layer->LayerVideo; };
					copyBonusOverride(l.LifeBonusNum3);
					copyBonusOverride(l.LifeBonusNum2);
					copyBonusOverride(l.LifeBonusNum1);
				}
				for (size_t i = 0; i < 7; ++i)
				{
					char buf[32] = {};
					sprintf_s(buf, "p_score%02zu_c", i + 1);
					l.ScoreDigits[i] = findLayer(aet, buf);
					sprintf_s(buf, "p_energy_num%02zu_c", i + 1);
					l.EnergyDigits[i] = findLayer(aet, buf);
				}
				l.SongEnergyBase = findLayer(aet, "song_energy_base_t");
				l.SongEnergyBaseReach = findLayer(aet, "song_energy_base_reach_t");
				l.SongEnergyBaseFT = findLayer(aet, "song_energy_base_ft");
				l.SongEnergyBaseReachFT = findLayer(aet, "song_energy_base_reach_ft");
				l.SongEnergyBaseF = findLayer(aet, "song_energy_base_f");
				l.SongEnergyBaseReachF = findLayer(aet, "song_energy_base_reach_f");
				l.SongEnergyNormal = findLayer(aet, "song_energy_normal");
				l.SongEnergyEffNormal = findLayer(aet, "song_energy_eff_normal");
				l.SongEnergyReach = findLayer(aet, "song_energy_reach");
				l.SongEnergyFull = findLayer(aet, "song_energy_full");
				l.SongEnergyNotClear = findLayer(aet, "song_energy_not_clear");
				l.SongEnergyNotClearText = findLayer(aet, "song_energy_not_clear_txt");
				l.SongEnergyEffReach = findLayer(aet, "song_energy_eff_reach");
				l.SongEnergyEdgeLine = findLayer(aet, "song_energy_edge_line");
				l.SongEnergyEdgeLine02 = findLayer(aet, "song_energy_edge_line02");
				l.SongEnergyBorder = findLayer(aet, "song_energy_border");
				l.SongEnergyBorderGreat = findLayer(aet, "song_energy_border_great");
				l.SongEnergyBorderExcellent = findLayer(aet, "song_energy_border_excellent");
				l.SongEnergyClearText = findLayer(aet, "song_energy_clear_txt");
				l.SongIconLoop = findLayer(aet, "song_icon_loop");
				l.LevelInfoEasy = findLayer(aet, "level_info_easy");
				l.LevelInfoNormal = findLayer(aet, "level_info_normal");
				l.LevelInfoHard = findLayer(aet, "level_info_hard");
				l.LevelInfoExtreme = findLayer(aet, "level_info_extreme");
				l.LevelInfoExExtreme = findLayer(aet, "level_info_extreme_extra");
				l.SongTitle = findLayer(aet, "p_song_title_lt");
				l.SongLyric = findLayer(aet, "p_song_lyric_lt");
				l.OptionInfoBase = findLayer(aet, "option_info_base");
				l.OptionInfoHiddenA = findLayer(aet, "option_info_hidden_a");
				l.OptionInfoHispeedA = findLayer(aet, "option_info_hispeed_a");
				l.OptionInfoSuddenA = findLayer(aet, "option_info_sudden_a");
				l.SuccessInfo = findLayer(aet, "success_info");
				l.FailedInfo = findLayer(aet, "failed_info");

				l.SyncInfoSingle = findLayer(aet, "sync_info_single");
				l.SyncInfoDouble = findLayer(aet, "sync_info_double");
				l.SyncInfoDoubleAdd = findLayer(aet, "sync_info_double_add");
				l.SyncInfoTriple = findLayer(aet, "sync_info_triple");
				l.SyncInfoTripleAdd = findLayer(aet, "sync_info_triple_add");
				l.SyncInfoQuadruple = findLayer(aet, "sync_info_quadruple");
				l.SyncInfoQuadrupleAdd = findLayer(aet, "sync_info_quadruple_add");
				l.SyncInfoMaxAdd = findLayer(aet, "sync_info_max_add");

				if (auto* layer = l.SyncInfoQuadruple.get(); layer != nullptr)
				{
					auto findLayerVideo = [&](std::string_view layerName)
					{
						auto* videoLayer = layer->GetCompItem()->FindLayer(layerName).get();
						return (videoLayer != nullptr) ? videoLayer->GetVideoItem() : nullptr;
					};
					v.SyncInfoButtonIconPlaceholders[0] = findLayerVideo("p_sync_icon01_c");
					v.SyncInfoButtonIconPlaceholders[1] = findLayerVideo("p_sync_icon02_c");
					v.SyncInfoButtonIconPlaceholders[2] = findLayerVideo("p_sync_icon03_c");
					v.SyncInfoButtonIconPlaceholders[3] = findLayerVideo("p_sync_icon04_c");

					v.SyncInfoScoreDigitPlaceholders[0] = findLayerVideo("p_sync_score_00000001_c");
					v.SyncInfoScoreDigitPlaceholders[1] = findLayerVideo("p_sync_score_00000010_c");
					v.SyncInfoScoreDigitPlaceholders[2] = findLayerVideo("p_sync_score_00000100_c");
					v.SyncInfoScoreDigitPlaceholders[3] = findLayerVideo("p_sync_score_00001000_c");
					v.SyncInfoScoreDigitPlaceholders[4] = findLayerVideo("p_sync_score_00010000_c");
					v.SyncInfoScoreDigitPlaceholders[5] = findLayerVideo("p_sync_score_00100000_c");
					v.SyncInfoScoreDigitPlaceholders[6] = findLayerVideo("p_sync_score_01000000_c");
					v.SyncInfoScoreDigitPlaceholders[7] = findLayerVideo("p_sync_score_10000000_c");

					m.SyncHoldInfo.LoopStart = TimeSpan::FromFrames(layer->FindMarkerFrame("loop_start").value_or(0.0f));
					m.SyncHoldInfo.LoopEnd = TimeSpan::FromFrames(layer->FindMarkerFrame("loop_end").value_or(0.0f));
					m.SyncHoldInfo.ChargeEnd = TimeSpan::FromFrames(layer->FindMarkerFrame("charge_end").value_or(0.0f));
				}

				if (auto* layer = l.SyncInfoQuadrupleAdd.get(); layer != nullptr)
					m.SyncHoldInfo.LoopStartAdd = TimeSpan::FromFrames(layer->FindMarkerFrame("loop_start").value_or(0.0f));

				if (auto* layer = l.SyncInfoMaxAdd.get(); layer != nullptr)
				{
					m.SyncHoldInfo.MaxLoopStart = TimeSpan::FromFrames(layer->FindMarkerFrame("loop_start").value_or(0.0f));
					m.SyncHoldInfo.MaxChargeEnd = TimeSpan::FromFrames(layer->FindMarkerFrame("charge_end").value_or(0.0f));
					m.SyncHoldInfo.MaxLoopEnd = TimeSpan::FromFrames(layer->FindMarkerFrame("loop_end").value_or(0.0f));
				}

				l.TargetAppearEffect = findLayer(aet, "target_eff");
				l.TouchPads[0] = findLayer(aet, "touch_pad_sankaku");
				l.TouchPads[1] = findLayer(aet, "touch_pad_shikaku");
				l.TouchPads[2] = findLayer(aet, "touch_pad_batsu");
				l.TouchPads[3] = findLayer(aet, "touch_pad_maru");
				l.TapEffect = findLayer(aet, "tapeffect");

				l.HitEffects[0] = findLayer(aet, "hit_eff00");
				l.HitEffects[1] = findLayer(aet, "hit_eff01");
				l.HitEffects[2] = findLayer(aet, "hit_eff02");
				l.HitEffects[3] = findLayer(aet, "hit_eff03");
				l.HitEffects[4] = findLayer(aet, "hit_eff04");
				l.HitEffectsSlideL[0] = findLayer(aet, "hit_eff00_l");
				l.HitEffectsSlideL[1] = findLayer(aet, "hit_eff01_l");
				l.HitEffectsSlideR[0] = findLayer(aet, "hit_eff00_r");
				l.HitEffectsSlideR[1] = findLayer(aet, "hit_eff01_r");
				l.HitEffectsChainL[0] = findLayer(aet, "hit_eff_slide01_l");
				l.HitEffectsChainR[0] = findLayer(aet, "hit_eff_slide01_r");

				l.ValueTextCool[0] = findLayer(aet, "value_text_cool01");
				l.ValueTextCool[1] = findLayer(aet, "value_text_cool02");
				l.ValueTextCool[2] = findLayer(aet, "value_text_cool03");
				l.ValueTextCool[3] = findLayer(aet, "value_text_cool04");

				l.ValueTextFine[0] = findLayer(aet, "value_text_fine01");
				l.ValueTextFine[1] = findLayer(aet, "value_text_fine02");
				l.ValueTextFine[2] = findLayer(aet, "value_text_fine03");

				l.ValueTextSad[0] = findLayer(aet, "value_text_sad");
				l.ValueTextSafe[0] = findLayer(aet, "value_text_safe");
				l.ValueTextWorst[0] = findLayer(aet, "value_text_worst");

				l.ValueTextWrong[0] = findLayer(aet, "value_text_wrong01");
				l.ValueTextWrong[1] = findLayer(aet, "value_text_wrong02");
				l.ValueTextWrong[2] = findLayer(aet, "value_text_wrong03");
				l.ValueTextWrong[3] = findLayer(aet, "value_text_wrong04");

				l.ValueTextAlmost[0] = findLayer(aet, "value_text_almost01");
				l.ValueTextAlmost[1] = findLayer(aet, "value_text_almost02");
				l.ValueTextAlmost[2] = findLayer(aet, "value_text_almost03");
				l.ValueTextAlmost[3] = findLayer(aet, "value_text_almost04");

				auto registerComboLayer = [&](ComboDigitPlace place, std::string_view layerName, auto& outArray)
				{
					outArray[static_cast<size_t>(place)] = findLayer(aet, layerName);
				};

				registerComboLayer(ComboDigitPlace::Ones, "combo_cool001", l.ComboCoolEarly);
				registerComboLayer(ComboDigitPlace::Tens, "combo_cool010", l.ComboCoolEarly);
				registerComboLayer(ComboDigitPlace::Hundreds, "combo_cool100", l.ComboCoolEarly);
				registerComboLayer(ComboDigitPlace::HundredsExact, "combo_cool100_b", l.ComboCoolEarly);
				registerComboLayer(ComboDigitPlace::Thousands, "combo_cool1000", l.ComboCoolEarly);

				registerComboLayer(ComboDigitPlace::Ones, "combo_just_cool001", l.ComboCoolJust);
				registerComboLayer(ComboDigitPlace::Tens, "combo_just_cool010", l.ComboCoolJust);
				registerComboLayer(ComboDigitPlace::Hundreds, "combo_just_cool100", l.ComboCoolJust);
				registerComboLayer(ComboDigitPlace::HundredsExact, "combo_just_cool100_b", l.ComboCoolJust);
				registerComboLayer(ComboDigitPlace::Thousands, "combo_just_cool1000", l.ComboCoolJust);

				registerComboLayer(ComboDigitPlace::Ones, "combo_tempo_cool001", l.ComboCoolLate);
				registerComboLayer(ComboDigitPlace::Tens, "combo_tempo_cool010", l.ComboCoolLate);
				registerComboLayer(ComboDigitPlace::Hundreds, "combo_tempo_cool100", l.ComboCoolLate);
				registerComboLayer(ComboDigitPlace::HundredsExact, "combo_tempo_cool100_b", l.ComboCoolLate);
				registerComboLayer(ComboDigitPlace::Thousands, "combo_tempo_cool1000", l.ComboCoolLate);

				registerComboLayer(ComboDigitPlace::Ones, "combo_fine001", l.ComboFineEarly);
				registerComboLayer(ComboDigitPlace::Tens, "combo_fine010", l.ComboFineEarly);
				registerComboLayer(ComboDigitPlace::Hundreds, "combo_fine100", l.ComboFineEarly);
				registerComboLayer(ComboDigitPlace::HundredsExact, "combo_fine100_b", l.ComboFineEarly);
				registerComboLayer(ComboDigitPlace::Thousands, "combo_fine1000", l.ComboFineEarly);

				registerComboLayer(ComboDigitPlace::Ones, "combo_tempo_fine001", l.ComboFineLate);
				registerComboLayer(ComboDigitPlace::Tens, "combo_tempo_fine010", l.ComboFineLate);
				registerComboLayer(ComboDigitPlace::Hundreds, "combo_tempo_fine100", l.ComboFineLate);
				registerComboLayer(ComboDigitPlace::HundredsExact, "combo_tempo_fine100_b", l.ComboFineLate);
				registerComboLayer(ComboDigitPlace::Thousands, "combo_tempo_fine1000", l.ComboFineLate);

				if (auto* layer = l.ComboCoolJust.back().get(); layer != nullptr)
				{
					auto findLayerVideo = [&](std::string_view layerName)
					{
						auto* videoLayer = layer->GetCompItem()->FindLayer(layerName).get();
						return (videoLayer != nullptr) ? videoLayer->GetVideoItem() : nullptr;
					};
					v.ComboNumberDigitPlaceholders[0] = findLayerVideo("p_combo_num001_c");
					v.ComboNumberDigitPlaceholders[1] = findLayerVideo("p_combo_num010_c");
					v.ComboNumberDigitPlaceholders[2] = findLayerVideo("p_combo_num100_c");
					v.ComboNumberDigitPlaceholders[3] = findLayerVideo("p_combo_num1000_c");
				}

				l.MaxSlidePointOdd = findLayer(aet, "max_slide_point_odd");
				l.MaxSlidePointEven = findLayer(aet, "max_slide_point_even");
				l.ChancePointOdd = findLayer(aet, "chance_point_odd");
				l.ChancePointEven = findLayer(aet, "chance_point_even");
				l.MaxSlideNumbers[0] = findLayer(aet, "max_slide_num_00");
				l.MaxSlideNumbers[1] = findLayer(aet, "max_slide_num_01");
				l.MaxSlideNumbers[2] = findLayer(aet, "max_slide_num_02");
				l.MaxSlideNumbers[3] = findLayer(aet, "max_slide_num_03");
				l.MaxSlideNumbers[4] = findLayer(aet, "max_slide_num_04");
				l.MaxSlideNumbers[5] = findLayer(aet, "max_slide_num_05");
				l.MaxSlideNumbers[6] = findLayer(aet, "max_slide_num_06");
				l.MaxSlideNumbers[7] = findLayer(aet, "max_slide_num_07");
				l.MaxSlideNumbers[8] = findLayer(aet, "max_slide_num_08");
				l.MaxSlideNumbers[9] = findLayer(aet, "max_slide_num_09");
				l.MaxSlideNumbers[10] = findLayer(aet, "max_slide_num_plus");

				if (auto* layer = l.ChancePointOdd.get(); layer != nullptr)
				{
					auto findLayerVideo = [&](std::string_view layerName)
					{
						auto* videoLayer = layer->GetCompItem()->FindLayer(layerName).get();
						return (videoLayer != nullptr) ? videoLayer->GetVideoItem() : nullptr;
					};
					v.ChancePointDigitPlaceholders[0] = findLayerVideo("p_chance_point_num01_c");
					v.ChancePointDigitPlaceholders[1] = findLayerVideo("p_chance_point_num02_c");
					v.ChancePointDigitPlaceholders[2] = findLayerVideo("p_chance_point_num03_c");
					v.ChancePointDigitPlaceholders[3] = findLayerVideo("p_chance_point_num04_c");
					v.ChancePointDigitPlaceholders[4] = findLayerVideo("p_chance_point_num05_c");
					v.ChancePointDigitPlaceholders[5] = findLayerVideo("p_chance_point_num06_c");
					v.ChancePointDigitPlaceholders[6] = findLayerVideo("p_chance_point_num07_c");
				}

				auto registerTypeLayer = [&](ButtonType button, std::string_view layerName, auto& outArray)
				{
					outArray[static_cast<size_t>(button)] = findLayer(aet, layerName);
				};

				registerTypeLayer(ButtonType::Triangle, "target_sankaku", l.Targets);
				registerTypeLayer(ButtonType::Square, "target_shikaku", l.Targets);
				registerTypeLayer(ButtonType::Cross, "target_batsu", l.Targets);
				registerTypeLayer(ButtonType::Circle, "target_maru", l.Targets);
				registerTypeLayer(ButtonType::SlideL, "target_slide18_l", l.Targets);
				registerTypeLayer(ButtonType::SlideR, "target_slide18_r", l.Targets);
				registerTypeLayer(ButtonType::SlideL, "target_slide18b_l", l.TargetsHit);
				registerTypeLayer(ButtonType::SlideR, "target_slide18b_r", l.TargetsHit);
				registerTypeLayer(ButtonType::SlideL, "target_slide26_l", l.TargetsFrag);
				registerTypeLayer(ButtonType::SlideR, "target_slide26_r", l.TargetsFrag);
				registerTypeLayer(ButtonType::SlideL, "target_slide26b_l", l.TargetsFragHit);
				registerTypeLayer(ButtonType::SlideR, "target_slide26b_r", l.TargetsFragHit);

				registerTypeLayer(ButtonType::Triangle, "target_sankaku_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::Square, "target_shikaku_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::Cross, "target_batsu_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::Circle, "target_maru_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::SlideL, "target_slide18_l_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::SlideR, "target_slide18_r_sync", l.TargetsSync);
				registerTypeLayer(ButtonType::SlideL, "target_slide26_l_sync", l.TargetsFragSync);
				registerTypeLayer(ButtonType::SlideR, "target_slide26_r_sync", l.TargetsFragSync);

				registerTypeLayer(ButtonType::Triangle, "target_sankaku_hold", l.TargetsHold);
				registerTypeLayer(ButtonType::Square, "target_shikaku_hold", l.TargetsHold);
				registerTypeLayer(ButtonType::Cross, "target_batsu_hold", l.TargetsHold);
				registerTypeLayer(ButtonType::Circle, "target_maru_hold", l.TargetsHold);
				registerTypeLayer(ButtonType::Triangle, "target_sankaku_synchold", l.TargetsSyncHold);
				registerTypeLayer(ButtonType::Square, "target_shikaku_synchold", l.TargetsSyncHold);
				registerTypeLayer(ButtonType::Cross, "target_batsu_synchold", l.TargetsSyncHold);
				registerTypeLayer(ButtonType::Circle, "target_maru_synchold", l.TargetsSyncHold);

				registerTypeLayer(ButtonType::Triangle, "target_sp_sankaku", l.TargetsChance);
				registerTypeLayer(ButtonType::Square, "target_sp_shikaku", l.TargetsChance);
				registerTypeLayer(ButtonType::Cross, "target_sp_batsu", l.TargetsChance);
				registerTypeLayer(ButtonType::Circle, "target_sp_maru", l.TargetsChance);
				registerTypeLayer(ButtonType::SlideL, "target_sp_slide18_l", l.TargetsChance);
				registerTypeLayer(ButtonType::SlideR, "target_sp_slide18_r", l.TargetsChance);

				registerTypeLayer(ButtonType::Triangle, "target_sp_sankaku_hold", l.TargetsChanceHold);
				registerTypeLayer(ButtonType::Square, "target_sp_shikaku_hold", l.TargetsChanceHold);
				registerTypeLayer(ButtonType::Cross, "target_sp_batsu_hold", l.TargetsChanceHold);
				registerTypeLayer(ButtonType::Circle, "target_sp_maru_hold", l.TargetsChanceHold);
				registerTypeLayer(ButtonType::SlideL, "target_sp_slide18_l_hold", l.TargetsChanceHold);
				registerTypeLayer(ButtonType::SlideR, "target_sp_slide18_r_hold", l.TargetsChanceHold);

				registerTypeLayer(ButtonType::Triangle, "target_sp_sankaku_sync", l.TargetsChanceSync);
				registerTypeLayer(ButtonType::Square, "target_sp_shikaku_sync", l.TargetsChanceSync);
				registerTypeLayer(ButtonType::Cross, "target_sp_batsu_sync", l.TargetsChanceSync);
				registerTypeLayer(ButtonType::Circle, "target_sp_maru_sync", l.TargetsChanceSync);
				registerTypeLayer(ButtonType::SlideL, "target_sp_slide18_l_sync", l.TargetsChanceSync);
				registerTypeLayer(ButtonType::SlideR, "target_sp_slide18_r_sync", l.TargetsChanceSync);

				registerTypeLayer(ButtonType::Triangle, "target_sp_sankaku_synchold", l.TargetsChanceSyncHold);
				registerTypeLayer(ButtonType::Square, "target_sp_shikaku_synchold", l.TargetsChanceSyncHold);
				registerTypeLayer(ButtonType::Cross, "target_sp_batsu_synchold", l.TargetsChanceSyncHold);
				registerTypeLayer(ButtonType::Circle, "target_sp_maru_synchold", l.TargetsChanceSyncHold);
				registerTypeLayer(ButtonType::SlideL, "target_sp_slide18_l_synchold", l.TargetsChanceSyncHold);
				registerTypeLayer(ButtonType::SlideR, "target_sp_slide18_r_synchold", l.TargetsChanceSyncHold);

				registerTypeLayer(ButtonType::Triangle, "button_sankaku", l.Buttons);
				registerTypeLayer(ButtonType::Square, "button_shikaku", l.Buttons);
				registerTypeLayer(ButtonType::Cross, "button_batsu", l.Buttons);
				registerTypeLayer(ButtonType::Circle, "button_maru", l.Buttons);
				registerTypeLayer(ButtonType::SlideL, "button_slide18_l", l.Buttons);
				registerTypeLayer(ButtonType::SlideR, "button_slide18_r", l.Buttons);
				registerTypeLayer(ButtonType::SlideL, "button_slide25_l", l.ButtonsFrag);
				registerTypeLayer(ButtonType::SlideR, "button_slide25_r", l.ButtonsFrag);

				registerTypeLayer(ButtonType::Triangle, "button_sankaku_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::Square, "button_shikaku_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::Cross, "button_batsu_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::Circle, "button_maru_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::SlideL, "button_slide18_l_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::SlideR, "button_slide18_r_sync", l.ButtonsSync);
				registerTypeLayer(ButtonType::SlideL, "button_slide25_l_sync", l.ButtonsFragSync);
				registerTypeLayer(ButtonType::SlideR, "button_slide25_r_sync", l.ButtonsFragSync);

				registerTypeLayer(ButtonType::Triangle, "shadow_sankaku", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::Square, "shadow_shikaku", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::Cross, "shadow_batsu", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::Circle, "shadow_maru", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::SlideL, "shadow_slide_l18_l", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::SlideR, "shadow_slide_l18_r", l.ButtonShadowsBlack);
				registerTypeLayer(ButtonType::SlideL, "shadow_slide_s25_l", l.ButtonShadowsBlackFrag);
				registerTypeLayer(ButtonType::SlideR, "shadow_slide_s25_r", l.ButtonShadowsBlackFrag);

				registerTypeLayer(ButtonType::Triangle, "white_sankaku", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Square, "white_shikaku", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Cross, "white_batsu", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Circle, "white_maru", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::SlideL, "white_slide_l18_l", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::SlideR, "white_slide_l18_r", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::SlideL, "white_slide_s25_l", l.ButtonShadowsWhiteFrag);
				registerTypeLayer(ButtonType::SlideR, "white_slide_s25_r", l.ButtonShadowsWhiteFrag);

				// Populate all 4 selectable note & Tap Mode icon sets (PlayStation, Switch ABXY, Arrows, Arrows Color)
				static constexpr const char* kIconStem[4][4] = {
					{ "sankaku", "shikaku", "batsu", "maru" },
					{ "xbtn",    "ybtn",    "bbtn",  "abtn" },
					{ "sankaku", "shikaku", "batsu", "maru" },
					{ "sankaku", "shikaku", "batsu", "maru" },
				};
				static constexpr const char* kIconSuffix[4] = { "", "", "_01", "_02" };
				static constexpr const char* kTouchPadName[4][4] = {
					{ "touch_pad_sankaku", "touch_pad_shikaku", "touch_pad_batsu", "touch_pad_maru" },
					{ "touch_pad_x",       "touch_pad_y",       "touch_pad_b",     "touch_pad_a" },
					{ "touch_pad_up_02",   "touch_pad_left_02", "touch_pad_down_02","touch_pad_right_02" },
					{ "touch_pad_up_01",   "touch_pad_left_01", "touch_pad_down_01","touch_pad_right_01" },
				};
				for (size_t sIdx = 0; sIdx < 4; ++sIdx)
				{
					auto& set = l.IconSets[sIdx];
					const std::string suf = kIconSuffix[sIdx];
					for (size_t i = 0; i < 4; ++i)
					{
						const std::string stem = kIconStem[sIdx][i];
						set.Targets[i] = findLayer(aet, "target_" + stem + suf);
						set.TargetsSync[i] = findLayer(aet, "target_" + stem + "_sync" + suf);
						set.TargetsHold[i] = findLayer(aet, "target_" + stem + "_hold" + suf);
						set.TargetsSyncHold[i] = findLayer(aet, "target_" + stem + "_synchold" + suf);
						set.TargetsChance[i] = findLayer(aet, "target_sp_" + stem + suf);
						set.TargetsChanceHold[i] = findLayer(aet, "target_sp_" + stem + "_hold" + suf);
						set.TargetsChanceSync[i] = findLayer(aet, "target_sp_" + stem + "_sync" + suf);
						set.TargetsChanceSyncHold[i] = findLayer(aet, "target_sp_" + stem + "_synchold" + suf);
						set.Buttons[i] = findLayer(aet, "button_" + stem + suf);
						set.ButtonsSync[i] = findLayer(aet, "button_" + stem + "_sync" + suf);
						set.ButtonShadowsBlack[i] = findLayer(aet, "shadow_" + stem + suf);
						set.ButtonShadowsWhite[i] = findLayer(aet, "white_" + stem + suf);
						set.TouchPads[i] = findLayer(aet, kTouchPadName[sIdx][i]);
					}
				}
				l.TouchPads = l.IconSets[0].TouchPads;

				v.TargetHand = findVideo(aet, "GAM_CMN_TARGET_HAND");
				out.aetLoaded = true;
			};

			auto populateCommonSpr = [&](SprSet& spr, GameCommonBundle& out)
			{
				renderer.UploadToGPUFreeCPUMemory(spr);
				auto& s = out.sprites;
				s.ButtonTrail = findSprite(spr, "KISEKI");
				s.ButtonSyncLine = findSprite(spr, "KISEKI_SYNC");

				static constexpr const char* kPadSprStem[4][4] = {
					{ "BTN_SANKAKU", "BTN_SHIKAKU", "BTN_BATSU",  "BTN_MARU" },
					{ "BTN_X",       "BTN_Y",       "BTN_B",      "BTN_A" },
					{ "BTN_UP02",    "BTN_LEFT02",  "BTN_DOWN02", "BTN_RIGHT02" },
					{ "BTN_UP01",    "BTN_LEFT01",  "BTN_DOWN01", "BTN_RIGHT01" },
				};
				for (size_t si = 0; si < 4; ++si)
				{
					for (size_t i = 0; i < 4; ++i)
					{
						s.TapPadOff[si][i] = findSprite(spr, std::string(kPadSprStem[si][i]) + "_OFF");
						s.TapPadOn[si][i] = findSprite(spr, std::string(kPadSprStem[si][i]) + "_ON");
					}
				}

				s.ComboNumbers[0] = findSprite(spr, "CMB_NUM_00");
				s.ComboNumbers[1] = findSprite(spr, "CMB_NUM_01");
				s.ComboNumbers[2] = findSprite(spr, "CMB_NUM_02");
				s.ComboNumbers[3] = findSprite(spr, "CMB_NUM_03");
				s.ComboNumbers[4] = findSprite(spr, "CMB_NUM_04");
				s.ComboNumbers[5] = findSprite(spr, "CMB_NUM_05");
				s.ComboNumbers[6] = findSprite(spr, "CMB_NUM_06");
				s.ComboNumbers[7] = findSprite(spr, "CMB_NUM_07");
				s.ComboNumbers[8] = findSprite(spr, "CMB_NUM_08");
				s.ComboNumbers[9] = findSprite(spr, "CMB_NUM_09");

				s.SyncInfoHoldScoreNumbers[0] = findSprite(spr, "SYNC_NUM_00");
				s.SyncInfoHoldScoreNumbers[1] = findSprite(spr, "SYNC_NUM_01");
				s.SyncInfoHoldScoreNumbers[2] = findSprite(spr, "SYNC_NUM_02");
				s.SyncInfoHoldScoreNumbers[3] = findSprite(spr, "SYNC_NUM_03");
				s.SyncInfoHoldScoreNumbers[4] = findSprite(spr, "SYNC_NUM_04");
				s.SyncInfoHoldScoreNumbers[5] = findSprite(spr, "SYNC_NUM_05");
				s.SyncInfoHoldScoreNumbers[6] = findSprite(spr, "SYNC_NUM_06");
				s.SyncInfoHoldScoreNumbers[7] = findSprite(spr, "SYNC_NUM_07");
				s.SyncInfoHoldScoreNumbers[8] = findSprite(spr, "SYNC_NUM_08");
				s.SyncInfoHoldScoreNumbers[9] = findSprite(spr, "SYNC_NUM_09");
				s.SyncInfoHoldScoreNumbers[10] = findSprite(spr, "SYNC_NUM_PLUS");

				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Triangle)] = findSprite(spr, "SYNC_ICON_SANKAKU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Square)] = findSprite(spr, "SYNC_ICON_SHIKAKU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Cross)] = findSprite(spr, "SYNC_ICON_BATSU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Circle)] = findSprite(spr, "SYNC_ICON_MARU");

				s.GaugeEdgeNormal = findSprite(spr, "GAUGE_BAR_EDGE");
				s.GaugeMidNormal = findSprite(spr, "GAUGE_BAR_MID");
				s.GaugeEdgeBlue = findSprite(spr, "GAUGE_BAR_EDGE_BLUE");
				s.GaugeMidBlue = findSprite(spr, "GAUGE_BAR_MID_BLUE");
				s.GaugeEdgeRed = findSprite(spr, "GAUGE_BAR_EDGE_RED");
				s.GaugeMidRed = findSprite(spr, "GAUGE_BAR_MID_RED");
				s.GaugeEdgeSafe = findSprite(spr, "GAUGE_BAR_EDGE_SAFE");
				s.GaugeMidSafe = findSprite(spr, "GAUGE_BAR_MID_SAFE");

				char sprNameBuf[32] = {};
				for (int d = 0; d < 10; ++d)
				{
					sprintf_s(sprNameBuf, "SCORE_NUM_%02d", d);
					s.ScoreNumbers[d] = findSprite(spr, sprNameBuf);
					sprintf_s(sprNameBuf, "ENERGY_NUM_%02d", d);
					s.EnergyNumbers[d] = findSprite(spr, sprNameBuf);
					sprintf_s(sprNameBuf, "ENERGY_RCH_NUM_%02d", d);
					s.EnergyReachNumbers[d] = findSprite(spr, sprNameBuf);
					sprintf_s(sprNameBuf, "LIFE_SAFE_NUM_%02d", d);
					s.LifeSafeNumbers[d] = findSprite(spr, sprNameBuf);
					sprintf_s(sprNameBuf, "LIFE_BONUS_NUM_%02d", d);
					s.LifeBonusNumbers[d] = findSprite(spr, sprNameBuf);
				}
				s.EnergyDot = findSprite(spr, "ENERGY_NUM_DOT");
				s.EnergyPercent = findSprite(spr, "ENERGY_NUM_PER");
				s.EnergyReachDot = findSprite(spr, "ENERGY_RCH_NUM_DOT");
				s.EnergyReachPercent = findSprite(spr, "ENERGY_RCH_NUM_PER");
				PrefixSprites(spr, "GAM_CMN_");
				out.sprLoaded = true;
			};

			std::unique_ptr<AetSet> loadedAet;
			std::unique_ptr<SprSet> loadedSpr;
			if (GetFutureIfReady(aetGameCommonFuture, loadedAet) && loadedAet != nullptr)
			{
				ps4Common.aet = std::move(loadedAet);
				populateCommonAet(*ps4Common.aet, ps4Common);
			}
			if (GetFutureIfReady(sprGameCommonFuture, loadedSpr) && loadedSpr != nullptr)
			{
				ps4Common.spr = std::move(loadedSpr);
				populateCommonSpr(*ps4Common.spr, ps4Common);
			}
			if (GetFutureIfReady(aetMixGameCommonFuture, loadedAet) && loadedAet != nullptr)
			{
				mixCommon.aet = std::move(loadedAet);
				populateCommonAet(*mixCommon.aet, mixCommon);
			}
			if (GetFutureIfReady(sprMixGameCommonFuture, loadedSpr) && loadedSpr != nullptr)
			{
				mixCommon.spr = std::move(loadedSpr);
				populateCommonSpr(*mixCommon.spr, mixCommon);
			}
			ApplyGameCommonMode(wantMixMode, &renderer);

			if (GetFutureIfReady(aetGameFuture, aetGame) && aetGame != nullptr)
			{
				layers.PracticeLevelInfoEasy = findLayer(*aetGame, "level_info_easy_prc");
				layers.PracticeLevelInfoNormal = findLayer(*aetGame, "level_info_normal_prc");
				layers.PracticeLevelInfoHard = findLayer(*aetGame, "level_info_hard_prc");
				layers.PracticeLevelInfoExtreme = findLayer(*aetGame, "level_info_extreme_prc");
				layers.PracticeLevelInfoExExtreme = findLayer(*aetGame, "level_info_extreme_extra_prc");
				layers.PracticeBackground = findLayer(*aetGame, "prc_bg");
				layers.PracticeGaugeBase = findLayer(*aetGame, "prc_gauge_base");
				layers.PracticeGaugeTime = findLayer(*aetGame, "prc_gauge_time");
				layers.PracticeGaugeBorderPlay = findLayer(*aetGame, "prc_gauge_border_play");
				layers.PracticeGaugeBorderRestart = findLayer(*aetGame, "prc_gauge_border_restart");
				layers.PracticeInfo = findLayer(*aetGame, "prc_info");

				layers.GamAddMainBaseFT = findLayer(*aetGame, "gam_add_main_base_ft");
				layers.GamAddMainBaseF = findLayer(*aetGame, "gam_add_main_base_f");
				layers.GamAddMainBaseT = findLayer(*aetGame, "gam_add_main_base_t");
				layers.GamBtnResumeFT = findLayer(*aetGame, "gam_btn_resume_ft");
				layers.GamBtnResumeF = findLayer(*aetGame, "gam_btn_resume_f");
				layers.GamBtnResumeT = findLayer(*aetGame, "gam_btn_resume_t");
				layers.GamBtnRetryFT = findLayer(*aetGame, "gam_btn_retry_ft");
				layers.GamBtnRetryF = findLayer(*aetGame, "gam_btn_retry_f");
				layers.GamBtnRetryT = findLayer(*aetGame, "gam_btn_retry_t");
				layers.GamBtnOptionFT = findLayer(*aetGame, "gam_btn_option_ft");
				layers.GamBtnOptionF = findLayer(*aetGame, "gam_btn_option_f");
				layers.GamBtnOptionT = findLayer(*aetGame, "gam_btn_option_t");
				layers.GamBtnBackFT = findLayer(*aetGame, "gam_btn_back_ft");
				layers.GamBtnBackF = findLayer(*aetGame, "gam_btn_back_f");
				layers.GamBtnBackT = findLayer(*aetGame, "gam_btn_back_t");
				layers.GamAddOptBaseFT = findLayer(*aetGame, "gam_add_opt_base_ft");
				layers.GamAddOptBaseF = findLayer(*aetGame, "gam_add_opt_base_f");
				layers.GamAddOptBaseT = findLayer(*aetGame, "gam_add_opt_base_t");
				layers.GamOptBaseBgmFT = findLayer(*aetGame, "gam_opt_base_bgm_ft");
				layers.GamOptBaseBgmF = findLayer(*aetGame, "gam_opt_base_bgm_f");
				layers.GamOptBaseBgmT = findLayer(*aetGame, "gam_opt_base_bgm_t");
				layers.GamOptBaseBtnFT = findLayer(*aetGame, "gam_opt_base_btn_ft");
				layers.GamOptBaseBtnF = findLayer(*aetGame, "gam_opt_base_btn_f");
				layers.GamOptBaseBtnT = findLayer(*aetGame, "gam_opt_base_btn_t");
				layers.GamOptBaseSeFT = findLayer(*aetGame, "gam_opt_base_se_ft");
				layers.GamOptBaseSeF = findLayer(*aetGame, "gam_opt_base_se_f");
				layers.GamOptBaseSeT = findLayer(*aetGame, "gam_opt_base_se_t");
				layers.GamOptBaseVibrationFT = findLayer(*aetGame, "gam_opt_base_vibration_ft");
				layers.GamOptBaseVibrationF = findLayer(*aetGame, "gam_opt_base_vibration_f");
				layers.GamOptBaseVibrationT = findLayer(*aetGame, "gam_opt_base_vibration_t");
				layers.GamOptBaseSpeakerFT = findLayer(*aetGame, "gam_opt_base_speaker_ft");
				layers.GamOptBaseSpeakerF = findLayer(*aetGame, "gam_opt_base_speaker_f");
				layers.GamOptBaseSpeakerT = findLayer(*aetGame, "gam_opt_base_speaker_t");
				layers.GamOptBaseTimingFT = findLayer(*aetGame, "gam_opt_base_timing_ft");
				layers.GamOptBaseTimingF = findLayer(*aetGame, "gam_opt_base_timing_f");
				layers.GamOptBaseTimingT = findLayer(*aetGame, "gam_opt_base_timing_t");
				layers.GamOptBaseTiming01FT = findLayer(*aetGame, "gam_opt_base_timing01_ft");
				layers.GamOptBaseTiming01F = findLayer(*aetGame, "gam_opt_base_timing01_f");
				layers.GamOptBaseTiming01T = findLayer(*aetGame, "gam_opt_base_timing01_t");
				layers.GamOptBaseTiming02FT = findLayer(*aetGame, "gam_opt_base_timing02_ft");
				layers.GamOptBaseTiming02F = findLayer(*aetGame, "gam_opt_base_timing02_f");
				layers.GamOptBaseTiming02T = findLayer(*aetGame, "gam_opt_base_timing02_t");
				layers.GamOptBaseBackFT = findLayer(*aetGame, "gam_opt_base_back_ft");
				layers.GamOptBaseBackF = findLayer(*aetGame, "gam_opt_base_back_f");
				layers.GamOptBaseBackT = findLayer(*aetGame, "gam_opt_base_back_t");
				layers.GamOptArrowL = findLayer(*aetGame, "gam_opt_arrow_l");
				layers.GamOptArrowR = findLayer(*aetGame, "gam_opt_arrow_r");
				layers.ResultAddBaseFT = findLayer(*aetGame, "result_add_base_ft");
				layers.ResultAddBaseF = findLayer(*aetGame, "result_add_base_f");
				layers.ResultAddBaseT = findLayer(*aetGame, "result_add_base_t");
				layers.ResultBtnRetryFT = findLayer(*aetGame, "result_btn_retry_ft");
				layers.ResultBtnRetryF = findLayer(*aetGame, "result_btn_retry_f");
				layers.ResultBtnRetryT = findLayer(*aetGame, "result_btn_retry_t");
				layers.ResultBtnBackFT = findLayer(*aetGame, "result_btn_back_ft");
				layers.ResultBtnBackF = findLayer(*aetGame, "result_btn_back_f");
				layers.ResultBtnBackT = findLayer(*aetGame, "result_btn_back_t");

				if (layers.PracticeGaugeBase != nullptr && layers.PracticeGaugeBase->GetCompItem() != nullptr)
				{
					layers.PracticeGaugeBaseNumPointMin = layers.PracticeGaugeBase->GetCompItem()->FindLayer("p_prc_num_min_rt");
					layers.PracticeGaugeBaseNumPointSec = layers.PracticeGaugeBase->GetCompItem()->FindLayer("p_prc_num_sec_rt");
					layers.PracticeGaugeBaseNumPointMS = layers.PracticeGaugeBase->GetCompItem()->FindLayer("p_prc_num_frm_rt");
				}

				videos.PracticeBackgroundCommon = findVideo(*aetGame, "PS4_GAME_PRC_BG_CMN");
				videos.PracticeColorBlack = findVideo(*aetGame, "PS4_GAME_COL_BLACK");
				videos.PracticeLogoDummy = findVideo(*aetGame, "PS4_GAME_SONG_LOGO_DUMMY");
				videos.PracticeCoverDummy = findVideo(*aetGame, "PS4_GAME_SONG_JK_DUMMY");
				videos.PracticeCoverShadow = findVideo(*aetGame, "PS4_GAME_SONG_JK_SDW");
				videos.PracticeBackgroundDummy = findVideo(*aetGame, "PS4_GAME_SONG_BG_DUMMY");

				if (layers.PracticeBackground != nullptr)
				{
					if (const auto& compItem = layers.PracticeBackground->GetCompItem(); compItem != nullptr)
					{
						for (auto& layer : compItem->GetLayers())
						{
							const auto* videoItem = layer->GetVideoItem().get();
							if (videoItem == videos.PracticeLogoDummy.get())
								videos.PracticeLogoDummyParentLayer = layer;
							else if (videoItem == videos.PracticeCoverDummy.get())
								videos.PracticeCoverDummyParentLayer = layer;
							else if (videoItem == videos.PracticeBackgroundDummy.get())
								videos.PracticeBackgroundDummyParentLayer = layer;
						}

						auto copyLayerVideoToRenderOverride = [](auto& layer) { if (layer != nullptr) { layer->RenderOverride.LayerVideo = *layer->LayerVideo; } };
						copyLayerVideoToRenderOverride(videos.PracticeLogoDummyParentLayer);
						copyLayerVideoToRenderOverride(videos.PracticeCoverDummyParentLayer);
						copyLayerVideoToRenderOverride(videos.PracticeBackgroundDummyParentLayer);
					}
				}
			}

			if (GetFutureIfReady(sprGameFuture, sprGame) && sprGame != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprGame);
				sprites.PracticeNumbers = findSprite(*sprGame, "PRC_NUM24X36");
				sprites.OptNum38x46 = findSprite(*sprGame, "OPT_NUM38X46");
				sprites.OptTxtOn = findSprite(*sprGame, "OPT_TXT_ON");
				sprites.OptTxtOff = findSprite(*sprGame, "OPT_TXT_OFF");
				sprites.BgOpt01 = findSprite(*sprGame, "BG_OPT01");
				sprites.BgOpt02 = findSprite(*sprGame, "BG_OPT02");
				sprites.GamFtPlate = findSprite(*sprGame, "GAM_FT_PLATE");
				sprites.GamFtPlateSel01 = findSprite(*sprGame, "GAM_FT_PLATE_SEL01");
				sprites.GamFtPlateSel02 = findSprite(*sprGame, "GAM_FT_PLATE_SEL02");
				sprites.GamFPlate = findSprite(*sprGame, "GAM_F_PLATE");
				sprites.GamFPlateSel01 = findSprite(*sprGame, "GAM_F_PLATE_SEL01");
				sprites.GamFPlateSel02 = findSprite(*sprGame, "GAM_F_PLATE_SEL02");

				for (auto& spr : sprGame->Sprites)
					spr.Name = "PS4_GAME_" + spr.Name;
			}

			GetFutureIfReady(aetNswGameFuture, aetNswGame);
			if (GetFutureIfReady(sprNswGameFuture, sprNswGame) && sprNswGame != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprNswGame);
				PrefixSprites(*sprNswGame, "NSWGAM_GAME_");
			}

			if (GetFutureIfReady(aetAdvFuture, aetAdv) && aetAdv != nullptr)
			{
				layers.AdvBgFT = findLayer(*aetAdv, "adv_bg_ft__f");
				layers.AdvBgF = findLayer(*aetAdv, "adv_bg_f__f");
				layers.AdvBgT = findLayer(*aetAdv, "adv_bg_t__f");
				layers.AdvPressFT = findLayer(*aetAdv, "adv_txt_press_ft");
				layers.AdvPressF = findLayer(*aetAdv, "adv_txt_press_f");
				layers.AdvPressT = findLayer(*aetAdv, "adv_txt_press_t");
			}
			if (GetFutureIfReady(sprAdvFuture, sprAdv) && sprAdv != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprAdv);
				PrefixSprites(*sprAdv, "PS4_ADV_");
			}

			if (GetFutureIfReady(aetCmnBgFuture, aetCmnBg) && aetCmnBg != nullptr)
			{
				layers.CmnBgFT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_ft");
				layers.CmnBgF = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_f");
				layers.CmnBgT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_t");
				if (!layers.CmnBgFT) layers.CmnBgFT = layers.CmnBgF = layers.CmnBgT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg");
			}
			if (GetFutureIfReady(sprCmnBgFuture, sprCmnBg) && sprCmnBg != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprCmnBg);
				PrefixSprites(*sprCmnBg, "NSWGAM_CMNBG_");
			}

			if (GetFutureIfReady(aetMenuFuture, aetMenu) && aetMenu != nullptr)
			{
				layers.MenuBgFT = findLayer(*aetMenu, "menu_bg_ft__f");
				layers.MenuBgF = findLayer(*aetMenu, "menu_bg_f__f");
				layers.MenuBgT = findLayer(*aetMenu, "menu_bg_t__f");
				layers.MenuDecoFT = findLayer(*aetMenu, "menu_deco_ft__f");
				layers.MenuDecoF = findLayer(*aetMenu, "menu_deco_f__f");
				layers.MenuDecoT = findLayer(*aetMenu, "menu_deco_t__f");
				layers.MenuHeaderFT = findLayer(*aetMenu, "menu_header_ft");
				layers.MenuHeaderF = findLayer(*aetMenu, "menu_header_f");
				layers.MenuHeaderT = findLayer(*aetMenu, "menu_header_t");
				layers.MenuFooter = findLayer(*aetMenu, "menu_footer_00");
				if (!layers.MenuFooter) layers.MenuFooter = findLayer(*aetMenu, "menu_footer");
				layers.MenuListIn = findLayer(*aetMenu, "menu_list_in02");

				// All 6 Future Tone main menu tabs (0 = Rhythm Game & 5 = Settings active; 1..4 are stubs)
				static constexpr const char* kCharaNames[6] = {
					"menu_chara_game", "menu_chara_custom", "menu_chara_pv",
					"menu_chara_myroom", "menu_chara_store", "menu_chara_option"
				};
				static constexpr const char* kPlateNames[6] = {
					"menu_plate_game", "menu_plate_custom", "menu_plate_pv",
					"menu_plate_myroom", "menu_plate_store", "menu_plate_option"
				};
				static constexpr const char* kPlateSelNames[6][3] = {
					{ "menu_plate_game_sel_ft", "menu_plate_game_sel_f", "menu_plate_game_sel_t" },
					{ "menu_plate_custom_sel_ft", "menu_plate_custom_sel_f", "menu_plate_custom_sel_t" },
					{ "menu_plate_pv_sel_ft", "menu_plate_pv_sel_f", "menu_plate_pv_sel_t" },
					{ "menu_plate_myroom_sel_ft", "menu_plate_myroom_sel_f", "menu_plate_myroom_sel_t" },
					{ "menu_plate_store_sel_ft", "menu_plate_store_sel_f", "menu_plate_store_sel_t" },
					{ "menu_plate_option_sel_ft", "menu_plate_option_sel_f", "menu_plate_option_sel_t" },
				};
				static constexpr const char* kTxtNames[6] = {
					"menu_txt_game", "menu_txt_custom", "menu_txt_pv",
					"menu_txt_myroom", "menu_txt_store", "menu_txt_option"
				};
				for (int i = 0; i < 6; ++i)
				{
					layers.MenuChara[i] = findLayer(*aetMenu, kCharaNames[i]);
					layers.MenuPlate[i] = findLayer(*aetMenu, kPlateNames[i]);
					layers.MenuPlateSelFT[i] = findLayer(*aetMenu, kPlateSelNames[i][0]);
					layers.MenuPlateSelF[i] = findLayer(*aetMenu, kPlateSelNames[i][1]);
					layers.MenuPlateSelT[i] = findLayer(*aetMenu, kPlateSelNames[i][2]);
					layers.MenuTxt[i] = findLayer(*aetMenu, kTxtNames[i]);
				}

				layers.GameHeaderFT = findLayer(*aetMenu, "game_header_ft");
				layers.GameHeaderF = findLayer(*aetMenu, "game_header_f");
				layers.GameHeaderT = findLayer(*aetMenu, "game_header_t");
				layers.GameFooter = findLayer(*aetMenu, "game_footer_00");
				if (!layers.GameFooter) layers.GameFooter = findLayer(*aetMenu, "game_footer");
				layers.SongBelt = findLayer(*aetMenu, "belt");
				layers.SongBeltExtra = findLayer(*aetMenu, "belt_extra");
				layers.SortBase = findLayer(*aetMenu, "sort_base");
				layers.SortSetName = findLayer(*aetMenu, "sort_set_name");
				layers.SortSetLevel = findLayer(*aetMenu, "sort_set_level");
				layers.SortSetClear = findLayer(*aetMenu, "sort_set_clear");
				for (int i = 0; i < 12; ++i)
				{
					char buf[32];
					std::snprintf(buf, sizeof(buf), "sort_name_%02d", i + 1);
					layers.SortNames[i] = findLayer(*aetMenu, buf);
				}
				layers.SortName = layers.SortNames[0];
				layers.LevelTabs[0] = findLayer(*aetMenu, "level_easy");
				layers.LevelTabs[1] = findLayer(*aetMenu, "level_nomal");
				layers.LevelTabs[2] = findLayer(*aetMenu, "level_hard");
				layers.LevelTabs[3] = findLayer(*aetMenu, "level_extreme");
				layers.LevelTabs[4] = findLayer(*aetMenu, "level_ex_extreme");
				layers.SongListLoop = findLayer(*aetMenu, "song_list_loop");
				static constexpr const char* kSongBaseNames[5] = {
					"song_list_base_easy", "song_list_base_nomal", "song_list_base_hard",
					"song_list_base_extreme", "song_list_base_extra_extreme"
				};
				static constexpr const char* kSongSelNames[5] = {
					"song_list_base_easy_sel", "song_list_base_nomal_sel", "song_list_base_hard_sel",
					"song_list_base_extreme_sel", "song_list_base_extra_extreme_sel"
				};
				for (int i = 0; i < 5; ++i)
				{
					layers.SongListBase[i] = findLayer(*aetMenu, kSongBaseNames[i]);
					layers.SongListBaseSel[i] = findLayer(*aetMenu, kSongSelNames[i]);
				}
				layers.UserInfo = findLayer(*aetMenu, "user_info");
				layers.SettingBase01 = findLayer(*aetMenu, "setting_base01");
				layers.ConfStartBtnGame = findLayer(*aetMenu, "conf_start_btn_game");
			}
			if (GetFutureIfReady(sprMenuFuture, sprMenu) && sprMenu != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprMenu);
				PrefixSprites(*sprMenu, "PS4_MENU_");
			}
			GetFutureIfReady(aetSongSortFuture, aetSongSort);
			if (GetFutureIfReady(sprSongSortFuture, sprSongSort) && sprSongSort != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprSongSort);
				PrefixSprites(*sprSongSort, "NSWGAM_SONGSELECTOR_");
			}

			if (GetFutureIfReady(aetOptFuture, aetOpt) && aetOpt != nullptr)
			{
				layers.OptTopMenuLoopFT = findLayer(*aetOpt, "option_top_menu loop_ft");
				layers.OptTopMenuLoopF = findLayer(*aetOpt, "option_top_menu loop_f");
				layers.OptTopMenuLoopT = findLayer(*aetOpt, "option_top_menu loop_t");
				static constexpr const char* kOptTopNames[6] = {
					"option_top_menu_sound", "option_top_menu_display", "option_top_menu_graphic",
					"option_top_menu_npr__f", "option_top_menu_autosave__f", "option_top_menu_save"
				};
				for (int i = 0; i < 6; ++i)
					layers.OptTopButtons[i] = findLayer(*aetOpt, kOptTopNames[i]);
				for (int i = 0; i < 8; ++i)
				{
					char buf[32];
					sprintf_s(buf, "option_submenu_%02d__f", i + 1);
					layers.OptSubmenuRows[i] = findLayer(*aetOpt, buf);
				}
				layers.OptFooterFT = findLayer(*aetOpt, "footer_01_ft");
				layers.OptFooterF = findLayer(*aetOpt, "footer_01_f");
				layers.OptFooterT = findLayer(*aetOpt, "footer_01_t");
			}
			if (GetFutureIfReady(sprOptFuture, sprOpt) && sprOpt != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprOpt);
				sprites.OptMainBase02 = findSprite(*sprOpt, "MAIN_BASE02");
				sprites.OptMainBase02Sel1 = findSprite(*sprOpt, "MAIN_BASE02_SEL_1");
				sprites.OptMainBase02Sel2 = findSprite(*sprOpt, "MAIN_BASE02_SEL_2");
				sprites.OptArrowS = findSprite(*sprOpt, "ARROW_S");
				sprites.OptBgTitleFT = findSprite(*sprOpt, "CMN_BG_TITLE_FT");
				PrefixSprites(*sprOpt, "NSWGAM_OPTION_");
			}
			if (GetFutureIfReady(aetCmnFuture, aetCmn) && aetCmn != nullptr)
			{
				// Loading screen layers resolved dynamically in DrawFrontendUI.
			}
			if (GetFutureIfReady(sprCmnFuture, sprCmn) && sprCmn != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprCmn);
				PrefixSprites(*sprCmn, "PS4_CMN_");
			}
			if (GetFutureIfReady(aetResultFuture, aetResult) && aetResult != nullptr)
			{
				// Result compositions are resolved dynamically from aetResult's scene during DrawResultMenu.
			}
			if (GetFutureIfReady(sprResultFuture, sprResult) && sprResult != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprResult);
				sprites.ResultAhvNum = findSprite(*sprResult, "AHV_NUM46X46");
				sprites.ResultCtNum = findSprite(*sprResult, "CT_NUM34X32");
				sprites.ResultFsNum = findSprite(*sprResult, "FS_NUM34X32");
				sprites.ResultScoNum34 = findSprite(*sprResult, "SCO_NUM34X32");
				sprites.ResultScoNum46 = findSprite(*sprResult, "SCO_NUM46X44");
				sprites.ResultVpNum = findSprite(*sprResult, "VP_NUM58X58");
				PrefixSprites(*sprResult, "PS4_RESULT_");
			}

			if (GetFutureIfReady(sprFont36Future, sprFont36) && sprFont36 != nullptr)
			{
				renderer.UploadToGPUFreeCPUMemory(*sprFont36);
			}

			if (GetFutureIfReady(fontMapFuture, fontMap) && fontMap != nullptr)
			{
				font36Index = FindIndexOf(fontMap->Fonts, [](auto& font) { return font.GetFontSize() == ivec2(36); });
				fontPracticeNumIndex = FindIndexOf(fontMap->Fonts, [](auto& font) { return font.GetFontSize() == ivec2(24, 30); });
			}

			if (const auto font36 = GetFont36(); font36 != nullptr && sprFont36 != nullptr)
			{
				// Always keep original Future Tone spr_fnt_36 everywhere by default;
				// real OpenType RodinWanpakuPro (rodinFont) is drawn directly for Options, Customization, Cover, and Modifiers preview!
				if (font36->Texture == nullptr && !sprFont36->TexSet.Textures.empty())
					font36->Texture = sprFont36->TexSet.Textures.front();
			}

			if (const auto fontNum = GetFontPracticeNum(); fontNum != nullptr && fontNum->Texture == nullptr && sprGame != nullptr)
			{
				if (sprites.PracticeNumbers != nullptr && InBounds(sprites.PracticeNumbers->TextureIndex, sprGame->TexSet.Textures))
				{
					fontNum->Texture = sprGame->TexSet.Textures[sprites.PracticeNumbers->TextureIndex];
					fontNum->SpritePixelRegion = sprites.PracticeNumbers->PixelRegion;
				}
			}
		}

		void SetGameTheme(GameTheme theme) { gameTheme = theme; }

		void SetAetSprGetter(Render::Renderer2D& renderer) const
		{
			renderer.Aet().SetSprGetter([this](const Aet::VideoSource& source) -> Render::TexSprView
			{
				for (const SprSet* s : { sprGameCommon.get(), mixCommon.spr.get(), ps4Common.spr.get(), sprNswGame.get(), sprGame.get(), sprAdv.get(), sprMenu.get(), sprSongSort.get(), sprCmnBg.get(), sprOpt.get(), sprCmn.get(), sprResult.get(), frontendFtOption.get(), frontendCustomSpr.get() })
				{
					if (auto result = Render::SprSetNameStringSprGetterExact(source, s); result)
						return result;
				}
				return Render::NullSprGetter(source);
			});
		}

		void SetCenteredScaledRenderOverrideIf(const Aet::Layer& layer, const Aet::Video& videoItem, Render::TexSprView texSpr) const
		{
			if (texSpr)
			{
				// Overrides own their keyframe arrays; a newly loaded frontend
				// placeholder has no override keys until we copy its native video.
				layer.RenderOverride.LayerVideo = *layer.LayerVideo;
				layer.RenderOverride.UseLayerVideo = true;
				layer.RenderOverride.LayerVideoNoParentTransform = true;
				layer.RenderOverride.UseTexSpr = true;
				layer.RenderOverride.Tex = texSpr.Tex;
				layer.RenderOverride.Spr = texSpr.Spr;

				auto& oldTransform2D = layer.LayerVideo->Transform;
				auto& newTransform2D = layer.RenderOverride.LayerVideo.Transform;
				const auto oldSprSize = vec2(texSpr.Spr->GetSize());
				const auto newSprSize = vec2(videoItem.Size) * vec2(oldTransform2D.Scale.X.Keys[0].Value, oldTransform2D.Scale.Y.Keys[0].Value);
				newTransform2D.Origin.X.Keys[0].Value = (oldSprSize.x * 0.5f);
				newTransform2D.Origin.Y.Keys[0].Value = (oldSprSize.y * 0.5f);
				newTransform2D.Scale.X.Keys[0].Value = (newSprSize.x / oldSprSize.x);
				newTransform2D.Scale.Y.Keys[0].Value = (newSprSize.y / oldSprSize.y);
			}
			else
			{
				layer.RenderOverride.UseLayerVideo = false;
				layer.RenderOverride.UseTexSpr = false;
			}
		}

		void DrawBackground(Render::Renderer2D& renderer, const BackgroundData& background) const
		{
			if (aetGame == nullptr || sprGame == nullptr || layers.PracticeBackground == nullptr)
				return;

			if (const auto& compItem = layers.PracticeBackground->GetCompItem(); compItem != nullptr)
			{
				for (auto& layer : compItem->GetLayers())
				{
					const auto* videoItem = layer->GetVideoItem().get();
					if (videoItem == videos.PracticeBackgroundCommon.get())
						layer->SetIsVisible(background.DrawGrid);
					else if (videoItem == videos.PracticeColorBlack.get())
						layer->SetIsVisible(background.DrawDim);
					else if (videoItem == videos.PracticeLogoDummy.get())
					{
						layer->SetIsVisible(background.DrawLogo);
						SetCenteredScaledRenderOverrideIf(*layer, *videoItem, background.LogoSprite);
					}
					else if (videoItem == videos.PracticeCoverDummy.get())
					{
						layer->SetIsVisible(background.DrawCover);
						SetCenteredScaledRenderOverrideIf(*layer, *videoItem, background.CoverSprite);
					}
					else if (videoItem == videos.PracticeCoverShadow.get())
						layer->SetIsVisible(background.DrawCover);
					else if (videoItem == videos.PracticeBackgroundDummy.get())
					{
						layer->SetIsVisible(background.DrawBackground);
						SetCenteredScaledRenderOverrideIf(*layer, *videoItem, background.BackgroundSprite);
					}
				}
			}

			const auto playbackFrame = background.PlaybackTime.ToFrames();
			TryDrawLayerLooped(renderer, layers.PracticeBackground, playbackFrame);
		}

		void DrawHUD(Render::Renderer2D& renderer, const HUDData& hud) const
		{
			if (aetGameCommon == nullptr || sprGameCommon == nullptr || aetGame == nullptr || sprGame == nullptr || sprFont36 == nullptr)
				return;

			const auto playbackFrame = hud.PlaybackTime.ToFrames();
			switch (gameTheme)
			{
			case GameTheme::PS4FutureTone: TryDrawLayerLooped(renderer, layers.FrameUpFT, playbackFrame); TryDrawLayerLooped(renderer, layers.FrameBottomFT, playbackFrame); break;
			case GameTheme::PS4FutureSound: TryDrawLayerLooped(renderer, layers.FrameUpF, playbackFrame); TryDrawLayerLooped(renderer, layers.FrameBottomF, playbackFrame); break;
			case GameTheme::PS4ColorfulTone: TryDrawLayerLooped(renderer, layers.FrameUpT, playbackFrame); TryDrawLayerLooped(renderer, layers.FrameBottomT, playbackFrame); break;
			default: break;
			}

			TryDrawLayerLooped(renderer, layers.LifeGauge, playbackFrame);
			TryDrawLayerLooped(renderer, layers.LifeGaugeInsurance, playbackFrame);
			TryDrawLayerLooped(renderer, layers.SongIconLoop, playbackFrame);

			switch (hud.Difficulty)
			{
			case Difficulty::Easy: TryDrawLayerLooped(renderer, layers.PracticeLevelInfoEasy, playbackFrame); break;
			case Difficulty::Normal: TryDrawLayerLooped(renderer, layers.PracticeLevelInfoNormal, playbackFrame); break;
			case Difficulty::Hard: TryDrawLayerLooped(renderer, layers.PracticeLevelInfoHard, playbackFrame); break;
			case Difficulty::Extreme: TryDrawLayerLooped(renderer, layers.PracticeLevelInfoExtreme, playbackFrame); break;
			case Difficulty::ExExtreme: TryDrawLayerLooped(renderer, layers.PracticeLevelInfoExExtreme, playbackFrame); break;
			default: break;
			}

			TryDrawLayerLooped(renderer, layers.PracticeGaugeBase, playbackFrame);
			DrawHUDPracitceTime(renderer, hud.PlaybackTime);

			const f32 progress = Clamp(static_cast<f32>(hud.PlaybackTime / hud.Duration), 0.0f, 1.0f);
			const f32 restartProgress = Clamp(static_cast<f32>(hud.RestartTime / hud.Duration), 0.0f, 1.0f);
			TryDrawLayer(renderer, layers.PracticeGaugeTime, progress * 100.0f);
			TryDrawLayer(renderer, layers.PracticeGaugeBorderRestart, restartProgress * 100.0f);

			if (hud.DrawPracticeInfo && layers.PracticeInfo != nullptr)
				renderer.Aet().DrawLayer(*layers.PracticeInfo, 11.0f);

			if (const auto* font = GetFont36(); font != nullptr && !hud.SongTitle.empty())
				renderer.Font().DrawBorder(*font, hud.SongTitle, TryGetTransform(layers.SongTitle, playbackFrame));
		}

		void DrawSpriteCentered(Render::Renderer2D& renderer, Spr* spr, vec2 pos, vec2 scale = vec2(1.0f)) const
		{
			if (!spr || !InBounds(spr->TextureIndex, sprGameCommon->TexSet.Textures))
				return;
			const auto* tex = sprGameCommon->TexSet.Textures[spr->TextureIndex].get();
			const vec2 origin = vec2(spr->PixelRegion.z, spr->PixelRegion.w) * 0.5f;
			renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), origin, pos, 0.0f, scale, spr->PixelRegion, Graphics::AetBlendMode::Normal, 1.0f));
		}

		void DrawGameSprite(Render::Renderer2D& renderer, Spr* spr, vec2 pos, vec2 scale = vec2(1.0f), f32 opacity = 1.0f, Graphics::AetBlendMode blend = Graphics::AetBlendMode::Normal) const
		{
			if (!spr || sprGame == nullptr || !InBounds(spr->TextureIndex, sprGame->TexSet.Textures))
				return;
			const auto* tex = sprGame->TexSet.Textures[spr->TextureIndex].get();
			const vec2 origin = vec2(spr->PixelRegion.z, spr->PixelRegion.w) * 0.5f;
			renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), origin, pos, 0.0f, scale, spr->PixelRegion, blend, opacity));
		}

		const std::shared_ptr<Aet::Layer>& PickTheme(const std::shared_ptr<Aet::Layer>& ft, const std::shared_ptr<Aet::Layer>& f, const std::shared_ptr<Aet::Layer>& t) const
		{
			switch (gameTheme)
			{
			case GameTheme::PS4FutureTone: return ft;
			case GameTheme::PS4FutureSound: return f;
			default: return t;
			}
		}

		void DrawOptNumber(Render::Renderer2D& renderer, const char* text, vec2 centerPos, f32 scale = 1.0f) const
		{
			if (!sprites.OptNum38x46 || sprGame == nullptr || !InBounds(sprites.OptNum38x46->TextureIndex, sprGame->TexSet.Textures))
				return;
			const auto* tex = sprGame->TexSet.Textures[sprites.OptNum38x46->TextureIndex].get();
			const auto& basePr = sprites.OptNum38x46->PixelRegion;
			constexpr f32 glyphW = 40.0f;
			constexpr f32 glyphH = 48.0f;
			const f32 advance = 34.0f * scale;
			const size_t len = std::strlen(text);
			if (len == 0)
				return;
			const f32 startX = centerPos.x - static_cast<f32>(len - 1) * advance * 0.5f;
			for (size_t i = 0; i < len; ++i)
			{
				i32 tile = -1;
				const char ch = text[i];
				if (ch >= '0' && ch <= '9') tile = ch - '0';
				else if (ch == '+') tile = 10;
				else if (ch == '-') tile = 11;
				else if (ch == '.') tile = 12;
				if (tile < 0)
					continue;
				const vec4 pr(basePr.x + tile * glyphW, basePr.y, glyphW, glyphH);
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), vec2(glyphW * 0.5f, glyphH * 0.5f), vec2(startX + i * advance, centerPos.y), 0.0f, vec2(scale), pr, Graphics::AetBlendMode::Normal, 1.0f));
			}
		}

		void DrawScoreDigits(Render::Renderer2D& renderer, i64 totalScore, vec2 rightMostCenterPos = vec2(1868.0f, 40.0f), f32 stepX = 48.0f, f32 scale = 1.0f, frame_t playbackFrame = 0.0f, bool useAetPlaceholders = false, f32 yOffset = 0.0f, f32 xOffset = 0.0f) const
		{
			i64 val = Clamp<i64>(totalScore, 0, 9999999);
			for (i32 i = 0; i < 7; ++i)
			{
				const i32 d = static_cast<i32>(val % 10);
				vec2 pos(rightMostCenterPos.x - i * stepX * scale, rightMostCenterPos.y);
				vec2 sc(scale);
				if (useAetPlaceholders && layers.ScoreDigits[i] != nullptr)
				{
					const auto tf = TryGetTransform(layers.ScoreDigits[i], playbackFrame);
					pos = tf.Position;
					pos += vec2(xOffset, yOffset);
					sc = tf.Scale * scale;
				}
				DrawSpriteCentered(renderer, sprites.ScoreNumbers[d], pos, sc);
				val /= 10;
			}
		}

		void DrawDifficultyBadge(Render::Renderer2D& renderer, Difficulty difficulty, frame_t playbackFrame, vec2 offset = vec2(0.0f)) const
		{
			std::shared_ptr<Aet::Layer> layer;
			switch (difficulty)
			{
			case Difficulty::Easy: layer = layers.LevelInfoEasy; break;
			case Difficulty::Normal: layer = layers.LevelInfoNormal; break;
			case Difficulty::Hard: layer = layers.LevelInfoHard; break;
			case Difficulty::Extreme: layer = layers.LevelInfoExtreme; break;
			case Difficulty::ExExtreme: layer = layers.LevelInfoExExtreme; break;
			default: break;
			}
			if (layer != nullptr && layer->Flags.VideoActive)
				renderer.Aet().DrawLayerLooped(*layer, playbackFrame, Graphics::Transform2D(offset));
		}

		static bool IsLayerActive(const std::shared_ptr<Aet::Layer>& layer)
		{
			return layer != nullptr && layer->Flags.VideoActive;
		}

		void TryDrawActiveLayer(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& layer, frame_t frame, const Graphics::Transform2D& transform = Graphics::Transform2D(vec2(0.0f))) const
		{
			if (IsLayerActive(layer)) renderer.Aet().DrawLayer(*layer, frame, transform);
		}

		void TryDrawActiveLayerLooped(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& layer, frame_t frame, const Graphics::Transform2D& transform = Graphics::Transform2D(vec2(0.0f))) const
		{
			if (IsLayerActive(layer)) renderer.Aet().DrawLayerLooped(*layer, frame, transform);
		}

		void DrawThemeFrames(Render::Renderer2D& renderer, frame_t playbackFrame, bool inDanger = false, bool drawBottom = true, const Graphics::Transform2D& topShift = vec2(0.0f), const Graphics::Transform2D& bottomShift = vec2(0.0f), f32 rightDx = 0.0f) const
		{
			auto drawTop = [&](const std::shared_ptr<Aet::Layer>& layer) {
				// Both plates share a composition. Anchor by sprite centre, not pivot.
				if (rightDx != topShift.Position.x)
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
						const auto& tf = obj.Transform;
						const f32 width = obj.Video ? static_cast<f32>(obj.Video->Size.x) : 0.0f;
						if (tf.Position.x + (width * 0.5f - tf.Origin.x) * tf.Scale.x < 960.0f) return false;
						auto shifted = extra;
						shifted.Position.x = rightDx;
						renderer.Aet().DrawObj(obj, shifted);
						return true;
					});
				TryDrawActiveLayerLooped(renderer, layer, playbackFrame, topShift);
				if (rightDx != topShift.Position.x) renderer.Aet().SetObjCallback({});
			};
			if (appliedMixMode)
			{
				drawTop(inDanger ? layers.FrameUpDangerFT : layers.FrameUpFT);
				return;
			}
			drawTop(PickTheme(layers.FrameUpFT, layers.FrameUpF, layers.FrameUpT));
			if (drawBottom)
				TryDrawActiveLayerLooped(renderer, PickTheme(layers.FrameBottomFT, layers.FrameBottomF, layers.FrameBottomT), playbackFrame, bottomShift);
			if (inDanger && gameTheme == GameTheme::PS4FutureTone)
			{
				drawTop(layers.FrameUpDangerFT);
				if (drawBottom)
					TryDrawActiveLayerLooped(renderer, layers.FrameBottomDangerFT, playbackFrame, bottomShift);
			}
		}

		void DrawFtPanelBox(Render::Renderer2D& renderer, vec2 centerPos, f32 widthScale, f32 heightScale, f32 opacity = 0.94f) const
		{
			if (!sprites.BgOpt01 || !sprites.BgOpt02 || sprGame == nullptr ||
				!InBounds(sprites.BgOpt01->TextureIndex, sprGame->TexSet.Textures) ||
				!InBounds(sprites.BgOpt02->TextureIndex, sprGame->TexSet.Textures))
				return;

			// BG_OPT01/02 are opaque on the right edge (u = width) and feather transparent to the left (u = 0).
			const auto drawHalf = [&](Spr* spr, vec2 pos, vec2 sc)
			{
				const auto* tex = sprGame->TexSet.Textures[spr->TextureIndex].get();
				const vec2 origin(spr->PixelRegion.z, spr->PixelRegion.w * 0.5f);
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), origin, pos, 0.0f, sc, spr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
			};

			const f32 halfHeight = 300.0f * heightScale;
			const vec2 bodyScale(widthScale, 60.0f * heightScale);
			const vec2 trimScale(widthScale, 1.0f);
			drawHalf(sprites.BgOpt02, centerPos, vec2(-bodyScale.x, bodyScale.y));
			drawHalf(sprites.BgOpt02, centerPos, bodyScale);
			drawHalf(sprites.BgOpt01, vec2(centerPos.x, centerPos.y - halfHeight), vec2(-trimScale.x, 1.0f));
			drawHalf(sprites.BgOpt01, vec2(centerPos.x, centerPos.y - halfHeight), trimScale);
			drawHalf(sprites.BgOpt01, vec2(centerPos.x, centerPos.y + halfHeight), vec2(-trimScale.x, 1.0f));
			drawHalf(sprites.BgOpt01, vec2(centerPos.x, centerPos.y + halfHeight), trimScale);
		}

		static constexpr Graphics::Transform2D ScaledTextTransform(vec2 pos, f32 scale)
		{
			return Graphics::Transform2D(vec2(0.0f), pos, 0.0f, vec2(scale), 1.0f);
		}

		void DrawFtPlateButton(Render::Renderer2D& renderer, vec2 centerPos, vec2 scale, std::string_view label, bool selected, f32 pulsePhase = 0.0f) const
		{
			Spr* plate = (gameTheme == GameTheme::PS4FutureSound) ? sprites.GamFPlate : sprites.GamFtPlate;
			Spr* sel1 = (gameTheme == GameTheme::PS4FutureSound) ? sprites.GamFPlateSel01 : sprites.GamFtPlateSel01;
			Spr* sel2 = (gameTheme == GameTheme::PS4FutureSound) ? sprites.GamFPlateSel02 : sprites.GamFtPlateSel02;
			if (!selected)
			{
				DrawGameSprite(renderer, plate, centerPos, scale, 0.92f);
			}
			else
			{
				DrawGameSprite(renderer, sel1, centerPos, scale, 1.0f);
				const f32 glowScale = 1.03f + 0.02f * std::sin(pulsePhase);
				DrawGameSprite(renderer, sel2, centerPos, scale * glowScale, 0.90f);
			}
			if (const auto* font = GetFont36(); font != nullptr && !label.empty())
			{
				const f32 fontScale = std::min(1.0f, scale.y) * 0.78f;
				const vec2 textSize = renderer.Font().Measure(*font, label) * fontScale;
				const vec2 textPos = centerPos - textSize * 0.5f;
				const vec3 inkColor = selected ? vec3(0.04f, 0.28f, 0.34f) : vec3(0.16f, 0.18f, 0.22f);
				renderer.Font().Draw(*font, label, ScaledTextTransform(textPos, fontScale), inkColor);
			}
		}

		void DrawTapModeOverlay(Render::Renderer2D& renderer, const PortableDsc::AdaptiveViewport& vp, const std::array<bool, 4>& lanePressed) const
		{
			const auto tap = PortableDsc::TapModeLayout::FromViewport(vp);
			const f32 lw = tap.laneWidth();
			const f32 padBandH = 195.0f;
			const f32 padTopY = vp.bottom - padBandH;

			// Subtle bottom Tap Mode bar spanning full screen width
			renderer.Draw(Render::RenderCommand2D(vec2(vp.left, padTopY), vec2(vp.width(), padBandH),
				vec4(0.01f, 0.025f, 0.06f, 0.42f)));
			renderer.Draw(Render::RenderCommand2D(vec2(vp.left, padTopY), vec2(vp.width(), 2.0f),
				vec4(0.30f, 0.88f, 0.98f, 0.48f)));

			static constexpr std::array<ButtonType, 4> kLaneButtons = {
				ButtonType::Triangle, ButtonType::Square, ButtonType::Cross, ButtonType::Circle
			};
			static constexpr std::array<vec4, 4> kLaneColors = {
				vec4(0.18f, 0.88f, 0.48f, 0.32f), // Triangle (green)
				vec4(0.92f, 0.42f, 0.72f, 0.32f), // Square (pink)
				vec4(0.28f, 0.62f, 0.98f, 0.32f), // Cross (blue)
				vec4(0.96f, 0.32f, 0.38f, 0.32f), // Circle (red)
			};

			// Uniform 1:1 icon scale (never stretched horizontally on wide or narrow displays)
			const size_t styleIdx = std::min<size_t>(static_cast<size_t>(activeIconStyle), 3);
			const f32 fallbackIconScale = Clamp(std::min(lw * 0.42f, padBandH * 0.72f) / 112.0f, 0.85f, 1.35f);

			for (i32 i = 0; i < 4; ++i)
			{
				const f32 lx = vp.left + lw * static_cast<f32>(i);
				if (i > 0)
					renderer.Draw(Render::RenderCommand2D(vec2(lx - 1.0f, padTopY), vec2(2.0f, padBandH),
						vec4(1.0f, 1.0f, 1.0f, 0.16f)));

				// Only light up the lane when actively held; idle pads stay clean.
				if (lanePressed[i])
				{
					renderer.Draw(Render::RenderCommand2D(vec2(lx, padTopY), vec2(lw, padBandH), kLaneColors[i]));
					renderer.Draw(Render::RenderCommand2D(vec2(lx, padTopY), vec2(lw, 6.0f),
						vec4(kLaneColors[i].r, kLaneColors[i].g, kLaneColors[i].b, 0.90f)));
				}

				// Authentic Mega Mix / Future Tone Tap Mode pad sprite (BTN_*_ON / BTN_*_OFF), 1:1 aspect ratio
				Spr* padSpr = lanePressed[i]
					? (sprites.TapPadOn[styleIdx][i] ? sprites.TapPadOn[styleIdx][i] : sprites.TapPadOn[0][i])
					: (sprites.TapPadOff[styleIdx][i] ? sprites.TapPadOff[styleIdx][i] : sprites.TapPadOff[0][i]);
				if (padSpr && sprGameCommon && InBounds(padSpr->TextureIndex, sprGameCommon->TexSet.Textures))
				{
					const auto* tex = sprGameCommon->TexSet.Textures[padSpr->TextureIndex].get();
					const vec2 sprSz(padSpr->PixelRegion.z, padSpr->PixelRegion.w);
					const f32 fitScale = Clamp(std::min((lw * 0.78f) / std::max(1.0f, sprSz.x), (padBandH * 0.82f) / std::max(1.0f, sprSz.y)), 0.55f, 1.25f);
					const f32 sc = lanePressed[i] ? (fitScale * 1.06f) : fitScale;
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), sprSz * 0.5f,
						vec2(tap.laneCenterX(i), tap.padCenterY), 0.0f, vec2(sc, sc), padSpr->PixelRegion,
						Graphics::AetBlendMode::Normal, lanePressed[i] ? 1.0f : 0.90f));
				}
				else if (const auto& btnLayer = layers.Buttons[static_cast<size_t>(kLaneButtons[i])])
				{
					const f32 sc = lanePressed[i] ? (fallbackIconScale * 1.10f) : fallbackIconScale;
					const Transform2D iconTf(vec2(0.0f), vec2(tap.laneCenterX(i), tap.padCenterY), 0.0f, vec2(sc, sc), lanePressed[i] ? 1.0f : 0.85f);
					DrawNativeGraph(renderer, btnLayer, 0.0f, iconTf);
				}
			}
		}

		void DrawChanceSuccessBanner(Render::Renderer2D& renderer, f32 elapsedSeconds) const
		{
			if (elapsedSeconds < 0.0f || !aetGameCommon || !sprGameCommon)
				return;
			SetAetSprGetter(renderer);
			if (layers.SuccessInfo)
			{
				const f32 frame = elapsedSeconds * 60.0f;
				const f32 maxFrame = std::max(1.0f, layers.SuccessInfo->EndFrame - 1.0f);
				if (frame <= maxFrame)
					DrawNativeGraph(renderer, layers.SuccessInfo, frame);
			}
		}

		void DrawArcadeHUD(Render::Renderer2D& renderer, const PortableDsc::ArcadeHUDData& hud) const
		{
			const bool tapMode = hud.Modifiers.tapMode;
			ApplyGameCommonMode(tapMode, &renderer);
			if (aetGameCommon == nullptr || sprGameCommon == nullptr || aetGame == nullptr || sprGame == nullptr || sprFont36 == nullptr)
				return;

			const auto playbackFrame = hud.PlaybackTime.ToFrames();
			const bool isMixUi = appliedMixMode;
			const bool inDanger = (hud.SafetyTimeRemaining <= 0.0 && hud.Life > 0 && hud.Life <= 64);
			const f32 screenLeft = hud.ScreenLeft;
			const f32 screenRight = (hud.ScreenRight > hud.ScreenLeft + 100.0f) ? hud.ScreenRight : 1920.0f;
			const f32 leftEdgeDx = screenLeft;
			const f32 rightEdgeDx = screenRight - 1920.0f;
			const Graphics::Transform2D topLeftShift(vec2(leftEdgeDx, hud.TopOffset));
			const Graphics::Transform2D topRightShift(vec2(rightEdgeDx, hud.TopOffset));
			Graphics::Transform2D bottomShift(vec2(screenLeft, hud.BottomOffset));
			bottomShift.Scale.x = (screenRight - screenLeft) / 1920.0f;
			DrawThemeFrames(renderer, playbackFrame, inDanger, !isMixUi, topLeftShift, bottomShift, rightEdgeDx);

			// 1. Life Gauge: anchored to top-left of screen without changing proportions.
			TryDrawActiveLayerLooped(renderer, layers.LifeGauge, playbackFrame, topLeftShift);
			const auto startTf = (layers.LifeGaugeStartL != nullptr) ? TryGetTransform(layers.LifeGaugeStartL, playbackFrame) : Transform2D(vec2(135.0f, 60.0f));
			const auto endTf = (layers.LifeGaugeEndR != nullptr) ? TryGetTransform(layers.LifeGaugeEndR, playbackFrame) : Transform2D(vec2(1321.0f, 60.0f));
			const f32 startX = startTf.Position.x + leftEdgeDx;
			const f32 endX = endTf.Position.x + leftEdgeDx;
			const f32 barScaleY = (startTf.Scale.y > 0.01f) ? startTf.Scale.y : 1.0f;
			const f32 totalBarWidth = std::max(24.0f, endX - startX);
			const f32 barCenterY = startTf.Position.y + hud.TopOffset + 11.0f * barScaleY;
			{
				const f32 maxLifeF = (hud.MaxLife > 0) ? static_cast<f32>(hud.MaxLife) : 255.0f;
				const f32 ratio = (hud.MaxLife > 0) ? Clamp(static_cast<f32>(hud.Life) / maxLifeF, 0.0f, 1.0f) : 0.0f;
				Spr* edgeSpr = sprites.GaugeEdgeNormal;
				Spr* midSpr = sprites.GaugeMidNormal;

				auto drawBarSegment = [&](Spr* eSpr, Spr* mSpr, f32 width, f32 opacity)
				{
					if (width <= 0.0f || !eSpr || !mSpr ||
						!InBounds(eSpr->TextureIndex, sprGameCommon->TexSet.Textures) ||
						!InBounds(mSpr->TextureIndex, sprGameCommon->TexSet.Textures))
						return;
					const auto* eTex = sprGameCommon->TexSet.Textures[eSpr->TextureIndex].get();
					const auto* mTex = sprGameCommon->TexSet.Textures[mSpr->TextureIndex].get();
					const f32 sprH = std::max(1.0f, eSpr->PixelRegion.w);
					const f32 sprScaleY = (22.0f * barScaleY) / sprH;
					const f32 edgeW = eSpr->PixelRegion.z * barScaleY;
					const f32 fillW = std::max(edgeW * 2.0f, width);
					const f32 midW = std::max(0.0f, fillW - edgeW * 2.0f);
					const vec2 origin(0.0f, sprH * 0.5f);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(eTex), origin, vec2(startX, barCenterY), 0.0f, vec2(barScaleY, sprScaleY), eSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
					if (midW > 0.0f)
						renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(mTex), origin, vec2(startX + edgeW, barCenterY), 0.0f, vec2(midW / std::max(1.0f, mSpr->PixelRegion.z), sprScaleY), mSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(eTex), origin, vec2(startX + fillW, barCenterY), 0.0f, vec2(-barScaleY, sprScaleY), eSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
				};

				if (ratio > 0.0f)
					drawBarSegment(edgeSpr, midSpr, totalBarWidth * ratio, 1.0f);

				if (hud.SafetyTimeRemaining > 0.0)
				{
					const f32 safeWidth = totalBarWidth * Clamp(64.0f / maxLifeF, 0.0f, 1.0f);
					drawBarSegment(sprites.GaugeEdgeSafe, sprites.GaugeMidSafe, safeWidth, 1.0f);
				}

				if (hud.MaxLife > 0 && hud.Life >= hud.MaxLife)
					TryDrawActiveLayerLooped(renderer, layers.LifeGaugeFull, playbackFrame, topLeftShift);
			}

			if (hud.SafetyTimeRemaining > 0.0 && IsLayerActive(layers.LifeSafeText))
			{
				const bool showCountdown = (hud.SafetyTimeRemaining <= 11.0);
				const i32 secs = Clamp<i32>(static_cast<i32>(std::floor(hud.SafetyTimeRemaining)), 0, 10);
				auto setSafeDigit = [&](const std::shared_ptr<Aet::Layer>& l, i32 digit, bool visible)
				{
					if (!l) return;
					l->RenderOverride.UseTexSpr = true;
					Spr* s = visible ? sprites.LifeSafeNumbers[Clamp(digit, 0, 9)] : nullptr;
					if (visible && s && InBounds(s->TextureIndex, sprGameCommon->TexSet.Textures))
					{
						l->RenderOverride.Tex = sprGameCommon->TexSet.Textures[s->TextureIndex].get();
						l->RenderOverride.Spr = s;
					}
					else
					{
						l->RenderOverride.Tex = nullptr;
						l->RenderOverride.Spr = nullptr;
					}
				};
				setSafeDigit(layers.LifeSafeNum10, (secs / 10) % 10, showCountdown);
				setSafeDigit(layers.LifeSafeNum01, secs % 10, showCountdown);
				const f32 safeX = isMixUi ? (startX + totalBarWidth * 0.25f) : (275.0f + leftEdgeDx);
				renderer.Aet().DrawLayerLooped(*layers.LifeSafeText, playbackFrame, Graphics::Transform2D(vec2(safeX, barCenterY)));
			}

			if (hud.LifeBonusAmount > 0 && hud.LifeBonusElapsed >= 0.0 && hud.LifeBonusElapsed < 1.0 && IsLayerActive(layers.LifeBonus))
			{
				const i32 bonusVal = Clamp<i32>(hud.LifeBonusAmount, 0, 999);
				const i32 d100 = (bonusVal / 100) % 10;
				const i32 d10 = (bonusVal / 10) % 10;
				const i32 d1 = bonusVal % 10;
				auto setBonusDigit = [&](const std::shared_ptr<Aet::Layer>& l, i32 digit, bool visible)
				{
					if (!l) return;
					l->RenderOverride.UseTexSpr = true;
					Spr* s = visible ? sprites.LifeBonusNumbers[Clamp(digit, 0, 9)] : nullptr;
					if (visible && s && InBounds(s->TextureIndex, sprGameCommon->TexSet.Textures))
					{
						l->RenderOverride.Tex = sprGameCommon->TexSet.Textures[s->TextureIndex].get();
						l->RenderOverride.Spr = s;
					}
					else
					{
						l->RenderOverride.Tex = nullptr;
						l->RenderOverride.Spr = nullptr;
					}
				};
				setBonusDigit(layers.LifeBonusNum3, d100, bonusVal >= 100);
				setBonusDigit(layers.LifeBonusNum2, d10, bonusVal >= 10);
				setBonusDigit(layers.LifeBonusNum1, d1, true);
				TryDrawActiveLayer(renderer, layers.LifeBonus, static_cast<frame_t>(hud.LifeBonusElapsed * 60.0), topLeftShift);
			}

			// 2. Song Icon, Difficulty badge, Song Title & Modifier Badges (top-left anchored, 1:1 proportions)
			TryDrawActiveLayerLooped(renderer, layers.SongIconLoop, playbackFrame, topLeftShift);
			DrawDifficultyBadge(renderer, hud.Difficulty, playbackFrame, vec2(leftEdgeDx, hud.TopOffset));
			if (const auto* font = GetFont36(); font != nullptr && !hud.SongTitle.empty() && IsLayerActive(layers.SongTitle))
			{
				auto titleTf = TryGetTransform(layers.SongTitle, playbackFrame);
				titleTf.Position.x += leftEdgeDx;
				titleTf.Position.y += hud.TopOffset;
				if (const auto& vid = layers.SongTitle->GetVideoItem(); vid != nullptr && vid->Size.x > 0)
				{
					const f32 maxW = static_cast<f32>(vid->Size.x);
					const vec2 measured = renderer.Font().Measure(*font, hud.SongTitle);
					if (measured.x > maxW)
						titleTf.Scale *= (maxW / std::max(1.0f, measured.x));
				}
				renderer.Font().DrawBorder(*font, hud.SongTitle, titleTf);
			}

			if (hud.Modifiers.hiSpeed || hud.Modifiers.hidden || hud.Modifiers.sudden)
			{
				TryDrawActiveLayerLooped(renderer, layers.OptionInfoBase, playbackFrame, topRightShift);
				if (hud.Modifiers.hiSpeed) TryDrawActiveLayerLooped(renderer, layers.OptionInfoHispeedA, playbackFrame, topRightShift);
				if (hud.Modifiers.hidden) TryDrawActiveLayerLooped(renderer, layers.OptionInfoHiddenA, playbackFrame, topRightShift);
				if (hud.Modifiers.sudden) TryDrawActiveLayerLooped(renderer, layers.OptionInfoSuddenA, playbackFrame, topRightShift);
			}
			if (hud.Autoplay)
			{
				if (const auto* font = GetFont36(); font != nullptr)
				{
					const vec2 autoPos = isMixUi
						? vec2((screenLeft + screenRight) * 0.5f, hud.TopOffset + 18.0f)
						: vec2(screenRight - 215.0f, hud.TopOffset + 92.0f);
					renderer.Font().DrawBorder(*font, "AUTOPLAY", ScaledTextTransform(autoPos, 0.68f), vec3(0.45f, 0.95f, 1.0f));
				}
			}

			// 3. Top-right Score (locked onto native frame_up_ft SCORE plate placeholders)
			DrawScoreDigits(renderer, hud.TotalScore, vec2(1868.0f + rightEdgeDx, hud.TopOffset + 40.0f), 48.0f, 1.0f, playbackFrame, true, hud.TopOffset, rightEdgeDx);

			// Integrated engine top-center semi-transparent Pause notch (double-tap activated, flush to top edge)
			if (hud.ShowTouchPauseButton)
			{
				EnsureCustomUiIcons(renderer);
				const f32 cx = (screenLeft + screenRight) * 0.5f;
				const f32 py = hud.TopOffset;
				const f32 pw = 188.0f;
				const f32 ph = 56.0f;
				const f32 op = hud.PauseDoubleTapArmed ? 0.85f : 0.48f;
				if (customPauseTex && !customPauseTex->MipMapsArray.empty() && !customPauseTex->MipMapsArray.front().empty())
				{
					const vec2 native = vec2(customPauseTex->MipMapsArray.front().front().Size);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(customPauseTex.get()),
						vec2(native.x * 0.5f, 0.0f), vec2(cx, py), 0.0f,
						vec2(pw / std::max(1.0f, native.x), ph / std::max(1.0f, native.y)),
						vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, op));
				}
				else
				{
					renderer.Draw(Render::RenderCommand2D(vec2(cx - pw * 0.5f, py), vec2(pw, ph), vec4(0.02f, 0.04f, 0.08f, op)));
				}
			}

			// Lyrics line at p_song_lyric_lt (only if visible and non-zero scaled in active AET; hidden in Mix Mode).
			if (!hud.CurrentLyric.empty() && IsLayerActive(layers.SongLyric))
			{
				if (const auto* font = GetFont36(); font != nullptr)
				{
					auto lyricTf = TryGetTransform(layers.SongLyric, playbackFrame);
					lyricTf.Position.y += hud.BottomOffset;
					if (std::abs(lyricTf.Scale.x) > 0.01f && std::abs(lyricTf.Scale.y) > 0.01f && lyricTf.Position.y < 1075.0f)
						renderer.Font().DrawBorder(*font, hud.CurrentLyric, lyricTf);
				}
			}

			// 4. Song Energy Gauge + Border/Great/Excellent Markers + Completion % Counter
			{
				const f32 pct = Clamp(static_cast<f32>(hud.CompletionPercent), 0.0f, 100.0f);
				const f32 border = Clamp(static_cast<f32>(hud.ClearBorderPercent), 0.0f, 100.0f);
				const f32 greatBorder = Clamp(static_cast<f32>(hud.GreatBorderPercent), 0.0f, 100.0f);
				const f32 excellentBorder = Clamp(static_cast<f32>(hud.ExcellentBorderPercent), 0.0f, 100.0f);
				const bool reached = (hud.CompletionPercent >= hud.ClearBorderPercent);

				const auto& baseLayer = PickTheme(layers.SongEnergyBaseFT, layers.SongEnergyBaseF, layers.SongEnergyBase);
				const auto& reachBaseLayer = PickTheme(layers.SongEnergyBaseReachFT, layers.SongEnergyBaseReachF, layers.SongEnergyBaseReach);
				const Graphics::Transform2D& energyShift = isMixUi ? topRightShift : bottomShift;
				// In PS4 gam_cmn, SongEnergyBase* is vis=1; in Mix Mode, frame_up_ft carries the backdrop and SongEnergyBase* is vis=0.
				TryDrawActiveLayer(renderer, baseLayer, border, energyShift);
				if (reached)
					TryDrawActiveLayer(renderer, reachBaseLayer, border, energyShift);

				if (reached || hud.OnClearPace)
				{
					TryDrawActiveLayer(renderer, layers.SongEnergyReach, pct, energyShift);
					if (reached)
						TryDrawActiveLayer(renderer, layers.SongEnergyEffReach, pct, energyShift);
					if (hud.CompletionPercent >= 100.0)
						TryDrawActiveLayerLooped(renderer, layers.SongEnergyFull, playbackFrame, energyShift);
				}
				else
				{
					TryDrawActiveLayer(renderer, layers.SongEnergyNormal, pct, energyShift);
					const f32 blinkPhase = 0.5f - 0.5f * std::cos(static_cast<f32>(hud.PlaybackTime.TotalSeconds()) * 16.0f);
					if (blinkPhase > 0.25f)
						TryDrawActiveLayer(renderer, layers.SongEnergyEffNormal, pct, energyShift);
				}
				const auto& edgeLineLayer = IsLayerActive(layers.SongEnergyEdgeLine02) ? layers.SongEnergyEdgeLine02 : layers.SongEnergyEdgeLine;
				if (pct > 0.0f && pct < 100.0f)
					TryDrawActiveLayer(renderer, edgeLineLayer, pct, energyShift);

				if (hud.CannotClear)
				{
					TryDrawActiveLayerLooped(renderer, layers.SongEnergyNotClear, playbackFrame, energyShift);
					TryDrawActiveLayer(renderer, layers.SongEnergyNotClearText, border, energyShift);
				}
				else
				{
					TryDrawActiveLayer(renderer, layers.SongEnergyClearText, border, energyShift);
				}

				const f32 evalScale = Clamp(static_cast<f32>(hud.EvaluatedPercent) / 100.0f, 0.0f, 1.0f);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorderExcellent, excellentBorder * evalScale, energyShift);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorderGreat, greatBorder * evalScale, energyShift);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorder, border * evalScale, energyShift);

				const auto& numArr = reached ? sprites.EnergyReachNumbers : sprites.EnergyNumbers;
				Spr* dotSpr = reached ? sprites.EnergyReachDot : sprites.EnergyDot;
				Spr* perSpr = reached ? sprites.EnergyReachPercent : sprites.EnergyPercent;

				const bool hasDecimalSlots = (layers.EnergyDigits[3] != nullptr); // p_energy_num04_c exists in PS4, omitted in Mix Mode
				auto drawEnergySlot = [&](size_t idx, Spr* spr, vec2 fallbackPos)
				{
					const auto& l = layers.EnergyDigits[idx];
					vec2 pos = fallbackPos;
					vec2 sc(1.0f);
					if (l != nullptr)
					{
						const auto tf = TryGetTransform(l, playbackFrame);
						pos = tf.Position;
						sc = tf.Scale;
					}
					pos.x = energyShift.Position.x + pos.x * energyShift.Scale.x;
					pos.y += energyShift.Position.y;
					sc.x *= energyShift.Scale.x;
					DrawSpriteCentered(renderer, spr, pos, sc);
				};

				if (hasDecimalSlots)
				{
					const i32 hundredths = Clamp<i32>(static_cast<i32>(std::round(hud.CompletionPercent * 100.0)), 0, 99999);
					const i32 d100 = hundredths / 10000;
					const i32 d10 = (hundredths / 1000) % 10;
					const i32 d1 = (hundredths / 100) % 10;
					const i32 f1 = (hundredths / 10) % 10;
					const i32 f2 = hundredths % 10;
					if (d100 > 0) drawEnergySlot(6, numArr[Clamp(d100, 0, 9)], vec2(45.0f, 1050.0f));
					if (d100 > 0 || d10 > 0) drawEnergySlot(5, numArr[d10], vec2(66.0f, 1050.0f));
					drawEnergySlot(4, numArr[d1], vec2(90.0f, 1050.0f));
					drawEnergySlot(3, dotSpr, vec2(114.0f, 1050.0f));
					drawEnergySlot(2, numArr[f1], vec2(129.0f, 1050.0f));
					drawEnergySlot(1, numArr[f2], vec2(153.0f, 1050.0f));
					drawEnergySlot(0, perSpr, vec2(177.0f, 1050.0f));
				}
				else
				{
					const i32 wholePct = Clamp<i32>(static_cast<i32>(std::floor(hud.CompletionPercent + 1e-4)), 0, 100);
					const i32 d100 = wholePct / 100;
					const i32 d10 = (wholePct / 10) % 10;
					const i32 d1 = wholePct % 10;
					if (d100 > 0) drawEnergySlot(6, numArr[Clamp(d100, 0, 9)], vec2(1840.0f, 88.0f));
					if (d100 > 0 || d10 > 0) drawEnergySlot(5, numArr[d10], vec2(1860.0f, 88.0f));
					drawEnergySlot(4, numArr[d1], vec2(1881.0f, 88.0f));
					drawEnergySlot(0, perSpr, vec2(1893.0f, 95.0f));
				}
			}

			if (hud.DrawTouchControls)
				DrawGameplayTouchControls(renderer, hud);
		}

		void DrawGameplayTouchControls(Render::Renderer2D& renderer, const PortableDsc::ArcadeHUDData& hud) const
		{
			const bool tapMode = hud.Modifiers.tapMode;
			ApplyGameCommonMode(tapMode, &renderer);
			if (aetGameCommon == nullptr || sprGameCommon == nullptr)
				return;
			SetAetSprGetter(renderer);
			const auto playbackFrame = hud.PlaybackTime.ToFrames();
			const f32 screenLeft = hud.ScreenLeft;
			const f32 screenRight = hud.ScreenRight;
			const Graphics::Transform2D bottomShift(vec2(0.0f, hud.BottomOffset));

			// 5. Authentic Tap Mode Bottom Pads: single draw per pad (ZERO doubling!) with
			// original pressed pose and smooth cubic ease-in-out return to idle on release.
			if (tapMode && !hud.ClassicControls && hud.TapPadOpacity > 0.005f)
			{
				const f32 padOpacity = Clamp(hud.TapPadOpacity, 0.0f, 1.0f);
				for (size_t i = 0; i < 4; ++i)
				{
					if (layers.TouchPads[i] == nullptr)
						continue;
					const auto& pad = *layers.TouchPads[i];
					const frame_t stIn = pad.FindMarkerFrame("st_in").value_or(0.0f);
					const frame_t edIn = pad.FindMarkerFrame("ed_in").value_or(11.0f);
					const frame_t stLp = pad.FindMarkerFrame("st_lp").value_or(16.0f);
					const frame_t edLp = pad.FindMarkerFrame("ed_lp").value_or(18.0f);
					const f32 rawGlow = Clamp(hud.TouchPadGlow[i], 0.0f, 1.0f);
					const f32 eased = rawGlow * rawGlow * (3.0f - 2.0f * rawGlow); // cubic ease-in-out

					frame_t padFrame = edIn;
					if (rawGlow >= 0.995f)
						padFrame = stLp + std::fmod(std::max(0.0f, playbackFrame), std::max(0.5f, edLp - stLp));
					else if (rawGlow > 0.001f)
						padFrame = edIn + (stLp - edIn) * eased;
					else if (playbackFrame >= 0.0f && playbackFrame < (edIn - stIn))
						padFrame = stIn + playbackFrame;

					Transform2D padTf = bottomShift;
					padTf.Opacity = padOpacity;
					renderer.Aet().DrawLayer(pad, padFrame, padTf);
				}
			}

			// 6. Classic Gamepad Mode: minimalist semi-transparent dark circular pads + synced
			// active NoteIconStyle symbols + corner QUAD pads + diagonal 2-note combo zones.
			// Left & Right clusters react INDEPENDENTLY via hud.ClassicButtonGlow[0..9]!
			if (hud.ClassicControls && hud.TapPadOpacity > 0.005f)
			{
				EnsureCustomUiIcons(renderer);
				PortableDsc::AdaptiveViewport gpVp {};
				gpVp.left = screenLeft;
				gpVp.right = screenRight;
				gpVp.top = hud.TopOffset;
				gpVp.bottom = 1080.0f + hud.BottomOffset;
				const auto gp = PortableDsc::ClassicGamepadLayout::FromViewport(gpVp);
				const f32 padOpacity = Clamp(hud.TapPadOpacity, 0.0f, 1.0f);
				static constexpr std::array<ButtonType, 4> kClassicBtnTypes = {
					ButtonType::Triangle, ButtonType::Square, ButtonType::Cross, ButtonType::Circle
				};
				auto drawCircle = [&](vec2 center, f32 radius, f32 alpha)
				{
					if (classicPadCircleTex && !classicPadCircleTex->MipMapsArray.empty() && !classicPadCircleTex->MipMapsArray.front().empty())
					{
						const vec2 native = vec2(classicPadCircleTex->MipMapsArray.front().front().Size);
						const f32 sc = (radius * 2.0f) / std::max(1.0f, native.x);
						renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(classicPadCircleTex.get()),
							native * 0.5f, center, 0.0f, vec2(sc, sc),
							vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, Clamp(alpha, 0.0f, 1.0f)));
					}
					else
					{
						renderer.Draw(Render::RenderCommand2D(center - vec2(radius), vec2(radius * 2.0f),
							vec4(0.04f, 0.05f, 0.08f, Clamp(alpha, 0.0f, 1.0f))));
					}
				};
				// Ultra-minimalist combo-zone touch cues between adjacent diamond buttons
				for (const auto& c : gp.combos)
					drawCircle(c.center, c.halfSize * 0.52f, 0.24f * padOpacity);

				// Main face buttons + corner QUAD buttons (each driven ONLY by its own physical slot!)
				for (size_t btnIdx = 0; btnIdx < gp.buttons.size(); ++btnIdx)
				{
					const auto& b = gp.buttons[btnIdx];
					const f32 rawG = Clamp(hud.ClassicButtonGlow[btnIdx], 0.0f, 1.0f);
					const f32 eased = rawG * rawG * (3.0f - 2.0f * rawG);
					const f32 pulseSc = 1.0f + 0.06f * eased;
					drawCircle(b.center, b.radius * pulseSc, (0.56f + 0.34f * eased) * padOpacity);
					const f32 iconAlpha = Clamp((0.72f + 0.28f * eased) * padOpacity, 0.0f, 1.0f);
					if (b.iconIndex >= 0 && b.iconIndex < 4)
					{
						if (const auto& btnL = layers.Buttons[static_cast<size_t>(kClassicBtnTypes[b.iconIndex])])
						{
							const f32 isc = (b.radius / 86.0f) * 1.12f * pulseSc;
							DrawNativeGraph(renderer, btnL, 0.0f, Transform2D(vec2(0.0f), b.center, 0.0f, vec2(isc), iconAlpha));
						}
					}
					else
					{
						// QUAD button: 4 mini synced icons in a diamond
						const f32 mOff = b.radius * 0.42f;
						const f32 mSc = (b.radius / 62.0f) * 0.44f * pulseSc;
						const std::array<vec2, 4> offsets = {{
							vec2(0.0f, -mOff), vec2(-mOff, 0.0f), vec2(0.0f, mOff), vec2(mOff, 0.0f)
						}};
						for (size_t k = 0; k < 4; ++k)
						{
							if (const auto& btnL = layers.Buttons[static_cast<size_t>(kClassicBtnTypes[k])])
								DrawNativeGraph(renderer, btnL, 0.0f, Transform2D(vec2(0.0f), b.center + offsets[k], 0.0f, vec2(mSc), iconAlpha));
						}
					}
				}
			}
		}

		void DrawPauseMenu(Render::Renderer2D& renderer, const PortableDsc::RenderPauseMenu& menu) const
		{
			if (!menu.active || aetGame == nullptr || sprGame == nullptr)
				return;
			SetAetSprGetter(renderer);

			auto pickTheme = [this](const std::shared_ptr<Aet::Layer>& ft, const std::shared_ptr<Aet::Layer>& f, const std::shared_ptr<Aet::Layer>& t) -> const std::shared_ptr<Aet::Layer>&
			{
				switch (gameTheme)
				{
				case GameTheme::PS4FutureTone: return ft;
				case GameTheme::PS4FutureSound: return f;
				default: return t;
				}
			};

			const f32 animFrames = static_cast<f32>(menu.animElapsed * 60.0);
			auto aetBaseFrame = [&](const std::shared_ptr<Aet::Layer>& l) -> frame_t
			{
				if (!l) return 0.0f;
				return PortableDsc::FrontendAetFrame(*l, menu.animElapsed);
			};
			auto aetButtonFrame = [&](const std::shared_ptr<Aet::Layer>& l, bool selected) -> frame_t
			{
				if (!l) return 0.0f;
				const frame_t stIn = l->FindMarkerFrame("st_in").value_or(0.0f);
				const frame_t edIn = l->FindMarkerFrame("ed_in").value_or(50.0f);
				const frame_t stLp = l->FindMarkerFrame("st_lp").value_or(51.0f);
				const frame_t edLp = l->FindMarkerFrame("ed_lp").value_or(110.0f);
				if (!selected)
					return std::min(edIn, stIn + animFrames);
				if (animFrames < 10.0f)
					return stIn + animFrames;
				return stLp + std::fmod(std::max(0.0f, animFrames - 10.0f), std::max(1.0f, edLp - stLp));
			};

			if (menu.screen == PortableDsc::PauseScreen::Main)
			{
				const auto& mainBase = pickTheme(layers.GamAddMainBaseFT, layers.GamAddMainBaseF, layers.GamAddMainBaseT);
				TryDrawLayer(renderer, mainBase, aetBaseFrame(mainBase));

				const std::array<std::shared_ptr<Aet::Layer>, 4> buttons =
				{
					pickTheme(layers.GamBtnResumeFT, layers.GamBtnResumeF, layers.GamBtnResumeT),
					pickTheme(layers.GamBtnRetryFT, layers.GamBtnRetryF, layers.GamBtnRetryT),
					pickTheme(layers.GamBtnOptionFT, layers.GamBtnOptionF, layers.GamBtnOptionT),
					pickTheme(layers.GamBtnBackFT, layers.GamBtnBackF, layers.GamBtnBackT),
				};
				for (i32 i = 0; i < static_cast<i32>(buttons.size()); ++i)
					TryDrawLayer(renderer, buttons[i], aetButtonFrame(buttons[i], i == menu.mainCursor));
				return;
			}

			const auto& optBase = pickTheme(layers.GamAddOptBaseFT, layers.GamAddOptBaseF, layers.GamAddOptBaseT);
			const frame_t optBaseFrame = aetBaseFrame(optBase);
			TryDrawLayer(renderer, optBase, optBaseFrame);

			const auto cur = static_cast<PortableDsc::PauseOptionItem>(menu.optionCursor);
			struct OptionLayerEntry
			{
				PortableDsc::PauseOptionItem item;
				std::shared_ptr<Aet::Layer> layer;
			};
			const std::array<OptionLayerEntry, 8> optionLayers =
			{{
				{ PortableDsc::PauseOptionItem::BgmVolume, pickTheme(layers.GamOptBaseBgmFT, layers.GamOptBaseBgmF, layers.GamOptBaseBgmT) },
				{ PortableDsc::PauseOptionItem::ButtonVolume, pickTheme(layers.GamOptBaseBtnFT, layers.GamOptBaseBtnF, layers.GamOptBaseBtnT) },
				{ PortableDsc::PauseOptionItem::SeVolume, pickTheme(layers.GamOptBaseSeFT, layers.GamOptBaseSeF, layers.GamOptBaseSeT) },
				{ PortableDsc::PauseOptionItem::Vibration, pickTheme(layers.GamOptBaseVibrationFT, layers.GamOptBaseVibrationF, layers.GamOptBaseVibrationT) },
				{ PortableDsc::PauseOptionItem::Speaker, pickTheme(layers.GamOptBaseSpeakerFT, layers.GamOptBaseSpeakerF, layers.GamOptBaseSpeakerT) },
				{ PortableDsc::PauseOptionItem::TimingCommon, pickTheme(layers.GamOptBaseTiming01FT, layers.GamOptBaseTiming01F, layers.GamOptBaseTiming01T) },
				{ PortableDsc::PauseOptionItem::TimingSong, pickTheme(layers.GamOptBaseTiming02FT, layers.GamOptBaseTiming02F, layers.GamOptBaseTiming02T) },
				{ PortableDsc::PauseOptionItem::Back, pickTheme(layers.GamOptBaseBackFT, layers.GamOptBaseBackF, layers.GamOptBaseBackT) },
			}};

			const bool timingSelected = (cur == PortableDsc::PauseOptionItem::TimingCommon || cur == PortableDsc::PauseOptionItem::TimingSong);
			const auto& timingContainer = pickTheme(layers.GamOptBaseTimingFT, layers.GamOptBaseTimingF, layers.GamOptBaseTimingT);
			TryDrawLayer(renderer, timingContainer, aetButtonFrame(timingContainer, timingSelected));
			for (const auto& entry : optionLayers)
				TryDrawLayer(renderer, entry.layer, aetButtonFrame(entry.layer, cur == entry.item));

			auto findOptSlot = [&](const char* name, vec2 fallbackPos) -> Transform2D
			{
				if (optBase != nullptr && optBase->GetCompItem() != nullptr)
				{
					if (auto slot = optBase->GetCompItem()->FindLayer(name); slot != nullptr && slot->LayerVideo != nullptr)
						return TryGetTransform(slot, optBaseFrame);
				}
				return Transform2D(fallbackPos);
			};

			// Map each PauseOptionItem to its exact placeholder slot index inside gam_add_opt_base_*
			// (note slot 02 in PS4 AET is unused; Btn SFX is row 03, SE is 04, Vib 05, Spk 06, TimingCommon 07, TimingSong 08).
			constexpr f32 kClassicRowY = 72.0f;
			const auto slot01Txt = findOptSlot("p_opt_txt01_c", vec2(1163.0f, 183.0f));
			const auto slot01ArrowL = findOptSlot("p_opt_arrow_l01_c", vec2(1028.0f, 183.0f));
			const auto slot01ArrowR = findOptSlot("p_opt_arrow_r01_c", vec2(1298.0f, 183.0f));

			// Classic presentation toggle sits above the native PS4 BgmVolume row
			// (y=183, top edge 121), matching the 812px width of gam_opt_base.
			DrawFtPlateButton(renderer, vec2(960.0f, kClassicRowY), vec2(1.705f, 0.54f), "", cur == PortableDsc::PauseOptionItem::ClassicControls, animFrames * 0.1f);
			if (const auto* font = GetFont36(); font != nullptr)
			{
				const vec3 lblCol = (cur == PortableDsc::PauseOptionItem::ClassicControls) ? vec3(0.04f, 0.30f, 0.36f) : vec3(0.18f, 0.22f, 0.28f);
				renderer.Font().Draw(*font, UiText(menu.settings.language, "classic_controls"),
					ScaledTextTransform(vec2(635.0f, kClassicRowY - 15.0f), 0.72f), lblCol);
			}

			auto drawGameSprCentered = [&](Spr* spr, vec2 pos, vec2 scale = vec2(1.0f))
			{
				if (!spr || !InBounds(spr->TextureIndex, sprGame->TexSet.Textures))
					return;
				const auto* tex = sprGame->TexSet.Textures[spr->TextureIndex].get();
				const vec2 origin = vec2(spr->PixelRegion.z, spr->PixelRegion.w) * 0.5f;
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), origin, pos, 0.0f, scale, spr->PixelRegion, Graphics::AetBlendMode::Normal, 1.0f));
			};

			auto formatSigned = [](char* buf, size_t bufSize, i32 val)
			{
				if (val >= 0) std::snprintf(buf, bufSize, "+%d", val);
				else std::snprintf(buf, bufSize, "%d", val);
			};

			struct OptRowSpec
			{
				i32 aetSlot;
				bool isNumber;
				bool boolVal;
				i32 numVal;
				bool signedNum;
			};
			const std::array<OptRowSpec, 7> optRows =
			{{
				{ 1, true,  false, menu.settings.bgmVolume, false },
				{ 3, true,  false, menu.settings.buttonVolume, false },
				{ 4, true,  false, menu.settings.seVolume, false },
				{ 5, false, menu.settings.vibration, 0, false },
				{ 6, false, menu.settings.controllerSpeaker, 0, false },
				{ 7, true,  false, menu.settings.timingCommonMs, true },
				{ 8, true,  false, menu.settings.timingSongMs, true },
			}};

			char numBuf[16] = {};
			for (const auto& row : optRows)
			{
				char slotName[32] = {};
				std::snprintf(slotName, sizeof(slotName), "p_opt_txt%02d_c", row.aetSlot);
				const auto txtTf = findOptSlot(slotName, vec2(1163.0f, 183.0f));
				if (row.isNumber)
				{
					if (row.signedNum) formatSigned(numBuf, sizeof(numBuf), row.numVal);
					else std::snprintf(numBuf, sizeof(numBuf), "%d", row.numVal);
					DrawOptNumber(renderer, numBuf, txtTf.Position, txtTf.Scale.x);
				}
				else
				{
					drawGameSprCentered(row.boolVal ? sprites.OptTxtOn : sprites.OptTxtOff, txtTf.Position, txtTf.Scale);
				}
			}
			renderer.Draw(Render::RenderCommand2D(vec2(slot01Txt.Position.x - 100.0f, kClassicRowY - 23.0f), vec2(200.0f, 46.0f), vec4(0.06f, 0.24f, 0.28f, 0.92f)));
			if (const auto* font = GetFont36(); font != nullptr)
			{
				const char* ctrlStr = !menu.settings.tapMode ? "STANDARD"
					: (menu.settings.classicControls ? "CLASSIC" : "TAP MODE");
				const vec2 sz = renderer.Font().Measure(*font, ctrlStr) * 0.60f;
				renderer.Font().Draw(*font, ctrlStr,
					ScaledTextTransform(vec2(slot01Txt.Position.x - sz.x * 0.5f, kClassicRowY - 15.0f), 0.60f),
					vec3(0.9f, 0.95f, 1.0f));
			}

			constexpr std::array<i32, 8> optionToSlot = { 1, 3, 4, 5, 6, -1, 7, 8 };
			if (menu.optionCursor >= 0 && menu.optionCursor < static_cast<i32>(optionToSlot.size()))
			{
				const i32 slot = optionToSlot[menu.optionCursor];
				vec2 posL(slot01ArrowL.Position.x, kClassicRowY);
				vec2 posR(slot01ArrowR.Position.x, kClassicRowY);
				if (slot > 0)
				{
					char bufL[32] = {}, bufR[32] = {};
					std::snprintf(bufL, sizeof(bufL), "p_opt_arrow_l%02d_c", slot);
					std::snprintf(bufR, sizeof(bufR), "p_opt_arrow_r%02d_c", slot);
					posL = findOptSlot(bufL, posL).Position;
					posR = findOptSlot(bufR, posR).Position;
				}
				const frame_t arrowFrame = (layers.GamOptArrowL != nullptr)
					? (layers.GamOptArrowL->FindMarkerFrame("st_lp").value_or(10.0f) +
						std::fmod(animFrames, std::max(1.0f, layers.GamOptArrowL->FindMarkerFrame("ed_lp").value_or(64.0f) - layers.GamOptArrowL->FindMarkerFrame("st_lp").value_or(10.0f))))
					: (10.0f + std::fmod(animFrames, 54.0f));
				TryDrawLayer(renderer, layers.GamOptArrowL, arrowFrame, Graphics::Transform2D(posL));
				TryDrawLayer(renderer, layers.GamOptArrowR, arrowFrame, Graphics::Transform2D(posR));
			}
		}

		static void FormatPercentTwoDecimals(char* buf, size_t bufSize, f64 percent)
		{
			const i32 hundredths = Clamp<i32>(static_cast<i32>(std::round(percent * 100.0)), 0, 99999);
			std::snprintf(buf, bufSize, "%d.%02d", hundredths / 100, hundredths % 100);
		}

		void DrawResultNumStrip(Render::Renderer2D& renderer, const Spr* spr, const char* text, const Transform2D& tf) const
		{
			if (!spr || !sprResult || !InBounds(spr->TextureIndex, sprResult->TexSet.Textures) || text == nullptr)
				return;
			const size_t len = std::strlen(text);
			if (len == 0 || tf.Opacity <= 0.01f)
				return;
			const auto* tex = sprResult->TexSet.Textures[spr->TextureIndex].get();
			const auto& basePr = spr->PixelRegion;
			const f32 cellW = basePr.z / 13.0f;
			const f32 cellH = basePr.w;
			f32 curRight = tf.Position.x;
			for (size_t k = len; k > 0; --k)
			{
				const char ch = text[k - 1];
				const bool isDot = (ch == '.' || ch == ',');
				i32 tile = -1;
				if (ch >= '0' && ch <= '9') tile = ch - '0';
				else if (ch == '+') tile = 10;
				else if (ch == '-') tile = 11;
				else if (isDot) tile = 12;
				const f32 drawW = isDot ? (cellW * 0.50f) : cellW;
				const f32 padRight = isDot ? (cellW * 0.08f * std::abs(tf.Scale.x)) : 0.0f;
				const f32 advance = (isDot ? (drawW + cellW * 0.08f) : (cellW * 0.86f)) * std::abs(tf.Scale.x);
				if (tile >= 0)
				{
					const vec4 pr(basePr.x + tile * cellW, basePr.y, drawW, cellH);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), vec2(drawW, 0.0f), vec2(curRight - padRight, tf.Position.y),
						tf.Rotation, tf.Scale, pr, Graphics::AetBlendMode::Normal, tf.Opacity));
				}
				curRight -= advance;
			}
		}

		void DrawResultMenu(Render::Renderer2D& renderer, const PortableDsc::RenderResultMenu& menu) const
		{
			if (!menu.active || aetGameCommon == nullptr || sprGameCommon == nullptr || aetGame == nullptr || sprGame == nullptr)
				return;

			SetAetSprGetter(renderer);
			const f32 animFrames = static_cast<f32>(menu.animElapsed * 60.0);
			const auto* font = GetFont36();

			auto drawActions = [&](f32 t) {
				auto drawResultButton = [&](const std::shared_ptr<Aet::Layer>& btn, bool selected, vec2 nativeCenter, vec2 targetCenter)
				{
					if (!btn) return;
					const frame_t stIn = btn->FindMarkerFrame("st_in").value_or(0.0f);
					const frame_t edIn = btn->FindMarkerFrame("ed_in").value_or(50.0f);
					const frame_t stLp = btn->FindMarkerFrame("st_lp").value_or(51.0f);
					const frame_t edLp = btn->FindMarkerFrame("ed_lp").value_or(110.0f);
					const frame_t f = selected
						? (stLp + std::fmod(t, std::max(1.0f, edLp - stLp)))
						: std::min(edIn, stIn + t);
					const Transform2D btnTf(nativeCenter, targetCenter, 0.0f, vec2(0.62f), 1.0f);
					DrawNativeGraph(renderer, btn, f, btnTf);
				};
				drawResultButton(PickTheme(layers.ResultBtnRetryFT, layers.ResultBtnRetryF, layers.ResultBtnRetryT), menu.cursor == 0, vec2(960.0f, 480.0f), vec2(380.0f, 1005.0f));
				drawResultButton(PickTheme(layers.ResultBtnBackFT, layers.ResultBtnBackF, layers.ResultBtnBackT), menu.cursor == 1, vec2(960.0f, 600.0f), vec2(740.0f, 1005.0f));
			};
			if (!aetResult || aetResult->GetScenes().empty() || !sprResult)
			{
				drawActions(animFrames);
				return;
			}

			const auto resLayer = [&](const std::string& name) -> std::shared_ptr<Aet::Layer>
			{
				return aetResult->GetScenes().front()->FindLayer(name);
			};

			const auto ahvLayer = resLayer("eff_clear");
			const f32 winStartFrame = ahvLayer ? ahvLayer->FindMarkerFrame("win_st").value_or(260.0f) : 260.0f;
			const auto& sc = menu.score;

			if (menu.pvId >= 0)
				SelectFrontendSong(renderer, menu.pvId, menu.artworkRoot);

			// 0. Completely opaque Future Tone Result backdrop (for BOTH Phase 1 CLEAR/NOT CLEAR and Phase 2 breakdown!)
			renderer.Draw(Render::RenderCommand2D(vec2(-960.0f, -540.0f), vec2(3840.0f, 2160.0f),
				vec4(0.018f, 0.035f, 0.070f, 1.0f)));
			if (aetMenu && !aetMenu->GetScenes().empty())
			{
				const char* bgSuffix = gameTheme == GameTheme::PS4FutureSound ? "f" : gameTheme == GameTheme::PS4ColorfulTone ? "t" : "ft";
				if (const auto menuBg = aetMenu->GetScenes().front()->FindLayer(std::string("cmn_bg01_") + bgSuffix + "__f"))
				{
					const Transform2D fullCover(vec2(960.0f, 540.0f), vec2(960.0f, 540.0f), 0.0f, vec2(1.45f), 0.92f);
					DrawNativeGraph(renderer, menuBg, PortableDsc::FrontendAetFrame(*menuBg, menu.animElapsed), fullCover);
				}
			}

			// Phase 1: PS4 opening fanfare (eff_clear + eff_clear_ahv, or eff_not_clear until win_st) over Result backdrop.
			if (animFrames < winStartFrame)
			{
				// Very light contrast wash behind CLEAR / NOT CLEAR fanfare banner so it stays bright and clear
				renderer.Draw(Render::RenderCommand2D(vec2(-960.0f, -540.0f), vec2(3840.0f, 2160.0f),
					vec4(0.010f, 0.020f, 0.045f, 0.12f)));
				if (menu.cleared && !menu.failed)
				{
					if (const auto clearEff = resLayer("eff_clear"))
						DrawNativeGraph(renderer, clearEff, animFrames);
					if (const auto clearAhv = resLayer("eff_clear_ahv"))
					{
						char pctBuf[16] = {};
						FormatPercentTwoDecimals(pctBuf, sizeof(pctBuf), sc.completionPercent);
						renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra)
						{
							if (obj.SourceLayer->GetName() != "p_song_energy_num_rt") return false;
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							DrawResultNumStrip(renderer, sprites.ResultAhvNum, pctBuf, tf);
							return true;
						});
						DrawNativeGraph(renderer, clearAhv, animFrames);
						renderer.Aet().SetObjCallback({});
					}
				}
				else
				{
					if (const auto notClearEff = resLayer("eff_not_clear"))
						DrawNativeGraph(renderer, notClearEff, animFrames);
				}
				return;
			}

			// Phase 2: Main PS4 Result breakdown screen (aet_ps4_result.bin compositions).
			const f32 t = std::max(0.0f, animFrames - winStartFrame);
			const f32 loopT = std::fmod(t, 60.0f);
			auto drawInLoop = [&](const std::string& baseName, frame_t inDur)
			{
				if (t < inDur)
				{
					if (const auto l = resLayer(baseName + "_in"))
					{
						DrawNativeGraph(renderer, l, t);
						return;
					}
				}
				if (const auto l = resLayer(baseName + "_loop"))
					DrawNativeGraph(renderer, l, std::fmod(std::max(0.0f, t - inDur), std::max(1.0f, l->EndFrame - l->StartFrame)));
			};

			// 1. Achievement Rate & Result Window Base FIRST (carries rsrt_bg_ft teal backing behind jacket/logo!)
			{
				char ahvBuf[16] = {};
				FormatPercentTwoDecimals(ahvBuf, sizeof(ahvBuf), sc.completionPercent);
				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra)
				{
					const auto& n = obj.SourceLayer->GetName();
					if (n != "p_song_energy_num_rt") return false;
					DrawResultNumStrip(renderer, sprites.ResultAhvNum, ahvBuf, Aet::Util::CombineTransformsCopy(obj.Transform, extra));
					return true;
				});
				drawInLoop("win_base", 65.0f);
				renderer.Aet().SetObjCallback({});
			}

			// 2. Top & bottom metallic belts + RESULT title + Difficulty badge (extend edges across ultrawide)
			renderer.Draw(Render::RenderCommand2D(vec2(-960.0f, 0.0f), vec2(962.0f, 118.0f), vec4(0.06f, 0.08f, 0.12f, 0.96f)));
			renderer.Draw(Render::RenderCommand2D(vec2(1918.0f, 0.0f), vec2(962.0f, 118.0f), vec4(0.06f, 0.08f, 0.12f, 0.96f)));
			renderer.Draw(Render::RenderCommand2D(vec2(-960.0f, 940.0f), vec2(962.0f, 140.0f), vec4(0.04f, 0.05f, 0.08f, 0.96f)));
			renderer.Draw(Render::RenderCommand2D(vec2(1918.0f, 940.0f), vec2(962.0f, 140.0f), vec4(0.04f, 0.05f, 0.08f, 0.96f)));

			renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D&)
			{
				const auto& n = obj.SourceLayer->GetName();
				return (n == "p_belt_rank_f_lt" || n == "p_belt_rank_t_lt" || n == "p_belt_vp_rt" ||
					n.find("ps4_result_txt_vp") != std::string::npos ||
					n.find("ps4_result_txt_fs_rank") != std::string::npos ||
					n.find("ps4_result_txt_ct_rank") != std::string::npos);
			});
			drawInLoop("belt_gam_rslt", 41.0f);
			renderer.Aet().SetObjCallback({});

			drawInLoop("result_tit", 41.0f);

			static constexpr const char* kLevelPrefix[] = {
				"g_level_easy", "g_level_normal", "g_level_hard", "g_level_extreme", "g_level_extreme_ex"
			};
			drawInLoop(kLevelPrefix[Clamp<i32>(menu.difficulty, 0, 4)], 11.0f);

			// 3. Jacket & Logo drawn ON TOP of win_base (never tinted teal or clipped behind the platform!)
			auto drawArtworkSprite = [&](Render::TexSprView view, const Aet::Util::Obj& obj, const Transform2D& extra)
			{
				if (!view) return;
				auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
				const auto native = vec2(obj.Video->Size);
				const auto actual = view.Spr->GetSize();
				tf.Origin *= actual / glm::max(native, vec2(1.0f));
				tf.Scale *= native / glm::max(actual, vec2(1.0f));
				DrawFrontendSprite(renderer, view, tf);
			};

			if (frontendSong)
			{
				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra)
				{
					const auto& n = obj.SourceLayer->GetName();
					if (n.find("song_jk_dummy") != n.npos)
					{
						char sp[64] = {};
						std::snprintf(sp, sizeof(sp), "SONG_JK%03d", frontendSongId);
						drawArtworkSprite(FrontendSprite(frontendSong.get(), sp), obj, extra);
						return true;
					}
					if (n.find("song_logo_dummy") != n.npos)
					{
						char sp[64] = {};
						std::snprintf(sp, sizeof(sp), "SONG_LOGO%03d", frontendSongId);
						if (auto view = FrontendSprite(frontendSong.get(), sp))
							drawArtworkSprite(view, obj, extra);
						else if (font != nullptr && !menu.songTitle.empty())
						{
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							const vec2 box = vec2(obj.Video->Size) * tf.Scale;
							const vec2 sz = renderer.Font().Measure(*font, menu.songTitle);
							const f32 scFit = std::min(box.x / std::max(1.0f, sz.x), box.y * 0.45f / std::max(1.0f, sz.y));
							tf.Origin = sz * 0.5f;
							tf.Scale = vec2(scFit);
							renderer.Font().DrawBorder(*font, menu.songTitle, tf);
						}
						return true;
					}
					return false;
				});
				drawInLoop("jk_img", 30.0f);
				drawInLoop("logo_img", 30.0f);
				renderer.Aet().SetObjCallback({});
			}
			else if (font != nullptr && !menu.songTitle.empty())
			{
				drawInLoop("jk_img", 30.0f);
				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra)
				{
					if (obj.SourceLayer->GetName().find("song_logo_dummy") == std::string::npos) return false;
					auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
					const vec2 box = vec2(obj.Video->Size) * tf.Scale;
					const vec2 sz = renderer.Font().Measure(*font, menu.songTitle);
					const f32 scFit = std::min(box.x / std::max(1.0f, sz.x), box.y * 0.45f / std::max(1.0f, sz.y));
					tf.Origin = sz * 0.5f;
					tf.Scale = vec2(scFit);
					renderer.Font().DrawBorder(*font, menu.songTitle, tf);
					return true;
				});
				drawInLoop("logo_img", 30.0f);
				renderer.Aet().SetObjCallback({});
			}

			// 4. Clear / Not Clear header & Rank banner
			drawInLoop((menu.cleared && !menu.failed) ? "tit_clear" : "tit_not_clear", 130.0f);

			const char* valueCompName = "tit_value_misstake";
			if (!sc.failed && menu.cleared)
			{
				if (sc.coolCount + sc.fineCount > 0 &&
					sc.safeCount == 0 && sc.sadCount == 0 && sc.worstCount == 0 && sc.wrongCount == 0)
					valueCompName = "tit_value_perfect";
				else if (sc.completionPercent >= sc.excellentBorderPercent)
					valueCompName = "tit_value_excellent";
				else if (sc.completionPercent >= sc.greatBorderPercent)
					valueCompName = "tit_value_great";
				else if (sc.completionPercent >= sc.clearBorderPercent)
					valueCompName = "tit_value_standard";
			}
			drawInLoop(valueCompName, 130.0f);

			// 5. Breakdown table (win or win_slide; exact row mapping & consistent percentage rounding)
			{
				const bool useSlideWin = (sc.slideBonusTotal > 0 || sc.lifeBonusTotal > 0);
				const std::string prefix = useSlideWin ? "win_slide" : "win";
				const i32 worstTotal = sc.worstCount + sc.wrongCount;
				const i32 totalJudged = std::max(1, sc.coolCount + sc.fineCount + sc.safeCount + sc.sadCount + worstTotal);
				const std::array<i32, 5> judgeCounts = { sc.coolCount, sc.fineCount, sc.safeCount, sc.sadCount, worstTotal };
				const f32 countT = Clamp((t - 65.0f) / 45.0f, 0.0f, 1.0f);
				const bool inLoopStage = (t >= 195.0f);
				const std::shared_ptr<Aet::Layer> winLayer =
					(t < 65.0f) ? resLayer(prefix + "_in") :
					!inLoopStage ? resLayer(prefix + "_count") : resLayer(prefix + "_loop");
				const frame_t winFrame =
					(t < 65.0f) ? t :
					!inLoopStage ? (t - 65.0f) : std::fmod(t - 195.0f, 60.0f);

				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra)
				{
					const auto& n = obj.SourceLayer->GetName();
					if (n.find("txt_set_new") != std::string::npos || n.find("txt_new_record") != std::string::npos)
						return true;
					auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
					int idx = -1;
					char buf[32] = {};
					if (std::sscanf(n.c_str(), "p_count_num_%d_rt", &idx) == 1)
					{
						if (idx >= 1 && idx <= 5)
						{
							const i32 v = static_cast<i32>(std::round(judgeCounts[idx - 1] * countT));
							std::snprintf(buf, sizeof(buf), "%d", v);
							DrawResultNumStrip(renderer, sprites.ResultCtNum, buf, tf);
							return true;
						}
						if (idx >= 6 && idx <= 9)
						{
							// Exact row order in win_slide / win:
							// 6 = COMBO, 7 = CHALLENGE TIME / LIFE BONUS, 8 = HOLD BONUS, 9 = SLIDE BONUS
							const i32 raw = (idx == 6) ? sc.maxCombo
								: (idx == 7) ? sc.lifeBonusTotal
								: (idx == 8) ? sc.holdBonusTotal
								: sc.slideBonusTotal;
							const i32 v = static_cast<i32>(std::round(raw * countT));
							std::snprintf(buf, sizeof(buf), "%d", v);
							DrawResultNumStrip(renderer, sprites.ResultScoNum34, buf, tf);
							return true;
						}
					}
					else if (std::sscanf(n.c_str(), "p_count_per_%d_rt", &idx) == 1 && idx >= 1 && idx <= 5)
					{
						const f64 p = (100.0 * judgeCounts[idx - 1] / totalJudged) * countT;
						const i32 hundredths = Clamp<i32>(static_cast<i32>(std::round(p * 100.0)), 0, 10000);
						std::snprintf(buf, sizeof(buf), "%d", hundredths / 100);
						DrawResultNumStrip(renderer, sprites.ResultFsNum, buf, tf);
						return true;
					}
					else if (std::sscanf(n.c_str(), "p_count_per_f_%d_rt", &idx) == 1 && idx >= 1 && idx <= 5)
					{
						const f64 p = (100.0 * judgeCounts[idx - 1] / totalJudged) * countT;
						const i32 hundredths = Clamp<i32>(static_cast<i32>(std::round(p * 100.0)), 0, 10000);
						std::snprintf(buf, sizeof(buf), "%02d", hundredths % 100);
						DrawResultNumStrip(renderer, sprites.ResultFsNum, buf, tf);
						return true;
					}
					else if (n == "p_score_num_rt")
					{
						const i64 v = static_cast<i64>(std::round(static_cast<f64>(sc.totalScore) * countT));
						std::snprintf(buf, sizeof(buf), "%07lld", static_cast<long long>(v));
						DrawResultNumStrip(renderer, sprites.ResultScoNum46, buf, tf);
						return true;
					}
					return false;
				});
				if (winLayer)
					DrawNativeGraph(renderer, winLayer, winFrame);
				renderer.Aet().SetObjCallback({});
			}

			// 6. Option modifier icons if active
			if (menu.modifiers.hiSpeed || menu.modifiers.hidden || menu.modifiers.sudden)
			{
				drawInLoop("win_option_base", 42.0f);
				if (menu.modifiers.hiSpeed) drawInLoop("win_option_hispeed_a", 42.0f);
				if (menu.modifiers.hidden) drawInLoop("win_option_hidden_a", 42.0f);
				if (menu.modifiers.sudden) drawInLoop("win_option_sudden_a", 42.0f);
			}

			drawActions(t);
		}

		static Render::TexSprView FrontendSprite(const SprSet* set, std::string_view name)
		{
			if (!set) return {};
			for (const auto& spr : set->Sprites)
				if (spr.Name == name && InBounds(spr.TextureIndex, set->TexSet.Textures))
					return { set->TexSet.Textures[spr.TextureIndex].get(), &spr };
			return {};
		}

		static void ReleaseFrontendTextures(Render::Renderer2D& renderer, const SprSet* set)
		{
			if (auto backend = PortableDsc::GetRenderer2DBackend(renderer); backend && set)
				for (const auto& texture : set->TexSet.Textures)
					if (texture) backend->FreeTexture(texture.get());
		}

		static void DrawFrontendSprite(Render::Renderer2D& renderer, Render::TexSprView view, const Transform2D& tf)
		{
			if (view)
				renderer.Draw(Render::RenderCommand2D(view.Tex, tf.Origin, tf.Position, tf.Rotation,
					tf.Scale, view.Spr->PixelRegion, AetBlendMode::Normal, tf.Opacity));
		}

		void EnsureCustomUiIcons(Render::Renderer2D& renderer) const
		{
			if (customIconsLoaded) return;
			customIconsLoaded = true;
			auto loadOne = [&](const char* path, std::unique_ptr<Graphics::Tex>& dst) {
				std::vector<u8> bytes;
				if (IO::File::ReadAllBytes(path, bytes) && !bytes.empty())
					PortableDsc::LoadPngTextureFromMemory(renderer, path, bytes.data(), bytes.size(), dst);
			};
			loadOne("dev_rom/2d/ui_back.png", customBackTex);
			loadOne("dev_rom/2d/ui_pause.png", customPauseTex);
			loadOne("dev_rom/2d/ui_mod_closed.png", modClosedTex);
			loadOne("dev_rom/2d/ui_mod_opened_panel.png", modOpenedPanelTex);
			loadOne("dev_rom/2d/ui_mod_btn_autoplay_on.png", modAutoOnTex);
			loadOne("dev_rom/2d/ui_mod_btn_autoplay_off.png", modAutoOffTex);
			loadOne("dev_rom/2d/ui_mod_btn_nofail_on.png", modNoFailOnTex);
			loadOne("dev_rom/2d/ui_mod_btn_nofail_off.png", modNoFailOffTex);
			loadOne("dev_rom/2d/ui_diff_default.png", diffDefaultTex);
			loadOne("dev_rom/2d/ui_diff_extra.png", diffExtraTex);
			loadOne("dev_rom/2d/ui_cover_plate.png", coverPlateTex);
			loadOne("dev_rom/2d/ui_credits.png", creditsTex);
			if (!rodinFont.IsLoaded())
				rodinFont.Load("dev_rom/2d/rodin_wanpaku.otf");

			// Procedural minimalist anti-aliased dark circular pad texture for Classic Mode
			constexpr i32 kSz = 128;
			auto circleTex = std::make_unique<Graphics::Tex>();
			circleTex->Name = "classic_pad_circle";
			Graphics::TexMipMap mip {};
			mip.Size = ivec2(kSz, kSz);
			mip.Format = Graphics::TextureFormat::RGBA8;
			mip.DataSize = static_cast<u32>(kSz * kSz * 4);
			mip.Data = std::make_unique<u8[]>(mip.DataSize);
			const f32 half = (kSz - 1) * 0.5f;
			for (i32 y = 0; y < kSz; ++y)
			{
				for (i32 x = 0; x < kSz; ++x)
				{
					const f32 dx = (x - half) / half;
					const f32 dy = (y - half) / half;
					const f32 r = std::sqrt(dx * dx + dy * dy);
					f32 alpha = 0.0f;
					u8 cr = 12, cg = 14, cb = 20;
					if (r < 0.98f)
					{
						const f32 edgeAA = Clamp((0.98f - r) / 0.035f, 0.0f, 1.0f);
						if (r > 0.91f)
						{
							// Subtle clean thin rim
							const f32 rimT = Clamp((r - 0.91f) / 0.04f, 0.0f, 1.0f);
							cr = static_cast<u8>(12 + rimT * 198);
							cg = static_cast<u8>(14 + rimT * 204);
							cb = static_cast<u8>(20 + rimT * 212);
							alpha = (0.72f + 0.16f * rimT) * edgeAA;
						}
						else
						{
							alpha = 0.78f * edgeAA;
						}
					}
					const size_t idx = static_cast<size_t>((y * kSz + x) * 4);
					mip.Data[idx + 0] = cr;
					mip.Data[idx + 1] = cg;
					mip.Data[idx + 2] = cb;
					mip.Data[idx + 3] = static_cast<u8>(Clamp(alpha, 0.0f, 1.0f) * 255.0f);
				}
			}
			circleTex->MipMapsArray.emplace_back().push_back(std::move(mip));
			renderer.UploadToGPUFreeCPUMemory(*circleTex);
			classicPadCircleTex = std::move(circleTex);
		}

		void EnsureFrontendExtras(Render::Renderer2D& renderer) const
		{
			EnsureCustomUiIcons(renderer);
			if (frontendExtrasLoaded) return;
			frontendExtrasLoaded = true;
			frontendModule = IO::File::Load<SprSet>("dev_rom/2d/spr_sel_md000cmn.farc<spr_sel_md000cmn.bin>");
			frontendFtOption = IO::File::Load<SprSet>("dev_rom/2d/spr_ps4_option.farc<spr_ps4_option.bin>");
			frontendFtOptionAet = IO::File::Load<AetSet>("dev_rom/2d/aet_ps4_option.bin");
			if (frontendModule) renderer.UploadToGPUFreeCPUMemory(*frontendModule);
			if (frontendFtOption) {
				renderer.UploadToGPUFreeCPUMemory(*frontendFtOption);
				PrefixSprites(*frontendFtOption, "PS4_OPTION_");
			}
		}

		void EnsureFrontendCustomAet(Render::Renderer2D& renderer, const std::vector<std::string>& romRoots) const
		{
			if (frontendCustomAet && frontendCustomSpr) return;
			if (frontendCustomAttempted && romRoots.size() == frontendCustomLastRootCount) return;
			frontendCustomAttempted = true;
			frontendCustomLastRootCount = romRoots.size();
			auto tryLoadPair = [&](const std::string& aetPath, const std::string& sprSpec) -> bool {
				auto aet = IO::File::Load<AetSet>(aetPath);
				if (!aet || aet->GetScenes().empty()) return false;
				auto spr = IO::File::Load<SprSet>(sprSpec);
				if (!spr) return false;
				PrefixSprites(*spr, "NSWGAM_CUSTOM_");
				// Prune unused textures from the 231MB spr_nswgam_custom.bin archive BEFORE GPU upload
				// by walking ONLY the Module Settings AET layers we actually render (saves ~70-85% VRAM on mobile!).
				if (spr->TexSet.Textures.size() > 8) {
					std::unordered_set<std::string> usedSprNames;
					std::unordered_set<const Aet::Composition*> visitedComps;
					auto collectComp = [&](auto&& self, const Aet::Composition* comp) -> void {
						if (!comp || !visitedComps.insert(comp).second) return;
						for (const auto& lyr : comp->GetLayers()) {
							if (!lyr) continue;
							if (const auto vid = lyr->GetVideoItem()) {
								for (const auto& src : vid->Sources)
									if (!src.Name.empty()) usedSprNames.insert(src.Name);
							}
							if (const auto sub = lyr->GetCompItem())
								self(self, sub.get());
						}
					};
					const auto cScene = aet->GetScenes().front();
					static constexpr const char* kUsedLayers[] = {
						"bg_image_01", "mdl_chara_list_loop",
						"mdl_plate_mei", "mdl_plate_other", "mdl_plate_rand", "mdl_plate_mik",
						"mdl_plate_rin", "mdl_plate_len", "mdl_plate_luk", "mdl_plate_kai",
						"filter_txt_all", "info_song", "info_set", "chara_vocal", "chara_guest_01",
						"chara_num_01", "chara_num_02", "chara_num_03", "chara_num_04", "chara_num_05",
						"choice_list_loop", "choice_list_mdl_base_f", "choice_list_mdl_base_f_sel",
						"choice_list_mdl_base_t", "choice_list_mdl_base_t_sel",
						"choice_list_recommend", "choice_list_recommend_sel",
						"choice_list_status_mdl_seticn", "choice_list_status_mdl_seticn_sel",
						"name_plate_module"
					};
					for (const char* ln : kUsedLayers) {
						if (const auto lyr = cScene->FindLayer(ln)) {
							if (const auto vid = lyr->GetVideoItem()) {
								for (const auto& src : vid->Sources)
									if (!src.Name.empty()) usedSprNames.insert(src.Name);
							}
							if (const auto sub = lyr->GetCompItem())
								collectComp(collectComp, sub.get());
						}
					}
					if (!usedSprNames.empty()) {
						std::vector<bool> keepTex(spr->TexSet.Textures.size(), false);
						for (const auto& sp : spr->Sprites) {
							if (sp.TextureIndex >= 0 && static_cast<size_t>(sp.TextureIndex) < keepTex.size() &&
								(usedSprNames.count(sp.Name) != 0 ||
                                 sp.Name.find("CUSTOM_SOUND_") != std::string::npos ||
                                 sp.Name.find("CUSTOM_MENU_") != std::string::npos ||
                                 sp.Name.find("CUSTOM_CONFIG_CTRL_ICON_BASE") != std::string::npos))
								keepTex[sp.TextureIndex] = true;
						}
						for (size_t ti = 0; ti < spr->TexSet.Textures.size(); ++ti) {
							if (!keepTex[ti] && spr->TexSet.Textures[ti])
								spr->TexSet.Textures[ti]->MipMapsArray.clear();
						}
					}
				}
				renderer.UploadToGPUFreeCPUMemory(*spr);
				frontendCustomAet = std::move(aet);
				frontendCustomSpr = std::move(spr);
				return true;
			};
			// 1. Check dev_rom/2d (automatically resolves 2d_en via AssetReader when English!)
			if (tryLoadPair("dev_rom/2d/aet_nswgam_custom.bin",
				"dev_rom/2d/spr_nswgam_custom.farc<spr_nswgam_custom.bin>"))
				return;
			auto probeRoot = [&](const std::string& base) -> bool {
				for (const char* sub : { "/rom_steam_en/rom/2d", "/rom/2d", "/dev_rom/2d_en", "/dev_rom/2d", "/2d", "" }) {
					const std::string aetP = base + sub + "/aet_nswgam_custom.bin";
					const std::string sprP = base + sub + "/spr_nswgam_custom.farc";
					if (IO::File::Exists(aetP) && IO::File::Exists(sprP)) {
						if (tryLoadPair(aetP, sprP + "<spr_nswgam_custom.bin>"))
							return true;
					}
				}
				return false;
			};
			// 2. Check mounted mod / ROM roots + 1-level nested folders (e.g. mods/PS4 FT UI 1.2/PS4 FT UI/rom/2d)
			for (const auto& root : romRoots) {
				if (root.empty()) continue;
				if (probeRoot(root)) return;
				std::error_code ec;
				for (std::filesystem::directory_iterator it(std::filesystem::u8path(root), ec), end;
					!ec && it != end; it.increment(ec)) {
					if (it->is_directory(ec)) {
						if (probeRoot(it->path().u8string())) return;
					}
				}
			}
		}

		// Compute exact translation aligning SettingBase01 (Song Specific module card) cleanly
		// to the exact same bottom baseline and right edge gap next to UserInfo (Records card)!
		vec2 ComputeAlignedSettingBaseOffset() const
		{
			if (!layers.SettingBase01 || !layers.UserInfo) return vec2(0.0f);
			auto measureLayer = [](const std::shared_ptr<Aet::Layer>& l, vec2& minP, vec2& maxP) -> bool {
				const frame_t fr = l->FindMarkerFrame("st_lp").value_or(
					l->FindMarkerFrame("ed_in").value_or(std::min<frame_t>(30.0f, l->EndFrame)));
				Aet::Util::ObjCache cache;
				Aet::Util::GetAddObjectsAt(cache, *l, fr);
				bool any = false;
				minP = vec2(1e9f); maxP = vec2(-1e9f);
				for (const auto& o : cache) {
					if (!o.Video || o.Transform.Opacity <= 0.01f) continue;
					const vec2 sz = vec2(o.Video->Size) * glm::abs(o.Transform.Scale);
					if (sz.x < 12.0f || sz.y < 12.0f) continue;
					const vec2 tl = o.Transform.Position - o.Transform.Origin * o.Transform.Scale;
					const vec2 br = tl + sz;
					minP = glm::min(minP, glm::min(tl, br));
					maxP = glm::max(maxP, glm::max(tl, br));
					any = true;
				}
				return any;
			};
			vec2 uMin, uMax, sMin, sMax;
			if (!measureLayer(layers.UserInfo, uMin, uMax) || !measureLayer(layers.SettingBase01, sMin, sMax))
				return vec2(0.0f);
			const f32 dy = uMax.y - sMax.y;
			const f32 targetRight = uMin.x - 16.0f;
			const f32 dx = (sMax.x > targetRight + 2.0f || sMax.x < targetRight - 36.0f) ? (targetRight - sMax.x) : 0.0f;
			return vec2(dx, dy);
		}

		const SprSet* ResolveModulePortrait(Render::Renderer2D& renderer, i32 moduleId, const std::string& chara, const std::vector<std::string>& romRoots) const
		{
			std::string chLow;
			for (char c : chara) chLow.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
			if (chLow.empty()) chLow = "mik";
			const std::string key = std::to_string(moduleId) + ":" + chLow;
			for (size_t i = 0; i < modulePortraitLru.size(); ++i) {
				if (modulePortraitLru[i].key == key) {
					if (i + 1 < modulePortraitLru.size()) {
						auto found = std::move(modulePortraitLru[i]);
						modulePortraitLru.erase(modulePortraitLru.begin() + static_cast<ptrdiff_t>(i));
						modulePortraitLru.push_back(std::move(found));
					}
					return modulePortraitLru.back().spr ? modulePortraitLru.back().spr.get() : frontendModule.get();
				}
			}

			std::unique_ptr<SprSet> loaded;
			if (moduleId >= 0) {
				auto loadPortraitFarc = [](const std::string& candidate, const std::string& expectedBin) -> std::unique_ptr<SprSet> {
					if (!IO::File::Exists(candidate)) return nullptr;
					if (auto spr = IO::File::Load<SprSet>(candidate + "<" + expectedBin + ">"))
						return spr;
					if (auto farc = IO::FArc::Open(candidate)) {
						for (const auto& e : farc->GetEntries()) {
							std::string low = e.Name;
							for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
							if (low.size() < 5 || low.substr(low.size() - 4) != ".bin") continue;
							auto buf = e.ReadArray();
							if (!buf || e.OriginalSize == 0) continue;
							IO::MemoryStream ms;
							ms.FromBuffer(e.OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, buf.get(), sz); });
							IO::StreamReader r(ms);
							auto spr = std::make_unique<SprSet>();
							if (spr->Read(r) == IO::StreamResult::Success) return spr;
						}
					}
					return nullptr;
				};

				std::vector<std::string> allRoots = romRoots;
				for (const auto& g : PortableDsc::GetGlobalModRoots())
					if (!g.empty() && std::find(allRoots.begin(), allRoots.end(), g) == allRoots.end())
						allRoots.push_back(g);

				char farcCmn[96], binCmn[64], farcPlain[96], binPlain[64], farcMod[96];
				std::snprintf(farcCmn, sizeof(farcCmn), "2d/spr_sel_md%03dcmn.farc", moduleId);
				std::snprintf(binCmn, sizeof(binCmn), "spr_sel_md%03dcmn.bin", moduleId);
				std::snprintf(farcPlain, sizeof(farcPlain), "2d/spr_sel_md%03d.farc", moduleId);
				std::snprintf(binPlain, sizeof(binPlain), "spr_sel_md%03d.bin", moduleId);
				std::snprintf(farcMod, sizeof(farcMod), "2d/mod_spr_sel_md%03dcmn.farc", moduleId);
				for (const auto& root : allRoots) {
					if (root.empty()) continue;
					for (const char* sub : { "", "/rom", "/rom_ps4/rom", "/rom_ps4_dlc/rom" }) {
						const std::string base = root + sub + "/";
						if ((loaded = loadPortraitFarc(base + farcCmn, binCmn))) break;
						if ((loaded = loadPortraitFarc(base + farcMod, binCmn))) break;
						if ((loaded = loadPortraitFarc(base + farcPlain, binPlain))) break;
					}
					if (loaded) break;
				}
				if (!loaded) {
					std::string devSpec = std::string("dev_rom/") + farcCmn + "<" + binCmn + ">";
					loaded = IO::File::Load<SprSet>(devSpec);
				}
			}
			if (!loaded) {
				const std::string devCh = "dev_rom/2d/spr_sel_mdr" + chLow + "cmn.farc<spr_sel_mdr" + chLow + "cmn.bin>";
				loaded = IO::File::Load<SprSet>(devCh);
			}
			if (loaded) renderer.UploadToGPUFreeCPUMemory(*loaded);
			constexpr size_t kMaxModulePortraits = 14;
			if (modulePortraitLru.size() >= kMaxModulePortraits) {
				ReleaseFrontendTextures(renderer, modulePortraitLru.front().spr.get());
				modulePortraitLru.erase(modulePortraitLru.begin());
			}
			modulePortraitLru.push_back({ key, std::move(loaded) });
			return modulePortraitLru.back().spr ? modulePortraitLru.back().spr.get() : frontendModule.get();
		}

		void SelectFrontendSong(Render::Renderer2D& renderer, i32 pvId, const std::string& romRoot = {}) const
		{
			if (frontendSongId != pvId || frontendSongRoot != romRoot)
			{
				frontendSongId = pvId;
				frontendSongRoot = romRoot;
				ReleaseFrontendTextures(renderer, frontendSong.get());
				frontendSong.reset();
			}
			// Do not block the render loop on FARC parsing or texture decode.
			// An obsolete in-flight request is drained before starting the
			// current one; rapid navigation only loads the final selected PV.
			if (frontendSongFuture.valid())
			{
				if (frontendSongFuture.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
					return;
				auto loaded = frontendSongFuture.get();
				if (frontendPendingSongId == pvId && frontendPendingSongRoot == romRoot)
				{
					frontendSong = std::move(loaded);
					if (frontendSong) renderer.UploadToGPUFreeCPUMemory(*frontendSong);
				}
				else
				{
					// Crucial: clear stale pending ID so returning to that song later ALWAYS reloads!
					frontendPendingSongId = -2;
					frontendPendingSongRoot.clear();
				}
			}
			if (frontendSong || pvId < 0 ||
				(frontendPendingSongId == pvId && frontendPendingSongRoot == romRoot))
				return;
			char path[128];
			std::snprintf(path, sizeof(path), "dev_rom/2d/spr_sel_pv%03d.farc<spr_sel_pv%03d.bin>", pvId, pvId);
			const std::string assetPath = path;
			frontendPendingSongId = pvId;
			frontendPendingSongRoot = romRoot;
			frontendSongFuture = std::async(std::launch::async, [assetPath, romRoot, pvId] {
				if (auto modSpr = PortableDsc::LoadModSongArtwork(romRoot, pvId))
					return modSpr;
				return IO::File::Load<SprSet>(assetPath);
			});
		}

		void DrawFrontendArtwork(Render::Renderer2D& renderer, const char* layerName,
			const char* spritePrefix) const
		{
			if (!aetMenu || aetMenu->GetScenes().empty()) return;
			const auto layer = aetMenu->GetScenes().front()->FindLayer(layerName);
			if (!layer || !layer->GetCompItem()) return;
			char spriteName[64];
			std::snprintf(spriteName, sizeof(spriteName), "%s%03d", spritePrefix, frontendSongId);
			const auto view = FrontendSprite(frontendSong.get(), spriteName);
			// Bind every animation segment, including the exit segment, so an old
			// song can never remain in a placeholder after selection/language changes.
			for (const auto& child : layer->GetCompItem()->GetLayers()) {
				const auto* video = child->GetVideoItem().get();
				if (!video) continue;
				if (child->GetName().find("sdw") != std::string::npos) continue;
				SetCenteredScaledRenderOverrideIf(*child, *video, view);
			}
			if (view) TryDrawLayer(renderer, layer, 30.0f);
		}

		void DrawFrontendSlot(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& parent,
			const char* slotName, Render::TexSprView view, bool rightTop = false,
			const Transform2D& parentTf = Transform2D(vec2(0.0f))) const
		{
			if (!view || !parent || !parent->GetCompItem()) return;
			auto slot = parent->GetCompItem()->FindLayer(slotName);
			if (!slot || !slot->LayerVideo) return;
			auto tf = Aet::Util::GetTransformAt(slot->LayerVideo->Transform, 30.0f);
			tf.Origin = rightTop ? vec2(view.Spr->GetSize().x, 0.0f) : view.Spr->GetSize() * 0.5f;
			Aet::Util::CombineTransforms(parentTf, tf);
			DrawFrontendSprite(renderer, view, tf);
		}

		void DrawFrontendDigits(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& parent,
			const char* slotPattern, const char* text, const char* spritePrefix, bool rightTop,
			const Transform2D& parentTf = Transform2D(vec2(0.0f))) const
		{
			const size_t len = std::strlen(text);
			for (size_t i = 0; i < len; ++i) {
				const char ch = text[len - 1 - i];
				char slot[80], name[80];
				std::snprintf(slot, sizeof(slot), slotPattern, static_cast<int>(i + 1));
				if (ch >= '0' && ch <= '9')
					std::snprintf(name, sizeof(name), "%s%02d", spritePrefix, ch - '0');
				else
					std::snprintf(name, sizeof(name), "%sHYP", spritePrefix);
				DrawFrontendSlot(renderer, parent, slot, FrontendSprite(sprMenu.get(), name), rightTop, parentTf);
			}
		}

		static void DrawNativeGraph(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& layer,
			frame_t frame, const Transform2D& tf = Transform2D(vec2(0.0f)))
		{
			if (!layer) return;
			// A local cache is essential: dynamic slots can insert another AET
			// composition while the parent graph is being traversed.
			Aet::Util::ObjCache cache;
			Aet::Util::GetAddObjectsAt(cache, *layer, frame);
			renderer.Aet().DrawObjCache(cache, tf);
		}

		double FrontendExitDuration(const PortableDsc::RenderFrontendData& data) const
		{
			double duration = 0.0;
			auto add = [&](const std::shared_ptr<Aet::Layer>& l, bool confirm = false) {
				if (!l) return;
				const auto start = l->FindMarkerFrame(confirm ? "st_sp" : "st_out");
				const auto end = l->FindMarkerFrame(confirm ? "ed_sp" : "ed_out");
				if (start && end) duration = std::max(duration, (*end - *start + 1.0) / 60.0);
			};
			if (data.mode == PortableDsc::FrontendMode::Loading)
				return 0.0;
			else if (data.mode == PortableDsc::FrontendMode::Title)
				add(PickTheme(layers.AdvPressFT, layers.AdvPressF, layers.AdvPressT), true);
			else if (data.mode == PortableDsc::FrontendMode::MainMenu) {
				const auto i = Clamp(data.mainMenuCursor, 0, 5);
				add(layers.MenuChara[i]); add(layers.MenuTxt[i]);
				add(PickTheme(layers.MenuPlateSelFT[i], layers.MenuPlateSelF[i], layers.MenuPlateSelT[i]));
			} else {
				const auto* set = data.mode == PortableDsc::FrontendMode::Options ? frontendFtOptionAet.get() : aetMenu.get();
				if (set && !set->GetScenes().empty()) {
					const auto scene = set->GetScenes().front();
					if (data.mode == PortableDsc::FrontendMode::Options)
						for (const char* n : { "sound", "img", "exp", "timing_easy", "timing", "auto_save", "save" })
							add(scene->FindLayer(std::string("main_base_") + n));
					else for (const char* n : { "song_bg", "song_jk", "song_logo", "song_list_start" })
						add(scene->FindLayer(n));
				}
			}
			return duration;
		}

		// Interpolate the original AET slots, including depth, for both drawing and picking.
        static void MoveModuleSlots(Aet::Util::ObjCache& cache, float offset)
        {
            if (std::abs(offset)<.001f) return;
            std::array<Transform2D,13> poses {};
            std::array<Aet::Util::Obj*,13> slots {};
            for(auto& obj:cache) {
                int index=-1;
                if(std::sscanf(obj.SourceLayer->GetName().c_str(),"p_choice_base%02d_c",&index)==1 && index>=0 && index<=12) {
                    slots[index]=&obj;
                    poses[index]=obj.Transform;
                }
            }
            for(int n=0;n<=12;n++) if(slots[n]) {
                const float pos=Clamp(n+offset,0.f,12.f);
                int a=int(pos), b=std::min(12,a+1);
                if(!slots[a] || !slots[b]) continue;
                auto& tf=slots[n]->Transform;
                const float t=pos-a;
                tf.Position=poses[a].Position*(1-t)+poses[b].Position*t;
                tf.Scale=poses[a].Scale*(1-t)+poses[b].Scale*t;
                tf.Opacity=(poses[a].Opacity*(1-t)+poses[b].Opacity*t)*Clamp(1.f-std::abs(n+offset-pos),0.f,1.f);
            }
        }

        PortableDsc::FrontendHit HitTestFrontend(const PortableDsc::RenderFrontendData& data, vec2 point) const
		{
			using Kind = PortableDsc::FrontendHitKind;
			PortableDsc::FrontendHit result;
			float closest = std::numeric_limits<float>::max();

			if (data.mode == PortableDsc::FrontendMode::Customization) {
                auto inside = [&](float x,float y,float w,float h) {
                    return std::abs(point.x-x)<w/2 && std::abs(point.y-y)<h/2;
                };
                if (point.y >= data.viewportBottom-80 && point.x < 240) return {Kind::Back,0,1};
                if (!data.customPage) {
                    for (int n=0;n<2;n++)
                        if (inside(370+26*n,450+130*n,570,120)) return {Kind::CustomOption,n,1};
                } else if (data.customPage==2) {
                    if(inside(335,830,550,130)) return {Kind::CustomOption,19,1};
                    bool more=data.customCursor>=6;
                    for(int n=0;n<(more?8:6);n++)
                        if(inside(1210,(more?165:255)+108*n,1080,104)) return {Kind::CustomOption,n+(more?6:0),point.x<1240?0:point.x<1480?-1:1};
                } else {
                    for (int n=0;n<3;n++) {
                        if (inside(1390,450+106*n,800,100) || (data.soundCategory && inside(180+298*n,140,290,110)))
                            return {Kind::CustomOption,30+n,1};
                    }
                    if (data.soundCategory) {
                        for (int n=0;n<7;n++)
                            if (inside(415+17*n,273+105*n,670,102)) return {Kind::CustomOption,1000+data.SoundPageStart()+n,1};
                        if (data.canImportSound && inside(1560,168,500,110)) return {Kind::CustomOption,20,1};
                        if (inside(340,975,235,78)) return {Kind::CustomOption,21,1};
                        if (inside(610,975,235,78)) return {Kind::CustomOption,22,1};
                        if (inside(1180,890,380,100)) return {Kind::CustomOption,24,1};
                        if (inside(1600,890,380,100)) return {Kind::CustomOption,23,1};
                    }
                }
                return {};
            }
            // Integrated hexagon Back icon in bottom-left corner of adapted viewport (large & easy to tap/click).
			if (data.showMobileNav && data.mode != PortableDsc::FrontendMode::Title && data.mode != PortableDsc::FrontendMode::Loading)
			{
				const f32 bx = data.viewportLeft + 18.0f;
				const f32 by = data.viewportBottom - 108.0f;
				if (point.x >= bx - 10.0f && point.x <= bx + 106.0f && point.y >= by - 10.0f && point.y <= by + 108.0f)
					return { Kind::Back, 0, 1 };
			}

			auto consider = [&](const Aet::Util::Obj& obj, Kind kind, int index, vec2 offset = vec2(0.0f), int dir = 1) {
				if (!obj.Video || !obj.IsVisible || obj.Transform.Opacity <= 0.01f) return;
				auto local = point - offset - obj.Transform.Position;
				const float angle = glm::radians(-obj.Transform.Rotation);
				local = vec2(local.x * std::cos(angle) - local.y * std::sin(angle),
					local.x * std::sin(angle) + local.y * std::cos(angle));
				if (std::abs(obj.Transform.Scale.x) < 0.001f || std::abs(obj.Transform.Scale.y) < 0.001f) return;
				local = local / obj.Transform.Scale + obj.Transform.Origin;
				const auto size = vec2(obj.Video->Size);
				if (local.x < 0 || local.y < 0 || local.x > size.x || local.y > size.y) return;
				const float distance = glm::length(local - size * 0.5f);
				if (distance < closest) { closest = distance; result = { kind, index, dir }; }
			};
			auto visit = [&](const std::shared_ptr<Aet::Layer>& l, auto inspect) {
				if (!l) return;
				Aet::Util::ObjCache cache;
				Aet::Util::GetAddObjectsAt(cache, *l, PortableDsc::FrontendAetFrame(*l, data.animElapsed));
				for (const auto& obj : cache) inspect(obj);
			};

			if (data.mode == PortableDsc::FrontendMode::Options && (!frontendFtOptionAet || frontendFtOptionAet->GetScenes().empty())) {
                const bool plates = frontendFtOption || (aetOpt && sprOpt && sprites.OptMainBase02);
                const float center = plates ? 514.f : 960.f;
                const int row = int(std::floor((point.y - 95.f) / 100.f));
                if (row >= 0 && row < PortableDsc::OptionMenu::For(data.optionCursor).count && std::abs(point.x-center) <= 400.f)
                    return {Kind::Option, data.OptionIndex(row), point.x < center ? 0 : point.x < (plates ? 723.f : center+200.f) ? -1 : 1};
                return {};
            }
            if (data.mode == PortableDsc::FrontendMode::Options && frontendFtOptionAet) {
				const char* rows[] = { "sound", "img", "exp", "timing_easy", "timing", "auto_save", "save" };
				// Left arrow zone (<) => -1, Right arrow zone (>) => +1, Label/center => 0 (select only)
				const int dir = (point.x >= 500.0f && point.x < 650.0f) ? -1
					: (point.x >= 755.0f && point.x <= 935.0f) ? 1 : 0;
				const int rowCount = PortableDsc::OptionMenu::For(data.optionCursor).count;
				for (int i = 0; i < rowCount; ++i)
					visit(frontendFtOptionAet->GetScenes().front()->FindLayer(std::string("main_base_") + rows[i]), [&](const auto& obj) {
						if (obj.SourceLayer->GetName().find("ps4_option_main_base") == 0) consider(obj, Kind::Option, data.OptionIndex(i), vec2(0.0f), dir);
					});
			} else if (data.mode == PortableDsc::FrontendMode::ModuleSelect) {
				// Top-right Performer Slot pills (Vocal 1 / Vocal 2 / Vocal 3) below info_set
				const int pCount = Clamp(data.modulePerformerCount, 1, 3);
				if (pCount >= 2) {
					for (int s = 0; s < pCount; ++s) {
						const f32 sx = 1480.0f + s * 138.0f;
						if (point.x >= sx && point.x <= sx + 128.0f && point.y >= 264.0f && point.y <= 314.0f)
							return { Kind::ModuleSlotTab, s, 1 };
					}
				}
				// Left / Right carousel scroll arrows
				if (point.x >= 12.0f && point.x <= 112.0f && point.y >= 720.0f && point.y <= 940.0f)
					return { Kind::ModuleScroll, 0, -1 };
				if (point.x >= 1808.0f && point.x <= 1908.0f && point.y >= 720.0f && point.y <= 940.0f)
					return { Kind::ModuleScroll, 0, 1 };
				// Center SELECTED / EQUIPPED confirmation pill below center hexagon
				if (point.x >= 780.0f && point.x <= 1140.0f && point.y >= 948.0f && point.y <= 1022.0f)
					return { Kind::ModuleConfirm, 0, 1 };

				// When authentic aet_nswgam_custom.bin is loaded, hit-test real AET character list & choice_list_loop slots!
				const int totalItems = 1 + static_cast<int>(data.filteredModuleIndices.size());
				const int cursor = Clamp(data.moduleCursor, 0, std::max(0, totalItems - 1));
				static constexpr int kCustomCharaFilterOrder[8] = { 6, 7, 0, 1, 2, 3, 4, 5 }; // MEIKO, Extra, Random/All, Miku, Rin, Len, Luka, KAITO
				bool customHitDone = false;
				if (frontendCustomAet && !frontendCustomAet->GetScenes().empty()) {
					const auto cScene = frontendCustomAet->GetScenes().front();
					if (const auto charaLoop = cScene->FindLayer("mdl_chara_list_loop")) {
						const frame_t fr = charaLoop->FindMarkerFrame("st_lp").value_or(0.0f);
						Aet::Util::ObjCache cache;
						Aet::Util::GetAddObjectsAt(cache, *charaLoop, fr);
						for (const auto& obj : cache) {
							int ci = -1;
							if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_chara_list%02d_c", &ci) == 1 && ci >= 1 && ci <= 8) {
								const vec2 pos = obj.Transform.Position;
								if (point.x >= pos.x - 160.0f && point.x <= pos.x + 160.0f &&
									point.y >= pos.y - 28.0f && point.y <= pos.y + 28.0f)
									return { Kind::ModuleCharaTab, kCustomCharaFilterOrder[ci - 1], 1 };
							}
						}
						customHitDone = true;
					}
					if (const auto choiceLoop = cScene->FindLayer("choice_list_loop")) {
						const frame_t fr = choiceLoop->FindMarkerFrame("st_lp").value_or(0.0f);
						Aet::Util::ObjCache cache;
						Aet::Util::GetAddObjectsAt(cache, *choiceLoop, fr);
                        MoveModuleSlots(cache,data.moduleOffset);
						// Hit-test closest-to-center (front row) first so faded back slots never steal clicks!
						for (int dist = 0; dist <= 6; ++dist) {
							for (const auto& obj : cache) {
								int slotIdx = -1;
								if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_choice_base%02d_c", &slotIdx) == 1 &&
									slotIdx >= 0 && slotIdx <= 12 && std::abs(slotIdx - 6) == dist) {
									const int off = slotIdx - 6;
									const int idx = cursor + off;
									if (idx < 0 || idx >= totalItems) continue;
									const vec2 pos = obj.Transform.Position;
									const f32 sc = std::max(0.5f, obj.Transform.Scale.x);
									const f32 halfW = ((off == 0) ? 136.0f : 92.0f) * sc;
									const f32 halfH = 135.0f * sc;
									if (point.x >= pos.x - halfW && point.x <= pos.x + halfW &&
										point.y >= pos.y - halfH && point.y <= pos.y + halfH) {
										if (off == 0) return { Kind::ModuleConfirm, idx, 1 };
										return { Kind::ModuleRow, idx, 1 };
									}
								}
							}
						}
					}
				}
				if (!customHitDone) {
					for (int i = 0; i < 8; ++i) {
						const f32 py = 74.0f + i * 56.0f;
						if (point.x >= 24.0f && point.x <= 368.0f && point.y >= py && point.y <= py + 50.0f)
							return { Kind::ModuleCharaTab, kCustomCharaFilterOrder[i], 1 };
					}
					for (int off = -4; off <= 4; ++off) {
						const int idx = cursor + off;
						if (idx < 0 || idx >= totalItems) continue;
						const f32 cx = 960.0f + (off + data.moduleOffset) * 192.0f;
						const f32 halfW = (off == 0) ? 132.0f : 90.0f;
						if (point.x >= cx - halfW && point.x <= cx + halfW && point.y >= 640.0f && point.y <= 952.0f) {
							if (off == 0) return { Kind::ModuleConfirm, idx, 1 };
							return { Kind::ModuleRow, idx, 1 };
						}
					}
				}
			} else if (data.mode == PortableDsc::FrontendMode::MainMenu && aetMenu) {
				if (const auto l = layers.MenuListIn) {
					Aet::Util::ObjCache cache;
					const frame_t settled = l->FindMarkerFrame("ed_in").value_or(std::max(l->StartFrame, l->EndFrame - 1.0f));
					const frame_t f = std::min<frame_t>(static_cast<frame_t>(data.animElapsed * 60.0), settled);
					Aet::Util::GetAddObjectsAt(cache, *l, f);
					const vec2 listOffset(data.viewportLeft * 0.55f, 0.0f);
					for (const auto& obj : cache) {
						int i = -1;
						// All 6 Future Tone tabs (0 = Rhythm Game, 5 = Settings active; 1..4 stubs)
						if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_menu_list%d_c", &i) == 1 && i >= 1 && i <= 6)
							consider(obj, Kind::Menu, i - 1, listOffset);
					}
				}
			} else if (data.mode == PortableDsc::FrontendMode::SongSelect) {
				if (data.showAlphabetTabs && data.sortMode == 0 && aetMenu && !aetMenu->GetScenes().empty()) {
					for (int i = 0; i < 12; ++i) {
						const auto& tabLayer = layers.SortNames[i];
						if (!tabLayer) continue;
						const int group = (i < 10) ? (i + 1) : (i == 10 ? 0 : 11);
						Aet::Util::ObjCache cache;
						Aet::Util::GetAddObjectsAt(cache, *tabLayer, 95.0f);
						for (const auto& obj : cache)
							consider(obj, Kind::Category, group);
					}
				}
				// When Modifiers drawer is open, capture clicks cleanly on Autoplay / No fail / Close
				if (data.modifiersOpen) {
					constexpr f32 sc = 0.68f;
					const vec2 panelTL(960.0f - 1641.0f * sc * 0.5f, 540.0f - 786.0f * sc * 0.5f);
					if (point.x >= panelTL.x + 580.0f * sc && point.x <= panelTL.x + 1450.0f * sc &&
						point.y >= panelTL.y + 240.0f * sc && point.y <= panelTL.y + 455.0f * sc)
						return { Kind::ModifierAutoplay, 0, 1 };
					if (point.x >= panelTL.x + 580.0f * sc && point.x <= panelTL.x + 1450.0f * sc &&
						point.y >= panelTL.y + 462.0f * sc && point.y <= panelTL.y + 675.0f * sc)
						return { Kind::ModifierNoFail, 0, 1 };
					// Header tab ("Modifires") or outside modal closes it cleanly
					const bool onHeaderTab = (point.x >= panelTL.x + 880.0f * sc && point.x <= panelTL.x + 1641.0f * sc &&
						point.y >= panelTL.y && point.y <= panelTL.y + 185.0f * sc);
					const bool insideBody = (point.x >= panelTL.x && point.x <= panelTL.x + 1641.0f * sc &&
						point.y >= panelTL.y + 150.0f * sc && point.y <= panelTL.y + 786.0f * sc);
					if (onHeaderTab || !insideBody)
						return { Kind::ModifiersToggle, 0, 1 };
					return { Kind::None, -1, 0 };
				}
				// Closed Modifiers plate directly underneath the raised Start Rhythm Game button
				if (point.x >= 895.0f && point.x <= 1215.0f && point.y >= 838.0f && point.y <= 966.0f)
					return { Kind::ModifiersToggle, 0, 1 };
				// Default / Extra difficulty switcher pill right under the difficulty bar (diff.psd)
				if (point.x >= 1269.0f && point.x <= 1621.0f && point.y >= 156.0f && point.y <= 252.0f) {
					const int curDiff = InBounds(data.songCursor, data.songs) ? data.songs[data.songCursor].difficulty : Clamp(data.selectedDifficulty, 0, 4);
					if (point.x >= 1458.0f) {
						if (curDiff != 4) return { Kind::Difficulty, 4 };
						return { Kind::None, -1, 0 };
					} else {
						if (curDiff == 4) return { Kind::Difficulty, 3 };
						return { Kind::None, -1, 0 };
					}
				}
				// Generous touch-friendly Favorite toggle on top-right corner of selected jacket
				if (!data.songs.empty() && point.x >= 1752.0f && point.x <= 1864.0f &&
					point.y >= 212.0f && point.y <= 318.0f)
					return { Kind::Favorite, 0 };
				// Baked Cover / Alternate Vocal Switch plate (MAIN_MENU_PLATE_SEL01_FT.psd, 780x206 @ 0.78x -> 857,322)
				if (!data.alternateSongLabel.empty()) {
					if (point.x >= 1188.0f && point.x <= 1266.0f && point.y >= 400.0f && point.y <= 478.0f)
						return { Kind::AlternateSong, 0, -1 };
					if (point.x >= 1266.0f && point.x <= 1346.0f && point.y >= 400.0f && point.y <= 478.0f)
						return { Kind::AlternateSong, 0, 1 };
					if (point.x >= 895.0f && point.x <= 1362.0f && point.y >= 322.0f && point.y <= 448.0f)
						return { Kind::AlternateSong, 0, 1 };
				}
				// Raised Start Rhythm Game button (above Modifiers plate) — hit-test both AET bounds & generous rect!
				if (!data.songs.empty()) {
					if (point.x >= 855.0f && point.x <= 1255.0f && point.y >= 680.0f && point.y <= 832.0f)
						return { Kind::Start, 0, 1 };
					if (layers.ConfStartBtnGame) {
						const vec2 startBase(1055.0f, 756.0f);
						Aet::Util::ObjCache sc;
						Aet::Util::GetAddObjectsAt(sc, *layers.ConfStartBtnGame,
							layers.ConfStartBtnGame->FindMarkerFrame("st_lp").value_or(10.0f));
						for (const auto& obj : sc) {
							if (!obj.Video || !obj.IsVisible || obj.Transform.Opacity <= 0.01f) continue;
							const vec2 sz = vec2(obj.Video->Size) * glm::abs(obj.Transform.Scale) * 0.82f;
							const vec2 pos = startBase + obj.Transform.Position * 0.82f - obj.Transform.Origin * obj.Transform.Scale * 0.82f;
							if (point.x >= pos.x && point.x <= pos.x + sz.x && point.y >= pos.y && point.y <= pos.y + sz.y)
								return { Kind::Start, 0, 1 };
						}
					}
				}
				// Authentic Future Tone Song Specific Module Card (setting_base01 aligned with UserInfo!)
				if (layers.SettingBase01) {
					const vec2 sbShift = ComputeAlignedSettingBaseOffset();
					visit(layers.SettingBase01, [&](const auto& obj) {
						consider(obj, Kind::ModuleCard, 0, sbShift);
					});
				}
				if (point.x >= 1225.0f && point.x <= 1548.0f && point.y >= 780.0f && point.y <= 988.0f)
					return { Kind::ModuleCard, 0, 1 };
				if (layers.UserInfo)
					visit(layers.UserInfo, [&](const auto& obj) {
						if (obj.SourceLayer->GetName() == "p_mdl01_01_c")
							consider(obj, Kind::ModuleCard, 0);
					});
				if (layers.SortBase)
					visit(layers.SortBase, [&](const auto& obj) {
						if (obj.SourceLayer->GetName().find("belt_sort_base") != std::string::npos)
							consider(obj, Kind::Sort, 0);
					});
				if (layers.SortSetName)
					visit(layers.SortSetName, [&](const auto& obj) {
						if (obj.SourceLayer->GetName().find("sort_") != std::string::npos)
							consider(obj, Kind::Sort, 0);
					});
				visit(layers.SongListLoop, [&](const auto& obj) {
					int i = -1;
					if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_song_list_base%d_c", &i) == 1 &&
						!data.songs.empty()) {
						const int count = static_cast<int>(data.songs.size());
						consider(obj, Kind::Song, ((data.songCursor + i - 5) % count + count) % count);
					}
				});
				const int selected = InBounds(data.songCursor, data.songs) ? data.songs[data.songCursor].difficulty : Clamp(data.selectedDifficulty, 0, 4);
				if (selected == 4) {
					visit(layers.LevelTabs[4], [&](const auto& obj) { consider(obj, Kind::Difficulty, 4); });
					// Clicking left half of EXTRA belt steps back to EXTREME
					if (point.x >= 960.0f && point.x <= 1620.0f && point.y >= 82.0f && point.y <= 200.0f)
						return { Kind::Difficulty, 3 };
				} else {
					for (int d = 0; d < 4; ++d)
						visit(layers.LevelTabs[d], [&](const auto& obj) { consider(obj, Kind::Difficulty, d); });
				}
			}
			return result;
		}

		void DrawFrontendUI(Render::Renderer2D& renderer, const PortableDsc::RenderFrontendData& data) const
		{
			EnsureFrontendExtras(renderer);
			SetAetSprGetter(renderer);
			const auto* font = GetFont36();
			auto layer = [](const AetSet* set, const std::string& name) -> std::shared_ptr<Aet::Layer> {
				if (!set || set->GetScenes().empty()) return nullptr;
				return set->GetScenes().front()->FindLayer(name);
			};
			const char* suffix = gameTheme == GameTheme::PS4FutureSound ? "f" : gameTheme == GameTheme::PS4ColorfulTone ? "t" : "ft";
			auto draw = [&](const std::shared_ptr<Aet::Layer>& l, bool selection = false) {
				if (l) DrawNativeGraph(renderer, l, PortableDsc::FrontendAetFrame(*l,
					data.exiting ? data.exitElapsed : selection ? data.selectionElapsed : data.animElapsed, data.exiting));
			};
			// Full-bleed viewport scale so Future Tone backgrounds cover ultrawide & 4:3 screens without black bars.
			const f32 vpW = std::max(1920.0f, data.viewportRight - data.viewportLeft);
			const f32 vpH = std::max(1080.0f, data.viewportBottom - data.viewportTop);
			const f32 bgScale = std::max(vpW / 1920.0f, vpH / 1080.0f) * ((vpW > 1920.5f || vpH > 1080.5f) ? 1.015f : 1.0f);
			const Transform2D bgCoverTf(vec2(960.0f, 540.0f),
				vec2((data.viewportLeft + data.viewportRight) * 0.5f, (data.viewportTop + data.viewportBottom) * 0.5f),
				0.0f, vec2(bgScale), 1.0f);

			// Top 54px Future Tone header side extensions + clean empty semi-transparent black bottom bar across ALL menus.
			const Transform2D headerShift(vec2(0.0f, data.viewportTop));
			auto drawHeaderAndEmptyFooter = [&]()
			{
				constexpr f32 barH = 54.0f;
				const auto hdrTile = FrontendSprite(sprMenu.get(), "PS4_MENU_HEADER_C");
				const vec4 fallbackHdr(0.105f, 0.105f, 0.115f, 0.96f);
				auto drawHdrSlice = [&](f32 x, f32 w) {
					if (hdrTile) {
						const vec2 sz = hdrTile.Spr->GetSize();
						renderer.Draw(Render::RenderCommand2D(hdrTile.Tex, vec2(0.0f), vec2(x, data.viewportTop), 0.0f,
							vec2(w / std::max(1.0f, sz.x), barH / std::max(1.0f, sz.y)), hdrTile.Spr->PixelRegion, Graphics::AetBlendMode::Normal, 1.0f));
					} else {
						renderer.Draw(Render::RenderCommand2D(vec2(x, data.viewportTop), vec2(w, barH), fallbackHdr));
					}
				};
				if (data.viewportLeft < -0.5f)
					drawHdrSlice(data.viewportLeft, -data.viewportLeft + 2.0f);
				if (data.viewportRight > 1920.5f)
					drawHdrSlice(1918.0f, data.viewportRight - 1920.0f + 2.0f);
				// Clean empty semi-transparent black footer bar spanning the full adapted screen width
				renderer.Draw(Render::RenderCommand2D(
					vec2(data.viewportLeft, data.viewportBottom - barH),
					vec2(data.viewportRight - data.viewportLeft, barH),
					vec4(0.0f, 0.0f, 0.0f, 0.62f)));
			};

			auto drawMobileBackButton = [&]()
			{
				if (!data.showMobileNav) return;
				const f32 bx = data.viewportLeft + 18.0f;
				const f32 by = data.viewportBottom - 108.0f;
				const f32 bw = 96.0f;
				const f32 bh = 100.0f;
				if (customBackTex && !customBackTex->MipMapsArray.empty() && !customBackTex->MipMapsArray.front().empty())
				{
					const vec2 native = vec2(customBackTex->MipMapsArray.front().front().Size);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(customBackTex.get()), vec2(0.0f),
						vec2(bx, by), 0.0f, vec2(bw / std::max(1.0f, native.x), bh / std::max(1.0f, native.y)),
						vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, 0.96f));
				}
				else if (font)
				{
					renderer.Draw(Render::RenderCommand2D(vec2(bx, by + 24.0f), vec2(140.0f, 52.0f), vec4(0.06f, 0.14f, 0.24f, 0.90f)));
					renderer.Font().DrawBorder(*font, "< BACK", ScaledTextTransform(vec2(bx + 16.0f, by + 34.0f), 0.68f), vec3(0.95f, 0.98f, 1.0f));
				}
			};
			auto textAt = [&](const std::string& text, Transform2D tf, vec2 box, bool centered) {
				if (!font || text.empty()) return;
				const auto size = renderer.Font().Measure(*font, text);
				const float scale = std::min(box.x / std::max(1.0f, size.x), box.y / std::max(1.0f, size.y));
				if (centered) tf.Origin = size * 0.5f;
				else {
					tf.Position -= tf.Origin * tf.Scale;
					tf.Origin = vec2(0);
				}
				tf.Scale *= scale;
				renderer.Font().DrawBorder(*font, text, tf);
			};
			auto spriteAt = [&](Render::TexSprView view, const Aet::Util::Obj& obj, const Transform2D& parent) {
				if (!view) return;
				auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, parent);
				const auto native = vec2(obj.Video->Size);
				const auto actual = view.Spr->GetSize();
				tf.Origin *= actual / glm::max(native, vec2(1));
				tf.Scale *= native / glm::max(actual, vec2(1));
				DrawFrontendSprite(renderer, view, tf);
			};

			// ---- 1. FUTURE TONE LOADING SCREEN (aet_ps4_cmn.bin) ----
			if (data.mode == PortableDsc::FrontendMode::Loading) {
				if (aetCmn && !aetCmn->GetScenes().empty()) {
					if (const auto bg = layer(aetCmn.get(), std::string("bg_") + suffix))
						DrawNativeGraph(renderer, bg, PortableDsc::FrontendAetFrame(*bg, data.animElapsed), bgCoverTf);
					draw(layer(aetCmn.get(), "rights_bg01"));
					draw(layer(aetCmn.get(), "rights_bg02"));
					SelectFrontendSong(renderer, data.loadingPvId, data.loadingArtworkRoot);
					if (frontendSong) {
						renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
							if (obj.SourceLayer->GetName().find("song_jk_dummy") == std::string::npos) return false;
							char sprite[64];
							std::snprintf(sprite, sizeof(sprite), "SONG_JK%03d", frontendSongId);
							spriteAt(FrontendSprite(frontendSong.get(), sprite), obj, extra);
							return true;
						});
						draw(layer(aetCmn.get(), "song_jk"));
						renderer.Aet().SetObjCallback({});
					}
					static constexpr const char* kDiffNames[] = { "EASY", "NORMAL", "HARD", "EXTREME", "EXTRA EXTREME" };
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
						const auto& n = obj.SourceLayer->GetName();
						if (n == "p_rights_song_lt" && !data.loadingSongTitle.empty()) {
							textAt(data.loadingSongTitle, Aet::Util::CombineTransformsCopy(obj.Transform, extra), vec2(520.0f, 30.0f), false);
							return true;
						}
						if (n == "p_rights_name01_lt") {
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							tf.Position.y += 4.0f;
							textAt(kDiffNames[Clamp(data.loadingDifficulty, 0, 4)], tf, vec2(220.0f, 18.0f), false);
							return true;
						}
						return (n.find("p_rights_name") == 0 || n.find("p_rights_base") == 0);
					});
					draw(layer(aetCmn.get(), "rights_list"));
					renderer.Aet().SetObjCallback({});
					draw(layer(aetCmn.get(), "txt_load"));
				}
				return;
			}

			// ---- 2. FUTURE TONE TITLE SCREEN (aet_ps4_adv.bin) ----
			// Keep key art & Future Tone logo at true unzoomed 1.0x aspect-preserved scale,
			// with a seamless full-bleed Future Tone pastel backdrop filling ultrawide/4:3 margins!
			if (data.mode == PortableDsc::FrontendMode::Title) {
				if (const auto cmnBg = layer(aetMenu.get(), std::string("cmn_bg01_") + suffix + "__f"))
					DrawNativeGraph(renderer, cmnBg, PortableDsc::FrontendAetFrame(*cmnBg, data.animElapsed), bgCoverTf);
				else
					renderer.Draw(Render::RenderCommand2D(vec2(data.viewportLeft, data.viewportTop),
						vec2(vpW, vpH), vec4(0.90f, 0.97f, 0.99f, 1.0f)));
				if (const auto bg = layer(aetAdv.get(), std::string("adv_bg_") + suffix + "__f"))
					DrawNativeGraph(renderer, bg, PortableDsc::FrontendAetFrame(*bg, data.animElapsed));
				draw(layer(aetAdv.get(), std::string("adv_txt_press_") + suffix));
				return;
			}

			// ---- 3. FUTURE TONE OPTIONS & CUSTOMIZATION SCREENS (aet_ps4_option.bin) ----
			if (data.mode == PortableDsc::FrontendMode::Options) {
				DrawNativeOptions(renderer, data, suffix, textAt, bgCoverTf);
				drawMobileBackButton();
				return;
			}
			if (data.mode == PortableDsc::FrontendMode::Customization) {
				DrawCustomPages(renderer,data,suffix,bgCoverTf);
				drawMobileBackButton();
				return;
			}
			if (data.mode == PortableDsc::FrontendMode::ModuleSelect) {
				DrawNativeModuleSelect(renderer, data, suffix, textAt, bgCoverTf);
				drawMobileBackButton();
				return;
			}

			if (!aetMenu || !sprMenu) { drawMobileBackButton(); return; }

			// ---- 4. FUTURE TONE MAIN MENU (aet_ps4_menu.bin) - All 6 tabs (Rhythm Game & Settings active, 1..4 stubs) ----
			if (data.mode == PortableDsc::FrontendMode::MainMenu) {
				const int selected = Clamp(data.mainMenuCursor, 0, 5);
				if (const auto bg = PickTheme(layers.MenuBgFT, layers.MenuBgF, layers.MenuBgT))
					DrawNativeGraph(renderer, bg, PortableDsc::FrontendAetFrame(*bg, data.animElapsed), bgCoverTf);
				if (const auto deco = PickTheme(layers.MenuDecoFT, layers.MenuDecoF, layers.MenuDecoT))
					DrawNativeGraph(renderer, deco, PortableDsc::FrontendAetFrame(*deco, data.animElapsed), bgCoverTf);

				// Character sprite: slide in smoothly from st_in..ed_in and hold steadily at ed_in.
				// Scale proportionally to screen height and anchor to bottom-right so characters NEVER clip on 4:3 or ultrawide!
				if (const auto& chara = layers.MenuChara[selected]) {
					const frame_t stIn = chara->FindMarkerFrame("st_in").value_or(0.0f);
					const frame_t edIn = chara->FindMarkerFrame("ed_in").value_or(20.0f);
					const frame_t stOut = chara->FindMarkerFrame("st_out").value_or(51.0f);
					const frame_t edOut = chara->FindMarkerFrame("ed_out").value_or(60.0f);
					const frame_t charaFrame = data.exiting
						? std::min<frame_t>(edOut, stOut + static_cast<frame_t>(data.exitElapsed * 60.0))
						: std::min<frame_t>(edIn, stIn + static_cast<frame_t>(data.selectionElapsed * 60.0));
					const f32 charaScale = std::max(1.0f, vpH / 1080.0f);
					const Transform2D charaTf(vec2(1920.0f, 1080.0f),
						vec2(data.viewportRight, data.viewportBottom), 0.0f, vec2(charaScale), 1.0f);
					DrawNativeGraph(renderer, chara, charaFrame, charaTf);
				}

				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
					int index = -1;
					if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_menu_list%d_c", &index) != 1) return false;
					if (index < 1 || index > 6) return true;
					auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
					tf.Origin = vec2(0);
					const int tabIdx = index - 1;
					const auto plate = tabIdx == selected
						? PickTheme(layers.MenuPlateSelFT[tabIdx], layers.MenuPlateSelF[tabIdx], layers.MenuPlateSelT[tabIdx])
						: layers.MenuPlate[tabIdx];
					if (tabIdx==selected) tf.Position.x += 20.f*(1.f-float(std::exp(-17*data.selectionElapsed)));
                    if (plate) DrawNativeGraph(renderer, plate, PortableDsc::FrontendAetFrame(*plate, tabIdx==selected?data.selectionElapsed:data.animElapsed), tf);
					return true;
				});
				const Transform2D listShift(vec2(data.viewportLeft * 0.55f, 0.0f));
				if (const auto list = layers.MenuListIn) {
					const frame_t settled = list->FindMarkerFrame("ed_in").value_or(std::max(list->StartFrame, list->EndFrame - 1.0f));
					const frame_t listFrame = data.exiting
						? std::max(0.0f, settled - static_cast<frame_t>(data.exitElapsed * 60.0))
						: std::min<frame_t>(static_cast<frame_t>(data.animElapsed * 60.0), settled);
					DrawNativeGraph(renderer, list, listFrame, listShift);
				}
				renderer.Aet().SetObjCallback({});
				if (const auto& txt = layers.MenuTxt[selected])
					DrawNativeGraph(renderer, txt, PortableDsc::FrontendAetFrame(*txt, data.selectionElapsed), listShift);
				drawHeaderAndEmptyFooter();
				if (const auto hdr = PickTheme(layers.MenuHeaderFT, layers.MenuHeaderF, layers.MenuHeaderT))
					DrawNativeGraph(renderer, hdr, PortableDsc::FrontendAetFrame(*hdr, data.animElapsed), headerShift);
				// Authentic Future Tone Main Menu BGM name plate (compact 1.0x right above footer, matching Future Tone layout)
				{
					const char* plate = data.settings.soundTheme == 2 ? "PS4_MENU_BGM_C_LIGHT_FT" :
                        data.settings.soundTheme == 1 ? "PS4_MENU_BGM_C_LIGHT_VERB" : "PS4_MENU_BGM_C_LIGHT_FIRST";
                    auto bgmPlate = FrontendSprite(sprMenu.get(), plate);
                    if (!bgmPlate) bgmPlate = FrontendSprite(sprMenu.get(), "PS4_MENU_BGM_C_LIGHT_FT");
					if (bgmPlate)
					{
						const vec2 sz = bgmPlate.Spr->GetSize();
						const f32 sc = 1.0f;
						const vec2 pos(data.viewportLeft + 132.0f + sz.x * sc * 0.5f,
							data.viewportBottom - 54.0f - sz.y * sc * 0.5f - 6.0f);
						Transform2D plateTf(sz * 0.5f, pos, 0.0f, vec2(sc), 0.96f);
						DrawFrontendSprite(renderer, bgmPlate, plateTf);
					}
				}
				drawMobileBackButton();
				return;
			}

			// ---- 5. FUTURE TONE SONG SELECTOR (aet_ps4_menu.bin + native hexagon sort strip) ----
			const PortableDsc::SongSelectorEntry* selected = InBounds(data.songCursor, data.songs) ? &data.songs[data.songCursor] : nullptr;
			SelectFrontendSong(renderer, selected ? selected->pvId : -1, selected ? selected->artworkRoot : std::string());
			const int difficulty = selected ? Clamp(selected->difficulty, 0, 4) : Clamp(data.selectedDifficulty, 0, 4);
			if (const auto bg = layer(aetMenu.get(), std::string("cmn_bg01_") + suffix + "__f"))
				DrawNativeGraph(renderer, bg, PortableDsc::FrontendAetFrame(*bg, data.animElapsed), bgCoverTf);

			renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
				const auto& name = obj.SourceLayer->GetName();
				const char* prefix = name.find("song_bg_dummy") != name.npos ? "SONG_BG"
					: name.find("song_jk_dummy") != name.npos ? "SONG_JK"
					: name.find("sel_pv_song_logo") != name.npos ? "SONG_LOGO" : nullptr;
				if (!prefix) return false;
				char sprite[64];
				std::snprintf(sprite, sizeof(sprite), "%s%03d", prefix, frontendSongId);
				spriteAt(FrontendSprite(frontendSong.get(), sprite), obj, extra);
				return true;
			});
			if (frontendSong) {
				if (const auto sbg = layer(aetMenu.get(), "song_bg"))
					DrawNativeGraph(renderer, sbg, PortableDsc::FrontendAetFrame(*sbg, data.selectionElapsed), bgCoverTf);
				draw(layer(aetMenu.get(), "song_jk"), true);
				draw(layer(aetMenu.get(), "song_logo"), true);
			}
			renderer.Aet().SetObjCallback({});

			// Seamless right-edge extension for the top-right Future Tone difficulty belt on ultrawide displays
			const bool isExtraExtreme = (difficulty == 4);
			if (data.viewportRight > 1920.5f)
			{
				const f32 extraR = data.viewportRight - 1920.0f;
				const vec4 beltFill = isExtraExtreme ? vec4(0.16f, 0.14f, 0.28f, 0.96f) : vec4(0.95f, 0.96f, 0.98f, 0.90f);
				const vec4 beltEdge = isExtraExtreme ? vec4(0.86f, 0.88f, 0.96f, 0.95f) : vec4(0.24f, 0.28f, 0.36f, 0.90f);
				renderer.Draw(Render::RenderCommand2D(vec2(1916.0f, 82.0f), vec2(extraR + 6.0f, 118.0f), beltFill));
				renderer.Draw(Render::RenderCommand2D(vec2(1916.0f, 82.0f), vec2(extraR + 6.0f, 5.0f), beltEdge));
				renderer.Draw(Render::RenderCommand2D(vec2(1916.0f, 195.0f), vec2(extraR + 6.0f, 5.0f), beltEdge));
			}
			draw((isExtraExtreme && layers.SongBeltExtra) ? layers.SongBeltExtra : layers.SongBelt);
			draw(layers.SortBase);
			{
				const auto& sortSetLayer = (data.sortMode == 1 && layers.SortSetLevel) ? layers.SortSetLevel
					: (data.sortMode == 2 && layers.SortSetClear) ? layers.SortSetClear
					: layers.SortSetName;
				draw(sortSetLayer, true);
			}

			auto ratingLayer = [&](float rating) {
				if (rating < 1 || rating > 10) return layer(aetMenu.get(), "level_star_none");
				char name[64];
				std::snprintf(name, sizeof(name), "level_star_%02d%s", static_cast<int>(rating),
					rating - static_cast<int>(rating) >= 0.25f ? "_5" : "");
				return layer(aetMenu.get(), name);
			};
			int tab = 0;
			renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
				if (obj.SourceLayer->GetName().find("p_level_star_") != 0) return false;
				auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
				tf.Origin = vec2(0);
				const auto star = ratingLayer(selected ? selected->ratings[tab] : -1);
				if (star) DrawNativeGraph(renderer, star, PortableDsc::FrontendAetFrame(*star, data.selectionElapsed), tf);
				return true;
			});
			for (tab = 0; tab < 5; ++tab) {
				// On EXTRA EXTREME, show ONLY the EXTRA EXTREME tab on belt_extra (hide EASY/NORMAL/HARD like Future Tone!)
				if (isExtraExtreme && tab != 4) continue;
				if (!isExtraExtreme && tab == 4) continue;
				const auto& l = layers.LevelTabs[tab];
				if (!l) continue;
				if (selected && std::any_of(selected->availableDifficulties.begin(), selected->availableDifficulties.end(), [](bool a) { return a; }) &&
					!selected->availableDifficulties[tab]) {
					DrawNativeGraph(renderer, l, l->FindMarkerFrame("st_out").value_or(l->StartFrame));
					continue;
				}
				const auto begin = l->FindMarkerFrame(tab == difficulty ? "st_lp" : "st_in").value_or(l->StartFrame);
				DrawNativeGraph(renderer, l, tab == difficulty ? PortableDsc::FrontendAetFrame(*l, data.selectionElapsed + begin / 60.0) :
					l->FindMarkerFrame("ed_in").value_or(l->StartFrame));
			}
			renderer.Aet().SetObjCallback({});

			// Song list with fully synchronized plate + title text + difficulty star scaling during scroll!
			constexpr double kSongScrollDuration = 0.14;
			const bool listEntering = (data.animElapsed * 60.0 < 30.0);
			const bool listScrolling = !data.exiting && !listEntering && data.selectionDirection != 0 && data.selectionElapsed < kSongScrollDuration;
			const int listBaseCursor = listScrolling ? (data.songCursor - data.selectionDirection) : data.songCursor;
			const f32 scrollU = listScrolling ? Clamp(static_cast<f32>(data.selectionElapsed / kSongScrollDuration), 0.0f, 1.0f) : 1.0f;
			const f32 scrollEased = 1.0f - (1.0f - scrollU) * (1.0f - scrollU) * (1.0f - scrollU);

			renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
				const auto& name = obj.SourceLayer->GetName();
				int slot = -1, digit = -1;
				enum Kind { Base, Title, Rating, Percent, Other } kind = Other;
				if (std::sscanf(name.c_str(), "p_song_list_base%d_c", &slot) == 1) kind = Base;
				else if (std::sscanf(name.c_str(), "p_song_name%d_lt", &slot) == 1) kind = Title;
				else if (std::sscanf(name.c_str(), "p_song_level%d_c", &slot) == 1) kind = Rating;
				else if (std::sscanf(name.c_str(), "p_achieve_num%d_%d_rt", &digit, &slot) == 2) kind = Percent;
				if (kind == Other) return false;
				if (data.songs.empty()) return true;
				const int count = static_cast<int>(data.songs.size());
				const int row = ((listBaseCursor + slot - 5) % count + count) % count;
				const auto& song = data.songs[row];
				auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
				// Exact lockstep interpolation weight [0=unselected .. 1=selected] shared by plate, title text, and star badge.
				const f32 selWeight = listScrolling
					? ((slot == 5 + data.selectionDirection) ? scrollEased : (slot == 5 ? (1.0f - scrollEased) : 0.0f))
					: (slot == 5 ? 1.0f : 0.0f);

				if (kind == Title) {
					if (listScrolling && selWeight > 0.0f) {
						// In song_list_up/down, p_song_name*_lt sits at scale 0.83333 & (+50, +6) relative to song_list_loop slot 5.
						const f32 s = glm::mix(0.833333f, 1.0f, selWeight);
						tf.Scale = vec2(s, s);
						tf.Position += vec2(-50.0f, -6.0f) * selWeight;
					}
					textAt(song.displayTitle, tf, vec2(obj.Video->Size), false);
				} else if (kind == Percent) {
					char digits[16] = "-----";
					if (song.hasRecord) std::snprintf(digits, sizeof(digits), "%05d", Clamp(static_cast<int>(std::round(song.bestPercent * 100.0)), 0, 99999));
					if (digit < 1 || digit > 5) return true;
					char sprite[64];
					const auto ch = digits[5 - digit];
					if (ch == '-') std::snprintf(sprite, sizeof(sprite), "PS4_MENU_ACHIEVE_NUM_HYP");
					else std::snprintf(sprite, sizeof(sprite), "PS4_MENU_ACHIEVE_NUM_%02d", ch - '0');
					spriteAt(FrontendSprite(sprMenu.get(), sprite), obj, extra);
				} else if (kind == Rating) {
					tf.Origin = vec2(0);
					if (listScrolling && selWeight > 0.0f) {
						// In song_list_up/down, p_song_level*_c sits at scale 0.80 & (+59, 0) relative to song_list_loop slot 5.
						const f32 s = glm::mix(0.80f, 1.0f, selWeight);
						tf.Scale = vec2(s, s);
						tf.Position += vec2(-59.0f, 0.0f) * selWeight;
					}
					if (const auto star = ratingLayer(song.ratings[Clamp(song.difficulty, 0, 4)]))
						DrawNativeGraph(renderer, star, PortableDsc::FrontendAetFrame(*star, data.selectionElapsed), tf);
				} else {
					tf.Origin = vec2(0);
					const int dIdx = Clamp(song.difficulty, 0, 4);
					const auto& baseL = layers.SongListBase[dIdx];
					const auto& selL = layers.SongListBaseSel[dIdx];
					if (listScrolling && selWeight > 0.001f && selWeight < 0.999f && baseL && selL) {
						Transform2D tfBase = tf;
						tfBase.Scale *= glm::mix(1.0f, 1.16f, selWeight);
						tfBase.Opacity *= (1.0f - selWeight);
						DrawNativeGraph(renderer, baseL, PortableDsc::FrontendAetFrame(*baseL, data.selectionElapsed), tfBase);
						Transform2D tfSel = tf;
						tfSel.Scale *= glm::mix(0.86f, 1.0f, selWeight);
						tfSel.Opacity *= selWeight;
						DrawNativeGraph(renderer, selL, PortableDsc::FrontendAetFrame(*selL, data.selectionElapsed), tfSel);
					} else {
						const auto& inserted = (selWeight >= 0.5f) ? selL : baseL;
						if (inserted) DrawNativeGraph(renderer, inserted, PortableDsc::FrontendAetFrame(*inserted, data.selectionElapsed), tf);
					}
				}
				return true;
			});
			auto list = layer(aetMenu.get(), data.exiting ? "song_list_start" : (listEntering ? "song_list_in" : "song_list_loop"));
			frame_t listFrame = list ? PortableDsc::FrontendAetFrame(*list, data.exiting ? data.exitElapsed : data.animElapsed, data.exiting) : 0.0f;
			if (listScrolling) {
				list = layer(aetMenu.get(), data.selectionDirection > 0 ? "song_list_up" : "song_list_down");
				listFrame = scrollEased * 5.0f;
			}
			if (list) DrawNativeGraph(renderer, list, listFrame);
			renderer.Aet().SetObjCallback({});

			// Authentic Future Tone hexagon alphabet/category tabs drawn ON TOP of song_list_loop (100% crisp & opaque!)
			if (data.showAlphabetTabs && data.sortMode == 0)
			{
				const int activeTab = (data.alphabetGroup == 0) ? 10
					: (data.alphabetGroup == 11 ? 11 : Clamp(data.alphabetGroup - 1, 0, 9));
				for (int i = 0; i < 12; ++i)
				{
					if (i == activeTab || !layers.SortNames[i]) continue;
					DrawNativeGraph(renderer, layers.SortNames[i], 95.0f);
				}
				if (const auto& activeLayer = layers.SortNames[activeTab])
				{
					const frame_t stLp = activeLayer->FindMarkerFrame("st_lp").value_or(10.0f);
					const frame_t edLp = activeLayer->FindMarkerFrame("ed_lp").value_or(90.0f);
					DrawNativeGraph(renderer, activeLayer, PortableDsc::FrontendAetRangeFrame(stLp, stLp, stLp, edLp, data.selectionElapsed));
				}
			}

			char best[16] = "-----", score[16] = "-------", current[16], total[16];
			if (selected && selected->hasRecord) {
				std::snprintf(best, sizeof(best), "%05d", Clamp(static_cast<int>(std::round(selected->bestPercent * 100.0)), 0, 99999));
				std::snprintf(score, sizeof(score), "%07lld", static_cast<long long>(Clamp<i64>(selected->bestScore, 0, 9999999)));
			}
			auto counter = layer(aetMenu.get(), "song_list_num");
			std::snprintf(current, sizeof(current), "%03d", selected ? std::min(data.songCursor + 1, 999) : 0);
			std::snprintf(total, sizeof(total), "%03d", static_cast<int>(std::min<size_t>(data.songs.size(), 999)));
			const int pCountSel = Clamp(data.modulePerformerCount, 1, 3);
			std::array<const SprSet*, 3> activeModPortraits { nullptr, nullptr, nullptr };
			for (int s = 0; s < pCountSel; ++s)
				activeModPortraits[s] = ResolveModulePortrait(renderer, data.selectedModules[s].moduleId, data.selectedModules[s].chara, data.moduleRomRoots);
			renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
				const auto& name = obj.SourceLayer->GetName();
				int mdlSlot = -1, mdlTotal = -1;
				if (std::sscanf(name.c_str(), "p_mdl%02d_%02d_c", &mdlSlot, &mdlTotal) == 2) {
					const bool wantSingle = (pCountSel <= 1 && mdlTotal == 1 && mdlSlot == 1);
					const bool wantDouble = (pCountSel == 2 && mdlTotal == 2 && mdlSlot >= 1 && mdlSlot <= 2);
					const bool wantTriple = (pCountSel >= 3 && mdlTotal == 3 && mdlSlot >= 1 && mdlSlot <= 3);
					if (wantSingle || wantDouble || wantTriple) {
						const SprSet* sset = activeModPortraits[Clamp(mdlSlot - 1, 0, 2)];
						auto spr = FrontendSprite(sset, "MD_IMG");
						if (!spr) spr = FrontendSprite(frontendModule.get(), "MD_IMG");
						spriteAt(spr, obj, extra);
					}
					return true;
				}
				int digit = -1;
				const char* value = nullptr;
				const char* prefix = "PS4_MENU_USER_NUM_";
				if (std::sscanf(name.c_str(), "p_best_achieve_num%d_rt", &digit) == 1) value = best;
				else if (std::sscanf(name.c_str(), "p_hi_score_num%d_rt", &digit) == 1) value = score;
				else if (std::sscanf(name.c_str(), "p_list_num%d_c", &digit) == 1) { value = current; prefix = "PS4_MENU_SONG_NUM_"; }
				else if (std::sscanf(name.c_str(), "p_list_all_num%d_c", &digit) == 1) { value = total; prefix = "PS4_MENU_SONG_NUM_"; }
				if (!value) return false;
				if (digit < 1 || digit > static_cast<int>(std::strlen(value))) return true;
				const char ch = value[std::strlen(value) - digit];
				char sprite[64];
				if (ch == '-') std::snprintf(sprite, sizeof(sprite), "%sHYP", prefix);
				else std::snprintf(sprite, sizeof(sprite), "%s%02d", prefix, ch - '0');
				spriteAt(FrontendSprite(sprMenu.get(), sprite), obj, extra);
				return true;
			});
			// Draw authentic SEGA Future Tone Song Specific module box (setting_base01) aligned cleanly with UserInfo!
			if (layers.SettingBase01) {
				const vec2 sbShift = ComputeAlignedSettingBaseOffset();
				const frame_t sbFrame = PortableDsc::FrontendAetFrame(*layers.SettingBase01, data.animElapsed);
				DrawNativeGraph(renderer, layers.SettingBase01, sbFrame, Transform2D(sbShift));
			}
			draw(layers.UserInfo);
			draw(counter);
			renderer.Aet().SetObjCallback({});

			// Baked Modifiers plate placed directly UNDERNEATH the raised Start Rhythm Game button
			{
				const f32 openT = Clamp(data.modifiersOpenAnim, 0.0f, 1.0f);
				const f32 closedAlpha = Clamp(1.0f - openT * 1.4f, 0.0f, 1.0f);
				if (closedAlpha > 0.01f && modClosedTex && !modClosedTex->MipMapsArray.empty() && !modClosedTex->MipMapsArray.front().empty())
				{
					const vec2 native = vec2(modClosedTex->MipMapsArray.front().front().Size);
					const f32 sc = 0.275f * (1.0f - 0.06f * openT);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(modClosedTex.get()),
						native * 0.5f, vec2(1055.0f, 902.0f), 0.0f, vec2(sc, sc),
						vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, closedAlpha));

					if (data.modifiers.noFail || data.autoplay)
					{
						std::string modPreview;
						if (data.modifiers.noFail) modPreview += "- No fail";
						if (data.autoplay) {
							if (!modPreview.empty()) modPreview += " ";
							modPreview += "- Autoplay";
						}
						const vec2 tagPos(955.0f, 926.0f);
						const vec2 tagSize(200.0f, 30.0f);
						const f32 b = 1.5f;
						renderer.Draw(Render::RenderCommand2D(tagPos - vec2(b), tagSize + vec2(b * 2.0f), vec4(0.24f, 0.30f, 0.34f, 0.88f * closedAlpha)));
						renderer.Draw(Render::RenderCommand2D(tagPos, tagSize, vec4(1.0f, 1.0f, 1.0f, 0.98f * closedAlpha)));
						const vec3 kTeal(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f);
						if (rodinFont.IsLoaded()) {
							rodinFont.Draw(renderer, modPreview, tagPos + tagSize * 0.5f, 19.0f, kTeal, closedAlpha, true, tagSize.x - 14.0f);
						} else if (font) {
							const vec2 sz = renderer.Font().Measure(*font, modPreview);
							const f32 ts = std::min(0.48f, (tagSize.x - 14.0f) / std::max(1.0f, sz.x));
							renderer.Font().Draw(*font, modPreview, ScaledTextTransform(tagPos + vec2((tagSize.x - sz.x * ts) * 0.5f, (tagSize.y - sz.y * ts) * 0.5f), ts), kTeal);
						}
					}
				}
			}

			// Baked Default / Extra difficulty switcher pill (diff.psd) right below difficulty bar (always clickable even on empty filter!)
			{
				const auto& diffTex = (difficulty == 4) ? diffExtraTex : diffDefaultTex;
				if (diffTex && !diffTex->MipMapsArray.empty() && !diffTex->MipMapsArray.front().empty())
				{
					const vec2 native = vec2(diffTex->MipMapsArray.front().front().Size);
					constexpr f32 sc = 0.39f;
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(diffTex.get()),
						native * 0.5f, vec2(1445.0f, 204.0f), 0.0f, vec2(sc, sc),
						vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, 1.0f));
				}
			}

			// Clean Future Tone Favorite heart badge on top-right of selected jacket (no overlap with EXTREME tab!)
			if (selected)
			{
				if (const auto favSpr = FrontendSprite(sprMenu.get(), "PS4_MENU_SORT_FAV"))
				{
					Transform2D favTf(favSpr.Spr->GetSize() * 0.5f, vec2(1808.0f, 265.0f), 0.0f,
						vec2(data.selectedFavorite ? 1.05f : 0.86f), data.selectedFavorite ? 1.0f : 0.35f);
					DrawFrontendSprite(renderer, favSpr, favTf);
				}

				// Baked Cover / Alternate Vocal Switch plate (updated MAIN_MENU_PLATE_SEL01_FT.psd, 780x206) with RodinWanpakuPro font
				if (!data.alternateSongLabel.empty())
				{
					constexpr f32 sc = 0.78f;
					const vec2 plateTL(857.0f, 322.0f);
					if (coverPlateTex && !coverPlateTex->MipMapsArray.empty() && !coverPlateTex->MipMapsArray.front().empty())
					{
						const vec2 native = vec2(coverPlateTex->MipMapsArray.front().front().Size);
						renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(coverPlateTex.get()),
							vec2(0.0f), plateTL, 0.0f, vec2(sc, sc),
							vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, 1.0f));
					}
					else
					{
						DrawFtPlateButton(renderer, vec2(1135.0f, 392.0f), vec2(0.96f, 0.84f), "", true, static_cast<f32>(data.animElapsed * 3.5));
					}
					if (rodinFont.IsLoaded())
					{
						// Exact Layer 4 slot ("Nastya Luch" in MAIN_MENU_PLATE_SEL01_FT.psd): x=347..571, centerY=84.5
						const f32 drawX = plateTL.x + 347.0f * sc;
						const f32 centerY = plateTL.y + 84.5f * sc;
						rodinFont.Draw(renderer, data.alternateSongLabel,
							vec2(drawX, centerY - 14.0f), 27.0f, vec3(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f), 1.0f, false, 175.0f);
					}
					else if (font)
					{
						const vec2 lblSz = renderer.Font().Measure(*font, data.alternateSongLabel);
						const f32 lblSc = std::min(0.84f, 175.0f / std::max(1.0f, lblSz.x));
						const f32 drawX = plateTL.x + 347.0f * sc;
						const f32 drawY = plateTL.y + 84.5f * sc - (lblSz.y * lblSc * 0.5f);
						renderer.Font().Draw(*font, data.alternateSongLabel,
							ScaledTextTransform(vec2(drawX, drawY), lblSc), vec3(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f));
					}
				}
				// Authentic Future Tone animated "Start Rhythm Game" button (larger, easier to tap!)
				if (layers.ConfStartBtnGame)
				{
					const auto& btn = *layers.ConfStartBtnGame;
					const frame_t stIn = btn.FindMarkerFrame("st_in").value_or(0.0f);
					const frame_t edIn = btn.FindMarkerFrame("ed_in").value_or(9.0f);
					const frame_t stLp = btn.FindMarkerFrame("st_lp").value_or(10.0f);
					const frame_t edLp = btn.FindMarkerFrame("ed_lp").value_or(69.0f);
					const frame_t stSp = btn.FindMarkerFrame("st_sp").value_or(70.0f);
					const frame_t edSp = btn.FindMarkerFrame("ed_sp").value_or(84.0f);
					const frame_t btnFrame = data.exiting
						? std::min<frame_t>(edSp, stSp + static_cast<frame_t>(data.exitElapsed * 60.0))
						: PortableDsc::FrontendAetRangeFrame(stIn, edIn, stLp, edLp, data.animElapsed);
					const Transform2D startBtnTf(vec2(0.0f), vec2(1055.0f, 756.0f), 0.0f, vec2(0.82f), 1.0f);
					DrawNativeGraph(renderer, layers.ConfStartBtnGame, btnFrame, startBtnTf);
				}
			}

			drawHeaderAndEmptyFooter();
			if (const auto hdr = PickTheme(layers.GameHeaderFT, layers.GameHeaderF, layers.GameHeaderT))
				DrawNativeGraph(renderer, hdr, PortableDsc::FrontendAetFrame(*hdr, data.animElapsed), headerShift);
			drawMobileBackButton();

			// Expanded baked Modifiers drawer (sadasd.psd Opened state with smooth ease-in-out animation!)
			if (data.modifiersOpenAnim > 0.005f && modOpenedPanelTex &&
				!modOpenedPanelTex->MipMapsArray.empty() && !modOpenedPanelTex->MipMapsArray.front().empty())
			{
				const f32 rawT = Clamp(data.modifiersOpenAnim, 0.0f, 1.0f);
				const f32 ease = rawT * rawT * (3.0f - 2.0f * rawT);
				renderer.Draw(Render::RenderCommand2D(
					vec2(data.viewportLeft, data.viewportTop),
					vec2(data.viewportRight - data.viewportLeft, data.viewportBottom - data.viewportTop),
					vec4(0.0f, 0.0f, 0.0f, 0.54f * ease)));
				const vec2 panelNative = vec2(modOpenedPanelTex->MipMapsArray.front().front().Size);
				const vec2 panelCenter = vec2(1055.0f, 902.0f) + (vec2(960.0f, 540.0f) - vec2(1055.0f, 902.0f)) * ease;
				const f32 sc = 0.24f + (0.68f - 0.24f) * ease;
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(modOpenedPanelTex.get()),
					panelNative * 0.5f, panelCenter, 0.0f, vec2(sc, sc),
					vec4(0.0f, 0.0f, panelNative.x, panelNative.y), Graphics::AetBlendMode::Normal, ease));

				const vec2 panelTL = panelCenter - panelNative * (sc * 0.5f);
				auto drawBakedBtn = [&](const std::unique_ptr<Graphics::Tex>& tex, vec2 relOffset)
				{
					if (!tex || tex->MipMapsArray.empty() || tex->MipMapsArray.front().empty()) return;
					const vec2 sz = vec2(tex->MipMapsArray.front().front().Size);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex.get()),
						vec2(0.0f), panelTL + relOffset * sc, 0.0f, vec2(sc, sc),
						vec4(0.0f, 0.0f, sz.x, sz.y), Graphics::AetBlendMode::Normal, ease));
				};
				drawBakedBtn(data.autoplay ? modAutoOnTex : modAutoOffTex, vec2(565.0f, 226.0f));
				drawBakedBtn(data.modifiers.noFail ? modNoFailOnTex : modNoFailOffTex, vec2(565.0f, 446.0f));
			}
		}

		template<typename TextDraw>
		void DrawNativeOptions(Render::Renderer2D& renderer, const PortableDsc::RenderFrontendData& data,
			const char* suffix, TextDraw textAt, const Transform2D& bgCoverTf) const
		{
			if (!frontendFtOptionAet || frontendFtOptionAet->GetScenes().empty()) return;
			static constexpr vec3 kRodinTeal(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f); // #0A737F
			auto rodinAt = [&](const std::string& text, const Transform2D& tf, vec2 box, bool centered,
				vec3 col = vec3(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f)) {
				if (text.empty()) return;
				if (!rodinFont.IsLoaded()) { textAt(text, tf, box, centered); return; }
				const f32 sx = std::max(0.1f, std::abs(tf.Scale.x));
				const f32 sy = std::max(0.1f, std::abs(tf.Scale.y));
				const f32 targetPx = Clamp(box.y * sy * 0.92f, 18.0f, 38.0f);
				const f32 maxW = std::max(10.0f, box.x * sx);
				vec2 pos = tf.Position;
				if (!centered) pos -= tf.Origin * tf.Scale;
				rodinFont.Draw(renderer, text, pos, targetPx, col, Clamp(tf.Opacity, 0.0f, 1.0f), centered, maxW);
			};
			const auto scene = frontendFtOptionAet->GetScenes().front();
			auto draw = [&](const std::string& name, bool selection = false) {
				const auto l = scene->FindLayer(name);
				if (l) DrawNativeGraph(renderer, l, PortableDsc::FrontendAetFrame(*l,
					data.exiting ? data.exitElapsed : selection ? data.selectionElapsed : data.animElapsed, data.exiting));
			};
			if (aetMenu && !aetMenu->GetScenes().empty()) {
				for (const auto& name : { std::string("cmn_bg01_") + suffix + "__f", std::string("cmn_bg02_") + suffix }) {
					const auto background = aetMenu->GetScenes().front()->FindLayer(name);
					if (background) DrawNativeGraph(renderer, background, PortableDsc::FrontendAetFrame(*background, data.animElapsed), bgCoverTf);
				}
			}
			if (const auto bg = scene->FindLayer(std::string("bg_") + suffix))
				DrawNativeGraph(renderer, bg, PortableDsc::FrontendAetFrame(*bg, data.animElapsed), bgCoverTf);
			const char* names[] = { "sound", "img", "exp", "timing_easy", "timing", "auto_save", "save" };
			const auto page = PortableDsc::OptionMenu::For(data.optionCursor);
			const int visibleRows = page.count;
			const int selectedRow = page.Index(data.optionCursor);
			const auto timing = scene->FindLayer("main_base_timing");
			const auto comp = timing ? timing->GetCompItem() : nullptr;
			const auto valueSlot = comp ? comp->FindLayer("p_opt_txt_timing_c") : nullptr;
			const auto labelSlot = comp ? comp->FindLayer("ps4_option_main_txt_timing.pic") : nullptr;
			const auto valueTf = TryGetTransform(valueSlot, data.animElapsed * 60);
			const auto labelTf = TryGetTransform(labelSlot, data.animElapsed * 60);
			const vec2 delta = valueTf.Position - labelTf.Position;
			for (int row = 0; row < visibleRows; ++row) {
				const auto entry = data.OptionAt(row);
				renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
					const auto& name = obj.SourceLayer->GetName();
					if (!entry.val.empty() && name.find("ps4_option_main_base01") == 0 && frontendFtOption) {
                        if (name.find("_sel_1") != std::string::npos) return false;
                        const auto plate = FrontendSprite(frontendFtOption.get(),
                            name.find("_sel") != std::string::npos ? "PS4_OPTION_MAIN_BASE02_SEL_2" : "PS4_OPTION_MAIN_BASE02");
                        if (plate) {
                            auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
                            tf.Origin = plate.Spr->GetSize() * 0.5f;
                            DrawFrontendSprite(renderer, plate, tf);
                            return true;
                        }
                    }
                    if (name.find("ps4_option_main_txt_") != 0) return false;
					auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
					rodinAt(entry.title, tf, vec2(obj.Video->Size), true, vec3(0.055f));
					if (entry.val.empty()) return true;
					Transform2D offset(vec2(delta.x, 0));
					auto parent = tf;
					parent.Origin = vec2(0);
					Aet::Util::CombineTransforms(parent, offset);
					rodinAt(entry.val, offset, vec2(180, 36), true, vec3(1.0f));
					if (row == selectedRow || PortableDsc::OptionMenu::Direct(data.OptionIndex(row))) {
						const auto arrow = FrontendSprite(frontendFtOption.get(), "PS4_OPTION_ARROW_S");
                        for (int dir : {-1, 1}) {
                            auto arrowTf = offset;
                            arrowTf.Position.x += dir * 136.0f;
                            if (arrow) {
                                const auto size = arrow.Spr->GetSize();
                                arrowTf.Origin = size * 0.5f;
                                arrowTf.Scale *= vec2(-dir, 1) * (62.0f / size.y);
                                DrawFrontendSprite(renderer, arrow, arrowTf);
                            } else rodinAt(dir < 0 ? "<" : ">", arrowTf, vec2(36), true);
                        }
					}
					return true;
				});
				draw(std::string("main_base_") + names[row] + (row == selectedRow ? "_sel" : ""), row == selectedRow);
			}
			renderer.Aet().SetObjCallback({});
			const vec4 hdrCol(0.105f, 0.105f, 0.115f, 0.96f);
			if (data.viewportLeft < -0.5f)
				renderer.Draw(Render::RenderCommand2D(vec2(data.viewportLeft, data.viewportTop), vec2(-data.viewportLeft + 2.0f, 54.0f), hdrCol));
			if (data.viewportRight > 1920.5f)
				renderer.Draw(Render::RenderCommand2D(vec2(1918.0f, data.viewportTop), vec2(data.viewportRight - 1920.0f + 2.0f, 54.0f), hdrCol));
			if (const auto hdr = scene->FindLayer(std::string("main_header_") + suffix))
				DrawNativeGraph(renderer, hdr, PortableDsc::FrontendAetFrame(*hdr, data.animElapsed), Transform2D(vec2(0.0f, data.viewportTop)));
			if (data.language != PortableDsc::UiLanguage::Japanese || data.rendererOptions) {
				// Localize top-left JP header title cleanly on the Future Tone header bar
				renderer.Draw(Render::RenderCommand2D(vec2(78.0f, data.viewportTop + 4.0f), vec2(560.0f, 46.0f), hdrCol));
				const std::string titleText = page.title;
				rodinAt(titleText, Transform2D(vec2(96.0f, data.viewportTop + 10.0f)), vec2(520.0f, 34.0f), false, vec3(1.0f));
			}
			// Credits card cleanly placed below Future Tone logo on bottom-right (matching user layout)
			if (creditsTex && !creditsTex->MipMapsArray.empty() && !creditsTex->MipMapsArray.front().empty()) {
				const vec2 native = vec2(creditsTex->MipMapsArray.front().front().Size);
				constexpr f32 sc = 0.88f;
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(creditsTex.get()),
					native * 0.5f, vec2(1382.0f, 795.0f), 0.0f, vec2(sc, sc),
					vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, 1.0f));
			}
			// Clean empty semi-transparent black bottom bar across full adapted viewport
			renderer.Draw(Render::RenderCommand2D(
				vec2(data.viewportLeft, data.viewportBottom - 54.0f),
				vec2(data.viewportRight - data.viewportLeft, 54.0f),
				vec4(0.0f, 0.0f, 0.0f, 0.62f)));
		}

		template<typename TextDraw>
		void DrawNativeModuleSelect(Render::Renderer2D& renderer, const PortableDsc::RenderFrontendData& data,
			const char* suffix, TextDraw&& textAt, const Transform2D& bgCoverTf) const
		{
			EnsureFrontendCustomAet(renderer, data.moduleRomRoots);
			auto rodinAt = [&](const std::string& text, const Transform2D& tf, vec2 box, bool centered,
				vec3 col = vec3(10.0f / 255.0f, 115.0f / 255.0f, 127.0f / 255.0f)) {
				if (text.empty()) return;
				if (!rodinFont.IsLoaded()) { textAt(text, tf, box, centered); return; }
				const f32 sx = std::max(0.1f, std::abs(tf.Scale.x));
				const f32 sy = std::max(0.1f, std::abs(tf.Scale.y));
				const f32 targetPx = Clamp(box.y * sy * 0.88f, 16.0f, 34.0f);
				const f32 maxW = std::max(10.0f, box.x * sx);
				vec2 pos = tf.Position;
				if (!centered) pos -= tf.Origin * tf.Scale;
				rodinFont.Draw(renderer, text, pos, targetPx, col, Clamp(tf.Opacity, 0.0f, 1.0f), centered, maxW);
			};

			// Shared helper to resolve carousel item (0 = Song's Recommended Default, 1..N = filtered catalog)
			const int slot = Clamp(data.modulePerformerSlot, 0, 2);
			const int pCount = Clamp(data.modulePerformerCount, 1, 3);
			const int totalItems = 1 + static_cast<int>(data.filteredModuleIndices.size());
			const int cursor = Clamp(data.moduleCursor, 0, std::max(0, totalItems - 1));
			const auto& recSlot = data.recommendedModules[slot];
			const auto& eqSlot = data.selectedModules[slot];
			struct CarouselItem { i32 modId; i32 cosId; std::string chara; std::string name; bool isRec; bool isEq; };
			auto resolveItem = [&](int idx) -> CarouselItem {
				if (idx <= 0) {
					const std::string recTitle = !recSlot.name.empty() ? recSlot.name : "PV Recommended";
					return { recSlot.moduleId, recSlot.cosId, recSlot.chara.empty() ? "MIK" : recSlot.chara,
						recTitle, true, !data.moduleCustomFlags[slot] };
				}
				const auto& m = data.moduleCatalog[data.filteredModuleIndices[idx - 1]];
				const bool isEq = data.moduleCustomFlags[slot] && eqSlot.chara == m.chara && eqSlot.cosId == m.cosId;
				const bool isRec = (recSlot.chara == m.chara && recSlot.cosId == m.cosId);
				return { m.id, m.cosId, m.chara, m.name, isRec, isEq };
			};
			const CarouselItem centerItem = resolveItem(cursor);

			// =========================================================================
			// PATH A: 100% AUTHENTIC SEGA PS4 FT UI AET (aet_nswgam_custom.bin + spr_nswgam_custom.farc)
			// =========================================================================
			if (frontendCustomAet && frontendCustomSpr && !frontendCustomAet->GetScenes().empty()) {
				const auto cScene = frontendCustomAet->GetScenes().front();
				auto cLayer = [&](const std::string& name) { return cScene->FindLayer(name); };
				auto cFrame = [&](const Aet::Layer& l, bool selected) -> frame_t {
					if (selected) {
						const frame_t stLp = l.FindMarkerFrame("st_lp").value_or(l.FindMarkerFrame("ed_in").value_or(10.0f));
						const frame_t edLp = l.FindMarkerFrame("ed_lp").value_or(std::max(stLp, l.EndFrame - 1.0f));
						return PortableDsc::FrontendAetRangeFrame(stLp, stLp, stLp, edLp, data.selectionElapsed);
					}
					return l.FindMarkerFrame("st_lp").value_or(l.FindMarkerFrame("ed_in").value_or(0.0f));
				};

				// 1. Background: ALWAYS draw Future Tone pastel hexagon studio background (cmn_bg01) first!
				if (aetMenu && !aetMenu->GetScenes().empty()) {
					if (const auto background = aetMenu->GetScenes().front()->FindLayer(std::string("cmn_bg01_") + suffix + "__f"))
						DrawNativeGraph(renderer, background, PortableDsc::FrontendAetFrame(*background, data.animElapsed), bgCoverTf);
				}
				if (const auto bg = cLayer("bg_image_01")) {
					DrawNativeGraph(renderer, bg, cFrame(*bg, false), bgCoverTf);
				}

				// 2. Center Stage Performers (MD_IMG full-body portraits + authentic chara_vocal / chara_guest_01 badges!)
				auto drawAetStagePerformer = [&](i32 modId, const std::string& ch, vec2 centerPos, f32 maxH, f32 alpha, int slotIndex, bool primary) {
					const SprSet* sset = ResolveModulePortrait(renderer, modId, ch, data.moduleRomRoots);
					auto spr = FrontendSprite(sset, "MD_IMG");
					if (!spr) spr = FrontendSprite(frontendModule.get(), "MD_IMG");
					if (spr) {
						const vec2 sz = spr.Spr->GetSize();
						const f32 sc = std::min((maxH * 0.86f) / std::max(1.0f, sz.x), maxH / std::max(1.0f, sz.y));
						DrawFrontendSprite(renderer, spr, Transform2D(sz * 0.5f, centerPos, 0.0f, vec2(sc), alpha));
					}
					if (const auto badge = cLayer(primary ? "chara_vocal" : "chara_guest_01")) {
						const vec2 bOff = centerPos + vec2(primary ? 96.0f : -12.0f, 118.0f) - TryGetTransform(badge, cFrame(*badge, primary)).Position;
						const int numIdx = Clamp(slotIndex + 1, 1, 5);
						char numName[32];
						std::snprintf(numName, sizeof(numName), "chara_num_%02d", numIdx);
						const auto numLayer = cLayer(numName);
						renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
							if (obj.SourceLayer->GetName() == "p_chara_num01_c" && numLayer) {
								auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
								tf.Origin = vec2(0.0f);
								DrawNativeGraph(renderer, numLayer, cFrame(*numLayer, primary), tf);
								return true;
							}
							return false;
						});
						DrawNativeGraph(renderer, badge, cFrame(*badge, primary), Transform2D(bOff));
						renderer.Aet().SetObjCallback({});
					}
				};
				if (pCount >= 2) {
					const int o1 = (slot == 0) ? 1 : 0;
					drawAetStagePerformer(data.selectedModules[o1].moduleId, data.selectedModules[o1].chara, vec2(650.0f, 395.0f), 470.0f, 0.85f, o1, false);
				}
				if (pCount >= 3) {
					const int o2 = (slot == 2) ? 1 : 2;
					drawAetStagePerformer(data.selectedModules[o2].moduleId, data.selectedModules[o2].chara, vec2(1270.0f, 395.0f), 470.0f, 0.85f, o2, false);
				}
				drawAetStagePerformer(centerItem.modId, centerItem.chara, vec2(960.0f, 360.0f), 580.0f, 1.0f, slot, true);

				// 3. Left Vertical Character List (mdl_chara_list_loop slots p_chara_list01_c..08_c -> MEIKO..KAITO!)
				static constexpr const char* kPlateLayers[8] = {
					"mdl_plate_mei", "mdl_plate_other", "mdl_plate_rand", "mdl_plate_mik",
					"mdl_plate_rin", "mdl_plate_len", "mdl_plate_luk", "mdl_plate_kai"
				};
				static constexpr int kPlateFilterIdx[8] = { 6, 7, 0, 1, 2, 3, 4, 5 };
				const int activeFilter = Clamp(data.moduleCharaFilter, 0, 7);
				if (const auto charaLoop = cLayer("mdl_chara_list_loop")) {
					const frame_t fr = cFrame(*charaLoop, false);
					Aet::Util::ObjCache cache;
					Aet::Util::GetAddObjectsAt(cache, *charaLoop, fr);
					for (const auto& obj : cache) {
						int ci = -1;
						if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_chara_list%02d_c", &ci) == 1 && ci >= 1 && ci <= 8) {
							const int idx = ci - 1;
							if (const auto pl = cLayer(kPlateLayers[idx])) {
								const bool sel = (kPlateFilterIdx[idx] == activeFilter);
								const frame_t pfr = sel ? cFrame(*pl, true) : pl->FindMarkerFrame("st_in").value_or(0.0f);
								const vec2 plBase = TryGetTransform(pl, pfr).Position;
								Transform2D tf(obj.Transform.Position - plBase);
								DrawNativeGraph(renderer, pl, pfr, tf);
							}
						}
					}
				}
				if (const auto fltLayer = cLayer("filter_txt_all"))
					DrawNativeGraph(renderer, fltLayer, cFrame(*fltLayer, false));

				// 4. Top-right Song Info (info_song) + authentic magenta "Song Specific" plate (info_set) + multi-vocal tabs
				if (const auto infoSong = cLayer("info_song")) {
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
						if (obj.SourceLayer->GetName() == "p_song_lt") {
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							rodinAt(data.moduleSongTitle.empty() ? "Song" : data.moduleSongTitle, tf,
								obj.Video ? vec2(obj.Video->Size) : vec2(380.0f, 30.0f), false, vec3(1.0f));
							return true;
						}
						return false;
					});
					DrawNativeGraph(renderer, infoSong, cFrame(*infoSong, false));
					renderer.Aet().SetObjCallback({});
				}
				if (const auto infoSet = cLayer("info_set")) {
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
						if (obj.SourceLayer->GetName() == "p_info_set_c") {
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							rodinAt("Song Specific", tf, vec2(260.0f, 32.0f), true, vec3(1.0f));
							return true;
						}
						return false;
					});
					DrawNativeGraph(renderer, infoSet, cFrame(*infoSet, false));
					renderer.Aet().SetObjCallback({});
				}
				if (pCount >= 2) {
					for (int s = 0; s < pCount; ++s) {
						const vec2 scTL(1480.0f + s * 138.0f, 266.0f), scSz(128.0f, 44.0f);
						const bool active = (s == slot);
						renderer.Draw(Render::RenderCommand2D(scTL - vec2(2.0f), scSz + vec2(4.0f), vec4(1.0f, 1.0f, 1.0f, 0.96f)));
						renderer.Draw(Render::RenderCommand2D(scTL, scSz,
							active ? vec4(0.88f, 0.08f, 0.58f, 0.96f) : vec4(0.32f, 0.24f, 0.58f, 0.92f)));
						rodinAt("Vocal " + std::to_string(s + 1), Transform2D(scTL + scSz * 0.5f), vec2(114.0f, 22.0f), true, vec3(1.0f));
					}
				}

				// 5. Bottom 13-Slot Horizontal Hexagon Carousel (choice_list_loop + choice_list_mdl_base_f/t(_sel)!)
				if (const auto choiceLoop = cLayer("choice_list_loop")) {
					const frame_t fr = cFrame(*choiceLoop, false);
					Aet::Util::ObjCache cache;
					Aet::Util::GetAddObjectsAt(cache, *choiceLoop, fr);
                        MoveModuleSlots(cache,data.moduleOffset);
					const auto baseBlue = cLayer("choice_list_mdl_base_f");
					const auto baseGoldSel = cLayer("choice_list_mdl_base_t_sel");
					const auto baseBlueSel = cLayer("choice_list_mdl_base_f_sel");
					const auto recBadge = cLayer("choice_list_recommend");
					const auto recBadgeSel = cLayer("choice_list_recommend_sel");
					const auto eqBadge = cLayer("choice_list_status_mdl_seticn");
					const auto eqBadgeSel = cLayer("choice_list_status_mdl_seticn_sel");

					auto drawChoiceSlot = [&](const Aet::Util::Obj& slotObj, int slotIdx) {
						const int off = slotIdx - 6;
						const int idx = cursor + off;
						if (idx < 0 || idx >= totalItems) return;
						const CarouselItem item = resolveItem(idx);
						const bool isCenter = (off == 0);
						const auto& hexLayer = isCenter ? (baseGoldSel ? baseGoldSel : baseBlueSel) : baseBlue;
						if (!hexLayer) return;
						const frame_t hfr = cFrame(*hexLayer, isCenter);
						const vec2 hBase = TryGetTransform(hexLayer, hfr).Position;
						const vec2 sc = slotObj.Transform.Scale;
						const f32 op = slotObj.Transform.Opacity;
						const Transform2D shiftTf(vec2(0.0f), slotObj.Transform.Position - hBase * sc, 0.0f, sc, op);
						const SprSet* cSet = ResolveModulePortrait(renderer, item.modId, item.chara, data.moduleRomRoots);
						auto cSpr = FrontendSprite(cSet, "MD_IMG");
						if (!cSpr) cSpr = FrontendSprite(frontendModule.get(), "MD_IMG");
						renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& o, const Transform2D& extra) {
							const auto& oname = o.SourceLayer->GetName();
							if (oname == "p_choice_mdl_pic_c" || oname == "p_choice_itm_pic_c") {
								if (cSpr) {
									auto tf = Aet::Util::CombineTransformsCopy(o.Transform, extra);
									const vec2 actual = cSpr.Spr->GetSize();
									const f32 targetH = (230.f+60.f*Clamp(1.f-std::abs(off+data.moduleOffset),0.f,1.f)) * std::max(0.25f, sc.y);
									const f32 psc = std::min((targetH * 0.85f) / std::max(1.0f, actual.x), targetH / std::max(1.0f, actual.y));
									DrawFrontendSprite(renderer, cSpr, Transform2D(actual * 0.5f, tf.Position, 0.0f, vec2(psc), tf.Opacity));
								}
								return true;
							}
							return false;
						});
						DrawNativeGraph(renderer, hexLayer, hfr, shiftTf);
						renderer.Aet().SetObjCallback({});
						if (item.isRec) {
							if (const auto& rb = isCenter ? (recBadgeSel ? recBadgeSel : recBadge) : recBadge) {
								const frame_t rfr = cFrame(*rb, isCenter);
								const vec2 rBase = TryGetTransform(rb, rfr).Position;
								DrawNativeGraph(renderer, rb, rfr, Transform2D(vec2(0.0f), slotObj.Transform.Position - rBase * sc, 0.0f, sc, op));
							}
						}
						if (item.isEq) {
							if (const auto& eb = isCenter ? (eqBadgeSel ? eqBadgeSel : eqBadge) : eqBadge) {
								const frame_t efr = cFrame(*eb, isCenter);
								const vec2 eBase = TryGetTransform(eb, efr).Position;
								DrawNativeGraph(renderer, eb, efr, Transform2D(vec2(0.0f), slotObj.Transform.Position - eBase * sc, 0.0f, sc, op));
							}
						}
					};
					// Draw farthest back-row slots (|off|=6) FIRST down to center slot (|off|=0) LAST on top!
					for (int dist = 6; dist >= 0; --dist) {
						for (const auto& obj : cache) {
							int slotIdx = -1;
							if (std::sscanf(obj.SourceLayer->GetName().c_str(), "p_choice_base%02d_c", &slotIdx) == 1 &&
								slotIdx >= 0 && slotIdx <= 12 && std::abs(slotIdx - 6) == dist)
								drawChoiceSlot(obj, slotIdx);
						}
					}
				}

				// 6. Center Module Name Plate (name_plate_module) + EQUIP pill ONLY when not already equipped!
				if (const auto namePlate = cLayer("name_plate_module")) {
					std::string labelTxt = centerItem.name;
					if (cursor == 0) labelTxt = "[Rec.] " + labelTxt;
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& o, const Transform2D& extra) {
						if (o.SourceLayer->GetName() == "p_item_name_c") {
							auto tf = Aet::Util::CombineTransformsCopy(o.Transform, extra);
							rodinAt(labelTxt, tf, o.Video ? vec2(o.Video->Size) : vec2(380.0f, 26.0f), true, vec3(1.0f));
							return true;
						}
						return false;
					});
					DrawNativeGraph(renderer, namePlate, cFrame(*namePlate, true));
					renderer.Aet().SetObjCallback({});
				}
				if (!centerItem.isEq) {
					const vec2 selTL(818.0f, 948.0f), selSz(284.0f, 44.0f);
					renderer.Draw(Render::RenderCommand2D(selTL - vec2(3.0f), selSz + vec2(6.0f), vec4(1.0f, 1.0f, 1.0f, 0.96f)));
					renderer.Draw(Render::RenderCommand2D(selTL, selSz, vec4(0.88f, 0.08f, 0.58f, 0.96f)));
					rodinAt("EQUIP MODULE", Transform2D(selTL + selSz * 0.5f), vec2(256.0f, 22.0f), true, vec3(1.0f));
				}

				// 7. Header & Footer
				const vec4 hdrCol(0.085f, 0.090f, 0.105f, 0.95f);
				if (data.viewportLeft < -0.5f)
					renderer.Draw(Render::RenderCommand2D(vec2(data.viewportLeft, data.viewportTop), vec2(-data.viewportLeft + 2.0f, 54.0f), hdrCol));
				if (data.viewportRight > 1920.5f)
					renderer.Draw(Render::RenderCommand2D(vec2(1918.0f, data.viewportTop), vec2(data.viewportRight - 1920.0f + 2.0f, 54.0f), hdrCol));
				if (layers.GameHeaderFT)
					DrawNativeGraph(renderer, layers.GameHeaderFT, PortableDsc::FrontendAetFrame(*layers.GameHeaderFT, data.animElapsed), Transform2D(vec2(0.0f, data.viewportTop)));
				renderer.Draw(Render::RenderCommand2D(vec2(72.0f, data.viewportTop + 4.0f), vec2(480.0f, 46.0f), hdrCol));
				const std::string titleText = "Module Settings";
				rodinAt(titleText, Transform2D(vec2(86.0f, data.viewportTop + 10.0f)), vec2(460.0f, 34.0f), false, vec3(1.0f));
				renderer.Draw(Render::RenderCommand2D(
					vec2(data.viewportLeft, data.viewportBottom - 54.0f),
					vec2(data.viewportRight - data.viewportLeft, 54.0f),
					vec4(0.0f, 0.0f, 0.0f, 0.62f)));
				return;
			}

			// =========================================================================
			// PATH B: Fallback using authentic spr_ps4_menu.farc hexagons & icons
			// =========================================================================
			// Helper to stretch any real SEGA spr_ps4_menu sprite cleanly to a target box
			auto drawMenuSpriteBox = [&](const char* sprName, vec2 centerPos, vec2 targetSz, f32 opacity = 1.0f, bool flipX = false) -> bool {
				const auto spr = FrontendSprite(sprMenu.get(), sprName);
				if (!spr) return false;
				const vec2 native = spr.Spr->GetSize();
				const vec2 sc((flipX ? -1.0f : 1.0f) * targetSz.x / std::max(1.0f, native.x), targetSz.y / std::max(1.0f, native.y));
				DrawFrontendSprite(renderer, spr, Transform2D(native * 0.5f, centerPos, 0.0f, sc, opacity));
				return true;
			};

			// 1. Clean Future Tone animated studio background (NO cmn_bg02 logo clutter behind characters!)
			if (aetMenu && !aetMenu->GetScenes().empty()) {
				const auto background = aetMenu->GetScenes().front()->FindLayer(std::string("cmn_bg01_") + suffix + "__f");
				if (background) DrawNativeGraph(renderer, background, PortableDsc::FrontendAetFrame(*background, data.animElapsed), bgCoverTf);
			}

			// 2. Real Future Tone dark top header bar (aet_ps4_menu.bin + PS4_MENU_HEADER_C)
			const vec4 hdrCol(0.085f, 0.090f, 0.105f, 0.95f);
			if (data.viewportLeft < -0.5f)
				renderer.Draw(Render::RenderCommand2D(vec2(data.viewportLeft, data.viewportTop), vec2(-data.viewportLeft + 2.0f, 54.0f), hdrCol));
			if (data.viewportRight > 1920.5f)
				renderer.Draw(Render::RenderCommand2D(vec2(1918.0f, data.viewportTop), vec2(data.viewportRight - 1920.0f + 2.0f, 54.0f), hdrCol));
			if (layers.GameHeaderFT)
				DrawNativeGraph(renderer, layers.GameHeaderFT, PortableDsc::FrontendAetFrame(*layers.GameHeaderFT, data.animElapsed), Transform2D(vec2(0.0f, data.viewportTop)));
			else
				renderer.Draw(Render::RenderCommand2D(vec2(0.0f, data.viewportTop), vec2(1920.0f, 54.0f), hdrCol));
			renderer.Draw(Render::RenderCommand2D(vec2(72.0f, data.viewportTop + 4.0f), vec2(480.0f, 46.0f), hdrCol));
			rodinAt("Module Settings", Transform2D(vec2(86.0f, data.viewportTop + 10.0f)), vec2(460.0f, 34.0f), false, vec3(1.0f));

			// 3. Top-right Song Title + bold magenta "Song Specific" plate (matching PS4 FT layout)
			{
				// White/teal Song Title pill
				const vec2 songTL(1446.0f, 68.0f), songSz(444.0f, 46.0f);
				renderer.Draw(Render::RenderCommand2D(songTL - vec2(2.0f), songSz + vec2(4.0f), vec4(0.18f, 0.56f, 0.64f, 0.92f)));
				renderer.Draw(Render::RenderCommand2D(songTL, songSz, vec4(0.96f, 0.99f, 1.0f, 0.96f)));
				const std::string sTitle = data.moduleSongTitle.empty() ? "Song" : data.moduleSongTitle;
				rodinAt(sTitle, Transform2D(songTL + songSz * 0.5f), vec2(416.0f, 24.0f), true, vec3(0.08f, 0.22f, 0.28f));

				// Bold magenta "Song Specific" plate
				const vec2 spTL(1474.0f, 128.0f), spSz(416.0f, 68.0f);
				renderer.Draw(Render::RenderCommand2D(spTL - vec2(4.0f), spSz + vec2(8.0f), vec4(1.0f, 1.0f, 1.0f, 0.96f)));
				renderer.Draw(Render::RenderCommand2D(spTL, spSz, vec4(0.86f, 0.08f, 0.56f, 0.96f)));
				rodinAt("Song Specific", Transform2D(spTL + spSz * 0.5f), vec2(360.0f, 30.0f), true, vec3(1.0f));

				// Only show Vocal 1 / 2 / 3 switcher pills for multi-vocal songs!
				if (pCount >= 2) {
					for (int s = 0; s < pCount; ++s) {
						const vec2 scTL(1480.0f + s * 138.0f, 214.0f), scSz(128.0f, 44.0f);
						const bool active = (s == slot);
						renderer.Draw(Render::RenderCommand2D(scTL - vec2(2.0f), scSz + vec2(4.0f), vec4(1.0f, 1.0f, 1.0f, 0.94f)));
						renderer.Draw(Render::RenderCommand2D(scTL, scSz, active ? vec4(0.88f, 0.10f, 0.60f, 0.96f) : vec4(0.32f, 0.24f, 0.58f, 0.92f)));
						rodinAt("Vocal " + std::to_string(s + 1), Transform2D(scTL + scSz * 0.5f), vec2(114.0f, 22.0f), true, vec3(1.0f));
					}
				}
			}

			// 4. Left Vertical Character Stack in EXACT PS4 FT order + Filter ALL badge!
			static constexpr const char* kCharaNames[8] = {
				"MEIKO", "Extra Characters", "Random", "Hatsune Miku",
				"Kagamine Rin", "Kagamine Len", "Megurine Luka", "KAITO"
			};
			static constexpr int kCharaFilterMap[8] = { 6, 7, 0, 1, 2, 3, 4, 5 };
			static constexpr const char* kCharaIconSpr[8] = {
				"PS4_MENU_SORT_CHARA_06", nullptr, nullptr, "PS4_MENU_SORT_CHARA_01",
				"PS4_MENU_SORT_CHARA_02", "PS4_MENU_SORT_CHARA_03", "PS4_MENU_SORT_CHARA_04", "PS4_MENU_SORT_CHARA_05"
			};
			static constexpr vec3 kCharaAccents[8] = {
				vec3(0.86f, 0.18f, 0.24f), vec3(0.88f, 0.50f, 0.20f), vec3(0.62f, 0.44f, 0.86f), vec3(0.14f, 0.78f, 0.74f),
				vec3(0.96f, 0.72f, 0.08f), vec3(0.96f, 0.82f, 0.16f), vec3(0.94f, 0.44f, 0.68f), vec3(0.20f, 0.44f, 0.92f)
			};
			const int activeFilter = Clamp(data.moduleCharaFilter, 0, 7);
			for (int c = 0; c < 8; ++c) {
				const f32 py = 74.0f + c * 56.0f;
				const bool sel = (kCharaFilterMap[c] == activeFilter);
				const f32 x0 = 24.0f + (sel ? 14.0f : c * 6.0f);
				const f32 w = sel ? 344.0f : 292.0f;
				const f32 h = sel ? 52.0f : 44.0f;
				const vec4 borderCol = sel ? vec4(0.92f, 0.12f, 0.64f, 0.98f) : vec4(kCharaAccents[c], 0.85f);
				renderer.Draw(Render::RenderCommand2D(vec2(x0 - 3.0f, py - 3.0f), vec2(w + 6.0f, h + 6.0f), borderCol));
				renderer.Draw(Render::RenderCommand2D(vec2(x0, py), vec2(w, h),
					sel ? vec4(0.98f, 0.90f, 0.96f, 0.98f) : vec4(0.98f, 0.99f, 1.0f, 0.94f)));
				if (kCharaIconSpr[c]) {
					drawMenuSpriteBox(kCharaIconSpr[c], vec2(x0 + 26.0f, py + h * 0.5f), vec2(38.0f, 38.0f), 1.0f);
				} else {
					renderer.Draw(Render::RenderCommand2D(vec2(x0 + 10.0f, py + (h - 28.0f) * 0.5f), vec2(28.0f, 28.0f), vec4(kCharaAccents[c], 0.95f)));
				}
				rodinAt(kCharaNames[c], Transform2D(vec2(x0 + 56.0f, py + (h - 24.0f) * 0.5f)), vec2(w - 68.0f, 24.0f), false,
					sel ? vec3(0.72f, 0.04f, 0.44f) : vec3(0.16f, 0.22f, 0.28f));
			}
			// Filter ALL badge next to top of character stack (matching PS4 FT layout)
			{
				const vec2 fTL(362.0f, 74.0f), fSz(142.0f, 74.0f);
				renderer.Draw(Render::RenderCommand2D(fTL - vec2(3.0f), fSz + vec2(6.0f), vec4(1.0f, 1.0f, 1.0f, 0.95f)));
				renderer.Draw(Render::RenderCommand2D(fTL, vec2(fSz.x, 30.0f), vec4(0.95f, 0.97f, 0.99f, 0.96f)));
				renderer.Draw(Render::RenderCommand2D(fTL + vec2(0.0f, 30.0f), vec2(fSz.x, 44.0f), vec4(0.86f, 0.08f, 0.58f, 0.96f)));
				rodinAt("Filter", Transform2D(fTL + vec2(fSz.x * 0.5f, 15.0f)), vec2(120.0f, 18.0f), true, vec3(0.50f, 0.16f, 0.46f));
				rodinAt("ALL", Transform2D(fTL + vec2(fSz.x * 0.5f, 52.0f)), vec2(120.0f, 24.0f), true, vec3(1.0f));
			}

			// 5. Center Stage: Full-body preview of highlighted module (+ flanking performers if multi-vocal!)
			auto drawStagePortrait = [&](i32 modId, const std::string& ch, vec2 centerPos, f32 maxH, f32 alpha, const std::string& badgeLbl, bool badgePrimary) {
				const SprSet* sset = ResolveModulePortrait(renderer, modId, ch, data.moduleRomRoots);
				auto spr = FrontendSprite(sset, "MD_IMG");
				if (!spr) spr = FrontendSprite(frontendModule.get(), "MD_IMG");
				if (spr) {
					const vec2 sz = spr.Spr->GetSize();
					const f32 sc = std::min((maxH * 0.86f) / std::max(1.0f, sz.x), maxH / std::max(1.0f, sz.y));
					Transform2D ptf(sz * 0.5f, centerPos, 0.0f, vec2(sc), alpha);
					DrawFrontendSprite(renderer, spr, ptf);
				}
				if (!badgeLbl.empty()) {
					const vec2 bCenter(centerPos.x + (badgePrimary ? 118.0f : -12.0f), centerPos.y + 114.0f);
					const vec2 bSz(138.0f, 40.0f);
					renderer.Draw(Render::RenderCommand2D(bCenter - bSz * 0.5f - vec2(3.0f), bSz + vec2(6.0f), vec4(1.0f, 1.0f, 1.0f, 0.96f * alpha)));
					renderer.Draw(Render::RenderCommand2D(bCenter - bSz * 0.5f, bSz,
						badgePrimary ? vec4(0.88f, 0.08f, 0.58f, 0.96f * alpha) : vec4(0.32f, 0.22f, 0.58f, 0.92f * alpha)));
					rodinAt(badgeLbl, Transform2D(bCenter), vec2(120.0f, 22.0f), true, vec3(1.0f));
				}
			};
			if (pCount >= 2) {
				const int other1 = (slot == 0) ? 1 : 0;
				drawStagePortrait(data.selectedModules[other1].moduleId, data.selectedModules[other1].chara,
					vec2(650.0f, 385.0f), 470.0f, 0.86f, "Guest " + std::to_string(other1 + 1), false);
			}
			if (pCount >= 3) {
				const int other2 = (slot == 2) ? 1 : 2;
				drawStagePortrait(data.selectedModules[other2].moduleId, data.selectedModules[other2].chara,
					vec2(1270.0f, 385.0f), 470.0f, 0.86f, "Guest " + std::to_string(other2 + 1), false);
			}
			drawStagePortrait(centerItem.modId, centerItem.chara,
				vec2(960.0f, 355.0f), 580.0f, 1.0f, "Vocal " + std::to_string(slot + 1), true);

			// 6. Bottom Horizontal 9-Card Carousel using REAL SEGA Future Tone Hexagons (PS4_MENU_MAIN_HEXA*)!
			for (int off = -4; off <= 4; ++off) {
				if (off == 0) continue; // draw center golden hexagon last on top!
				const int idx = cursor + off;
				if (idx < 0 || idx >= totalItems) continue;
				const CarouselItem item = resolveItem(idx);
				const f32 cx = 960.0f + (off + data.moduleOffset) * 192.0f;
				const f32 cy = 816.0f;
				drawMenuSpriteBox("PS4_MENU_MAIN_HEXA02_WHITE", vec2(cx, cy), vec2(190.0f, 190.0f), 0.95f);
				drawMenuSpriteBox(item.isRec ? "PS4_MENU_MAIN_HEXA01_07ORNG" : "PS4_MENU_MAIN_HEXA01_01SKY", vec2(cx, cy), vec2(174.0f, 174.0f), 0.95f);
				const SprSet* cSet = ResolveModulePortrait(renderer, item.modId, item.chara, data.moduleRomRoots);
				auto cSpr = FrontendSprite(cSet, "MD_IMG");
				if (!cSpr) cSpr = FrontendSprite(frontendModule.get(), "MD_IMG");
				if (cSpr) {
					const vec2 sz = cSpr.Spr->GetSize();
					const f32 sc = std::min(162.0f / std::max(1.0f, sz.x), 228.0f / std::max(1.0f, sz.y));
					DrawFrontendSprite(renderer, cSpr, Transform2D(sz * 0.5f, vec2(cx, cy - 18.0f), 0.0f, vec2(sc), 0.98f));
				}
				renderer.Draw(Render::RenderCommand2D(vec2(cx - 82.0f, cy + 66.0f), vec2(164.0f, 28.0f), vec4(0.06f, 0.12f, 0.18f, 0.86f)));
				rodinAt(item.name, Transform2D(vec2(cx, cy + 80.0f)), vec2(154.0f, 16.0f), true, vec3(1.0f));
			}

			// Center Highlighted Golden-Orange Future Tone Hexagon (PS4_MENU_MAIN_HEXA01_07ORNG / 08AMB)!
			{
				const f32 cx = 960.0f + data.moduleOffset*192.f, cy = 796.0f;
				drawMenuSpriteBox("PS4_MENU_MAIN_HEXA02_WHITE", vec2(cx, cy), vec2(292.0f, 292.0f), 0.98f);
				if (!drawMenuSpriteBox("PS4_MENU_MAIN_HEXA01_07ORNG", vec2(cx, cy), vec2(270.0f, 270.0f), 0.98f))
					renderer.Draw(Render::RenderCommand2D(vec2(cx - 128.0f, cy - 128.0f), vec2(256.0f, 256.0f), vec4(0.95f, 0.60f, 0.10f, 0.96f)));
				drawMenuSpriteBox("PS4_MENU_MAIN_HEXA01_08AMB", vec2(cx, cy), vec2(238.0f, 238.0f), 0.72f);
				const SprSet* cSet = ResolveModulePortrait(renderer, centerItem.modId, centerItem.chara, data.moduleRomRoots);
				auto cSpr = FrontendSprite(cSet, "MD_IMG");
				if (!cSpr) cSpr = FrontendSprite(frontendModule.get(), "MD_IMG");
				if (cSpr) {
					const vec2 sz = cSpr.Spr->GetSize();
					const f32 sc = std::min(238.0f / std::max(1.0f, sz.x), 290.0f / std::max(1.0f, sz.y));
					DrawFrontendSprite(renderer, cSpr, Transform2D(sz * 0.5f, vec2(cx, cy - 32.0f), 0.0f, vec2(sc), 1.0f));
				}
				// Dark name plate + crisp magenta SELECTED / EQUIP pill below center hexagon
				renderer.Draw(Render::RenderCommand2D(vec2(754.0f, 902.0f), vec2(412.0f, 42.0f), vec4(0.08f, 0.10f, 0.14f, 0.90f)));
				std::string labelTxt = centerItem.name;
				if (cursor == 0) labelTxt = "[Rec.] " + labelTxt;
				rodinAt(labelTxt, Transform2D(vec2(960.0f, 923.0f)), vec2(394.0f, 22.0f), true, vec3(1.0f));

				const vec2 selTL(808.0f, 954.0f), selSz(304.0f, 48.0f);
				renderer.Draw(Render::RenderCommand2D(selTL - vec2(3.0f), selSz + vec2(6.0f), vec4(1.0f, 1.0f, 1.0f, 0.96f)));
				renderer.Draw(Render::RenderCommand2D(selTL, selSz,
					centerItem.isEq ? vec4(0.88f, 0.10f, 0.60f, 0.98f) : vec4(0.10f, 0.66f, 0.78f, 0.98f)));
				const char* btnLbl = centerItem.isEq ? "SELECTED" : "EQUIP MODULE";
				rodinAt(btnLbl, Transform2D(selTL + selSz * 0.5f), vec2(276.0f, 24.0f), true, vec3(1.0f));
			}

			// Real SEGA Future Tone Left / Right Scroll Arrows + Counter
			if (!drawMenuSpriteBox("PS4_MENU_GAME_CONF_ARROW_B", vec2(64.0f, 824.0f), vec2(66.0f, 88.0f), 0.95f, false)) {
				renderer.Draw(Render::RenderCommand2D(vec2(22.0f, 770.0f), vec2(84.0f, 108.0f), vec4(0.10f, 0.16f, 0.24f, 0.82f)));
				rodinAt("<", Transform2D(vec2(64.0f, 824.0f)), vec2(60.0f, 44.0f), true, vec3(1.0f));
			}
			if (!drawMenuSpriteBox("PS4_MENU_GAME_CONF_ARROW_B", vec2(1856.0f, 824.0f), vec2(66.0f, 88.0f), 0.95f, true)) {
				renderer.Draw(Render::RenderCommand2D(vec2(1814.0f, 770.0f), vec2(84.0f, 108.0f), vec4(0.10f, 0.16f, 0.24f, 0.82f)));
				rodinAt(">", Transform2D(vec2(1856.0f, 824.0f)), vec2(60.0f, 44.0f), true, vec3(1.0f));
			}
			rodinAt(std::to_string(cursor + 1) + " / " + std::to_string(totalItems),
				Transform2D(vec2(1740.0f, 978.0f)), vec2(180.0f, 24.0f), true, vec3(0.14f, 0.22f, 0.28f));

			// Clean bottom footer bar
			renderer.Draw(Render::RenderCommand2D(
				vec2(data.viewportLeft, data.viewportBottom - 54.0f),
				vec2(data.viewportRight - data.viewportLeft, 54.0f),
				vec4(0.0f, 0.0f, 0.0f, 0.62f)));
		}

		void DrawCustomPages(Render::Renderer2D& renderer, const PortableDsc::RenderFrontendData& data,
            const char* suffix, const Transform2D& bgCoverTf) const
        {
            EnsureFrontendCustomAet(renderer,data.moduleRomRoots);
            if (aetMenu && !aetMenu->GetScenes().empty())
                for (const auto& name : {std::string("cmn_bg01_")+suffix+"__f"})
                    if (auto bg=aetMenu->GetScenes().front()->FindLayer(name))
                        DrawNativeGraph(renderer,bg,PortableDsc::FrontendAetFrame(*bg,data.animElapsed),bgCoverTf);
            const vec3 ink(.12f,.22f,.23f), white(1.f);
            auto label=[&](std::string value,float x,float y,float size,float width,bool light=false){
                rodinFont.Draw(renderer,value,vec2(x,y),size,light?white:ink,1,true,width);
            };
            auto sprite=[&](const char* id,float x,float y,float w,float h){
                auto v=FrontendSprite(frontendCustomSpr.get(),std::string("NSWGAM_CUSTOM_")+id);
                if (!v) return;
                vec2 size(v.Spr->PixelRegion.z,v.Spr->PixelRegion.w);
                DrawFrontendSprite(renderer,v,Transform2D(size*.5f,vec2(x,y),0,vec2(w,h)/size,1));
            };
            auto plate=[&](float x,float y,float w,float h,bool sel){
                if(!frontendCustomSpr) {
                    DrawFtPlateButton(renderer,vec2(x,y),vec2(w/880.f,h/220.f),"",sel);
                    return;
                }
                sprite(sel?"MENU_PLATE_SEL01":"MENU_PLATE",x,y,w,h);
                if(sel) sprite("MENU_PLATE_SEL02",x,y,w,h);
            };
            auto pretty=[](std::string name){
                if(name.empty()) return std::string("Default");
                if(name.find("Custom ")==0 && name.find('_')!=std::string::npos) name.erase(0,name.find('_')+1);
                std::replace(name.begin(),name.end(),'_',' ');
                return name;
            };
            const int page=data.customPage, cur=data.customCursor, cat=data.soundCategory;
            const char* titles[]={"Customization","Button FX Config","Game/Control Config"};
            const char* fx[]={"Button FX","Slide FX","Chain Slide FX"};
            const std::string values[]={pretty(data.hitSoundLabel),pretty(data.slideSoundLabel),pretty(data.chainSlideSoundLabel)};
            for(float y:{data.viewportTop,data.viewportBottom-56.f})
                renderer.Draw(Render::RenderCommand2D(vec2(data.viewportLeft,y),vec2(data.viewportRight-data.viewportLeft,56),vec4(.04f,.09f,.1f,.9f)));
            label(titles[page],285,data.viewportTop+28,36,540,true);
            const float slide=52.f*(1.f-data.customReveal);
            if(!page || page==2){
                for(int n=page?1:0;n<2;n++){
                    float x=(page?335:370+26*n+24*data.customFocus[n])-slide,y=page?325:450+130*n;
                    plate(x,y,640,166,page || cur==n);
                    sprite(n?"MENU_ICON_SETTING":"MENU_ICON_SOUND",x-200,y,92,92);
                    label(titles[n+1],x+48,y,35,390);
                }
            }
            if(page!=2){
                // The atlas has four printed rows. Keep the three supported by the audio engine.
                if(auto v=FrontendSprite(frontendCustomSpr.get(),"NSWGAM_CUSTOM_SOUND_SET_BASE")){
                    auto region=v.Spr->PixelRegion;
                    region.w=400;
                    renderer.Draw(Render::RenderCommand2D(v.Tex,vec2(0),vec2(935,320),0,vec2(1),region,AetBlendMode::Normal,1));
                    region.y+=490;
                    region.w=40;
                    renderer.Draw(Render::RenderCommand2D(v.Tex,vec2(0),vec2(935,720),0,vec2(1),region,AetBlendMode::Normal,1));
                }
                for(int n=0;n<3;n++){
                    float y=450+106*n;
                    bool sel=page && (cat?cat-1:cur)==n;
                    const float icon=88*data.fxFocus[n];
                    if(icon>1) sprite("MENU_ICON_SOUND",940,y,icon,icon);
                    if(!frontendCustomSpr) {
                        plate(1390,y,880,142,sel);
                        label(fx[n],1200,y,29,320);
                    }
                    label(values[n],1590,y,28,229,frontendCustomSpr!=nullptr);
                    if(cat){
                        sprite(sel?"SOUND_TYPE_BASE_SEL":"SOUND_TYPE_BASE",180+298*n,140,sel?328:284,sel?160:86);
                        if(!frontendCustomSpr) plate(180+298*n,140,303,115,sel);
                        label(fx[n],180+298*n,140,27,224,frontendCustomSpr!=nullptr);
                    }
                }
                if(!page) return;
                for(int n=0;n<7;n++){
                    int idx=data.SoundPageStart()+n;
                    if(idx>=int(data.soundChoices.size())) break;
                    float x=415+17*n+20*data.customFocus[n]-slide*(1+n*.08f),y=273+105*n;
                    bool sel=idx==data.soundCursor;
                    sprite(sel?"SOUND_LIST_BASE_SEL01":"SOUND_LIST_BASE",x,y,800,185);
                    if(sel) sprite("SOUND_LIST_BASE_SEL02",x,y,800,185);
                    if(!frontendCustomSpr) plate(x,y,800,140,sel);
                    label(pretty(data.soundChoices[idx]),x,y,32,495,frontendCustomSpr!=nullptr);
                }
                auto action=[&](std::string name,float x,float y,float w,float h){
                    plate(x,y,w,h,false);
                    label(name,x,y,30,w*.68f);
                };
                if(data.canImportSound) action("Import",1560,168,540,148);
                action("< Prev",340,975,265,110);
                action("Next >",610,975,265,110);
                action("Preview",1180,890,418,140);
                action("Apply",1600,890,418,140);
                return;
            }
            const size_t iconIdx=std::min<size_t>(static_cast<size_t>(data.settings.noteIconStyle),3);
            const char* styles[]={"PS4","Switch","Arrows 1","Arrows 2"};
            const char* keys[]={"Button style","Tap pad opacity","L1","R1","L2","R2"};
            const auto& cfg=data.settings;
            const PortableDsc::TriggerBind binds[]={cfg.bindL1,cfg.bindR1,cfg.bindL2,cfg.bindR2};
            ApplyIconStyle(cfg.noteIconStyle);
            SetAetSprGetter(renderer);
            const bool more=cur>=6;
            plate(335,830,580,150,false);
            label(more?"Style / Triggers":"Face buttons / D-pad",335,830,31,438);
            const char* buttons[]={"Y / Triangle","X / Square","A / Cross","B / Circle","D-pad Up","D-pad Left","D-pad Down","D-pad Right"};
            for(int n=0;n<(more?8:6);n++){
                float y=(more?165:255)+108*n+slide*.45f;
                if(auto v=FrontendSprite(frontendCustomSpr.get(),"NSWGAM_CUSTOM_CONFIG_CTRL_ICON_BASE")){
                    auto region=v.Spr->PixelRegion;
                    region.z=176;
                    renderer.Draw(Render::RenderCommand2D(v.Tex,vec2(88,35),vec2(935,y),0,vec2(3,1.35f),region,AetBlendMode::Normal,1));
                }
                plate(1480,y,540+38*data.customFocus[n+(more?6:0)],139,n+(more?6:0)==cur);
                label(more?buttons[n]:keys[n],935,y,33,440);
                label("<",1310,y,30,34);
                label(">",1650,y,30,34);
                if(!more && n<2) {
                    label(n==0?std::string(styles[iconIdx]):std::to_string(cfg.tapPadOpacity)+"%",1480,y,30,260);
                    continue;
                }
                const auto bind=more?cfg.padButtons[n]:binds[n-2];
                PortableDsc::ButtonFlags flags=0;
                PortableDsc::SlidePosition slide {};
                u16 mask=0;
                if(!PortableDsc::ResolveTriggerBind(bind,flags,slide,mask)) {
                    label("Off",1480,y,30,220);
                    continue;
                }
                constexpr ButtonType types[]={ButtonType::Triangle,ButtonType::Square,ButtonType::Cross,
                    ButtonType::Circle,ButtonType::SlideL,ButtonType::SlideR};
                int count=0;
                for(int k=0;k<6;k++) if(flags&(1<<k)) ++count;
                float x=1480.f-33.f*(count-1);
                for(int k=0;k<6;k++) if(flags&(1<<k)) {
                    if(auto layer=layers.Buttons[static_cast<size_t>(types[k])])
                        DrawNativeGraph(renderer,layer,0,Transform2D(vec2(0),vec2(x,y),0,vec2(.62f),1));
                    x+=66.f;
                }
            }
            static constexpr std::array<ButtonType, 4> kPrevButtons = {
				ButtonType::Triangle, ButtonType::Square, ButtonType::Cross, ButtonType::Circle
			};
			const auto& padSprites = mixCommon.sprLoaded ? mixCommon.sprites : sprites;
			const SprSet* padSprSet = mixCommon.sprLoaded ? mixCommon.spr.get() : sprGameCommon.get();
			for (int i = 0; i < 4; ++i)
			{
				const f32 cx = 112.f + i * 148.f;
				if (const auto& btnL = layers.Buttons[static_cast<size_t>(kPrevButtons[i])])
					DrawNativeGraph(renderer, btnL, 0.0f, Transform2D(vec2(0.0f), vec2(cx, 492.f), 0.0f, vec2(0.92f), 1.0f));
				Spr* padSpr = padSprites.TapPadOff[iconIdx][i] ? padSprites.TapPadOff[iconIdx][i] : padSprites.TapPadOff[0][i];
				if (padSpr && padSprSet && InBounds(padSpr->TextureIndex, padSprSet->TexSet.Textures))
				{
					const auto* tex = padSprSet->TexSet.Textures[padSpr->TextureIndex].get();
					const vec2 sprSz(padSpr->PixelRegion.z, padSpr->PixelRegion.w);
					const f32 sc = Clamp(108.0f / std::max(1.0f, std::max(sprSz.x, sprSz.y)), 0.42f, 1.05f);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), sprSz * 0.5f,
						vec2(cx, 650.f), 0.0f, vec2(sc*.76f), padSpr->PixelRegion, Graphics::AetBlendMode::Normal,
						Clamp(static_cast<f32>(data.settings.tapPadOpacity) * 0.01f, 0.0f, 1.0f)));
				}
			}

        }

		// Retained only as a reference for the former approximate implementation.
		// Runtime frontend dispatch uses DrawFrontendUI above exclusively.
		void DrawLegacyFrontendUI(Render::Renderer2D& renderer, const PortableDsc::RenderFrontendData& data) const
		{
			if (aetGameCommon == nullptr || sprGameCommon == nullptr || aetGame == nullptr || sprGame == nullptr)
				return;
			SetAetSprGetter(renderer);
			EnsureFrontendExtras(renderer);

			const f32 animFrames = static_cast<f32>(data.animElapsed * 60.0);
			const auto playbackFrame = static_cast<frame_t>(animFrames);
			const f32 pulse = static_cast<f32>(data.animElapsed * 4.5);
			const auto* font = GetFont36();
			const bool hasAdv = (aetAdv != nullptr && sprAdv != nullptr);
			const bool hasMenu = (aetMenu != nullptr && sprMenu != nullptr);
			const bool hasCmnBg = (aetCmnBg != nullptr && sprCmnBg != nullptr);
			const bool hasOpt = (aetOpt != nullptr && sprOpt != nullptr);

			const char* themeName = (gameTheme == GameTheme::PS4FutureTone) ? "FUTURE TONE"
				: (gameTheme == GameTheme::PS4FutureSound) ? "FUTURE SOUND" : "COLORFUL TONE";
			const char* langLabel = (data.language == PortableDsc::UiLanguage::Japanese) ? "JP (2d)" : "EN (2d_en)";

			auto drawFallbackBg = [&]()
			{
				renderer.Draw(Render::RenderCommand2D(vec2(0.0f), Rules::PlacementAreaSize, vec4(0.04f, 0.06f, 0.10f, 1.0f)));
				BackgroundData bg {};
				bg.DrawGrid = true;
				bg.PlaybackTime = TimeSpan::FromSeconds(data.animElapsed);
				DrawBackground(renderer, bg);
				renderer.Draw(Render::RenderCommand2D(vec2(0.0f), Rules::PlacementAreaSize, vec4(0.03f, 0.05f, 0.09f, 0.45f)));
			};
			auto drawFrontendBg = [&]() {
				if (hasMenu && !aetMenu->GetScenes().empty()) {
					const char* name = gameTheme == GameTheme::PS4FutureSound ? "cmn_bg01_f__f"
						: gameTheme == GameTheme::PS4ColorfulTone ? "cmn_bg01_t__f" : "cmn_bg01_ft__f";
					if (auto layer = aetMenu->GetScenes().front()->FindLayer(name)) {
						TryDrawLayer(renderer, layer, 30.0f + std::fmod(animFrames, 1380.0f));
						return;
					}
				}
				if (hasCmnBg)
					TryDrawLayer(renderer, PickTheme(layers.CmnBgFT, layers.CmnBgF, layers.CmnBgT), 20.0f + std::fmod(animFrames, 400.0f));
				else drawFallbackBg();
			};

			// ---- 1. AUTHENTIC TITLE SCREEN (aet_nswgam_adv) ----
			if (data.mode == PortableDsc::FrontendMode::Loading)
				return;
			else if (data.mode == PortableDsc::FrontendMode::Title)
			{
				if (hasAdv)
				{
					const f32 advBgFrame = 20.0f + std::fmod(animFrames, 400.0f);
					const f32 pressFrame = 25.0f + std::fmod(animFrames, 55.0f);
					TryDrawLayer(renderer, PickTheme(layers.AdvBgFT, layers.AdvBgF, layers.AdvBgT), advBgFrame);
					TryDrawLayer(renderer, layers.AdvLogo, std::min(45.0f, animFrames));
					TryDrawLayer(renderer, PickTheme(layers.AdvPressFT, layers.AdvPressF, layers.AdvPressT), pressFrame);
					TryDrawLayer(renderer, layers.AdvCopyright, 45.0f);
					if (font != nullptr && data.showDebugOverlay)
					{
						char topPill[96] = {};
						std::snprintf(topPill, sizeof(topPill), "[L] LANG: %s   |   [T] %s", langLabel, themeName);
						renderer.Font().DrawBorder(*font, topPill, ScaledTextTransform(vec2(1285.0f, 22.0f), 0.62f), vec3(0.45f, 0.92f, 1.0f));
						renderer.Font().DrawBorder(*font, "ENTER / CLICK TO START", ScaledTextTransform(vec2(790.0f, 955.0f), 0.64f), vec3(0.20f, 0.45f, 0.55f));
					}
				}
				else
				{
					drawFallbackBg();
					DrawThemeFrames(renderer, playbackFrame, false);
					DrawFtPanelBox(renderer, vec2(960.0f, 540.0f), 0.78f, 1.06f, 0.94f);
					if (font != nullptr)
						renderer.Font().DrawBorder(*font, "HATSUNE MIKU : PROJECT DIVA", ScaledTextTransform(vec2(610.0f, 260.0f), 1.0f), vec3(0.45f, 0.95f, 1.0f));
					DrawFtPlateButton(renderer, vec2(960.0f, 520.0f), vec2(1.0f, 0.80f), "PRESS ENTER TO START", true, pulse);
				}
				return;
			}

			// ---- 2. AUTHENTIC PS4 MAIN MENU (aet_ps4_menu) ----
			if (data.mode == PortableDsc::FrontendMode::MainMenu)
			{
				const i32 sel = Clamp(data.mainMenuCursor, 0, 5);
				if (hasMenu)
				{
					const f32 bgFrame = 20.0f + std::fmod(animFrames, 700.0f);
					const f32 selPlateFrame = 31.0f + std::fmod(animFrames, 59.0f);
					TryDrawLayer(renderer, PickTheme(layers.MenuBgFT, layers.MenuBgF, layers.MenuBgT), bgFrame);
					TryDrawLayer(renderer, PickTheme(layers.MenuDecoFT, layers.MenuDecoF, layers.MenuDecoT), bgFrame);
					TryDrawLayer(renderer, layers.MenuChara[sel], 30.0f);

					if (layers.MenuListIn != nullptr && layers.MenuListIn->GetCompItem() != nullptr)
					{
						static constexpr const char* kSlotNames[6] = {
							"p_menu_list01_c", "p_menu_list02_c", "p_menu_list03_c",
							"p_menu_list04_c", "p_menu_list05_c", "p_menu_list06_c"
						};
						for (int i = 0; i < 6; ++i)
						{
							auto slot = layers.MenuListIn->GetCompItem()->FindLayer(kSlotNames[i]);
							if (!slot || !slot->LayerVideo) continue;
							const auto tf = Aet::Util::GetTransformAt(slot->LayerVideo->Transform, 15.0f);
							auto slotOv = tf;
							// The root plate layer already supplies its centered origin.
							slotOv.Origin = vec2(0.0f);
							if (i == sel)
							{
								const auto& selPlate = PickTheme(layers.MenuPlateSelFT[i], layers.MenuPlateSelF[i], layers.MenuPlateSelT[i]);
								TryDrawLayer(renderer, selPlate, selPlateFrame, slotOv);
							}
							else
							{
								TryDrawLayer(renderer, layers.MenuPlate[i], 30.0f, slotOv);
							}
						}
					}
					TryDrawLayer(renderer, layers.MenuTxt[sel], 30.0f);
					TryDrawLayer(renderer, PickTheme(layers.MenuHeaderFT, layers.MenuHeaderF, layers.MenuHeaderT), 45.0f);
					TryDrawLayer(renderer, layers.MenuFooter, 45.0f);
					if (font != nullptr && data.showDebugOverlay)
					{
						static constexpr const char* kMenuEnTags[6] = {
							"RHYTHM GAME", "CUSTOMIZATION", "CUSTOM PLAYLISTS",
							"GALLERY / PV", "OPEN .DSC FILE", "OPTIONS"
						};
						char hint[128] = {};
						std::snprintf(hint, sizeof(hint), "%s   |   [TAB] CLASSIC: %s   [L] LANG: %s",
							kMenuEnTags[sel], data.settings.classicControls ? "ON" : "OFF", langLabel);
						renderer.Font().DrawBorder(*font, hint, ScaledTextTransform(vec2(380.0f, 12.0f), 0.58f), vec3(0.45f, 0.94f, 1.0f));
					}
				}
				else
				{
					drawFallbackBg();
					DrawThemeFrames(renderer, playbackFrame, false);
					const std::string_view kMenuItems[6] = {
						UiText(data.language, "rhythm"), UiText(data.language, "customize"),
						UiText(data.language, "playlists"), UiText(data.language, "gallery"),
						UiText(data.language, "open_chart"), UiText(data.language, "options")
					};
					for (int i = 0; i < 6; ++i)
						DrawFtPlateButton(renderer, vec2(490.0f, 195.0f + i * 135.0f), vec2(1.05f, 0.78f), kMenuItems[i], i == sel, pulse);
				}
				return;
			}

			// ---- 3. AUTHENTIC OPTIONS SCREEN (aet_nswgam_option) ----
			if (data.mode == PortableDsc::FrontendMode::Options)
			{
				drawFrontendBg();

				const auto page = PortableDsc::OptionMenu::For(data.optionCursor);
				PortableDsc::RenderFrontendData::OptionEntry entries[7];
				for (int i = 0; i < page.count; ++i) entries[i] = data.OptionAt(i);

				auto optSprite = [&](const char* name, const Spr* fallback) -> const Spr* {
					return frontendFtOption ? FrontendSprite(frontendFtOption.get(), std::string("PS4_OPTION_") + name).Spr : fallback;
				};
				auto drawOptSpr = [&](const Spr* spr, vec2 pos, vec2 sc = vec2(1.0f), Graphics::AetBlendMode blend = Graphics::AetBlendMode::Normal, f32 op = 1.0f)
				{
					if (frontendFtOption && spr) {
						const std::string prefix = "NSWGAM_OPTION_";
						const auto name = spr->Name.rfind(prefix, 0) == 0 ? spr->Name.substr(prefix.size())
							: spr->Name.substr(std::string("PS4_OPTION_").size());
						auto view = FrontendSprite(frontendFtOption.get(), "PS4_OPTION_" + name);
						if (view) {
							// Scale 160px plates to the 100px row spacing.
							if (name.find("MAIN_BASE") == 0) sc.y *= 0.62f;
							renderer.Draw(Render::RenderCommand2D(view.Tex, view.Spr->GetSize() * 0.5f,
								pos, 0.0f, sc, view.Spr->PixelRegion, blend, op));
							return;
						}
						// No Mega Mix gold plate behind a Future Tone screen.
						return;
					}
					if (!spr || !sprOpt || !InBounds(spr->TextureIndex, sprOpt->TexSet.Textures))
						return;
					const auto* tex = sprOpt->TexSet.Textures[spr->TextureIndex].get();
					const vec2 origin = vec2(spr->PixelRegion.z, spr->PixelRegion.w) * 0.5f;
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(tex), origin, pos, 0.0f, sc, spr->PixelRegion, blend, op));
				};

				const i32 cur = page.Index(data.optionCursor);
				if (frontendFtOption || (hasOpt && sprites.OptMainBase02 != nullptr))
				{
					if (!frontendFtOption)
						drawOptSpr(sprites.OptBgTitleFT, vec2(1430.0f, 460.0f), vec2(0.95f));
					else {
						auto view = FrontendSprite(sprMenu.get(), "PS4_MENU_CMN_BG_TITLE_FT");
						Transform2D tf(vec2(1430.0f, 460.0f));
						if (view) tf.Origin = view.Spr->GetSize() * 0.5f;
						tf.Scale = vec2(0.95f);
						DrawFrontendSprite(renderer, view, tf);
					}
					for (int i = 0; i < page.count; ++i)
					{
						const f32 y = 145.0f + i * 100.0f;
						const bool isSel = (i == cur);
						if (isSel)
						{
							drawOptSpr(optSprite("MAIN_BASE02_SEL_2", sprites.OptMainBase02Sel2), vec2(514.0f, y));
							const f32 glowOp = 0.55f + 0.45f * std::sin(pulse);
							drawOptSpr(optSprite("MAIN_BASE02_SEL_1", sprites.OptMainBase02Sel1), vec2(514.0f, y), vec2(1.0f), Graphics::AetBlendMode::Add, glowOp);
							drawOptSpr(optSprite("ARROW_S", sprites.OptArrowS), vec2(584.0f, y), vec2(0.65f));
							drawOptSpr(optSprite("ARROW_S", sprites.OptArrowS), vec2(862.0f, y), vec2(-0.65f, 0.65f));
						}
						else
						{
							drawOptSpr(optSprite("MAIN_BASE02", sprites.OptMainBase02), vec2(514.0f, y));
						}

						if (font != nullptr)
						{
							renderer.Font().Draw(*font, entries[i].title, ScaledTextTransform(vec2(175.0f, y - 15.0f), 0.68f),
								isSel ? vec3(0.05f, 0.35f, 0.45f) : vec3(0.16f, 0.18f, 0.22f));
							const f32 valScale = 0.62f;
							const vec2 valSz = renderer.Font().Measure(*font, entries[i].val) * valScale;
							renderer.Font().DrawBorder(*font, entries[i].val,
								ScaledTextTransform(vec2(723.0f - valSz.x * 0.5f, y - 14.0f), valScale),
								isSel ? vec3(1.0f, 0.96f, 0.45f) : vec3(0.94f, 0.97f, 1.0f));
						}
					}
					if (frontendFtOptionAet && !frontendFtOptionAet->GetScenes().empty()) {
						auto scene = frontendFtOptionAet->GetScenes().front();
						const char* header = gameTheme == GameTheme::PS4FutureSound ? "main_header_f"
							: gameTheme == GameTheme::PS4ColorfulTone ? "main_header_t" : "main_header_ft";
						TryDrawLayer(renderer, scene->FindLayer(header), 45.0f);
						TryDrawLayer(renderer, scene->FindLayer("main_footer"), 45.0f);
					} else
						TryDrawLayer(renderer, PickTheme(layers.OptFooterFT, layers.OptFooterF, layers.OptFooterT), 15.0f);
				}
				else
				{
					DrawThemeFrames(renderer, playbackFrame, false);
					for (int i = 0; i < page.count; ++i)
					{
						std::string row = entries[i].title + (entries[i].val.empty() ? "" : "   " + entries[i].val);
						DrawFtPlateButton(renderer, vec2(960.0f, 145.0f + i * 100.0f), vec2(1.15f, 0.72f), row, i == cur, pulse);
					}
				}
				if (font != nullptr && data.showDebugOverlay)
				{
					renderer.Font().DrawBorder(*font, "OPTIONS   |   [L] LANG   [TAB] CLASSIC", ScaledTextTransform(vec2(380.0f, 12.0f), 0.58f), vec3(0.55f, 0.96f, 1.0f));
					renderer.Font().DrawBorder(*font, "UP/DOWN: Select   LEFT/RIGHT: Change Value   ESC: Back", ScaledTextTransform(vec2(95.0f, 1030.0f), 0.62f), vec3(0.88f, 0.94f, 1.0f));
				}
				return;
			}

			// ---- 4. AUTHENTIC RHYTHM GAME SONG SELECTOR (aet_ps4_menu) ----
			drawFrontendBg();

			const auto selDiff = InBounds(data.songCursor, data.songs)
				? static_cast<Difficulty>(Clamp<i32>(data.songs[data.songCursor].difficulty, 0, 4))
				: Difficulty::Extreme;
			const int selDiffIdx = Clamp<int>(static_cast<int>(selDiff), 0, 4);
			SelectFrontendSong(renderer, InBounds(data.songCursor, data.songs) ? data.songs[data.songCursor].pvId : -1);

			if (hasMenu)
			{
				DrawFrontendArtwork(renderer, "song_bg", "SONG_BG");
				DrawFrontendArtwork(renderer, "song_jk", "SONG_JK");
				DrawFrontendArtwork(renderer, "song_logo", "SONG_LOGO");
				TryDrawLayer(renderer, layers.SongBelt, 80.0f);
				TryDrawLayer(renderer, layers.SortBase, 45.0f);
				TryDrawLayer(renderer, layers.SortName, 30.0f);
				{
					const auto label = FrontendSprite(sprMenu.get(), "PS4_MENU_BELT_SORT_NAME");
					Transform2D tf(vec2(1086.0f, 270.0f));
					if (label) tf.Origin = label.Spr->GetSize() * 0.5f;
					DrawFrontendSprite(renderer, label, tf);
				}
				for (int d = 0; d < 5; ++d)
				{
					// EXTREME / EXTRA EXTREME share one physical tab in this AET.
					if ((d == 4 && selDiffIdx != 4) || (d == 3 && selDiffIdx == 4)) continue;
					const f32 tabFrame = (d == selDiffIdx) ? (51.0f + std::fmod(animFrames, 50.0f)) : 30.0f;
					TryDrawLayer(renderer, layers.LevelTabs[d], tabFrame);
					if (InBounds(data.songCursor, data.songs)) {
						const auto rating = data.songs[data.songCursor].ratings[d];
						char name[64];
						if (rating >= 1.0f && rating <= 10.0f)
							std::snprintf(name, sizeof(name), "PS4_MENU_LV_ICON_LV%d%s",
								static_cast<int>(rating), (rating - static_cast<int>(rating) >= 0.25f) ? "_5" : "");
						else std::snprintf(name, sizeof(name), "PS4_MENU_LV_ICON_NONE");
						const char* slots[] = { "p_level_star_easy_c", "p_level_star_nomal_c",
							"p_level_star_hard_c", "p_level_star_extreme_c", "p_level_star_extreme_c" };
						DrawFrontendSlot(renderer, layers.LevelTabs[d], slots[d], FrontendSprite(sprMenu.get(), name));
					}
				}

				const i32 totalSongs = static_cast<i32>(data.songs.size());
				if (layers.SongListLoop != nullptr && layers.SongListLoop->GetCompItem() != nullptr && totalSongs > 0)
				{
					for (int slotIdx = 1; slotIdx <= 11; ++slotIdx)
					{
						const i32 songIdx = data.songCursor + (slotIdx - 5);
						if (songIdx < 0 || songIdx >= totalSongs)
							continue;
						char sn[32] = {};
						sprintf_s(sn, "p_song_list_base%02d_c", slotIdx);
						auto slot = layers.SongListLoop->GetCompItem()->FindLayer(sn);
						if (!slot || !slot->LayerVideo)
							continue;
						const auto tf = Aet::Util::GetTransformAt(slot->LayerVideo->Transform, 10.0f);
						auto ov = tf;
						ov.Origin = vec2(0.0f); // root base layer already has (460,90)
						const auto& s = data.songs[songIdx];
						const int sDiff = Clamp<int>(s.difficulty, 0, 4);
						const bool isCenter = (slotIdx == 5);
						TryDrawLayer(renderer, isCenter ? layers.SongListBaseSel[sDiff] : layers.SongListBase[sDiff],
							isCenter ? std::fmod(animFrames, 40.0f) : 10.0f, ov);

						if (font != nullptr)
						{
							char titleSlot[40];
							std::snprintf(titleSlot, sizeof(titleSlot), "p_song_name%02d_lt", slotIdx);
							auto titleLayer = layers.SongListLoop->GetCompItem()->FindLayer(titleSlot);
							const auto titleTf = TryGetTransform(titleLayer, 30.0f);
							const f32 titleX = titleTf.Position.x;
							const f32 titleY = titleTf.Position.y;
							const f32 nominalScale = isCenter ? 1.0f : 0.83f;
							const f32 width = renderer.Font().Measure(*font, s.displayTitle).x;
							const f32 titleScale = std::min(nominalScale, 610.0f / std::max(1.0f, width));
							renderer.Font().DrawBorder(*font, s.displayTitle, ScaledTextTransform(vec2(titleX, titleY), titleScale));
							char tag[48] = {};
							sprintf_s(tag, "%s%s", s.hasOgg ? "[OGG]" : "", s.hasMp4 ? " [PV]" : "");
							if (data.showDebugOverlay && tag[0] != '\0')
								renderer.Font().Draw(*font, tag, ScaledTextTransform(vec2(titleX, titleY + 34.0f), 0.48f), vec3(0.15f, 0.35f, 0.45f));
							char pct[32];
							if (s.hasRecord) std::snprintf(pct, sizeof(pct), "%05d", Clamp(static_cast<int>(s.bestPercent * 100.0), 0, 99999));
							else std::snprintf(pct, sizeof(pct), "-----");
							char pctSlot[40];
							std::snprintf(pctSlot, sizeof(pctSlot), "p_achieve_%02d", slotIdx);
							auto pctLayer = layers.SongListLoop->GetCompItem()->FindLayer(pctSlot);
							auto pctTf = TryGetTransform(pctLayer, 30.0f);
							char digitPattern[64];
							std::snprintf(digitPattern, sizeof(digitPattern), "p_achieve_num%%02d_%02d_rt", slotIdx);
							DrawFrontendDigits(renderer, pctLayer, digitPattern, pct, "PS4_MENU_ACHIEVE_NUM_", true, pctTf);
						}
					}
				}

				TryDrawLayer(renderer, layers.UserInfo, 30.0f);
				char best[32] = "-----", score[32] = "-------";
				if (InBounds(data.songCursor, data.songs) && data.songs[data.songCursor].hasRecord) {
					const auto& s = data.songs[data.songCursor];
					std::snprintf(best, sizeof(best), "%05d", Clamp(static_cast<int>(s.bestPercent * 100.0), 0, 99999));
					std::snprintf(score, sizeof(score), "%07lld", static_cast<long long>(Clamp<i64>(s.bestScore, 0, 9999999)));
				}
				DrawFrontendDigits(renderer, layers.UserInfo, "p_best_achieve_num%02d_rt", best, "PS4_MENU_USER_NUM_", true);
				DrawFrontendDigits(renderer, layers.UserInfo, "p_hi_score_num%02d_rt", score, "PS4_MENU_USER_NUM_", true);
				TryDrawLayer(renderer, layers.SettingBase01, 30.0f);
				DrawFrontendSlot(renderer, layers.SettingBase01, "p_mdl01_01_c", FrontendSprite(frontendModule.get(), "MD_IMG"));
				if (aetMenu && !aetMenu->GetScenes().empty()) {
					auto counter = aetMenu->GetScenes().front()->FindLayer("song_list_num");
					TryDrawLayer(renderer, counter, 30.0f);
					char current[16], total[16];
					std::snprintf(current, sizeof(current), "%03d", totalSongs ? std::min(999, data.songCursor + 1) : 0);
					std::snprintf(total, sizeof(total), "%03d", std::min(999, totalSongs));
					DrawFrontendDigits(renderer, counter, "p_list_num%02d_c", current, "PS4_MENU_SONG_NUM_", false);
					DrawFrontendDigits(renderer, counter, "p_list_all_num%02d_c", total, "PS4_MENU_SONG_NUM_", false);
				}
				TryDrawLayer(renderer, PickTheme(layers.GameHeaderFT, layers.GameHeaderF, layers.GameHeaderT), 45.0f);
				TryDrawLayer(renderer, layers.GameFooter, 45.0f);
				if (!data.alternateSongLabel.empty())
					DrawFtPlateButton(renderer, vec2(1575.0f, 800.0f), vec2(0.85f, 0.60f),
						data.alternateSongLabel, false, pulse);
			}
			else
			{
				DrawThemeFrames(renderer, playbackFrame, false);
				DrawFtPanelBox(renderer, vec2(490.0f, 540.0f), 0.56f, 1.28f, 0.94f);
				const i32 totalSongs = static_cast<i32>(data.songs.size());
				for (i32 i = 0; i < std::min<i32>(6, totalSongs); ++i)
					DrawFtPlateButton(renderer, vec2(490.0f, 250.0f + i * 112.0f), vec2(1.42f, 0.78f), data.songs[i].displayTitle, i == data.songCursor, pulse);
			}

			if (InBounds(data.songCursor, data.songs) && font != nullptr && data.showDebugOverlay)
			{
				const auto& sel = data.songs[data.songCursor];
				const i32 durMin = static_cast<i32>(sel.durationSeconds) / 60;
				const i32 durSec = static_cast<i32>(sel.durationSeconds) % 60;
				renderer.Font().DrawBorder(*font, sel.displayTitle, ScaledTextTransform(vec2(970.0f, 360.0f), 0.98f), vec3(1.0f, 0.98f, 0.90f));
				char infoBuf[160] = {};
				sprintf_s(infoBuf, "NOTES: %d   |   TIME: %d:%02d   |   %s", sel.noteCount, durMin, durSec, sel.hasMp4 ? "MP4 PV" : "GRID STAGE");
				renderer.Font().DrawBorder(*font, infoBuf, ScaledTextTransform(vec2(970.0f, 425.0f), 0.68f), vec3(0.85f, 0.94f, 1.0f));
				sprintf_s(infoBuf, "[TAB] CLASSIC: %s   [B] AUTOPLAY: %s   [H/N/U] MODS: %s%s%s",
					data.settings.classicControls ? "ON" : "OFF",
					data.autoplay ? "ON" : "OFF",
					data.modifiers.hiSpeed ? "HI-SPD " : "",
					data.modifiers.hidden ? "HID " : "",
					data.modifiers.sudden ? "SUD" : (!data.modifiers.hiSpeed && !data.modifiers.hidden ? "NONE" : ""));
				renderer.Font().DrawBorder(*font, infoBuf, ScaledTextTransform(vec2(950.0f, 495.0f), 0.60f), vec3(0.45f, 0.95f, 1.0f));
				sprintf_s(infoBuf, "LANG: %s   |   [O] OPTIONS   |   [ENTER] PLAY", langLabel);
				renderer.Font().DrawBorder(*font, infoBuf, ScaledTextTransform(vec2(390.0f, 12.0f), 0.56f), vec3(0.65f, 0.95f, 1.0f));
			}
		}

		SyncHoldInfoMarkerData GetSyncHoldInfoMarkerData() const { return markers.SyncHoldInfo; }

		void DrawSyncHoldInfo(Render::Renderer2D& renderer, const SyncHoldInfoData& data) const
		{
			std::array<ButtonType, 4> buttonIconTypes = { ButtonType::Count, ButtonType::Count, ButtonType::Count, ButtonType::Count };
			u32 syncCount = 0;
			if (data.TypeFlags & ButtonTypeFlags_Triangle) { buttonIconTypes[syncCount++] = ButtonType::Triangle; }
			if (data.TypeFlags & ButtonTypeFlags_Square) { buttonIconTypes[syncCount++] = ButtonType::Square; }
			if (data.TypeFlags & ButtonTypeFlags_Cross) { buttonIconTypes[syncCount++] = ButtonType::Cross; }
			if (data.TypeFlags & ButtonTypeFlags_Circle) { buttonIconTypes[syncCount++] = ButtonType::Circle; }
			if (syncCount < 1)
				return;

			auto getSyncInfoLayer = [this](const SyncHoldInfoData& d, u32 sc) -> const std::shared_ptr<Aet::Layer>&
			{
				switch (sc)
				{
				default:
				case 1: return layers.SyncInfoSingle;
				case 2: return d.TypeAdded ? layers.SyncInfoDoubleAdd : layers.SyncInfoDouble;
				case 3: return d.TypeAdded ? layers.SyncInfoTripleAdd : layers.SyncInfoTriple;
				case 4: return d.TypeAdded ? layers.SyncInfoQuadrupleAdd : layers.SyncInfoQuadruple;
				}
			};

			const auto* syncInfoLayer = getSyncInfoLayer(data, syncCount).get();
			if (syncInfoLayer == nullptr || syncInfoLayer->GetCompItem() == nullptr)
				return;
			if (data.Time.ToFrames() >= syncInfoLayer->EndFrame)
				return;

			char decimalString[16] = {};
			const auto decimalStringLen = sprintf_s(decimalString, "+%d", Clamp(data.HoldScore, 0, 999999));

			const auto& compItem = *syncInfoLayer->GetCompItem();
			for (auto& layer : compItem.GetLayers())
			{
				const auto* videoItem = layer->GetVideoItem().get();
				for (size_t digitIndex = 0; digitIndex < videos.SyncInfoScoreDigitPlaceholders.size(); digitIndex++)
				{
					auto* digitVideo = videos.SyncInfoScoreDigitPlaceholders[digitIndex].get();
					if (videoItem == digitVideo)
					{
						const char decimalChar = (digitIndex <= static_cast<size_t>(decimalStringLen)) ? decimalString[decimalStringLen - digitIndex] : '\0';
						if (decimalChar == '\0' || data.HideScore)
						{
							layer->RenderOverride.UseTexSpr = false;
						}
						else
						{
							const i8 digit = (decimalChar == '+') ? 10 : (decimalChar - '0');
							const auto texSpr = GetSyncInfoHoldNumerSprite(digit);
							layer->RenderOverride.UseTexSpr = true;
							layer->RenderOverride.Tex = texSpr.Tex;
							layer->RenderOverride.Spr = texSpr.Spr;
						}
					}
				}

				for (size_t buttonIconIndex = 0; buttonIconIndex < videos.SyncInfoButtonIconPlaceholders.size(); buttonIconIndex++)
				{
					auto* buttonVideo = videos.SyncInfoButtonIconPlaceholders[buttonIconIndex].get();
					if (videoItem == buttonVideo)
					{
						auto buttonType = buttonIconTypes[buttonIconIndex];
						if (buttonType < ButtonType::Count)
						{
							const auto texSpr = GetSyncInfoHoldButtonSprite(buttonType);
							layer->RenderOverride.UseTexSpr = true;
							layer->RenderOverride.Tex = texSpr.Tex;
							layer->RenderOverride.Spr = texSpr.Spr;
						}
						else
						{
							layer->RenderOverride.UseTexSpr = false;
						}
					}
				}
			}

			renderer.Aet().DrawLayer(*syncInfoLayer, data.Time.ToFrames());
		}

		void DrawSyncHoldInfoMax(Render::Renderer2D& renderer, const SyncHoldInfoData& data) const
		{
			const auto* syncInfoMaxLayer = layers.SyncInfoMaxAdd.get();
			if (syncInfoMaxLayer == nullptr || syncInfoMaxLayer->GetCompItem() == nullptr)
				return;
			if (data.Time.ToFrames() >= syncInfoMaxLayer->EndFrame)
				return;

			char decimalString[16] = {};
			const auto decimalStringLen = sprintf_s(decimalString, "+%d", Clamp(data.HoldScore, 0, 999999));

			const auto& compItem = *syncInfoMaxLayer->GetCompItem();
			for (auto& layer : compItem.GetLayers())
			{
				const auto* videoItem = layer->GetVideoItem().get();
				for (size_t digitIndex = 0; digitIndex < videos.SyncInfoScoreDigitPlaceholders.size(); digitIndex++)
				{
					auto* digitVideo = videos.SyncInfoScoreDigitPlaceholders[digitIndex].get();
					if (videoItem == digitVideo)
					{
						const char decimalChar = (digitIndex <= static_cast<size_t>(decimalStringLen)) ? decimalString[decimalStringLen - digitIndex] : '\0';
						if (decimalChar == '\0' || data.HideScore)
						{
							layer->RenderOverride.UseTexSpr = false;
						}
						else
						{
							const i8 digit = (decimalChar == '+') ? 10 : (decimalChar - '0');
							const auto texSpr = GetSyncInfoHoldNumerSprite(digit);
							layer->RenderOverride.UseTexSpr = true;
							layer->RenderOverride.Tex = texSpr.Tex;
							layer->RenderOverride.Spr = texSpr.Spr;
						}
					}
				}
			}

			renderer.Aet().DrawLayer(*syncInfoMaxLayer, data.Time.ToFrames());
		}

		void PushSetScaleKeyFrames(const Aet::Layer& baseLayer) const
		{
			auto push = [&](auto& keys)
			{
				const auto staticScale = keys.empty() ? 0.0f : keys.front().Value;
				std::for_each(keys.begin(), keys.end(), [&](auto& key)
				{
					tempKeyFrameBackupStack.push(key.Value);
					key.Value = staticScale;
					tempKeyFrameBackupStack.push(key.Curve);
					key.Curve = 0.0f;
				});
			};
			auto& layerList = baseLayer.GetCompItem()->GetLayers();
			std::for_each(layerList.begin(), layerList.end(), [&](auto& layer)
			{
				push(layer->LayerVideo->Transform.Scale.X.Keys);
				push(layer->LayerVideo->Transform.Scale.Y.Keys);
			});
		}

		void PopRestoreScaleKeyFrames(const Aet::Layer& baseLayer) const
		{
			auto pop = [&](auto& keys)
			{
				std::for_each(keys.rbegin(), keys.rend(), [&](auto& key)
				{
					key.Curve = tempKeyFrameBackupStack.top();
					tempKeyFrameBackupStack.pop();
					key.Value = tempKeyFrameBackupStack.top();
					tempKeyFrameBackupStack.pop();
				});
			};
			auto& layerList = baseLayer.GetCompItem()->GetLayers();
			std::for_each(layerList.rbegin(), layerList.rend(), [&](auto& layer)
			{
				pop(layer->LayerVideo->Transform.Scale.Y.Keys);
				pop(layer->LayerVideo->Transform.Scale.X.Keys);
			});
		}

		void PushHideHandLayers(const Aet::Layer& baseLayer) const
		{
			auto push = [&](Aet::Layer& layer)
			{
				if (layer.GetVideoItem().get() == videos.TargetHand.get())
				{
					tempLayerVisibleBackupStack.push(layer.Flags.VideoActive);
					layer.Flags.VideoActive = false;
				}
			};
			auto& layerList = baseLayer.GetCompItem()->GetLayers();
			std::for_each(layerList.begin(), layerList.end(), [&](auto& layer)
			{
				if (auto& comp = layer->GetCompItem(); comp != nullptr)
					std::for_each(comp->GetLayers().begin(), comp->GetLayers().end(), [&](auto& l) { push(*l); });
				else
					push(*layer);
			});
		}

		void PopRestoreHandLayers(const Aet::Layer& baseLayer) const
		{
			auto pop = [&](Aet::Layer& layer)
			{
				if (layer.GetVideoItem().get() == videos.TargetHand.get())
				{
					layer.Flags.VideoActive = tempLayerVisibleBackupStack.top();
					tempLayerVisibleBackupStack.pop();
				}
			};
			auto& layerList = baseLayer.GetCompItem()->GetLayers();
			std::for_each(layerList.rbegin(), layerList.rend(), [&](auto& layer)
			{
				if (auto& comp = layer->GetCompItem(); comp != nullptr)
					std::for_each(comp->GetLayers().rbegin(), comp->GetLayers().rend(), [&](auto& l) { pop(*l); });
				else
					pop(*layer);
			});
		}

		void DrawTargetAppearEffect(Render::Renderer2D& renderer, const TargetAppearData& data) const
		{
			if (layers.TargetAppearEffect != nullptr)
				renderer.Aet().DrawLayer(*layers.TargetAppearEffect, data.Time.ToFrames(), Transform2D(data.Position));
		}

		void DrawTargetHitEffect(Render::Renderer2D& renderer, const TargetHitData& data) const
		{
			auto getLayer = [this](const TargetHitData& d) -> const std::shared_ptr<Aet::Layer>&
			{
				if (d.SlideL) return d.Chain ? layers.HitEffectsChainL[0] : layers.HitEffectsSlideL[d.CoolHit ? 0 : 1];
				if (d.SlideR) return d.Chain ? layers.HitEffectsChainR[0] : layers.HitEffectsSlideR[d.CoolHit ? 0 : 1];
				return layers.HitEffects[d.CoolHit ? 0 : d.FineHit ? 1 : d.SafeHit ? 2 : d.SadHit ? 3 : 4];
			};
			const auto* layer = getLayer(data).get();
			if (layer != nullptr)
				renderer.Aet().DrawLayer(*layer, data.Time.ToFrames(), Transform2D(data.Position));
		}

		void DrawTargetComboText(Render::Renderer2D& renderer, const TargetComboTextData& data) const
		{
			if (data.Evaluation == HitEvaluation::None)
				return;

			auto getValueTextLayer = [this](const TargetComboTextData& d) -> const std::shared_ptr<Aet::Layer>&
			{
				switch (d.Evaluation)
				{
				case HitEvaluation::Cool: return layers.ValueTextCool[(d.Precision == HitPrecision::Early) ? 0 : (d.Precision == HitPrecision::Late) ? 2 : 3];
				case HitEvaluation::Fine: return layers.ValueTextFine[(d.Precision == HitPrecision::Early) ? 0 : 2];
				case HitEvaluation::Safe: return layers.ValueTextSafe[0];
				case HitEvaluation::Sad: return layers.ValueTextSad[0];
				case HitEvaluation::WrongCool: return layers.ValueTextWrong[0];
				case HitEvaluation::WrongFine: return layers.ValueTextWrong[1];
				case HitEvaluation::WrongSafe: return layers.ValueTextWrong[2];
				case HitEvaluation::WrongSad: return layers.ValueTextWrong[3];
				case HitEvaluation::AlmostCool: return layers.ValueTextAlmost[0];
				case HitEvaluation::AlmostFine: return layers.ValueTextAlmost[1];
				case HitEvaluation::AlmostSafe: return layers.ValueTextAlmost[2];
				case HitEvaluation::AlmostSad: return layers.ValueTextAlmost[3];
				case HitEvaluation::Worst: return layers.ValueTextWorst[0];
				default: return layers.ValueTextCool[0];
				}
			};

			auto getComboLayer = [this](const TargetComboTextData& d) -> const std::shared_ptr<Aet::Layer>&
			{
				const auto digitPlace = GetComboDigitPlace(d.ComboCount);
				if (d.Evaluation == HitEvaluation::Cool)
					return (d.Precision == HitPrecision::Early ? layers.ComboCoolEarly : d.Precision == HitPrecision::Just ? layers.ComboCoolJust : layers.ComboCoolLate)[static_cast<u8>(digitPlace)];
				else
					return (d.Precision == HitPrecision::Early ? layers.ComboFineEarly : layers.ComboFineLate)[static_cast<u8>(digitPlace)];
			};

			if (data.ComboCount <= 1)
			{
				if (const auto* layer = getValueTextLayer(data).get(); layer != nullptr)
					renderer.Aet().DrawLayer(*layer, data.Time.ToFrames(), Transform2D(data.Position));
			}
			else if (const auto* layer = getComboLayer(data).get(); layer != nullptr)
			{
				char decimalString[8] = {};
				sprintf_s(decimalString, "%04d", Clamp(data.ComboCount, 0, 9999));

				std::array<i8, 4> decimalDigits = { 0, 0, 0, 0 };
				for (i32 i = static_cast<i32>(decimalDigits.size()) - 1; i >= 0; i--)
					decimalDigits[i] = (decimalString[i] >= '0' && decimalString[i] <= '9') ? (decimalString[i] - '0') : 0;

				if (const auto& compItem = layer->GetCompItem(); compItem != nullptr)
				{
					for (auto& subLayer : compItem->GetLayers())
					{
						const auto* videoItem = subLayer->GetVideoItem().get();
						for (size_t digitIndex = 0; digitIndex < videos.ComboNumberDigitPlaceholders.size(); digitIndex++)
						{
							auto* digitVideo = videos.ComboNumberDigitPlaceholders[digitIndex].get();
							if (videoItem == digitVideo)
							{
								const auto texSpr = GetComboNumberSprite(decimalDigits[(decimalDigits.size() - 1) - digitIndex]);
								subLayer->RenderOverride.UseTexSpr = true;
								subLayer->RenderOverride.Tex = texSpr.Tex;
								subLayer->RenderOverride.Spr = texSpr.Spr;
							}
						}
					}
				}

				renderer.Aet().DrawLayer(*layer, data.Time.ToFrames(), Transform2D(data.Position));
			}
		}

		void DrawChainSlidePointText(Render::Renderer2D& renderer, const ChainSlidePointTextData& data) const
		{
			const auto* layer = (data.Max ? layers.MaxSlidePointOdd : layers.ChancePointOdd).get();
			if (layer == nullptr)
				return;

			const auto inputFrame = data.Time.ToFrames();
			const auto inputFrameNumber = data.Max ? inputFrame : (inputFrame + 30.0f);
			const auto inputPositionTransform = Transform2D(data.Position + vec2(0.0f, +160.0f));

			if (const auto& compItem = layer->GetCompItem(); compItem != nullptr)
			{
				auto baseLayerTransform = Aet::Util::GetTransformAt(*layer->LayerVideo, inputFrame);
				Aet::Util::CombineTransforms(inputPositionTransform, baseLayerTransform);

				char decimalString[8] = {};
				sprintf_s(decimalString, "+%d", Clamp(data.Points, 0, 99999));

				std::array<i8, 8> decimalDigits = {};
				for (i32 i = static_cast<i32>(decimalDigits.size()) - 1; i >= 0; i--)
					decimalDigits[i] = (decimalString[i] >= '0' && decimalString[i] <= '9') ? (decimalString[i] - '0') : (decimalString[i] == '+') ? 10 : -1;

				const auto nonNullDigitCount = std::count_if(decimalDigits.begin(), decimalDigits.end(), [](i8 d) { return (d != -1); });

				for (auto& subLayer : compItem->GetLayers())
				{
					const auto* videoItem = subLayer->GetVideoItem().get();
					for (i32 digitIndex = 0; digitIndex < static_cast<i32>(videos.ChancePointDigitPlaceholders.size()); digitIndex++)
					{
						auto* digitVideo = videos.ChancePointDigitPlaceholders[digitIndex].get();
						if (videoItem != digitVideo || digitIndex > nonNullDigitCount)
							continue;

						const auto sliderNumberIndex = decimalDigits[nonNullDigitCount - digitIndex];
						if (!InBounds(sliderNumberIndex, layers.MaxSlideNumbers))
							continue;

						const auto* maxSlideNumber = layers.MaxSlideNumbers[sliderNumberIndex].get();
						if (maxSlideNumber == nullptr)
							continue;

						auto numberTransform = Aet::Util::GetPositionTransformAt(*subLayer->LayerVideo, inputFrame);
						Aet::Util::CombineTransforms(baseLayerTransform, numberTransform);
						renderer.Aet().DrawLayer(*maxSlideNumber, inputFrameNumber, numberTransform);
					}
				}
			}

			renderer.Aet().DrawLayer(*layer, inputFrame, inputPositionTransform);
		}

		void DrawTarget(Render::Renderer2D& renderer, const TargetData& data) const
		{
			auto getLayerArray = [this](const TargetData& d) -> const std::array<std::shared_ptr<Aet::Layer>, EnumCount<ButtonType>()>&
			{
				if (d.ChainHit) return !d.ChainStart ? layers.TargetsFragHit : layers.TargetsHit;
				if (d.Chain && !d.ChainStart) return d.Sync ? layers.TargetsFragSync : layers.TargetsFrag;
				if (d.Chance)
				{
					if (d.Sync) return d.HoldText ? layers.TargetsChanceSyncHold : layers.TargetsChanceSync;
					return d.HoldText ? layers.TargetsChanceHold : layers.TargetsChance;
				}
				if (d.Sync) return d.HoldText ? layers.TargetsSyncHold : layers.TargetsSync;
				if (d.HoldText) return layers.TargetsHold;
				return layers.Targets;
			};

			if (data.Scale <= 0.0f)
				return;

			const auto* layer = getLayerArray(data)[static_cast<size_t>(data.Type)].get();
			if (layer == nullptr)
				return;

			if (data.NoScale) PushSetScaleKeyFrames(*layer);
			if (data.NoHand) PushHideHandLayers(*layer);

			auto transform = Transform2D(data.Position);
			transform.Scale = vec2(data.Scale);
			transform.Opacity = data.Opacity;

			constexpr auto layerFrameScale = 360.0f;
			renderer.Aet().DrawLayer(*layer, data.Progress * layerFrameScale, transform);

			if (data.NoHand) PopRestoreHandLayers(*layer);
			if (data.NoScale) PopRestoreScaleKeyFrames(*layer);
		}

		void DrawButton(Render::Renderer2D& renderer, const ButtonData& data) const
		{
			auto getLayerArray = [this](const ButtonData& d) -> const std::array<std::shared_ptr<Aet::Layer>, EnumCount<ButtonType>()>&
			{
				if (d.Chain && !d.ChainStart)
					return d.Sync ? layers.ButtonsFragSync : layers.ButtonsFrag;
				return d.Sync ? layers.ButtonsSync : layers.Buttons;
			};

			if (data.Scale <= 0.0f)
				return;

			const auto* layer = getLayerArray(data)[static_cast<size_t>(data.Type)].get();
			if (layer == nullptr)
				return;

			auto transform = Transform2D(data.Position);
			transform.Scale = vec2(data.Scale);
			constexpr auto layerFrameScale = 360.0f;
			renderer.Aet().DrawLayer(*layer, (data.Progress * layerFrameScale), transform);
		}

		void DrawButtonShadow(Render::Renderer2D& renderer, const ButtonData& data) const
		{
			if (data.Scale <= 0.0f)
				return;

			const bool fragment = (data.Chain && !data.ChainStart);
			const auto* layer =
				(data.Shadow == ButtonShadowType::Black) ? (fragment ? layers.ButtonShadowsBlackFrag : layers.ButtonShadowsBlack)[static_cast<size_t>(data.Type)].get() :
				(data.Shadow == ButtonShadowType::White) ? (fragment ? layers.ButtonShadowsWhiteFrag : layers.ButtonShadowsWhite)[static_cast<size_t>(data.Type)].get() : nullptr;
			if (layer == nullptr)
				return;

			auto transform = Transform2D(data.Position);
			transform.Scale = vec2(data.Scale);
			constexpr auto layerFrameScale = 360.0f;
			renderer.Aet().DrawLayer(*layer, (data.Progress * layerFrameScale), transform);
		}

		void DrawButtonTrail(Render::Renderer2D& renderer, const ButtonTrailData& data) const
		{
			if (data.Opacity <= 0.0f)
				return;

			const auto trail = GetButtonTrailSprite();
			if (!trail)
				return;

			constexpr i32 segmentCount = 40;
			constexpr i32 verticesPerSegment = 2;
			constexpr i32 vertexCount = (segmentCount * verticesPerSegment);
			constexpr auto texSizeScale = vec2(8.0f, 0.25f);
			constexpr auto texCoordOffsetU = 0.35f;

			static constexpr std::array<u8, segmentCount> trailSegmentAlphaValues =
			{
				0x00, 0x00, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
				0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F, 0x7F,
				0x7F, 0x7F, 0x7F, 0x7F, 0x72, 0x72, 0x65, 0x65,
				0x59, 0x59, 0x4C, 0x4C, 0x3F, 0x3F, 0x32, 0x32,
				0x26, 0x26, 0x19, 0x19, 0x0C, 0x0C, 0x00, 0x00,
			};

			static constexpr std::array<vec3, EnumCount<ButtonType>()> trailButtonColors =
			{
				vec3(0.95f, 1.00f, 0.69f),
				vec3(1.00f, 0.81f, 1.00f),
				vec3(0.71f, 1.00f, 1.00f),
				vec3(0.93f, 0.27f, 0.29f),
				vec3(1.00f, 1.00f, 0.78f),
				vec3(1.00f, 1.00f, 0.78f),
			};

			static constexpr vec3 chanceTrailColor = vec3(1.0f, 1.0f, 1.0f);

			const auto texSize = trail.Spr->GetSize() * texSizeScale;
			const auto sprSize = vec2(texSize.x, texSize.y / 2);
			const f32 progressPerSegment = (data.ProgressEnd - data.ProgressStart) / static_cast<f32>(segmentCount);
			std::array<Render::PositionTextureColorVertex, vertexCount> vertices;

			std::array<vec2, segmentCount> segmentPositions;
			for (i32 i = 0; i < segmentCount; i++)
				segmentPositions[i] = GetButtonPathSinePoint(Min(data.ProgressStart + (static_cast<f32>(i) * progressPerSegment), data.ProgressMax), data.Properties);

			for (i32 segment = 0, vertex = 0; segment < segmentCount; segment++)
			{
				const auto getNormal = [](vec2 v) { return vec2(v.y, -v.x); };
				const auto normal =
					(segment < 1) ? glm::normalize(getNormal(segmentPositions[segment + 1] - segmentPositions[segment])) :
					(segment >= segmentCount - 1) ? glm::normalize(getNormal(segmentPositions[segment] - segmentPositions[segment - 1])) :
					glm::normalize(getNormal(segmentPositions[segment] - segmentPositions[segment - 1]) + getNormal(segmentPositions[segment + 1] - segmentPositions[segment]));

				vertices[vertex++].Position = vec2(segmentPositions[segment] + normal * +sprSize.y);
				vertices[vertex++].Position = vec2(segmentPositions[segment] + normal * -sprSize.y);
			}

			const auto texCoordsV = std::array { vec2(0.0f, 0.5f), vec2(0.5, 1.0f) }[data.Chance];
			f32 coordDistU = (data.Progress + texCoordOffsetU);

			for (i32 vertex = 0; vertex < vertexCount; vertex += verticesPerSegment)
			{
				if (vertex > 0)
					coordDistU += (glm::distance(vertices[vertex - 1].Position, vertices[vertex].Position) / sprSize.x) * -0.5f;
				vertices[vertex + 0].TextureCoordinates = vec2(coordDistU, texCoordsV.x);
				vertices[vertex + 1].TextureCoordinates = vec2(coordDistU, texCoordsV.y);
			}

			const auto buttonColor = data.Chance ? chanceTrailColor : trailButtonColors[static_cast<size_t>(data.Type)];
			for (i32 segment = 0, vertex = 0; segment < segmentCount; segment++)
			{
				const auto segmentAlpha = trailSegmentAlphaValues[segment] * (1.0f / static_cast<f32>(std::numeric_limits<u8>::max()));
				const auto segmentColor = vec4(buttonColor, segmentAlpha * data.Opacity);
				vertices[vertex++].Color = segmentColor;
				vertices[vertex++].Color = segmentColor;
			}

			renderer.DrawVertices(
				vertices.data(),
				vertices.size(),
				Render::TexSamplerView(trail.Tex, TextureAddressMode::WrapRepeat, TextureAddressMode::ClampBorder, TextureFilter::Linear),
				AetBlendMode::Normal,
				PrimitiveType::TriangleStrip);
		}

		void DrawButtonPairSyncLines(Render::Renderer2D& renderer, const ButtonSyncLineData& data) const
		{
			if (data.SyncPairCount < 2 || data.Scale <= 0.0f || data.Opacity <= 0.0f)
				return;

			const auto syncLine = GetButtonSyncLineSprite();
			if (!syncLine)
				return;

			if (data.SyncPairCount == 2)
			{
				DrawSingleButtonSyncLine(renderer, syncLine, data.ButtonPositions[0], data.ButtonPositions[1], data.Progress, data.Scale, data.Opacity);
			}
			else if (data.SyncPairCount == 3)
			{
				DrawSingleButtonSyncLine(renderer, syncLine, data.ButtonPositions[0], data.ButtonPositions[1], data.Progress, data.Scale, data.Opacity);
				DrawSingleButtonSyncLine(renderer, syncLine, data.ButtonPositions[1], data.ButtonPositions[2], data.Progress, data.Scale, data.Opacity);
				DrawSingleButtonSyncLine(renderer, syncLine, data.ButtonPositions[2], data.ButtonPositions[0], data.Progress, data.Scale, data.Opacity);
			}
			else if (data.SyncPairCount == 4)
			{
				const auto& targets = data.TargetPositions;
				const auto& buttons = data.ButtonPositions;
				const auto centroid = (targets[0] + targets[1] + targets[2] + targets[3]) / 4.0f;
				const auto centroidAngle = [centroid](const auto& v) { return glm::atan(centroid.y - v.y, centroid.x - v.x); };

				std::array<const vec2*, 4> sortedTargets;
				for (size_t i = 0; i < sortedTargets.size(); i++)
					sortedTargets[i] = &targets[i];
				std::sort(sortedTargets.begin(), sortedTargets.end(), [&](auto& a, auto& b) { return centroidAngle(*a) > centroidAngle(*b); });

				std::array<vec2, 4> sortedButtons;
				for (size_t i = 0; i < 4; i++)
					sortedButtons[i] = buttons[std::distance(&targets[0], sortedTargets[i])];

				DrawSingleButtonSyncLine(renderer, syncLine, sortedButtons[0], sortedButtons[1], data.Progress, data.Scale, data.Opacity);
				DrawSingleButtonSyncLine(renderer, syncLine, sortedButtons[1], sortedButtons[2], data.Progress, data.Scale, data.Opacity);
				DrawSingleButtonSyncLine(renderer, syncLine, sortedButtons[2], sortedButtons[3], data.Progress, data.Scale, data.Opacity);
				DrawSingleButtonSyncLine(renderer, syncLine, sortedButtons[3], sortedButtons[0], data.Progress, data.Scale, data.Opacity);
			}
		}

		void DrawSingleButtonSyncLine(Render::Renderer2D& renderer, Render::TexSprView syncLine, vec2 start, vec2 end, f32 progress, f32 scale, f32 opacity) const
		{
			assert(syncLine);
			std::array<Render::RenderCommand2D, 2> commands;

			const auto spriteSize = syncLine.Spr->GetSize();
			const auto spriteSizeHalf = spriteSize * 0.5f;
			const auto distance = glm::distance(start, end);

			commands[0].TexView.Texture = syncLine.Tex;
			commands[0].TexView.AddressU = TextureAddressMode::WrapRepeat;
			commands[1].TexView = commands[0].TexView;

			constexpr auto transparentWhite = vec4(1.0f, 1.0f, 1.0f, 0.0f);
			commands[0].CornerColors[0] = transparentWhite;
			commands[0].CornerColors[2] = transparentWhite;
			commands[1].CornerColors[1] = transparentWhite;
			commands[1].CornerColors[3] = transparentWhite;

			commands[0].CornerColors[1].a = opacity;
			commands[0].CornerColors[3].a = opacity;
			commands[1].CornerColors[0].a = opacity;
			commands[1].CornerColors[2].a = opacity;

			commands[0].Position = start;
			commands[1].Position = (end + start) / 2.0f;
			commands[0].Origin = vec2(0.0f, spriteSizeHalf.y);
			commands[1].Origin = commands[0].Origin;

			auto vecToAngle = [](vec2 vec) { return glm::degrees(glm::atan(vec.y, vec.x)); };
			commands[0].Rotation = vecToAngle(end - start);
			commands[1].Rotation = commands[0].Rotation;

			commands[0].Scale = vec2((distance / spriteSize.x), -0.5f * scale);
			commands[1].Scale = commands[0].Scale;

			constexpr auto textureWidthsToScrollPerFullProgressCycle = 1.0f;
			const auto scroll = (progress * spriteSize.x * textureWidthsToScrollPerFullProgressCycle);
			commands[0].SourceRegion = vec4(scroll, 0.0f, spriteSizeHalf.x, spriteSize.y);
			commands[1].SourceRegion = vec4(scroll + spriteSizeHalf.x, 0.0f, spriteSizeHalf.x, spriteSize.y);

			for (const auto& command : commands)
				renderer.Draw(command);
		}

		BitmapFont* GetFont36() const
		{
			return (sprFont36 == nullptr || fontMap == nullptr) ? nullptr : IndexOrNull(font36Index, fontMap->Fonts);
		}

	private:
		void DrawHUDPracitceTime(Render::Renderer2D& renderer, TimeSpan playbackTime) const
		{
			if (layers.PracticeGaugeBase == nullptr || sprites.PracticeNumbers == nullptr)
				return;
			const auto* font = GetFontPracticeNum();
			if (font == nullptr)
				return;

			constexpr auto minValidTime = TimeSpan::Zero();
			constexpr auto maxValidTime = TimeSpan::FromMinutes(9.0) + TimeSpan::FromSeconds(59.0) + TimeSpan::FromMilliseconds(999.0);

			const auto playbackTimeRound = TimeSpan::RoundToMilliseconds(playbackTime);
			const auto totalSeconds = playbackTimeRound.TotalSeconds();
			const auto adjustedTime = (glm::isnan(totalSeconds) || glm::isinf(totalSeconds)) ? minValidTime : playbackTimeRound;
			const auto clampedSeconds = Clamp(adjustedTime, minValidTime, maxValidTime).TotalSeconds();

			const auto fractionMin = glm::floor(glm::mod(clampedSeconds, 3600.0) / 60.0);
			const auto fractionSec = glm::mod(clampedSeconds, 60.0);
			const auto fractionMS = (fractionSec - glm::floor(fractionSec)) * 100.0;

			char formatBuffer[16] = {};
			sprintf_s(formatBuffer, "%01d:%02d.%02d",
				static_cast<i32>(fractionMin),
				static_cast<i32>(fractionSec),
				static_cast<i32>(fractionMS));

			const auto formattedTime = std::string_view(formatBuffer, std::size(formatBuffer));
			renderer.Font().Draw(*font, formattedTime.substr(0, 1), TryGetTransform(layers.PracticeGaugeBaseNumPointMin, 0.0f));
			renderer.Font().Draw(*font, formattedTime.substr(2, 2), TryGetTransform(layers.PracticeGaugeBaseNumPointSec, 0.0f));
			renderer.Font().Draw(*font, formattedTime.substr(5, 2), TryGetTransform(layers.PracticeGaugeBaseNumPointMS, 0.0f));
		}

		void TryDrawLayer(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& layer, frame_t frame, const Graphics::Transform2D& transform = Graphics::Transform2D(vec2(0.0f))) const
		{
			if (layer != nullptr) { renderer.Aet().DrawLayer(*layer, frame, transform); }
		}

		void TryDrawLayerLooped(Render::Renderer2D& renderer, const std::shared_ptr<Aet::Layer>& layer, frame_t frame, const Graphics::Transform2D& transform = Graphics::Transform2D(vec2(0.0f))) const
		{
			if (layer != nullptr) { renderer.Aet().DrawLayerLooped(*layer, frame, transform); }
		}

		Transform2D TryGetTransform(const std::shared_ptr<Aet::Layer>& layer, frame_t frame) const
		{
			return (layer != nullptr && layer->LayerVideo != nullptr) ? Aet::Util::GetTransformAt(*layer->LayerVideo, frame) : Transform2D(vec2(0.0f));
		}

		BitmapFont* GetFontPracticeNum() const
		{
			return (sprGame == nullptr || fontMap == nullptr) ? nullptr : IndexOrNull(fontPracticeNumIndex, fontMap->Fonts);
		}

		Render::TexSprView GetComboNumberSprite(i8 number) const
		{
			auto digitSprite = sprites.ComboNumbers[number];
			return (digitSprite == nullptr) ? Render::TexSprView { nullptr, nullptr } :
				Render::TexSprView { sprGameCommon->TexSet.Textures[digitSprite->TextureIndex].get(), digitSprite };
		}

		Render::TexSprView GetSyncInfoHoldNumerSprite(i8 number) const
		{
			auto digitSprite = sprites.SyncInfoHoldScoreNumbers[number];
			return (digitSprite == nullptr) ? Render::TexSprView { nullptr, nullptr } :
				Render::TexSprView { sprGameCommon->TexSet.Textures[digitSprite->TextureIndex].get(), digitSprite };
		}

		Render::TexSprView GetSyncInfoHoldButtonSprite(ButtonType type) const
		{
			auto buttonSprite = sprites.SyncInfoHoldButtonIcons[static_cast<u8>(type)];
			return (buttonSprite == nullptr) ? Render::TexSprView { nullptr, nullptr } :
				Render::TexSprView { sprGameCommon->TexSet.Textures[buttonSprite->TextureIndex].get(), buttonSprite };
		}

		Render::TexSprView GetButtonTrailSprite() const
		{
			return (sprites.ButtonTrail == nullptr) ? Render::TexSprView { nullptr, nullptr } :
				Render::TexSprView { sprGameCommon->TexSet.Textures[sprites.ButtonTrail->TextureIndex].get(), sprites.ButtonTrail };
		}

		Render::TexSprView GetButtonSyncLineSprite() const
		{
			return (sprites.ButtonSyncLine == nullptr) ? Render::TexSprView { nullptr, nullptr } :
				Render::TexSprView { sprGameCommon->TexSet.Textures[sprites.ButtonSyncLine->TextureIndex].get(), sprites.ButtonSyncLine };
		}

	private:
		std::future<std::unique_ptr<AetSet>> aetGameCommonFuture = IO::File::LoadAsync<AetSet>("dev_rom/2d/aet_gam_cmn.bin");
		std::future<std::unique_ptr<SprSet>> sprGameCommonFuture = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_gam_cmn.farc<spr_gam_cmn.bin>");
		std::future<std::unique_ptr<AetSet>> aetMixGameCommonFuture = LoadOptionalAsync<AetSet>("dev_rom/2d_mix/aet_gam_cmn.bin");
		std::future<std::unique_ptr<SprSet>> sprMixGameCommonFuture = LoadOptionalAsync<SprSet>("dev_rom/2d_mix/spr_gam_cmn.farc<spr_gam_cmn.bin>");
		std::future<std::unique_ptr<AetSet>> aetGameFuture = IO::File::LoadAsync<AetSet>("dev_rom/2d/aet_ps4_game.bin");
		std::future<std::unique_ptr<SprSet>> sprGameFuture = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_ps4_game.farc<spr_ps4_game.bin>");
		std::future<std::unique_ptr<AetSet>> aetNswGameFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_game.bin");
		std::future<std::unique_ptr<SprSet>> sprNswGameFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_game.farc<spr_nswgam_game.bin>");
		std::future<std::unique_ptr<SprSet>> sprFont36Future = IO::File::LoadAsync<SprSet>("dev_rom/2d/spr_fnt_36.farc<spr_fnt_36.bin>");
		std::future<std::unique_ptr<FontMap>> fontMapFuture = IO::File::LoadAsync<FontMap>("dev_rom/fontmap.farc<fontmap.bin>");
		std::future<std::unique_ptr<AetSet>> aetAdvFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_adv.bin");
		std::future<std::unique_ptr<SprSet>> sprAdvFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_adv.farc<spr_ps4_adv.bin>");
		std::future<std::unique_ptr<AetSet>> aetMenuFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_menu.bin");
		std::future<std::unique_ptr<SprSet>> sprMenuFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_menu.farc<spr_ps4_menu.bin>");
		std::future<std::unique_ptr<AetSet>> aetSongSortFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_songselector.bin");
		std::future<std::unique_ptr<SprSet>> sprSongSortFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_songselector.farc<spr_nswgam_songselector.bin>");
		std::future<std::unique_ptr<AetSet>> aetCmnBgFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_cmnbg.bin");
		std::future<std::unique_ptr<SprSet>> sprCmnBgFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_cmnbg.farc<spr_nswgam_cmnbg.bin>");
		std::future<std::unique_ptr<AetSet>> aetOptFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_nswgam_option.bin");
		std::future<std::unique_ptr<SprSet>> sprOptFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_nswgam_option.farc<spr_nswgam_option.bin>");
		std::future<std::unique_ptr<AetSet>> aetCmnFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_cmn.bin");
		std::future<std::unique_ptr<SprSet>> sprCmnFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_cmn.farc<spr_ps4_cmn.bin>");
		std::future<std::unique_ptr<AetSet>> aetResultFuture = LoadOptionalAsync<AetSet>("dev_rom/2d/aet_ps4_result.bin");
		std::future<std::unique_ptr<SprSet>> sprResultFuture = LoadOptionalAsync<SprSet>("dev_rom/2d/spr_ps4_result.farc<spr_ps4_result.bin>");

		mutable std::shared_ptr<AetSet> aetGameCommon = nullptr;
		mutable std::shared_ptr<SprSet> sprGameCommon = nullptr;
		mutable bool wantMixMode = false;
		mutable bool appliedMixMode = false;
		mutable bool hasAppliedCommon = false;
		std::unique_ptr<AetSet> aetGame = nullptr;
		std::unique_ptr<SprSet> sprGame = nullptr;
		std::unique_ptr<AetSet> aetNswGame = nullptr;
		std::unique_ptr<SprSet> sprNswGame = nullptr;
		std::unique_ptr<SprSet> sprFont36 = nullptr;
		mutable bool frontendExtrasLoaded = false;
		mutable bool customIconsLoaded = false;
		mutable std::unique_ptr<Graphics::Tex> customBackTex, customPauseTex, classicPadCircleTex;
		mutable std::unique_ptr<Graphics::Tex> modClosedTex, modOpenedPanelTex;
		mutable std::unique_ptr<Graphics::Tex> modAutoOnTex, modAutoOffTex, modNoFailOnTex, modNoFailOffTex;
		mutable std::unique_ptr<Graphics::Tex> diffDefaultTex, diffExtraTex, coverPlateTex, creditsTex;
		mutable PortableDsc::PortableTrueTypeFont rodinFont;
		mutable i32 frontendSongId = -2;
		mutable std::string frontendSongRoot;
		mutable std::unique_ptr<SprSet> frontendSong, frontendModule, frontendFtOption, frontendCustomSpr;
		struct ModulePortraitCacheEntry { std::string key; std::unique_ptr<SprSet> spr; };
		mutable std::vector<ModulePortraitCacheEntry> modulePortraitLru;
		mutable std::future<std::unique_ptr<SprSet>> frontendSongFuture;
		mutable i32 frontendPendingSongId = -2;
		mutable std::string frontendPendingSongRoot;
		mutable std::unique_ptr<AetSet> frontendFtOptionAet, frontendCustomAet;
		mutable bool frontendCustomAttempted = false;
		mutable size_t frontendCustomLastRootCount = 0;
		std::unique_ptr<FontMap> fontMap = nullptr;
		std::unique_ptr<AetSet> aetAdv = nullptr;
		std::unique_ptr<SprSet> sprAdv = nullptr;
		std::unique_ptr<AetSet> aetMenu = nullptr;
		std::unique_ptr<SprSet> sprMenu = nullptr;
		std::unique_ptr<AetSet> aetSongSort = nullptr;
		std::unique_ptr<SprSet> sprSongSort = nullptr;
		std::unique_ptr<AetSet> aetCmnBg = nullptr;
		std::unique_ptr<SprSet> sprCmnBg = nullptr;
		std::unique_ptr<AetSet> aetOpt = nullptr;
		std::unique_ptr<SprSet> sprOpt = nullptr;
		std::unique_ptr<AetSet> aetCmn = nullptr;
		std::unique_ptr<SprSet> sprCmn = nullptr;
		std::unique_ptr<AetSet> aetResult = nullptr;
		std::unique_ptr<SprSet> sprResult = nullptr;
		size_t font36Index = std::numeric_limits<size_t>::max();
		size_t fontPracticeNumIndex = std::numeric_limits<size_t>::max();

		GameTheme gameTheme = GameTheme::PS4ColorfulTone;

		mutable std::stack<f32> tempKeyFrameBackupStack;
		mutable std::stack<bool> tempLayerVisibleBackupStack;

		struct GameCommonLayerCache
		{
			std::shared_ptr<Aet::Layer>
				FrameUpFT, FrameUpT, FrameUpF,
				FrameBottomFT, FrameBottomT, FrameBottomF,
				FrameUpDangerFT, FrameBottomDangerFT,
				LifeGauge, LifeGaugeFull, LifeGaugeInsurance,
				LifeGaugeStartL, LifeGaugeEndR,
				LifeSafeText, LifeSafeNum10, LifeSafeNum01,
				LifeBonus, LifeBonusNum3, LifeBonusNum2, LifeBonusNum1,
				SongEnergyBase, SongEnergyBaseReach, SongEnergyBaseFT, SongEnergyBaseReachFT, SongEnergyBaseF, SongEnergyBaseReachF,
				SongEnergyNormal, SongEnergyEffNormal, SongEnergyReach, SongEnergyEffReach, SongEnergyEdgeLine, SongEnergyEdgeLine02, SongEnergyFull, SongEnergyNotClear, SongEnergyNotClearText,
				SongEnergyBorder, SongEnergyBorderGreat, SongEnergyBorderExcellent, SongEnergyClearText, SongIconLoop,
				LevelInfoEasy, LevelInfoNormal, LevelInfoHard, LevelInfoExtreme, LevelInfoExExtreme,
				SongTitle, SongLyric,
				OptionInfoBase, OptionInfoHiddenA, OptionInfoHispeedA, OptionInfoSuddenA,
				SuccessInfo, FailedInfo,
				SyncInfoSingle, SyncInfoDouble, SyncInfoDoubleAdd,
				SyncInfoTriple, SyncInfoTripleAdd,
				SyncInfoQuadruple, SyncInfoQuadrupleAdd, SyncInfoMaxAdd,
				TargetAppearEffect;

			std::array<std::shared_ptr<Aet::Layer>, 7> ScoreDigits;
			std::array<std::shared_ptr<Aet::Layer>, 7> EnergyDigits;
			std::array<std::shared_ptr<Aet::Layer>, 5> HitEffects;
			std::array<std::shared_ptr<Aet::Layer>, 2> HitEffectsSlideL, HitEffectsSlideR;
			std::array<std::shared_ptr<Aet::Layer>, 1> HitEffectsChainL, HitEffectsChainR;
			std::array<std::shared_ptr<Aet::Layer>, 4> ValueTextCool, ValueTextFine;
			std::array<std::shared_ptr<Aet::Layer>, 1> ValueTextSad, ValueTextSafe, ValueTextWorst;
			std::array<std::shared_ptr<Aet::Layer>, 4> ValueTextWrong, ValueTextAlmost;
			std::array<std::shared_ptr<Aet::Layer>, EnumCount<ComboDigitPlace>()>
				ComboCoolEarly, ComboCoolJust, ComboCoolLate, ComboFineEarly, ComboFineLate;
			std::shared_ptr<Aet::Layer> MaxSlidePointOdd, MaxSlidePointEven, ChancePointOdd, ChancePointEven;
			std::array<std::shared_ptr<Aet::Layer>, 11> MaxSlideNumbers;
			std::array<std::shared_ptr<Aet::Layer>, EnumCount<ButtonType>()>
				Targets, TargetsHit, TargetsFrag, TargetsFragHit,
				TargetsSync, TargetsFragSync, TargetsHold, TargetsSyncHold,
				TargetsChance, TargetsChanceHold, TargetsChanceSync, TargetsChanceSyncHold,
				Buttons, ButtonsFrag, ButtonsSync, ButtonsFragSync,
				ButtonShadowsBlack, ButtonShadowsBlackFrag, ButtonShadowsWhite, ButtonShadowsWhiteFrag;
			std::array<std::shared_ptr<Aet::Layer>, 4> TouchPads;
			std::shared_ptr<Aet::Layer> TapEffect;
			struct IconStyleLayers
			{
				std::array<std::shared_ptr<Aet::Layer>, 4>
					Targets, TargetsSync, TargetsHold, TargetsSyncHold,
					TargetsChance, TargetsChanceHold, TargetsChanceSync, TargetsChanceSyncHold,
					Buttons, ButtonsSync, ButtonShadowsBlack, ButtonShadowsWhite, TouchPads;
			};
			std::array<IconStyleLayers, 4> IconSets;
		};
		mutable PortableDsc::NoteIconStyle activeIconStyle = PortableDsc::NoteIconStyle::PlayStation;

		struct LayerCache : GameCommonLayerCache
		{
			std::shared_ptr<Aet::Layer>
				PracticeLevelInfoEasy, PracticeLevelInfoNormal, PracticeLevelInfoHard, PracticeLevelInfoExtreme, PracticeLevelInfoExExtreme,
				PracticeBackground, PracticeGaugeBase,
				PracticeGaugeBaseNumPointMin, PracticeGaugeBaseNumPointSec, PracticeGaugeBaseNumPointMS,
				PracticeGaugeTime, PracticeGaugeBorderPlay, PracticeGaugeBorderRestart, PracticeInfo,
				GamAddMainBaseFT, GamAddMainBaseF, GamAddMainBaseT,
				GamBtnResumeFT, GamBtnResumeF, GamBtnResumeT,
				GamBtnRetryFT, GamBtnRetryF, GamBtnRetryT,
				GamBtnOptionFT, GamBtnOptionF, GamBtnOptionT,
				GamBtnBackFT, GamBtnBackF, GamBtnBackT,
				GamAddOptBaseFT, GamAddOptBaseF, GamAddOptBaseT,
				GamOptBaseBgmFT, GamOptBaseBgmF, GamOptBaseBgmT,
				GamOptBaseBtnFT, GamOptBaseBtnF, GamOptBaseBtnT,
				GamOptBaseSeFT, GamOptBaseSeF, GamOptBaseSeT,
				GamOptBaseVibrationFT, GamOptBaseVibrationF, GamOptBaseVibrationT,
				GamOptBaseSpeakerFT, GamOptBaseSpeakerF, GamOptBaseSpeakerT,
				GamOptBaseTimingFT, GamOptBaseTimingF, GamOptBaseTimingT,
				GamOptBaseTiming01FT, GamOptBaseTiming01F, GamOptBaseTiming01T,
				GamOptBaseTiming02FT, GamOptBaseTiming02F, GamOptBaseTiming02T,
				GamOptBaseBackFT, GamOptBaseBackF, GamOptBaseBackT,
				GamOptArrowL, GamOptArrowR,
				ResultAddBaseFT, ResultAddBaseF, ResultAddBaseT,
				ResultBtnRetryFT, ResultBtnRetryF, ResultBtnRetryT,
				ResultBtnBackFT, ResultBtnBackF, ResultBtnBackT;

			std::shared_ptr<Aet::Layer>
				AdvBgFT, AdvBgF, AdvBgT, AdvLogo, AdvPressFT, AdvPressF, AdvPressT, AdvCopyright,
				CmnBgFT, CmnBgF, CmnBgT,
				MenuBgFT, MenuBgF, MenuBgT, MenuDecoFT, MenuDecoF, MenuDecoT,
				MenuHeaderFT, MenuHeaderF, MenuHeaderT, MenuFooter, MenuListIn,
				GameHeaderFT, GameHeaderF, GameHeaderT, GameFooter,
				SongBelt, SongBeltExtra, SortBase, SortName, SortSetName, SortSetLevel, SortSetClear, SongListLoop, UserInfo, SettingBase01, ConfStartBtnGame,
				OptTopMenuLoopFT, OptTopMenuLoopF, OptTopMenuLoopT, OptFooterFT, OptFooterF, OptFooterT;
			std::array<std::shared_ptr<Aet::Layer>, 12> SortNames;
			std::array<std::shared_ptr<Aet::Layer>, 6>
				MenuChara, MenuPlate, MenuPlateSelFT, MenuPlateSelF, MenuPlateSelT, MenuTxt, OptTopButtons;
			std::array<std::shared_ptr<Aet::Layer>, 8> OptSubmenuRows;
			std::array<std::shared_ptr<Aet::Layer>, 5> LevelTabs, SongListBase, SongListBaseSel;
		};
		mutable LayerCache layers = {};

		struct GameCommonVideoCache
		{
			std::shared_ptr<Aet::Video> TargetHand;
			std::array<std::shared_ptr<Aet::Video>, 4> ComboNumberDigitPlaceholders;
			std::array<std::shared_ptr<Aet::Video>, 4> SyncInfoButtonIconPlaceholders;
			std::array<std::shared_ptr<Aet::Video>, 8> SyncInfoScoreDigitPlaceholders;
			std::array<std::shared_ptr<Aet::Video>, 7> ChancePointDigitPlaceholders;
		};

		struct VideoCache : GameCommonVideoCache
		{
			std::shared_ptr<Aet::Video>
				PracticeBackgroundCommon, PracticeColorBlack,
				PracticeLogoDummy, PracticeCoverDummy, PracticeCoverShadow, PracticeBackgroundDummy;
			std::shared_ptr<Aet::Layer>
				PracticeLogoDummyParentLayer, PracticeCoverDummyParentLayer, PracticeBackgroundDummyParentLayer;
		};
		mutable VideoCache videos = {};

		struct MarkerCache
		{
			SyncHoldInfoMarkerData SyncHoldInfo;
		};
		mutable MarkerCache markers = {};

		struct GameCommonSpriteCache
		{
			Spr* ButtonTrail;
			Spr* ButtonSyncLine;
			std::array<std::array<Spr*, 4>, 4> TapPadOff {};
			std::array<std::array<Spr*, 4>, 4> TapPadOn {};
			Spr* GaugeEdgeNormal;
			Spr* GaugeMidNormal;
			Spr* GaugeEdgeBlue;
			Spr* GaugeMidBlue;
			Spr* GaugeEdgeRed;
			Spr* GaugeMidRed;
			Spr* GaugeEdgeSafe;
			Spr* GaugeMidSafe;
			Spr* EnergyDot;
			Spr* EnergyPercent;
			Spr* EnergyReachDot;
			Spr* EnergyReachPercent;
			std::array<Spr*, 10> ComboNumbers;
			std::array<Spr*, 10> ScoreNumbers;
			std::array<Spr*, 10> EnergyNumbers;
			std::array<Spr*, 10> EnergyReachNumbers;
			std::array<Spr*, 10> LifeSafeNumbers;
			std::array<Spr*, 10> LifeBonusNumbers;
			std::array<Spr*, 11> SyncInfoHoldScoreNumbers;
			std::array<Spr*, EnumCount<ButtonType>()> SyncInfoHoldButtonIcons;
		};

		struct SpriteCache : GameCommonSpriteCache
		{
			Spr* PracticeNumbers;
			Spr* OptNum38x46;
			Spr* OptTxtOn;
			Spr* OptTxtOff;
			Spr* BgOpt01;
			Spr* BgOpt02;
			Spr* GamFtPlate;
			Spr* GamFtPlateSel01;
			Spr* GamFtPlateSel02;
			Spr* GamFPlate;
			Spr* GamFPlateSel01;
			Spr* GamFPlateSel02;
			Spr* OptMainBase02;
			Spr* OptMainBase02Sel1;
			Spr* OptMainBase02Sel2;
			Spr* OptArrowS;
			Spr* OptBgTitleFT;
			Spr* ResultAhvNum;
			Spr* ResultCtNum;
			Spr* ResultFsNum;
			Spr* ResultScoNum34;
			Spr* ResultScoNum46;
			Spr* ResultVpNum;
		};
		mutable SpriteCache sprites = {};

		struct GameCommonBundle
		{
			std::shared_ptr<AetSet> aet;
			std::shared_ptr<SprSet> spr;
			GameCommonLayerCache layers {};
			GameCommonVideoCache videos {};
			MarkerCache markers {};
			GameCommonSpriteCache sprites {};
			bool aetLoaded = false;
			bool sprLoaded = false;
		};
		GameCommonBundle ps4Common {}, mixCommon {};
	};

	namespace
	{
		std::unordered_map<const TargetRenderHelper*, std::function<bool(Render::Renderer2D&)>> g_waiters;
		std::unordered_map<const TargetRenderHelper*, std::function<bool(Render::Renderer2D&)>> g_reloaders;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, bool)>> g_mixModeSetters;
		std::unordered_map<const TargetRenderHelper*, std::function<void(PortableDsc::NoteIconStyle)>> g_iconStyleSetters;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, f32)>> g_chanceSuccessDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::ArcadeHUDData&)>> g_arcadeHudDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::ArcadeHUDData&)>> g_touchControlsDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::AdaptiveViewport&, const std::array<bool, 4>&)>> g_tapModeDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::RenderPauseMenu&)>> g_pauseMenuDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::RenderResultMenu&)>> g_resultMenuDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<void(Render::Renderer2D&, const PortableDsc::RenderFrontendData&)>> g_frontendDrawers;
		std::unordered_map<const TargetRenderHelper*, std::function<double(const PortableDsc::RenderFrontendData&)>> g_frontendExitDurations;
		std::unordered_map<const TargetRenderHelper*, std::function<PortableDsc::FrontendHit(const PortableDsc::RenderFrontendData&, vec2)>> g_frontendHitTests;
	}

	TargetRenderHelper::TargetRenderHelper() : impl(std::make_unique<Impl>())
	{
		g_arcadeHudDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::ArcadeHUDData& h) { raw->DrawArcadeHUD(r, h); };
		g_touchControlsDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::ArcadeHUDData& h) { raw->DrawGameplayTouchControls(r, h); };
		g_tapModeDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::AdaptiveViewport& vp, const std::array<bool, 4>& p) { raw->DrawTapModeOverlay(r, vp, p); };
		g_pauseMenuDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::RenderPauseMenu& m) { raw->DrawPauseMenu(r, m); };
		g_resultMenuDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::RenderResultMenu& m) { raw->DrawResultMenu(r, m); };
		g_frontendDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, const PortableDsc::RenderFrontendData& d) { raw->DrawFrontendUI(r, d); };
		g_frontendExitDurations[this] = [raw = impl.get()](const PortableDsc::RenderFrontendData& d) { return raw->FrontendExitDuration(d); };
		g_frontendHitTests[this] = [raw = impl.get()](const PortableDsc::RenderFrontendData& d, vec2 p) { return raw->HitTestFrontend(d, p); };
		g_waiters[this] = [raw = impl.get()](Render::Renderer2D& r) { return raw->WaitUntilLoaded(r); };
		g_reloaders[this] = [raw = impl.get()](Render::Renderer2D& r) { return raw->ReloadAssets(r); };
		g_mixModeSetters[this] = [raw = impl.get()](Render::Renderer2D& r, bool enabled) { raw->ApplyGameCommonMode(enabled, &r); };
		g_iconStyleSetters[this] = [raw = impl.get()](PortableDsc::NoteIconStyle style) { raw->ApplyIconStyle(style); };
		g_chanceSuccessDrawers[this] = [raw = impl.get()](Render::Renderer2D& r, f32 elapsed) { raw->DrawChanceSuccessBanner(r, elapsed); };
	}
	TargetRenderHelper::~TargetRenderHelper()
	{
		g_waiters.erase(this);
		g_reloaders.erase(this);
		g_mixModeSetters.erase(this);
		g_iconStyleSetters.erase(this);
		g_chanceSuccessDrawers.erase(this);
		g_arcadeHudDrawers.erase(this);
		g_touchControlsDrawers.erase(this);
		g_tapModeDrawers.erase(this);
		g_pauseMenuDrawers.erase(this);
		g_resultMenuDrawers.erase(this);
		g_frontendDrawers.erase(this);
		g_frontendExitDurations.erase(this);
		g_frontendHitTests.erase(this);
	}
	void TargetRenderHelper::UpdateAsyncLoading(Render::Renderer2D& renderer) { impl->UpdateAsyncLoading(renderer); }
	void TargetRenderHelper::SetGameTheme(GameTheme theme) { impl->SetGameTheme(theme); }
	void TargetRenderHelper::SetAetSprGetter(Render::Renderer2D& renderer) { impl->SetAetSprGetter(renderer); }
	void TargetRenderHelper::DrawBackground(Render::Renderer2D& renderer, const BackgroundData& background) const { impl->DrawBackground(renderer, background); }
	void TargetRenderHelper::DrawHUD(Render::Renderer2D& renderer, const HUDData& hud) const { impl->DrawHUD(renderer, hud); }
	TargetRenderHelper::SyncHoldInfoMarkerData TargetRenderHelper::GetSyncHoldInfoMarkerData() const { return impl->GetSyncHoldInfoMarkerData(); }
	void TargetRenderHelper::DrawSyncHoldInfo(Render::Renderer2D& renderer, const SyncHoldInfoData& data) const { impl->DrawSyncHoldInfo(renderer, data); }
	void TargetRenderHelper::DrawSyncHoldInfoMax(Render::Renderer2D& renderer, const SyncHoldInfoData& data) const { impl->DrawSyncHoldInfoMax(renderer, data); }
	void TargetRenderHelper::DrawTargetAppearEffect(Render::Renderer2D& renderer, const TargetAppearData& data) const { impl->DrawTargetAppearEffect(renderer, data); }
	void TargetRenderHelper::DrawTargetHitEffect(Render::Renderer2D& renderer, const TargetHitData& data) const { impl->DrawTargetHitEffect(renderer, data); }
	void TargetRenderHelper::DrawTargetComboText(Render::Renderer2D& renderer, const TargetComboTextData& data) const { impl->DrawTargetComboText(renderer, data); }
	void TargetRenderHelper::DrawChainSlidePointText(Render::Renderer2D& renderer, const ChainSlidePointTextData& data) const { impl->DrawChainSlidePointText(renderer, data); }
	void TargetRenderHelper::DrawTarget(Render::Renderer2D& renderer, const TargetData& data) const { impl->DrawTarget(renderer, data); }
	void TargetRenderHelper::DrawButton(Render::Renderer2D& renderer, const ButtonData& data) const { impl->DrawButton(renderer, data); }
	void TargetRenderHelper::DrawButtonShadow(Render::Renderer2D& renderer, const ButtonData& data) const { impl->DrawButtonShadow(renderer, data); }
	void TargetRenderHelper::DrawButtonTrail(Render::Renderer2D& renderer, const ButtonTrailData& data) const { impl->DrawButtonTrail(renderer, data); }
	void TargetRenderHelper::DrawButtonPairSyncLines(Render::Renderer2D& renderer, const ButtonSyncLineData& data) const { impl->DrawButtonPairSyncLines(renderer, data); }
	const Graphics::BitmapFont* TargetRenderHelper::TryGetFont36() const { return impl->GetFont36(); }

	bool WaitTargetRenderHelperLoaded(TargetRenderHelper& helper, Render::Renderer2D& renderer)
	{
		if (auto it = g_waiters.find(&helper); it != g_waiters.end())
			return it->second(renderer);
		return false;
	}
}

namespace Comfy::PortableDsc
{
	void DrawTapModeOverlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const AdaptiveViewport& vp,
		const std::array<bool, 4>& lanePressed)
	{
		if (auto it = Studio::Editor::g_tapModeDrawers.find(&renderHelper); it != Studio::Editor::g_tapModeDrawers.end())
			it->second(renderer, vp, lanePressed);
	}

	void DrawGameplayTouchControls(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud)
	{
		if (auto it = Studio::Editor::g_touchControlsDrawers.find(&renderHelper); it != Studio::Editor::g_touchControlsDrawers.end())
			it->second(renderer, hud);
	}

	void DrawArcadeHUD(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud)
	{
		if (auto it = Studio::Editor::g_arcadeHudDrawers.find(&renderHelper); it != Studio::Editor::g_arcadeHudDrawers.end())
			it->second(renderer, hud);
	}

	void DrawPauseMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderPauseMenu& menu)
	{
		if (auto it = Studio::Editor::g_pauseMenuDrawers.find(&renderHelper); it != Studio::Editor::g_pauseMenuDrawers.end())
			it->second(renderer, menu);
	}

	void DrawResultMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderResultMenu& menu)
	{
		if (auto it = Studio::Editor::g_resultMenuDrawers.find(&renderHelper); it != Studio::Editor::g_resultMenuDrawers.end())
			it->second(renderer, menu);
	}

	void DrawFrontendUI(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrontendData& data)
	{
		if (auto it = Studio::Editor::g_frontendDrawers.find(&renderHelper); it != Studio::Editor::g_frontendDrawers.end())
			it->second(renderer, data);
	}

	bool ReloadTargetRenderHelperAssets(
		Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer)
	{
		if (auto it = Studio::Editor::g_reloaders.find(&renderHelper); it != Studio::Editor::g_reloaders.end())
			return it->second(renderer);
		return false;
	}

	void SetTargetRenderHelperMixMode(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer,
		bool enabled)
	{
		if (auto it = Studio::Editor::g_mixModeSetters.find(&renderHelper); it != Studio::Editor::g_mixModeSetters.end())
			it->second(renderer, enabled);
	}

	void SetTargetRenderHelperIconStyle(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		NoteIconStyle style)
	{
		if (auto it = Studio::Editor::g_iconStyleSetters.find(&renderHelper); it != Studio::Editor::g_iconStyleSetters.end())
			it->second(style);
	}

	void DrawChanceSuccessBanner(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		f32 elapsedSeconds)
	{
		if (auto it = Studio::Editor::g_chanceSuccessDrawers.find(&renderHelper); it != Studio::Editor::g_chanceSuccessDrawers.end())
			it->second(renderer, elapsedSeconds);
	}

	double GetFrontendExitDuration(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data)
	{
		if (auto it = Studio::Editor::g_frontendExitDurations.find(&helper); it != Studio::Editor::g_frontendExitDurations.end())
			return it->second(data);
		return 0.0;
	}

	FrontendHit HitTestFrontendUI(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data, vec2 point)
	{
		if (auto it = Studio::Editor::g_frontendHitTests.find(&helper); it != Studio::Editor::g_frontendHitTests.end())
			return it->second(data, point);
		return {};
	}
}
