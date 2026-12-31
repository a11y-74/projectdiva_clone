#include "GameTheme.h"
#include "PortableComfyPlatform.h"
#include "PortablePath.h"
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
				sprSongSort.get(), sprCmnBg.get(), sprOpt.get(), sprCmn.get(), sprResult.get(), frontendSong.get(), frontendModule.get(), frontendFtOption.get(), frontendCustomSpr.get(), sprGameNC.get(), sprGameNcCmn.get(), sprGameNcTz.get(), sprSelPvNc.get() })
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
			hasAppliedIconStyle = false;
			sprLookupValid = false;
			sprLookupCache.clear();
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
			aetGameNC.reset();
			sprGameNC.reset();
			aetGameNcCmn.reset();
			sprGameNcCmn.reset();
			aetGameNcTz.reset();
			sprGameNcTz.reset();
			aetSelPvNc.reset();
			sprSelPvNc.reset();
			ncAssetsChecked = false;
			ncCheckedRoots.clear();
			ncExtraLayers.clear();
			ncExtraScale = 1.5f;
			uiModsApplied = false;
			hasCustomUiMod = false;
			uiModAppliedRoots.clear();
			uiModAetStorage.clear();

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
			hasAppliedIconStyle = false;
			sprLookupValid = false;
			ApplyIconStyle(activeIconStyle);
			if (renderer != nullptr)
				SetAetSprGetter(*renderer);
		}

		void ApplyNcLayers() const
		{
			auto findL = [](AetSet& aetSet, std::string_view layerName, size_t sceneIndex = 0)
			{
				return InBounds(sceneIndex, aetSet.GetScenes()) ? aetSet.GetScenes()[sceneIndex]->FindLayer(layerName) : nullptr;
			};
			ncExtraLayers.clear();
			videos.ExtraTargetHands.clear();
			auto collectHandVideos = [&](AetSet& aetSet) {
				if (aetSet.GetScenes().empty()) return;
				for (const auto& vid : aetSet.GetScenes()[0]->Videos)
				{
					if (!vid || vid->Sources.empty()) continue;
					const std::string& nm = vid->Sources[0].Name;
					if (nm.find("TARGET_HAND") != std::string::npos || nm.find("TOUCH_HAND") != std::string::npos)
						videos.ExtraTargetHands.push_back(vid.get());
				}
			};
			// 1. Apply F2X/New Classics aet_gam_cmn overlay first (built-in dev_rom/2d_f2x or mod)
			if (aetGameNcCmn && !aetGameNcCmn->GetScenes().empty())
			{
				collectHandVideos(*aetGameNcCmn);
				auto regCmn = [&](ButtonType b, std::string_view nm, auto& arr) {
					if (auto ly = findL(*aetGameNcCmn, nm)) arr[static_cast<size_t>(b)] = ly;
				};
				regCmn(ButtonType::Star, "target_touch", layers.Targets);
				regCmn(ButtonType::Star, "target_touch_ch", layers.TargetsChance);
				regCmn(ButtonType::Star, "button_touch", layers.Buttons);
				regCmn(ButtonType::Star, "button_touch_ch", layers.ButtonsChance);
				regCmn(ButtonType::Triangle, "target_up_w", layers.TargetsDouble);
				regCmn(ButtonType::Circle, "target_right_w", layers.TargetsDouble);
				regCmn(ButtonType::Cross, "target_down_w", layers.TargetsDouble);
				regCmn(ButtonType::Square, "target_left_w", layers.TargetsDouble);
				regCmn(ButtonType::Star, "target_touch_w", layers.TargetsDouble);
				regCmn(ButtonType::Triangle, "target_sankaku_long", layers.TargetsLong);
				regCmn(ButtonType::Circle, "target_maru_long", layers.TargetsLong);
				regCmn(ButtonType::Cross, "target_batsu_long", layers.TargetsLong);
				regCmn(ButtonType::Square, "target_shikaku_long", layers.TargetsLong);
				regCmn(ButtonType::Triangle, "button_up_w", layers.ButtonsDouble);
				regCmn(ButtonType::Circle, "button_right_w", layers.ButtonsDouble);
				regCmn(ButtonType::Cross, "button_down_w", layers.ButtonsDouble);
				regCmn(ButtonType::Square, "button_left_w", layers.ButtonsDouble);
				regCmn(ButtonType::Star, "button_touch_w", layers.ButtonsDouble);
				regCmn(ButtonType::Triangle, "button_sankaku_long", layers.ButtonsLong);
				regCmn(ButtonType::Circle, "button_maru_long", layers.ButtonsLong);
				regCmn(ButtonType::Cross, "button_batsu_long", layers.ButtonsLong);
				regCmn(ButtonType::Square, "button_shikaku_long", layers.ButtonsLong);
			}
			if (sprGameNcCmn)
			{
				sprites.F2xLongKiseki = nullptr;
				for (auto& spr : sprGameNcCmn->Sprites)
				{
					if (!InBounds(spr.TextureIndex, sprGameNcCmn->TexSet.Textures)) continue;
					if (spr.Name == "GAM_CMN_KISEKI_LONG_ALL" || spr.Name == "KISEKI_LONG_ALL")
					{
						sprites.F2xLongKiseki = &spr;
						break;
					}
				}
			}
			// 2. Apply New Classics aet_gam_extra on top when mounted (adds Rush, Link, Chance Gauge, Switch nsw_*, KISEKI02..07)
			if (aetGameNC && !aetGameNC->GetScenes().empty())
			{
				collectHandVideos(*aetGameNC);
				const auto& res = aetGameNC->GetScenes()[0]->Resolution;
				ncExtraScale = (res.x > 0) ? (1920.0f / static_cast<f32>(res.x)) : 1.5f;
				auto findNc = [&](std::string_view nm) -> std::shared_ptr<Aet::Layer> {
					auto ly = findL(*aetGameNC, nm);
					if (ly) ncExtraLayers.insert(ly.get());
					return ly;
				};
				auto reg = [&](ButtonType b, std::string_view nm, auto& arr) {
					if (auto ly = findNc(nm)) arr[static_cast<size_t>(b)] = ly;
				};
				const bool isSw = (activeIconStyle == PortableDsc::NoteIconStyle::SwitchABXY);
				const bool isArr = (activeIconStyle == PortableDsc::NoteIconStyle::Arrows ||
					activeIconStyle == PortableDsc::NoteIconStyle::ArrowsColor);
				const bool isArrColor = (activeIconStyle == PortableDsc::NoteIconStyle::ArrowsColor);
				const std::string platPrefix = (isSw || isArrColor) ? "nsw_" : "";
				const std::string arrowSuffix = isArr ? "_01" : "";
				auto regPlat = [&](ButtonType b, std::string_view nm, auto& arr) {
					if (!platPrefix.empty())
					{
						if (auto ly = findNc(platPrefix + std::string(nm)))
						{
							arr[static_cast<size_t>(b)] = ly;
							return;
						}
					}
					if (auto ly = findNc(nm)) arr[static_cast<size_t>(b)] = ly;
				};
				auto regArrowable = [&](ButtonType b, std::string_view nm, auto& arr) {
					if (!arrowSuffix.empty())
					{
						if (!platPrefix.empty())
						{
							if (auto ly = findNc(platPrefix + std::string(nm) + arrowSuffix))
							{
								arr[static_cast<size_t>(b)] = ly;
								return;
							}
						}
						if (auto ly = findNc(std::string(nm) + arrowSuffix))
						{
							arr[static_cast<size_t>(b)] = ly;
							return;
						}
					}
					regPlat(b, nm, arr);
				};
				reg(ButtonType::Star, "target_touch", layers.Targets);
				reg(ButtonType::Star, "button_touch", layers.Buttons);
				reg(ButtonType::Star, "target_touch_ch", layers.TargetsChance);
				reg(ButtonType::Star, "button_touch_ch", layers.ButtonsChance);
				layers.TargetChanceStarMiss = findNc("target_touch_ch_miss");
				layers.ButtonChanceStarMiss = findNc("button_touch_ch_miss");
				reg(ButtonType::Star, "target_touch_w", layers.TargetsDouble);
				reg(ButtonType::Star, "button_touch_w", layers.ButtonsDouble);
				reg(ButtonType::Star, "target_touch_long", layers.TargetsLong);
				reg(ButtonType::Star, "button_touch_long", layers.ButtonsLong);
				reg(ButtonType::Star, "target_link", layers.TargetsLink);
				reg(ButtonType::Star, "button_link", layers.ButtonsLink);
				reg(ButtonType::Star, "target_touch_bal", layers.TargetsRush);
				reg(ButtonType::Star, "button_touch_bal", layers.ButtonsRush);
				regPlat(ButtonType::Triangle, "target_up_w", layers.TargetsDouble);
				regPlat(ButtonType::Circle, "target_right_w", layers.TargetsDouble);
				regPlat(ButtonType::Cross, "target_down_w", layers.TargetsDouble);
				regPlat(ButtonType::Square, "target_left_w", layers.TargetsDouble);
				regPlat(ButtonType::Triangle, "button_up_w", layers.ButtonsDouble);
				regPlat(ButtonType::Circle, "button_right_w", layers.ButtonsDouble);
				regPlat(ButtonType::Cross, "button_down_w", layers.ButtonsDouble);
				regPlat(ButtonType::Square, "button_left_w", layers.ButtonsDouble);
				regArrowable(ButtonType::Triangle, "target_sankaku_long", layers.TargetsLong);
				regArrowable(ButtonType::Circle, "target_maru_long", layers.TargetsLong);
				regArrowable(ButtonType::Cross, "target_batsu_long", layers.TargetsLong);
				regArrowable(ButtonType::Square, "target_shikaku_long", layers.TargetsLong);
				regArrowable(ButtonType::Triangle, "button_sankaku_long", layers.ButtonsLong);
				regArrowable(ButtonType::Circle, "button_maru_long", layers.ButtonsLong);
				regArrowable(ButtonType::Cross, "button_batsu_long", layers.ButtonsLong);
				regArrowable(ButtonType::Square, "button_shikaku_long", layers.ButtonsLong);
				regArrowable(ButtonType::Triangle, "target_sankaku_bal", layers.TargetsRush);
				regArrowable(ButtonType::Circle, "target_maru_bal", layers.TargetsRush);
				regArrowable(ButtonType::Cross, "target_batsu_bal", layers.TargetsRush);
				regArrowable(ButtonType::Square, "target_shikaku_bal", layers.TargetsRush);
				regArrowable(ButtonType::Triangle, "button_sankaku_bal", layers.ButtonsRush);
				regArrowable(ButtonType::Circle, "button_maru_bal", layers.ButtonsRush);
				regArrowable(ButtonType::Cross, "button_batsu_bal", layers.ButtonsRush);
				regArrowable(ButtonType::Square, "button_shikaku_bal", layers.ButtonsRush);
				layers.NcBalloonEff = findNc("target_balloon_eff");
				layers.NcBalHitEff = findNc("bal_hit_eff");
				layers.NcChanceFrameTop = findNc("chance_frame_top");
				layers.NcChanceFrameBottom = findNc("chance_frame_bottom");
				layers.NcChanceStartTxt = findNc("chance_start_txt");
				layers.NcChanceSuccessTxt = findNc("chance_result_success_txt");
				layers.NcChanceEndTxt = findNc("chance_end_txt");
				for (size_t g = 0; g < 16; ++g)
				{
					char gn[32];
					std::snprintf(gn, sizeof(gn), "gauge_ch%02zu", g);
					layers.NcChanceGauge[g] = findNc(gn);
				}
			}
			if (sprGameNC)
			{
				auto findNcSpr = [&](std::string_view suffix) -> Spr* {
					for (auto& spr : sprGameNC->Sprites)
					{
						if (!InBounds(spr.TextureIndex, sprGameNC->TexSet.Textures)) continue;
						if (spr.Name == suffix ||
							(spr.Name.size() >= suffix.size() &&
							 spr.Name.compare(spr.Name.size() - suffix.size(), suffix.size(), suffix) == 0))
							return &spr;
					}
					return nullptr;
				};
				// Matches nc-main/src/game/target.cpp KisekiSprites order:
				// 0=Green (KISEKI02), 1=Pink (KISEKI05), 2=Blue (KISEKI04),
				// 3=Red (KISEKI03), 4=Yellow (KISEKI06), 5=Orange (KISEKI07)
				sprites.NcLongKiseki[0] = findNcSpr("KISEKI02");
				sprites.NcLongKiseki[1] = findNcSpr("KISEKI05");
				sprites.NcLongKiseki[2] = findNcSpr("KISEKI04");
				sprites.NcLongKiseki[3] = findNcSpr("KISEKI03");
				sprites.NcLongKiseki[4] = findNcSpr("KISEKI06");
				sprites.NcLongKiseki[5] = findNcSpr("KISEKI07");
				sprites.NcLinkLineNormal = findNcSpr("LINK_LINE_01");
				sprites.NcLinkLineGlow = findNcSpr("LINK_LINE_02");
				const bool isSw = (activeIconStyle == PortableDsc::NoteIconStyle::SwitchABXY);
				const bool isArr = (activeIconStyle == PortableDsc::NoteIconStyle::Arrows || activeIconStyle == PortableDsc::NoteIconStyle::ArrowsColor);
				const bool isArrColor = (activeIconStyle == PortableDsc::NoteIconStyle::ArrowsColor);
				auto pickBal = [&](std::string_view primary, std::string_view fb) -> Spr* {
					if (Spr* s = findNcSpr(primary)) return s;
					return findNcSpr(fb);
				};
				sprites.NcBalloonNote[0] = isSw ? findNcSpr("BUTTON_XBTN") : (isArrColor ? pickBal("NSW_BUTTON_UP", "PS_BUTTON_UP") : (isArr ? findNcSpr("PS_BUTTON_UP") : findNcSpr("FT_BUTTON_SANKAKU")));
				sprites.NcBalloonNote[1] = isSw ? findNcSpr("BUTTON_YBTN") : (isArrColor ? pickBal("NSW_BUTTON_LEFT", "PS_BUTTON_LEFT") : (isArr ? findNcSpr("PS_BUTTON_LEFT") : findNcSpr("FT_BUTTON_SHIKAKU")));
				sprites.NcBalloonNote[2] = isSw ? findNcSpr("BUTTON_BBTN") : (isArrColor ? pickBal("NSW_BUTTON_DOWN", "PS_BUTTON_DOWN") : (isArr ? findNcSpr("PS_BUTTON_DOWN") : findNcSpr("FT_BUTTON_BATSU")));
				sprites.NcBalloonNote[3] = isSw ? findNcSpr("BUTTON_ABTN") : (isArr ? findNcSpr("PS_BUTTON_RIGHT") : findNcSpr("FT_BUTTON_MARU"));
				sprites.NcBalloonNote[4] = findNcSpr("N_BUTTON_TOUCH");
			}
			if (aetGameNcTz && !aetGameNcTz->GetScenes().empty())
			{
				const size_t tzScene = (aetGameNcTz->GetScenes().size() > 3) ? 3 : 0;
				layers.NcTzBonusZone = findL(*aetGameNcTz, "bonus_zone", tzScene);
				layers.NcTzStartTxt = findL(*aetGameNcTz, "bonus_start_txt", tzScene);
				layers.NcTzCompleteTxt = findL(*aetGameNcTz, "bonus_complete_txt", tzScene);
				layers.NcTzEndTxt = findL(*aetGameNcTz, "bonus_end_txt", tzScene);
				if (!layers.NcTzBonusZone && tzScene != 0)
				{
					layers.NcTzBonusZone = findL(*aetGameNcTz, "bonus_zone", 0);
					layers.NcTzStartTxt = findL(*aetGameNcTz, "bonus_start_txt", 0);
					layers.NcTzCompleteTxt = findL(*aetGameNcTz, "bonus_complete_txt", 0);
					layers.NcTzEndTxt = findL(*aetGameNcTz, "bonus_end_txt", 0);
				}
			}
			if (sprGameNcTz)
			{
				auto findTzSpr = [&](std::string_view nm) -> Spr* {
					for (auto& spr : sprGameNcTz->Sprites)
					{
						if (!InBounds(spr.TextureIndex, sprGameNcTz->TexSet.Textures)) continue;
						if (spr.Name == nm ||
							(spr.Name.size() >= nm.size() &&
							 spr.Name.compare(spr.Name.size() - nm.size(), nm.size(), nm) == 0))
							return &spr;
					}
					return nullptr;
				};
				sprites.NcTzNumFT = findTzSpr("NUM33X42");
				sprites.NcTzNumMM = findTzSpr("NUM37X41");
				sprites.NcTzNumF = findTzSpr("NUM60X64");
			}
			if (aetSelPvNc && !aetSelPvNc->GetScenes().empty())
			{
				layers.NcSelStyleWin = findL(*aetSelPvNc, "ps4_game_style_win");
				layers.NcSelStyleTxtEn = findL(*aetSelPvNc, "ps4_game_style_txt_en");
				layers.NcSelStyleTxtJp = findL(*aetSelPvNc, "ps4_game_style_txt_jp");
				layers.NcSelStyleNamesEn[0] = findL(*aetSelPvNc, "ps4_game_style_arcade_en");
				layers.NcSelStyleNamesEn[1] = findL(*aetSelPvNc, "ps4_game_style_console_en");
				layers.NcSelStyleNamesEn[2] = findL(*aetSelPvNc, "ps4_game_style_mixed_en");
				layers.NcSelStyleNamesJp[0] = findL(*aetSelPvNc, "ps4_game_style_arcade_jp");
				layers.NcSelStyleNamesJp[1] = findL(*aetSelPvNc, "ps4_game_style_console_jp");
				layers.NcSelStyleNamesJp[2] = findL(*aetSelPvNc, "ps4_game_style_mixed_jp");
			}
			if (sprSelPvNc)
			{
				auto findSelSpr = [&](std::string_view suffix) -> Spr* {
					for (auto& spr : sprSelPvNc->Sprites)
					{
						if (!InBounds(spr.TextureIndex, sprSelPvNc->TexSet.Textures)) continue;
						if (spr.Name == suffix ||
							(spr.Name.size() >= suffix.size() &&
							 spr.Name.compare(spr.Name.size() - suffix.size(), suffix.size(), suffix) == 0))
							return &spr;
					}
					return nullptr;
				};
				sprites.NcSelKeyIconPc = findSelSpr("KEYICON_GP_FT_PC");
				sprites.NcSelKeyIconPs = findSelSpr("KEYICON_GP_FT_PS");
				sprites.NcSelKeyIconXb = findSelSpr("KEYICON_GP_FT_XB");
			}
		}

		void ApplyIconStyle(PortableDsc::NoteIconStyle style) const
		{
			if (hasAppliedIconStyle && activeIconStyle == style)
				return;
			activeIconStyle = style;
			hasAppliedIconStyle = true;
			const size_t idx = std::min<size_t>(static_cast<size_t>(style), 3);
			const auto& src = layers.IconSets[idx];
			const auto& mixSrc = mixCommon.aetLoaded ? mixCommon.layers.IconSets[idx] : src;
			const auto& arrFallback = (idx == 3) ? layers.IconSets[2] : layers.IconSets[0];
			const auto& fallback = layers.IconSets[0];
			static constexpr std::array<ButtonType, 4> kFace = {
				ButtonType::Triangle, ButtonType::Square, ButtonType::Cross, ButtonType::Circle
			};
			for (size_t i = 0; i < 4; ++i)
			{
				const size_t b = static_cast<size_t>(kFace[i]);
				auto pick = [&](const auto& a, const auto& m, const auto& afb, const auto& fb) { return a ? a : (m ? m : (afb ? afb : fb)); };
				layers.Targets[b] = pick(src.Targets[i], mixSrc.Targets[i], arrFallback.Targets[i], fallback.Targets[i]);
				layers.TargetsSync[b] = pick(src.TargetsSync[i], mixSrc.TargetsSync[i], arrFallback.TargetsSync[i], fallback.TargetsSync[i]);
				layers.TargetsHold[b] = pick(src.TargetsHold[i], mixSrc.TargetsHold[i], arrFallback.TargetsHold[i], fallback.TargetsHold[i]);
				layers.TargetsSyncHold[b] = pick(src.TargetsSyncHold[i], mixSrc.TargetsSyncHold[i], arrFallback.TargetsSyncHold[i], fallback.TargetsSyncHold[i]);
				layers.TargetsChance[b] = pick(src.TargetsChance[i], mixSrc.TargetsChance[i], arrFallback.TargetsChance[i], fallback.TargetsChance[i]);
				layers.TargetsChanceHold[b] = pick(src.TargetsChanceHold[i], mixSrc.TargetsChanceHold[i], arrFallback.TargetsChanceHold[i], fallback.TargetsChanceHold[i]);
				layers.TargetsChanceSync[b] = pick(src.TargetsChanceSync[i], mixSrc.TargetsChanceSync[i], arrFallback.TargetsChanceSync[i], fallback.TargetsChanceSync[i]);
				layers.TargetsChanceSyncHold[b] = pick(src.TargetsChanceSyncHold[i], mixSrc.TargetsChanceSyncHold[i], arrFallback.TargetsChanceSyncHold[i], fallback.TargetsChanceSyncHold[i]);
				layers.Buttons[b] = pick(src.Buttons[i], mixSrc.Buttons[i], arrFallback.Buttons[i], fallback.Buttons[i]);
				layers.ButtonsSync[b] = pick(src.ButtonsSync[i], mixSrc.ButtonsSync[i], arrFallback.ButtonsSync[i], fallback.ButtonsSync[i]);
				layers.ButtonShadowsBlack[b] = pick(src.ButtonShadowsBlack[i], mixSrc.ButtonShadowsBlack[i], arrFallback.ButtonShadowsBlack[i], fallback.ButtonShadowsBlack[i]);
				layers.ButtonShadowsWhite[b] = pick(src.ButtonShadowsWhite[i], mixSrc.ButtonShadowsWhite[i], arrFallback.ButtonShadowsWhite[i], fallback.ButtonShadowsWhite[i]);
				layers.TouchPads[i] = pick(src.TouchPads[i], mixSrc.TouchPads[i], arrFallback.TouchPads[i], fallback.TouchPads[i]);
				if (Spr* si = sprites.SyncInfoHoldButtonIconsByStyle[idx][i])
					sprites.SyncInfoHoldButtonIcons[b] = si;
				else if (idx == 3 && sprites.SyncInfoHoldButtonIconsByStyle[2][i])
					sprites.SyncInfoHoldButtonIcons[b] = sprites.SyncInfoHoldButtonIconsByStyle[2][i];
				else if (Spr* fbSi = sprites.SyncInfoHoldButtonIconsByStyle[0][i])
					sprites.SyncInfoHoldButtonIcons[b] = fbSi;
			}
			ApplyNcLayers();
		}

		static std::unique_ptr<SprSet> LoadSprSetAuto(const std::string& farcPath)
		{
			if (farcPath.empty() || !IO::File::Exists(farcPath))
				return nullptr;
			if (auto farc = IO::FArc::Open(farcPath))
			{
				const std::string stem = PortableDsc::PathToUtf8(PortableDsc::PathFromUtf8(farcPath).stem());
				std::string fallbackBin;
				for (const auto& entry : farc->GetEntries())
				{
					if (entry.Name.size() < 4 || entry.Name.compare(entry.Name.size() - 4, 4, ".bin") != 0)
						continue;
					if (entry.Name == stem + ".bin")
						return IO::File::Load<SprSet>(farcPath + "<" + entry.Name + ">");
					if (fallbackBin.empty())
						fallbackBin = entry.Name;
				}
				if (!fallbackBin.empty())
					return IO::File::Load<SprSet>(farcPath + "<" + fallbackBin + ">");
			}
			return nullptr;
		}

		static std::string_view StripKnownSprPrefix(std::string_view name)
		{
			static constexpr std::string_view kPrefixes[] = {
				"NSWGAM_SONGSELECTOR_", "NSWGAM_CMNBG_", "NSWGAM_OPTION_", "NSWGAM_CUSTOM_",
				"NSWGAM_RESULT_", "NSWGAM_GAME_", "NSWGAM_MENU_", "NSWGAM_CMN_", "NSWGAM_ADV_",
				"PS4_OPTION_", "PS4_RESULT_", "PS4_GAME_", "PS4_MENU_", "PS4_CMN_", "PS4_ADV_",
				"GAM_CMNMIX_", "GAM_CMN_", "GAM_EXTRA_", "NCGAM_TZ_", "SEL_PV_NC_"
			};
			for (std::string_view p : kPrefixes)
			{
				if (name.size() > p.size() && name.substr(0, p.size()) == p)
					return name.substr(p.size());
			}
			return name;
		}

		static bool IsGameplayNoteSpriteCore(std::string_view core)
		{
			auto starts = [&](std::string_view p) {
				return core.size() >= p.size() && core.compare(0, p.size(), p) == 0;
			};
			return starts("TARGET_") || starts("TGT_") || starts("EFF_TARGET") ||
				starts("BUTTON_") || starts("BTN_") ||
				starts("SHADOW_") || starts("WHITE_") || starts("HAND_") ||
				starts("KISEKI") || starts("HIT_EFF") || starts("SLIDE_") ||
				starts("TOUCH_") || starts("ARROW_") || starts("HOLD_") ||
				starts("CHANCE_STAR");
		}

		static bool ModSprHasVanillaSizedNotes(const SprSet& modSpr)
		{
			// Vanilla Future Tone / Mega Mix+ note sprites are ~102px (TGT_*) and ~78px (BUTTON_*).
			// HD AET-rescaled mods (like X UI) ship ~132px targets and ~104px buttons scaled down in AET.
			for (const auto& s : modSpr.Sprites)
			{
				const std::string_view core = StripKnownSprPrefix(s.Name);
				if (core == "TGT_SHIKAKU" || core == "TGT_MARU" || core == "TGT_SANKAKU" || core == "TGT_BATSU")
					return s.PixelRegion.z > 1.0f && s.PixelRegion.z <= 115.0f;
				if (core == "BUTTON_SHIKAKU" || core == "BUTTON_MARU" || core == "BUTTON_SANKAKU" || core == "BUTTON_BATSU")
					return s.PixelRegion.z > 1.0f && s.PixelRegion.z <= 90.0f;
			}
			return false;
		}

		static size_t MergeModSprSet(SprSet& base, SprSet& modSpr, std::string_view targetPrefix,
			Render::Renderer2D& renderer, bool appendUnmatched,
			std::string_view extraAliasPrefix = {},
			const std::unordered_set<std::string>* allowedPrefixedNames = nullptr,
			bool notesOnly = false)
		{
			std::unordered_map<std::string, size_t> baseByCore;
			std::unordered_map<std::string, size_t> aliasByFull;
			baseByCore.reserve(base.Sprites.size() + 32);
			for (size_t i = 0; i < base.Sprites.size(); ++i)
			{
				const std::string& nm = base.Sprites[i].Name;
				if (!extraAliasPrefix.empty() && nm.size() > extraAliasPrefix.size() &&
					nm.compare(0, extraAliasPrefix.size(), extraAliasPrefix) == 0)
				{
					aliasByFull[nm] = i;
					continue;
				}
				std::string core(StripKnownSprPrefix(nm));
				baseByCore.emplace(std::move(core), i);
			}

			std::vector<bool> usedTex(modSpr.TexSet.Textures.size(), false);
			struct Action { size_t modIdx; int baseIdx; std::string coreName; };
			std::vector<Action> actions;
			actions.reserve(modSpr.Sprites.size());

			for (size_t i = 0; i < modSpr.Sprites.size(); ++i)
			{
				const auto& ms = modSpr.Sprites[i];
				if (!InBounds(ms.TextureIndex, modSpr.TexSet.Textures))
					continue;
				const auto& tex = modSpr.TexSet.Textures[ms.TextureIndex];
				if (!tex || tex->MipMapsArray.empty() || tex->MipMapsArray[0].empty())
					continue;
				std::string core(StripKnownSprPrefix(ms.Name));
				if (notesOnly && !IsGameplayNoteSpriteCore(core))
					continue;
				if (allowedPrefixedNames != nullptr)
				{
					const std::string fullName = std::string(targetPrefix) + core;
					if (allowedPrefixedNames->count(fullName) == 0)
						continue;
				}
				auto it = baseByCore.find(core);
				if (it != baseByCore.end())
				{
					usedTex[ms.TextureIndex] = true;
					actions.push_back({ i, static_cast<int>(it->second), std::move(core) });
				}
				else if (appendUnmatched)
				{
					usedTex[ms.TextureIndex] = true;
					actions.push_back({ i, -1, std::move(core) });
				}
			}
			if (actions.empty())
				return 0;

			std::vector<i32> texRemap(modSpr.TexSet.Textures.size(), -1);
			for (size_t ti = 0; ti < modSpr.TexSet.Textures.size(); ++ti)
			{
				if (!usedTex[ti] || !modSpr.TexSet.Textures[ti])
					continue;
				renderer.UploadToGPUFreeCPUMemory(*modSpr.TexSet.Textures[ti]);
				texRemap[ti] = static_cast<i32>(base.TexSet.Textures.size());
				base.TexSet.Textures.push_back(modSpr.TexSet.Textures[ti]);
			}

			size_t applied = 0;
			for (const auto& act : actions)
			{
				const auto& ms = modSpr.Sprites[act.modIdx];
				const i32 mappedTex = texRemap[ms.TextureIndex];
				if (mappedTex < 0) continue;
				if (act.baseIdx >= 0)
				{
					auto& dst = base.Sprites[static_cast<size_t>(act.baseIdx)];
					dst.TextureIndex = mappedTex;
					dst.Rotate = ms.Rotate;
					dst.PixelRegion = ms.PixelRegion;
					dst.TexelRegion = ms.TexelRegion;
					dst.Extra = ms.Extra;
				}
				else
				{
					Spr copy = ms;
					copy.Name = std::string(targetPrefix) + act.coreName;
					copy.TextureIndex = mappedTex;
					baseByCore[act.coreName] = base.Sprites.size();
					base.Sprites.push_back(std::move(copy));
				}
				if (!extraAliasPrefix.empty())
				{
					const std::string aliasName = std::string(extraAliasPrefix) + act.coreName;
					auto ait = aliasByFull.find(aliasName);
					if (ait != aliasByFull.end())
					{
						auto& adst = base.Sprites[ait->second];
						adst.TextureIndex = mappedTex;
						adst.Rotate = ms.Rotate;
						adst.PixelRegion = ms.PixelRegion;
						adst.TexelRegion = ms.TexelRegion;
						adst.Extra = ms.Extra;
					}
					else
					{
						Spr aliasCopy = ms;
						aliasCopy.Name = aliasName;
						aliasCopy.TextureIndex = mappedTex;
						aliasByFull[aliasName] = base.Sprites.size();
						base.Sprites.push_back(std::move(aliasCopy));
					}
				}
				++applied;
			}
			return applied;
		}

		static std::vector<std::string> DeduplicateModRootsInPriorityOrder(const std::vector<std::string>& rawRoots)
		{
			namespace fs = std::filesystem;
			std::vector<std::string> uniqueRoots;
			std::vector<fs::path> canonicalBases;
			std::error_code ec;
			for (const auto& r : rawRoots)
			{
				if (r.empty() || PortableDsc::IsModDisabledByConfig(r) || PortableDsc::IsBaseGameRomRoot(r))
					continue;
				fs::path p = PortableDsc::PathFromUtf8(r);
				if (!fs::is_directory(p, ec))
					continue;
				std::string leaf = PortableDsc::PathToUtf8(p.filename());
				for (char& c : leaf) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
				fs::path baseKey = (leaf == "rom" && !p.parent_path().empty()) ? p.parent_path() : p;
				fs::path canon = fs::weakly_canonical(baseKey, ec);
				if (ec || canon.empty()) canon = baseKey.lexically_normal();
				bool dup = false;
				for (const auto& ex : canonicalBases)
				{
					std::error_code eqEc;
					if (ex == canon || (fs::equivalent(ex, canon, eqEc) && !eqEc))
					{
						dup = true;
						break;
					}
				}
				if (dup) continue;
				canonicalBases.push_back(canon);
				uniqueRoots.push_back(r);
			}
			return uniqueRoots;
		}

		template <typename Bundle>
		static void MergeCommonBundleAet(Bundle& dst, const Bundle& src)
		{
			auto copyIf = [](auto& d, const auto& s) { if (s) d = s; };
			auto copyArr = [&](auto& dArr, const auto& sArr) {
				for (size_t i = 0; i < dArr.size(); ++i)
					if (sArr[i]) dArr[i] = sArr[i];
			};
			auto& dl = dst.layers;
			const auto& sl = src.layers;
			copyIf(dl.FrameUpFT, sl.FrameUpFT); copyIf(dl.FrameUpT, sl.FrameUpT); copyIf(dl.FrameUpF, sl.FrameUpF);
			copyIf(dl.FrameBottomFT, sl.FrameBottomFT); copyIf(dl.FrameBottomT, sl.FrameBottomT); copyIf(dl.FrameBottomF, sl.FrameBottomF);
			copyIf(dl.FrameUpDangerFT, sl.FrameUpDangerFT); copyIf(dl.FrameBottomDangerFT, sl.FrameBottomDangerFT);
			// When a UI mod ships its own full HUD frames (e.g. X UI), honor intentionally omitted
			// base HUD backdrop layers (such as life_gauge or song_energy_base_*) so old FT bars
			// never bleed through behind the mod's custom frame_up_ft / frame_bottom_ft layout.
			const bool hasCustomHudFrames = (sl.FrameUpFT != nullptr || sl.FrameBottomFT != nullptr);
			auto copyHud = [&](auto& d, const auto& s) {
				if (hasCustomHudFrames) d = s;
				else if (s) d = s;
			};
			copyHud(dl.LifeGauge, sl.LifeGauge); copyHud(dl.LifeGaugeFull, sl.LifeGaugeFull); copyHud(dl.LifeGaugeInsurance, sl.LifeGaugeInsurance);
			copyIf(dl.LifeGaugeStartL, sl.LifeGaugeStartL); copyIf(dl.LifeGaugeEndR, sl.LifeGaugeEndR);
			copyIf(dl.LifeSafeText, sl.LifeSafeText); copyIf(dl.LifeSafeNum10, sl.LifeSafeNum10); copyIf(dl.LifeSafeNum01, sl.LifeSafeNum01);
			copyIf(dl.LifeBonus, sl.LifeBonus); copyIf(dl.LifeBonusNum3, sl.LifeBonusNum3); copyIf(dl.LifeBonusNum2, sl.LifeBonusNum2); copyIf(dl.LifeBonusNum1, sl.LifeBonusNum1);
			copyHud(dl.SongEnergyBase, sl.SongEnergyBase); copyHud(dl.SongEnergyBaseReach, sl.SongEnergyBaseReach);
			copyHud(dl.SongEnergyBaseFT, sl.SongEnergyBaseFT); copyHud(dl.SongEnergyBaseReachFT, sl.SongEnergyBaseReachFT);
			copyHud(dl.SongEnergyBaseF, sl.SongEnergyBaseF); copyHud(dl.SongEnergyBaseReachF, sl.SongEnergyBaseReachF);
			copyHud(dl.SongEnergyNormal, sl.SongEnergyNormal); copyHud(dl.SongEnergyEffNormal, sl.SongEnergyEffNormal);
			copyHud(dl.SongEnergyReach, sl.SongEnergyReach); copyHud(dl.SongEnergyEffReach, sl.SongEnergyEffReach);
			copyHud(dl.SongEnergyEdgeLine, sl.SongEnergyEdgeLine); copyHud(dl.SongEnergyEdgeLine02, sl.SongEnergyEdgeLine02);
			copyHud(dl.SongEnergyFull, sl.SongEnergyFull); copyHud(dl.SongEnergyNotClear, sl.SongEnergyNotClear); copyHud(dl.SongEnergyNotClearText, sl.SongEnergyNotClearText);
			copyHud(dl.SongEnergyBorder, sl.SongEnergyBorder); copyHud(dl.SongEnergyBorderGreat, sl.SongEnergyBorderGreat); copyHud(dl.SongEnergyBorderExcellent, sl.SongEnergyBorderExcellent);
			copyHud(dl.SongEnergyClearText, sl.SongEnergyClearText); copyHud(dl.SongIconLoop, sl.SongIconLoop);
			copyIf(dl.LevelInfoEasy, sl.LevelInfoEasy); copyIf(dl.LevelInfoNormal, sl.LevelInfoNormal); copyIf(dl.LevelInfoHard, sl.LevelInfoHard);
			copyIf(dl.LevelInfoExtreme, sl.LevelInfoExtreme); copyIf(dl.LevelInfoExExtreme, sl.LevelInfoExExtreme);
			copyIf(dl.SongTitle, sl.SongTitle); copyIf(dl.SongLyric, sl.SongLyric);
			copyIf(dl.OptionInfoBase, sl.OptionInfoBase); copyIf(dl.OptionInfoHiddenA, sl.OptionInfoHiddenA);
			copyIf(dl.OptionInfoHispeedA, sl.OptionInfoHispeedA); copyIf(dl.OptionInfoSuddenA, sl.OptionInfoSuddenA);
			copyIf(dl.SuccessInfo, sl.SuccessInfo); copyIf(dl.FailedInfo, sl.FailedInfo);
			copyIf(dl.SyncInfoSingle, sl.SyncInfoSingle); copyIf(dl.SyncInfoDouble, sl.SyncInfoDouble); copyIf(dl.SyncInfoDoubleAdd, sl.SyncInfoDoubleAdd);
			copyIf(dl.SyncInfoTriple, sl.SyncInfoTriple); copyIf(dl.SyncInfoTripleAdd, sl.SyncInfoTripleAdd);
			copyIf(dl.SyncInfoQuadruple, sl.SyncInfoQuadruple); copyIf(dl.SyncInfoQuadrupleAdd, sl.SyncInfoQuadrupleAdd); copyIf(dl.SyncInfoMaxAdd, sl.SyncInfoMaxAdd);
			copyIf(dl.TargetAppearEffect, sl.TargetAppearEffect);
			// If a mod defines digit placeholder slots, replace the full array so mixed-slot AETs
			// (e.g. 4-slot Mix vs 7-slot PS4) never leave stale overlapping digits from the base AET.
			auto copyDigitArr = [&](auto& dArr, const auto& sArr) {
				bool anySrc = false;
				for (const auto& x : sArr) if (x) { anySrc = true; break; }
				if (!anySrc) return;
				if (hasCustomHudFrames)
					dArr = sArr;
				else
					copyArr(dArr, sArr);
			};
			copyDigitArr(dl.ScoreDigits, sl.ScoreDigits); copyDigitArr(dl.EnergyDigits, sl.EnergyDigits);
			copyArr(dl.HitEffects, sl.HitEffects); copyArr(dl.HitEffectsSlideL, sl.HitEffectsSlideL); copyArr(dl.HitEffectsSlideR, sl.HitEffectsSlideR);
			copyArr(dl.HitEffectsChainL, sl.HitEffectsChainL); copyArr(dl.HitEffectsChainR, sl.HitEffectsChainR);
			copyArr(dl.ValueTextCool, sl.ValueTextCool); copyArr(dl.ValueTextFine, sl.ValueTextFine);
			copyArr(dl.ValueTextSad, sl.ValueTextSad); copyArr(dl.ValueTextSafe, sl.ValueTextSafe); copyArr(dl.ValueTextWorst, sl.ValueTextWorst);
			copyArr(dl.ValueTextWrong, sl.ValueTextWrong); copyArr(dl.ValueTextAlmost, sl.ValueTextAlmost);
			copyArr(dl.ComboCoolEarly, sl.ComboCoolEarly); copyArr(dl.ComboCoolJust, sl.ComboCoolJust); copyArr(dl.ComboCoolLate, sl.ComboCoolLate);
			copyArr(dl.ComboFineEarly, sl.ComboFineEarly); copyArr(dl.ComboFineLate, sl.ComboFineLate);
			copyIf(dl.MaxSlidePointOdd, sl.MaxSlidePointOdd); copyIf(dl.MaxSlidePointEven, sl.MaxSlidePointEven);
			copyIf(dl.ChancePointOdd, sl.ChancePointOdd); copyIf(dl.ChancePointEven, sl.ChancePointEven);
			copyArr(dl.MaxSlideNumbers, sl.MaxSlideNumbers);
			copyArr(dl.Targets, sl.Targets); copyArr(dl.TargetsHit, sl.TargetsHit); copyArr(dl.TargetsFrag, sl.TargetsFrag); copyArr(dl.TargetsFragHit, sl.TargetsFragHit);
			copyArr(dl.TargetsSync, sl.TargetsSync); copyArr(dl.TargetsFragSync, sl.TargetsFragSync); copyArr(dl.TargetsHold, sl.TargetsHold); copyArr(dl.TargetsSyncHold, sl.TargetsSyncHold);
			copyArr(dl.TargetsChance, sl.TargetsChance); copyArr(dl.TargetsChanceHold, sl.TargetsChanceHold); copyArr(dl.TargetsChanceSync, sl.TargetsChanceSync); copyArr(dl.TargetsChanceSyncHold, sl.TargetsChanceSyncHold);
			copyArr(dl.TargetsDouble, sl.TargetsDouble); copyArr(dl.TargetsLong, sl.TargetsLong); copyArr(dl.TargetsLink, sl.TargetsLink); copyArr(dl.TargetsRush, sl.TargetsRush);
			copyArr(dl.Buttons, sl.Buttons); copyArr(dl.ButtonsFrag, sl.ButtonsFrag); copyArr(dl.ButtonsSync, sl.ButtonsSync); copyArr(dl.ButtonsFragSync, sl.ButtonsFragSync);
			copyArr(dl.ButtonsChance, sl.ButtonsChance); copyArr(dl.ButtonsDouble, sl.ButtonsDouble); copyArr(dl.ButtonsLong, sl.ButtonsLong); copyArr(dl.ButtonsLink, sl.ButtonsLink); copyArr(dl.ButtonsRush, sl.ButtonsRush);
			copyArr(dl.ButtonShadowsBlack, sl.ButtonShadowsBlack); copyArr(dl.ButtonShadowsBlackFrag, sl.ButtonShadowsBlackFrag);
			copyArr(dl.ButtonShadowsWhite, sl.ButtonShadowsWhite); copyArr(dl.ButtonShadowsWhiteFrag, sl.ButtonShadowsWhiteFrag);
			copyArr(dl.TouchPads, sl.TouchPads);
			copyIf(dl.TapEffect, sl.TapEffect);
			for (size_t s = 0; s < 4; ++s)
			{
				copyArr(dl.IconSets[s].Targets, sl.IconSets[s].Targets);
				copyArr(dl.IconSets[s].TargetsSync, sl.IconSets[s].TargetsSync);
				copyArr(dl.IconSets[s].TargetsHold, sl.IconSets[s].TargetsHold);
				copyArr(dl.IconSets[s].TargetsSyncHold, sl.IconSets[s].TargetsSyncHold);
				copyArr(dl.IconSets[s].TargetsChance, sl.IconSets[s].TargetsChance);
				copyArr(dl.IconSets[s].TargetsChanceHold, sl.IconSets[s].TargetsChanceHold);
				copyArr(dl.IconSets[s].TargetsChanceSync, sl.IconSets[s].TargetsChanceSync);
				copyArr(dl.IconSets[s].TargetsChanceSyncHold, sl.IconSets[s].TargetsChanceSyncHold);
				copyArr(dl.IconSets[s].Buttons, sl.IconSets[s].Buttons);
				copyArr(dl.IconSets[s].ButtonsSync, sl.IconSets[s].ButtonsSync);
				copyArr(dl.IconSets[s].ButtonShadowsBlack, sl.IconSets[s].ButtonShadowsBlack);
				copyArr(dl.IconSets[s].ButtonShadowsWhite, sl.IconSets[s].ButtonShadowsWhite);
				copyArr(dl.IconSets[s].TouchPads, sl.IconSets[s].TouchPads);
			}
			copyIf(dst.videos.TargetHand, src.videos.TargetHand);
			copyArr(dst.videos.ComboNumberDigitPlaceholders, src.videos.ComboNumberDigitPlaceholders);
			copyArr(dst.videos.SyncInfoButtonIconPlaceholders, src.videos.SyncInfoButtonIconPlaceholders);
			copyArr(dst.videos.SyncInfoScoreDigitPlaceholders, src.videos.SyncInfoScoreDigitPlaceholders);
			copyArr(dst.videos.ChancePointDigitPlaceholders, src.videos.ChancePointDigitPlaceholders);
			if (sl.SyncInfoQuadruple != nullptr)
			{
				dst.markers.SyncHoldInfo.LoopStart = src.markers.SyncHoldInfo.LoopStart;
				dst.markers.SyncHoldInfo.LoopEnd = src.markers.SyncHoldInfo.LoopEnd;
				dst.markers.SyncHoldInfo.ChargeEnd = src.markers.SyncHoldInfo.ChargeEnd;
			}
			if (sl.SyncInfoQuadrupleAdd != nullptr)
				dst.markers.SyncHoldInfo.LoopStartAdd = src.markers.SyncHoldInfo.LoopStartAdd;
			if (sl.SyncInfoMaxAdd != nullptr)
			{
				dst.markers.SyncHoldInfo.MaxLoopStart = src.markers.SyncHoldInfo.MaxLoopStart;
				dst.markers.SyncHoldInfo.MaxChargeEnd = src.markers.SyncHoldInfo.MaxChargeEnd;
				dst.markers.SyncHoldInfo.MaxLoopEnd = src.markers.SyncHoldInfo.MaxLoopEnd;
			}
		}

		template <typename Bundle>
		static void CopyNoteAetLayers(Bundle& dst, const Bundle& src)
		{
			auto copyIf = [](auto& d, const auto& s) { if (s) d = s; };
			auto copyArr = [&](auto& dArr, const auto& sArr) {
				for (size_t i = 0; i < dArr.size(); ++i)
					if (sArr[i]) dArr[i] = sArr[i];
			};
			auto& dl = dst.layers;
			const auto& sl = src.layers;
			copyIf(dl.TargetAppearEffect, sl.TargetAppearEffect);
			copyArr(dl.Targets, sl.Targets); copyArr(dl.TargetsHit, sl.TargetsHit); copyArr(dl.TargetsFrag, sl.TargetsFrag); copyArr(dl.TargetsFragHit, sl.TargetsFragHit);
			copyArr(dl.TargetsSync, sl.TargetsSync); copyArr(dl.TargetsFragSync, sl.TargetsFragSync); copyArr(dl.TargetsHold, sl.TargetsHold); copyArr(dl.TargetsSyncHold, sl.TargetsSyncHold);
			copyArr(dl.TargetsChance, sl.TargetsChance); copyArr(dl.TargetsChanceHold, sl.TargetsChanceHold); copyArr(dl.TargetsChanceSync, sl.TargetsChanceSync); copyArr(dl.TargetsChanceSyncHold, sl.TargetsChanceSyncHold);
			copyArr(dl.TargetsDouble, sl.TargetsDouble); copyArr(dl.TargetsLong, sl.TargetsLong); copyArr(dl.TargetsLink, sl.TargetsLink); copyArr(dl.TargetsRush, sl.TargetsRush);
			copyArr(dl.Buttons, sl.Buttons); copyArr(dl.ButtonsFrag, sl.ButtonsFrag); copyArr(dl.ButtonsSync, sl.ButtonsSync); copyArr(dl.ButtonsFragSync, sl.ButtonsFragSync);
			copyArr(dl.ButtonsChance, sl.ButtonsChance); copyArr(dl.ButtonsDouble, sl.ButtonsDouble); copyArr(dl.ButtonsLong, sl.ButtonsLong); copyArr(dl.ButtonsLink, sl.ButtonsLink); copyArr(dl.ButtonsRush, sl.ButtonsRush);
			copyArr(dl.ButtonShadowsBlack, sl.ButtonShadowsBlack); copyArr(dl.ButtonShadowsBlackFrag, sl.ButtonShadowsBlackFrag);
			copyArr(dl.ButtonShadowsWhite, sl.ButtonShadowsWhite); copyArr(dl.ButtonShadowsWhiteFrag, sl.ButtonShadowsWhiteFrag);
			for (size_t s = 0; s < 4; ++s)
			{
				copyArr(dl.IconSets[s].Targets, sl.IconSets[s].Targets);
				copyArr(dl.IconSets[s].TargetsSync, sl.IconSets[s].TargetsSync);
				copyArr(dl.IconSets[s].TargetsHold, sl.IconSets[s].TargetsHold);
				copyArr(dl.IconSets[s].TargetsSyncHold, sl.IconSets[s].TargetsSyncHold);
				copyArr(dl.IconSets[s].TargetsChance, sl.IconSets[s].TargetsChance);
				copyArr(dl.IconSets[s].TargetsChanceHold, sl.IconSets[s].TargetsChanceHold);
				copyArr(dl.IconSets[s].TargetsChanceSync, sl.IconSets[s].TargetsChanceSync);
				copyArr(dl.IconSets[s].TargetsChanceSyncHold, sl.IconSets[s].TargetsChanceSyncHold);
				copyArr(dl.IconSets[s].Buttons, sl.IconSets[s].Buttons);
				copyArr(dl.IconSets[s].ButtonsSync, sl.IconSets[s].ButtonsSync);
				copyArr(dl.IconSets[s].ButtonShadowsBlack, sl.IconSets[s].ButtonShadowsBlack);
				copyArr(dl.IconSets[s].ButtonShadowsWhite, sl.IconSets[s].ButtonShadowsWhite);
			}
			copyIf(dst.videos.TargetHand, src.videos.TargetHand);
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
				const auto found = FindIfOrNull(sprSet.Sprites, [&](const auto& spr) {
					return spr.Name == spriteName || StripKnownSprPrefix(spr.Name) == spriteName;
				});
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
				registerTypeLayer(ButtonType::Star, "target_touch", l.Targets);
				if (!l.Targets[static_cast<size_t>(ButtonType::Star)])
					l.Targets[static_cast<size_t>(ButtonType::Star)] = l.Targets[static_cast<size_t>(ButtonType::SlideR)];
				registerTypeLayer(ButtonType::SlideL, "target_slide18b_l", l.TargetsHit);
				registerTypeLayer(ButtonType::SlideR, "target_slide18b_r", l.TargetsHit);
				l.TargetsHit[static_cast<size_t>(ButtonType::Star)] = l.TargetsHit[static_cast<size_t>(ButtonType::SlideR)];
				registerTypeLayer(ButtonType::SlideL, "target_slide26_l", l.TargetsFrag);
				registerTypeLayer(ButtonType::SlideR, "target_slide26_r", l.TargetsFrag);
				l.TargetsFrag[static_cast<size_t>(ButtonType::Star)] = l.TargetsFrag[static_cast<size_t>(ButtonType::SlideR)];
				registerTypeLayer(ButtonType::SlideL, "target_slide26b_l", l.TargetsFragHit);
				registerTypeLayer(ButtonType::SlideR, "target_slide26b_r", l.TargetsFragHit);
				l.TargetsFragHit[static_cast<size_t>(ButtonType::Star)] = l.TargetsFragHit[static_cast<size_t>(ButtonType::SlideR)];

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
				registerTypeLayer(ButtonType::Star, "target_touch_ch", l.TargetsChance);
				if (!l.TargetsChance[static_cast<size_t>(ButtonType::Star)])
					l.TargetsChance[static_cast<size_t>(ButtonType::Star)] = l.TargetsChance[static_cast<size_t>(ButtonType::SlideR)];

				registerTypeLayer(ButtonType::Triangle, "target_up_w", l.TargetsDouble);
				registerTypeLayer(ButtonType::Circle, "target_right_w", l.TargetsDouble);
				registerTypeLayer(ButtonType::Cross, "target_down_w", l.TargetsDouble);
				registerTypeLayer(ButtonType::Square, "target_left_w", l.TargetsDouble);
				registerTypeLayer(ButtonType::Star, "target_touch_w", l.TargetsDouble);

				registerTypeLayer(ButtonType::Triangle, "target_sankaku_long", l.TargetsLong);
				registerTypeLayer(ButtonType::Circle, "target_maru_long", l.TargetsLong);
				registerTypeLayer(ButtonType::Cross, "target_batsu_long", l.TargetsLong);
				registerTypeLayer(ButtonType::Square, "target_shikaku_long", l.TargetsLong);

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
				registerTypeLayer(ButtonType::Star, "button_touch", l.Buttons);
				if (!l.Buttons[static_cast<size_t>(ButtonType::Star)])
					l.Buttons[static_cast<size_t>(ButtonType::Star)] = l.Buttons[static_cast<size_t>(ButtonType::SlideR)];
				registerTypeLayer(ButtonType::SlideL, "button_slide25_l", l.ButtonsFrag);
				registerTypeLayer(ButtonType::SlideR, "button_slide25_r", l.ButtonsFrag);
				l.ButtonsFrag[static_cast<size_t>(ButtonType::Star)] = l.ButtonsFrag[static_cast<size_t>(ButtonType::SlideR)];

				registerTypeLayer(ButtonType::Star, "button_touch_ch", l.ButtonsChance);

				registerTypeLayer(ButtonType::Triangle, "button_up_w", l.ButtonsDouble);
				registerTypeLayer(ButtonType::Circle, "button_right_w", l.ButtonsDouble);
				registerTypeLayer(ButtonType::Cross, "button_down_w", l.ButtonsDouble);
				registerTypeLayer(ButtonType::Square, "button_left_w", l.ButtonsDouble);
				registerTypeLayer(ButtonType::Star, "button_touch_w", l.ButtonsDouble);

				registerTypeLayer(ButtonType::Triangle, "button_sankaku_long", l.ButtonsLong);
				registerTypeLayer(ButtonType::Circle, "button_maru_long", l.ButtonsLong);
				registerTypeLayer(ButtonType::Cross, "button_batsu_long", l.ButtonsLong);
				registerTypeLayer(ButtonType::Square, "button_shikaku_long", l.ButtonsLong);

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
				l.ButtonShadowsBlack[static_cast<size_t>(ButtonType::Star)] = l.ButtonShadowsBlack[static_cast<size_t>(ButtonType::SlideR)];
				registerTypeLayer(ButtonType::SlideL, "shadow_slide_s25_l", l.ButtonShadowsBlackFrag);
				registerTypeLayer(ButtonType::SlideR, "shadow_slide_s25_r", l.ButtonShadowsBlackFrag);
				l.ButtonShadowsBlackFrag[static_cast<size_t>(ButtonType::Star)] = l.ButtonShadowsBlackFrag[static_cast<size_t>(ButtonType::SlideR)];

				registerTypeLayer(ButtonType::Triangle, "white_sankaku", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Square, "white_shikaku", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Cross, "white_batsu", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::Circle, "white_maru", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::SlideL, "white_slide_l18_l", l.ButtonShadowsWhite);
				registerTypeLayer(ButtonType::SlideR, "white_slide_l18_r", l.ButtonShadowsWhite);
				l.ButtonShadowsWhite[static_cast<size_t>(ButtonType::Star)] = l.ButtonShadowsWhite[static_cast<size_t>(ButtonType::SlideR)];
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
				if (!v.TargetHand)
					v.TargetHand = findVideo(aet, "GAM_CMNMIX_TARGET_HAND");
				out.aetLoaded = true;
			};

			auto populateCommonSpr = [&](SprSet& spr, GameCommonBundle& out, bool uploadAndPrefix = true)
			{
				if (uploadAndPrefix)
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

				s.ChanceNumbers[0] = findSprite(spr, "CHANCE_NUM_00");
				s.ChanceNumbers[1] = findSprite(spr, "CHANCE_NUM_01");
				s.ChanceNumbers[2] = findSprite(spr, "CHANCE_NUM_02");
				s.ChanceNumbers[3] = findSprite(spr, "CHANCE_NUM_03");
				s.ChanceNumbers[4] = findSprite(spr, "CHANCE_NUM_04");
				s.ChanceNumbers[5] = findSprite(spr, "CHANCE_NUM_05");
				s.ChanceNumbers[6] = findSprite(spr, "CHANCE_NUM_06");
				s.ChanceNumbers[7] = findSprite(spr, "CHANCE_NUM_07");
				s.ChanceNumbers[8] = findSprite(spr, "CHANCE_NUM_08");
				s.ChanceNumbers[9] = findSprite(spr, "CHANCE_NUM_09");
				s.ChanceNumbers[10] = findSprite(spr, "CHANCE_NUM_PLUS");

				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Triangle)] = findSprite(spr, "SYNC_ICON_SANKAKU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Square)] = findSprite(spr, "SYNC_ICON_SHIKAKU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Cross)] = findSprite(spr, "SYNC_ICON_BATSU");
				s.SyncInfoHoldButtonIcons[static_cast<u8>(ButtonType::Circle)] = findSprite(spr, "SYNC_ICON_MARU");
				static constexpr const char* kSyncIconNames[4][4] = {
					{ "SYNC_ICON_SANKAKU",    "SYNC_ICON_SHIKAKU",    "SYNC_ICON_BATSU",    "SYNC_ICON_MARU" },
					{ "SYNC_ICON_XBTN",       "SYNC_ICON_YBTN",       "SYNC_ICON_BBTN",     "SYNC_ICON_ABTN" },
					{ "SYNC_ICON_SANKAKU_01", "SYNC_ICON_SHIKAKU_01", "SYNC_ICON_BATSU_01", "SYNC_ICON_MARU_01" },
					{ "SYNC_ICON_SANKAKU_02", "SYNC_ICON_SHIKAKU_02", "SYNC_ICON_BATSU_02", "SYNC_ICON_MARU_02" },
				};
				for (size_t si = 0; si < 4; ++si)
					for (size_t i = 0; i < 4; ++i)
						s.SyncInfoHoldButtonIconsByStyle[si][i] = findSprite(spr, kSyncIconNames[si][i]);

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
				if (uploadAndPrefix)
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

			// General UI Mod Overlay Engine (Mega Mix+ / Future Tone / DivaModLoader 2D mods).
			// Applies all mounted UI mods in priority order (lowest -> highest) onto base sets
			// using name-based sprite merging (preserving FT fallbacks & avoiding VRAM bloat)
			// plus paired AET fallback overlays when a mod ships custom layouts (e.g. X UI).
			if (hasAppliedCommon && ps4Common.aetLoaded && ps4Common.sprLoaded && aetGame != nullptr && sprGame != nullptr && !inUiModReload)
			{
				const auto rawRoots = PortableDsc::GetGlobalModRoots();
				const auto lang = PortableDsc::GetAssetLanguage();
				const bool needApply = (!uiModsApplied || rawRoots != uiModAppliedRoots || lang != uiModAppliedLang);
				if (needApply)
				{
					// If non-empty UI mods were already baked into base sets and roots/language changed,
					// reload clean base assets first before applying the new mod stack.
					if (uiModsApplied && !uiModAppliedRoots.empty() && !rawRoots.empty())
					{
						inUiModReload = true;
						ReloadAssets(renderer);
						inUiModReload = false;
						return;
					}
					uiModsApplied = true;
					uiModAppliedRoots = rawRoots;
					uiModAppliedLang = lang;

					const auto uniqueRoots = DeduplicateModRootsInPriorityOrder(rawRoots);
					if (!uniqueRoots.empty())
					{
						bool anyCommonChanged = false;
						bool anyGameSprChanged = false;
						bool anyGameAetChanged = false;
						bool anyAdvAetChanged = false;
						bool anyCmnBgAetChanged = false;
						bool anyMenuAetChanged = false;
						bool anyOptAetChanged = false;
						bool anyOptSprChanged = false;
						bool anyResultSprChanged = false;
						bool anySprChanged = false;
						bool hasCustomGamCmnAet = false;
						bool hasCustomMixAet = false;
						std::string modFont36Path;
						const GameCommonBundle basePs4NoteSnapshot = ps4Common;
						const GameCommonBundle baseMixNoteSnapshot = mixCommon;

						// Apply lowest priority -> highest priority so higher-priority mods win on conflict.
						for (auto rit = uniqueRoots.rbegin(); rit != uniqueRoots.rend(); ++rit)
						{
							const std::string& modRoot = *rit;

							// 1. In-game HUD / targets / notes / hit effects / trails (gam_cmn)
							const std::string sprCmnPath = PortableDsc::FindMod2DFile(modRoot, "spr_gam_cmn.farc", lang);
							const std::string aetCmnPath = PortableDsc::FindMod2DFile(modRoot, "aet_gam_cmn.bin", lang);
							const std::string sprMixPath = PortableDsc::FindMod2DFile(modRoot, "spr_gam_cmnmix.farc", lang);
							const std::string aetMixPath = PortableDsc::FindMod2DFile(modRoot, "aet_gam_cmnmix.bin", lang);

							std::shared_ptr<AetSet> modFullAetCmn;
							if (!aetCmnPath.empty() && ps4Common.aet != nullptr)
							{
								if (auto modAet = IO::File::Load<AetSet>(aetCmnPath); modAet && !modAet->GetScenes().empty())
								{
									// Only treat as full/HUD gam_cmn override if it contains standard HUD or button/target layers
									// (F2X-only star/double overlays are handled separately by aetGameNcCmn).
									const bool isFullCommon =
										findLayer(*modAet, "frame_up_ft") != nullptr ||
										findLayer(*modAet, "frame_bottom_ft") != nullptr ||
										findLayer(*modAet, "life_gauge") != nullptr ||
										findLayer(*modAet, "song_energy_normal") != nullptr ||
										findLayer(*modAet, "target_maru") != nullptr ||
										findLayer(*modAet, "button_maru") != nullptr;
									if (isFullCommon)
										modFullAetCmn = std::shared_ptr<AetSet>(std::move(modAet));
								}
							}

							// Inspect Mix AET compatibility up-front: our Tap Mode HUD uses Future Tone Mix layout
							// (`frame_up_ft`). Switch Joy-Con Mix AETs (`hud_all` without `frame_up_ft`, e.g. X UI's
							// aet_gam_cmnmix.bin) have incompatible anchor coordinates and 4-slot reversed digits.
							std::shared_ptr<AetSet> modFullAetMix;
							bool mixAetIncompatible = false;
							if (!aetMixPath.empty() && mixCommon.aet != nullptr)
							{
								if (auto modAet = IO::File::Load<AetSet>(aetMixPath); modAet && !modAet->GetScenes().empty())
								{
									if (findLayer(*modAet, "frame_up_ft") != nullptr)
										modFullAetMix = std::shared_ptr<AetSet>(std::move(modAet));
									else
										mixAetIncompatible = true;
								}
							}

							GameCommonBundle modCmnBundle {};
							if (modFullAetCmn != nullptr)
								populateCommonAet(*modFullAetCmn, modCmnBundle);

							if (!sprCmnPath.empty() && ps4Common.spr != nullptr)
							{
								// If a sprite-only MM+ mod (e.g. Button Target Colours) sits above a full custom AET HUD
								// mod (e.g. X UI), its spr_gam_cmn.farc contains a full vanilla HUD atlas; restrict it to
								// gameplay note/target/button/trail/hit-effect sprites so custom AET HUD sprites stay intact!
								const bool restrictToNotes = (hasCustomGamCmnAet && modFullAetCmn == nullptr);
								if (auto modSpr = LoadSprSetAuto(sprCmnPath))
								{
									const bool vanillaNoteSize = ModSprHasVanillaSizedNotes(*modSpr);
									if (MergeModSprSet(*ps4Common.spr, *modSpr, "GAM_CMN_", renderer, !restrictToNotes, {}, nullptr, restrictToNotes) > 0)
									{
										// If a sprite-only mod supplies vanilla-sized (~102px/78px) target/button sprites
										// over a custom AET mod whose AET downscaled HD (~132px/104px) notes to 0.75x,
										// restore ONLY the note/target/button AET layers to base 1.0x while preserving
										// 100% of the custom mod's HUD AET!
										if (restrictToNotes && vanillaNoteSize)
											CopyNoteAetLayers(ps4Common, basePs4NoteSnapshot);
										anyCommonChanged = true;
										anySprChanged = true;
									}
								}
								// If mod doesn't ship a compatible spr_gam_cmnmix.farc, also theme Mix/Tap Mode targets & notes!
								// Always pair note AET scale (custom HD vs vanilla 1.0x) with the merged note sprites so
								// targets and flying buttons never mismatch in size.
								if ((sprMixPath.empty() || mixAetIncompatible) && mixCommon.spr != nullptr)
								{
									// Never overwrite Mix Mode (2d_mix) HUD sprites with non-mix spr_gam_cmn.farc:
									// shared core names like COL_CHIP_RED (2x24 vs 8x8) and ENE_BORDER_LINE* have
									// completely different dimensions and anchors between 2d/ and 2d_mix/.
									const bool restrictMixToNotes = true;
									if (auto modSprMix = LoadSprSetAuto(sprCmnPath))
									{
										const bool vanillaNoteSize = ModSprHasVanillaSizedNotes(*modSprMix);
										if (MergeModSprSet(*mixCommon.spr, *modSprMix, "GAM_CMN_", renderer, !restrictMixToNotes, "GAM_CMNMIX_", nullptr, restrictMixToNotes) > 0)
										{
											if (modFullAetCmn != nullptr)
											{
												uiModAetStorage.push_back(modFullAetCmn);
												CopyNoteAetLayers(mixCommon, modCmnBundle);
											}
											else if (vanillaNoteSize)
											{
												CopyNoteAetLayers(mixCommon, baseMixNoteSnapshot);
											}
											anyCommonChanged = true;
											anySprChanged = true;
										}
									}
								}
							}
							if (modFullAetCmn != nullptr && ps4Common.aet != nullptr)
							{
								uiModAetStorage.push_back(ps4Common.aet);
								uiModAetStorage.push_back(modFullAetCmn);
								MergeCommonBundleAet(ps4Common, modCmnBundle);
								ps4Common.aet = modFullAetCmn;
								hasCustomGamCmnAet = true;
								anyCommonChanged = true;
							}

							// 2. Mix / Tap Mode HUD & targets (gam_cmnmix) — skip Switch-only incompatible HUD overrides
							if (!sprMixPath.empty() && !mixAetIncompatible && mixCommon.spr != nullptr)
							{
								const bool restrictMixToNotes = (hasCustomMixAet && modFullAetMix == nullptr);
								if (auto modSpr = LoadSprSetAuto(sprMixPath))
								{
									const bool vanillaNoteSize = ModSprHasVanillaSizedNotes(*modSpr);
									if (MergeModSprSet(*mixCommon.spr, *modSpr, "GAM_CMN_", renderer, !restrictMixToNotes, "GAM_CMNMIX_", nullptr, restrictMixToNotes) > 0)
									{
										if (restrictMixToNotes && vanillaNoteSize)
											CopyNoteAetLayers(mixCommon, baseMixNoteSnapshot);
										anyCommonChanged = true;
										anySprChanged = true;
									}
								}
							}
							if (modFullAetMix != nullptr && mixCommon.aet != nullptr)
							{
								uiModAetStorage.push_back(mixCommon.aet);
								uiModAetStorage.push_back(modFullAetMix);
								GameCommonBundle tmpBundle {};
								populateCommonAet(*modFullAetMix, tmpBundle);
								MergeCommonBundleAet(mixCommon, tmpBundle);
								mixCommon.aet = modFullAetMix;
								hasCustomMixAet = true;
								anyCommonChanged = true;
							}

							// 3. Switch/MM+ In-Game UI (nswgam_game)
							const std::string sprNswGamePath = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_game.farc", lang);
							const std::string aetNswGamePath = PortableDsc::FindMod2DFile(modRoot, "aet_nswgam_game.bin", lang);
							if (!sprNswGamePath.empty() && sprNswGame != nullptr)
							{
								if (auto modSpr = LoadSprSetAuto(sprNswGamePath))
									if (MergeModSprSet(*sprNswGame, *modSpr, "NSWGAM_GAME_", renderer, true) > 0)
										anySprChanged = true;
							}
							if (!aetNswGamePath.empty())
							{
								if (auto modAet = IO::File::Load<AetSet>(aetNswGamePath); modAet && !modAet->GetScenes().empty())
									aetNswGame = std::move(modAet);
							}

							// 4. Pause / Practice / In-game Options (ps4_game, with matching-only nswgam_game fallback)
							const std::string sprPs4GamePath = PortableDsc::FindMod2DFile(modRoot, "spr_ps4_game.farc", lang);
							const std::string aetPs4GamePath = PortableDsc::FindMod2DFile(modRoot, "aet_ps4_game.bin", lang);
							if (!sprPs4GamePath.empty())
							{
								if (auto modSpr = LoadSprSetAuto(sprPs4GamePath))
									if (MergeModSprSet(*sprGame, *modSpr, "PS4_GAME_", renderer, true) > 0)
										{ anyGameSprChanged = true; anySprChanged = true; }
							}
							else if (!sprNswGamePath.empty())
							{
								if (auto modSpr = LoadSprSetAuto(sprNswGamePath))
									if (MergeModSprSet(*sprGame, *modSpr, "PS4_GAME_", renderer, false) > 0)
										{ anyGameSprChanged = true; anySprChanged = true; }
							}
							if (!aetPs4GamePath.empty())
							{
								if (auto modAet = IO::File::Load<AetSet>(aetPs4GamePath); modAet && !modAet->GetScenes().empty())
								{
									aetGame = std::move(modAet);
									anyGameAetChanged = true;
								}
							}

							// 5. Main Menu & Song Selector (ps4_menu, with matching-only nswgam_menu fallback)
							if (sprMenu != nullptr)
							{
								const std::string sprPs4MenuPath = PortableDsc::FindMod2DFile(modRoot, "spr_ps4_menu.farc", lang);
								const std::string sprNswMenuPath = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_menu.farc", lang);
								if (!sprPs4MenuPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprPs4MenuPath))
										if (MergeModSprSet(*sprMenu, *modSpr, "PS4_MENU_", renderer, true) > 0)
											anySprChanged = true;
								}
								else if (!sprNswMenuPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprNswMenuPath))
										if (MergeModSprSet(*sprMenu, *modSpr, "PS4_MENU_", renderer, false) > 0)
											anySprChanged = true;
								}
							}
							if (const std::string aetPs4MenuPath = PortableDsc::FindMod2DFile(modRoot, "aet_ps4_menu.bin", lang); !aetPs4MenuPath.empty())
							{
								if (auto modAet = IO::File::Load<AetSet>(aetPs4MenuPath); modAet && !modAet->GetScenes().empty())
								{
									aetMenu = std::move(modAet);
									anyMenuAetChanged = true;
								}
							}

							// 6. Song Selector badges / icons (nswgam_songselector)
							if (sprSongSort != nullptr)
							{
								if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_songselector.farc", lang); !p.empty())
									if (auto modSpr = LoadSprSetAuto(p))
										if (MergeModSprSet(*sprSongSort, *modSpr, "NSWGAM_SONGSELECTOR_", renderer, true) > 0)
											anySprChanged = true;
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_nswgam_songselector.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									aetSongSort = std::move(modAet);

							// 7. Common animated menu background (nswgam_cmnbg)
							if (sprCmnBg != nullptr)
							{
								if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_cmnbg.farc", lang); !p.empty())
									if (auto modSpr = LoadSprSetAuto(p))
										if (MergeModSprSet(*sprCmnBg, *modSpr, "NSWGAM_CMNBG_", renderer, true) > 0)
											anySprChanged = true;
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_nswgam_cmnbg.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									{ aetCmnBg = std::move(modAet); anyCmnBgAetChanged = true; }

							// 8. Result screen (ps4_result, with matching-only nswgam_result fallback)
							if (sprResult != nullptr)
							{
								const std::string sprPs4ResPath = PortableDsc::FindMod2DFile(modRoot, "spr_ps4_result.farc", lang);
								const std::string sprNswResPath = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_result.farc", lang);
								if (!sprPs4ResPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprPs4ResPath))
										if (MergeModSprSet(*sprResult, *modSpr, "PS4_RESULT_", renderer, true) > 0)
											{ anyResultSprChanged = true; anySprChanged = true; }
								}
								else if (!sprNswResPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprNswResPath))
										if (MergeModSprSet(*sprResult, *modSpr, "PS4_RESULT_", renderer, false) > 0)
											{ anyResultSprChanged = true; anySprChanged = true; }
								}
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_ps4_result.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									aetResult = std::move(modAet);

							// 9. Common / Loading UI (ps4_cmn, with matching-only nswgam_cmn fallback)
							if (sprCmn != nullptr)
							{
								const std::string sprPs4CmnPath = PortableDsc::FindMod2DFile(modRoot, "spr_ps4_cmn.farc", lang);
								const std::string sprNswCmnPath = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_cmn.farc", lang);
								if (!sprPs4CmnPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprPs4CmnPath))
										if (MergeModSprSet(*sprCmn, *modSpr, "PS4_CMN_", renderer, true) > 0)
											anySprChanged = true;
								}
								else if (!sprNswCmnPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprNswCmnPath))
										if (MergeModSprSet(*sprCmn, *modSpr, "PS4_CMN_", renderer, false) > 0)
											anySprChanged = true;
								}
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_ps4_cmn.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									aetCmn = std::move(modAet);

							// 10. Title screen (ps4_adv, with matching-only nswgam_adv fallback)
							if (sprAdv != nullptr)
							{
								const std::string sprPs4AdvPath = PortableDsc::FindMod2DFile(modRoot, "spr_ps4_adv.farc", lang);
								const std::string sprNswAdvPath = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_adv.farc", lang);
								if (!sprPs4AdvPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprPs4AdvPath))
										if (MergeModSprSet(*sprAdv, *modSpr, "PS4_ADV_", renderer, true) > 0)
											anySprChanged = true;
								}
								else if (!sprNswAdvPath.empty())
								{
									if (auto modSpr = LoadSprSetAuto(sprNswAdvPath))
										if (MergeModSprSet(*sprAdv, *modSpr, "PS4_ADV_", renderer, false) > 0)
											anySprChanged = true;
								}
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_ps4_adv.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									{ aetAdv = std::move(modAet); anyAdvAetChanged = true; }

							// 11. Options menu (nswgam_option)
							if (sprOpt != nullptr)
							{
								if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "spr_nswgam_option.farc", lang); !p.empty())
									if (auto modSpr = LoadSprSetAuto(p))
										if (MergeModSprSet(*sprOpt, *modSpr, "NSWGAM_OPTION_", renderer, true) > 0)
											{ anyOptSprChanged = true; anySprChanged = true; }
							}
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "aet_nswgam_option.bin", lang); !p.empty())
								if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
									{ aetOpt = std::move(modAet); anyOptAetChanged = true; }

							// 12. Bitmap font override (spr_fnt_36.farc) — highest priority wins (last in reverse loop)
							if (const std::string p = PortableDsc::FindMod2DFile(modRoot, "spr_fnt_36.farc", lang); !p.empty())
								modFont36Path = p;
						}

						if (!modFont36Path.empty() && sprFont36 != nullptr && !sprFont36->TexSet.Textures.empty())
						{
							if (auto modFont = LoadSprSetAuto(modFont36Path); modFont && !modFont->TexSet.Textures.empty())
							{
								// Only swap spr_fnt_36 if atlas dimensions match dev_rom/fontmap.farc so glyphs never break.
								const ivec2 baseSz = sprFont36->TexSet.Textures.front()->GetSize();
								const ivec2 modSz = modFont->TexSet.Textures.front()->GetSize();
								if (baseSz == modSz && modSz.x > 0 && modSz.y > 0)
								{
									renderer.UploadToGPUFreeCPUMemory(*modFont);
									ReleaseFrontendTextures(renderer, sprFont36.get());
									sprFont36 = std::move(modFont);
									if (const auto font36 = GetFont36(); font36 != nullptr)
										font36->Texture = sprFont36->TexSet.Textures.front();
								}
							}
						}

						if (anyCommonChanged)
						{
							if (ps4Common.spr != nullptr) populateCommonSpr(*ps4Common.spr, ps4Common, false);
							if (mixCommon.spr != nullptr) populateCommonSpr(*mixCommon.spr, mixCommon, false);
							hasAppliedCommon = false;
							ApplyGameCommonMode(wantMixMode, &renderer);
						}

						if (anyGameAetChanged && aetGame != nullptr)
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
						}

						if (anyGameSprChanged && sprGame != nullptr)
						{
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
							if (const auto fontNum = GetFontPracticeNum(); fontNum != nullptr && sprites.PracticeNumbers != nullptr && InBounds(sprites.PracticeNumbers->TextureIndex, sprGame->TexSet.Textures))
							{
								fontNum->Texture = sprGame->TexSet.Textures[sprites.PracticeNumbers->TextureIndex];
								fontNum->SpritePixelRegion = sprites.PracticeNumbers->PixelRegion;
							}
						}

						if (anyAdvAetChanged && aetAdv != nullptr)
						{
							layers.AdvBgFT = findLayer(*aetAdv, "adv_bg_ft__f");
							layers.AdvBgF = findLayer(*aetAdv, "adv_bg_f__f");
							layers.AdvBgT = findLayer(*aetAdv, "adv_bg_t__f");
							layers.AdvPressFT = findLayer(*aetAdv, "adv_txt_press_ft");
							layers.AdvPressF = findLayer(*aetAdv, "adv_txt_press_f");
							layers.AdvPressT = findLayer(*aetAdv, "adv_txt_press_t");
						}

						if (anyCmnBgAetChanged && aetCmnBg != nullptr)
						{
							layers.CmnBgFT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_ft");
							layers.CmnBgF = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_f");
							layers.CmnBgT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg_t");
							if (!layers.CmnBgFT) layers.CmnBgFT = layers.CmnBgF = layers.CmnBgT = findLayer(*aetCmnBg, "nswgam_cmnbg_bg");
						}

						if (anyMenuAetChanged && aetMenu != nullptr)
						{
							auto assignM = [&](std::shared_ptr<Aet::Layer>& dst, std::string_view nm) {
								if (auto ly = findLayer(*aetMenu, nm)) dst = ly;
							};
							assignM(layers.MenuBgFT, "menu_bg_ft__f");
							assignM(layers.MenuBgF, "menu_bg_f__f");
							assignM(layers.MenuBgT, "menu_bg_t__f");
							assignM(layers.MenuDecoFT, "menu_deco_ft__f");
							assignM(layers.MenuDecoF, "menu_deco_f__f");
							assignM(layers.MenuDecoT, "menu_deco_t__f");
							assignM(layers.MenuHeaderFT, "menu_header_ft");
							assignM(layers.MenuHeaderF, "menu_header_f");
							assignM(layers.MenuHeaderT, "menu_header_t");
							if (auto ly = findLayer(*aetMenu, "menu_footer_00")) layers.MenuFooter = ly;
							else assignM(layers.MenuFooter, "menu_footer");
							assignM(layers.MenuListIn, "menu_list_in02");
							static constexpr const char* kCh[6] = { "menu_chara_game", "menu_chara_custom", "menu_chara_pv", "menu_chara_myroom", "menu_chara_store", "menu_chara_option" };
							static constexpr const char* kPl[6] = { "menu_plate_game", "menu_plate_custom", "menu_plate_pv", "menu_plate_myroom", "menu_plate_store", "menu_plate_option" };
							static constexpr const char* kTx[6] = { "menu_txt_game", "menu_txt_custom", "menu_txt_pv", "menu_txt_myroom", "menu_txt_store", "menu_txt_option" };
							static constexpr const char* kPlSel[6][3] = {
								{ "menu_plate_game_sel_ft", "menu_plate_game_sel_f", "menu_plate_game_sel_t" },
								{ "menu_plate_custom_sel_ft", "menu_plate_custom_sel_f", "menu_plate_custom_sel_t" },
								{ "menu_plate_pv_sel_ft", "menu_plate_pv_sel_f", "menu_plate_pv_sel_t" },
								{ "menu_plate_myroom_sel_ft", "menu_plate_myroom_sel_f", "menu_plate_myroom_sel_t" },
								{ "menu_plate_store_sel_ft", "menu_plate_store_sel_f", "menu_plate_store_sel_t" },
								{ "menu_plate_option_sel_ft", "menu_plate_option_sel_f", "menu_plate_option_sel_t" },
							};
							for (int i = 0; i < 6; ++i)
							{
								assignM(layers.MenuChara[i], kCh[i]);
								assignM(layers.MenuPlate[i], kPl[i]);
								assignM(layers.MenuPlateSelFT[i], kPlSel[i][0]);
								assignM(layers.MenuPlateSelF[i], kPlSel[i][1]);
								assignM(layers.MenuPlateSelT[i], kPlSel[i][2]);
								assignM(layers.MenuTxt[i], kTx[i]);
							}
							assignM(layers.GameHeaderFT, "game_header_ft");
							assignM(layers.GameHeaderF, "game_header_f");
							assignM(layers.GameHeaderT, "game_header_t");
							if (auto ly = findLayer(*aetMenu, "game_footer_00")) layers.GameFooter = ly;
							else assignM(layers.GameFooter, "game_footer");
							assignM(layers.SongBelt, "belt");
							assignM(layers.SongBeltExtra, "belt_extra");
							assignM(layers.SortBase, "sort_base");
							assignM(layers.SortSetName, "sort_set_name");
							assignM(layers.SortSetLevel, "sort_set_level");
							assignM(layers.SortSetClear, "sort_set_clear");
							for (int i = 0; i < 12; ++i)
							{
								char buf[32];
								std::snprintf(buf, sizeof(buf), "sort_name_%02d", i + 1);
								assignM(layers.SortNames[i], buf);
							}
							if (layers.SortNames[0]) layers.SortName = layers.SortNames[0];
							assignM(layers.LevelTabs[0], "level_easy");
							assignM(layers.LevelTabs[1], "level_nomal");
							assignM(layers.LevelTabs[2], "level_hard");
							assignM(layers.LevelTabs[3], "level_extreme");
							assignM(layers.LevelTabs[4], "level_ex_extreme");
							assignM(layers.SongListLoop, "song_list_loop");
							static constexpr const char* kSB[5] = { "song_list_base_easy", "song_list_base_nomal", "song_list_base_hard", "song_list_base_extreme", "song_list_base_extra_extreme" };
							static constexpr const char* kSS[5] = { "song_list_base_easy_sel", "song_list_base_nomal_sel", "song_list_base_hard_sel", "song_list_base_extreme_sel", "song_list_base_extra_extreme_sel" };
							for (int i = 0; i < 5; ++i)
							{
								assignM(layers.SongListBase[i], kSB[i]);
								assignM(layers.SongListBaseSel[i], kSS[i]);
							}
							assignM(layers.UserInfo, "user_info");
							assignM(layers.SettingBase01, "setting_base01");
							assignM(layers.ConfStartBtnGame, "conf_start_btn_game");
						}

						if (anyOptAetChanged && aetOpt != nullptr)
						{
							layers.OptTopMenuLoopFT = findLayer(*aetOpt, "option_top_menu loop_ft");
							layers.OptTopMenuLoopF = findLayer(*aetOpt, "option_top_menu loop_f");
							layers.OptTopMenuLoopT = findLayer(*aetOpt, "option_top_menu loop_t");
							layers.OptFooterFT = findLayer(*aetOpt, "footer_01_ft");
							layers.OptFooterF = findLayer(*aetOpt, "footer_01_f");
							layers.OptFooterT = findLayer(*aetOpt, "footer_01_t");
						}

						if (anyOptSprChanged && sprOpt != nullptr)
						{
							sprites.OptMainBase02 = findSprite(*sprOpt, "MAIN_BASE02");
							sprites.OptMainBase02Sel1 = findSprite(*sprOpt, "MAIN_BASE02_SEL_1");
							sprites.OptMainBase02Sel2 = findSprite(*sprOpt, "MAIN_BASE02_SEL_2");
							sprites.OptArrowS = findSprite(*sprOpt, "ARROW_S");
							sprites.OptBgTitleFT = findSprite(*sprOpt, "CMN_BG_TITLE_FT");
						}

						if (anyResultSprChanged && sprResult != nullptr)
						{
							sprites.ResultAhvNum = findSprite(*sprResult, "AHV_NUM46X46");
							sprites.ResultCtNum = findSprite(*sprResult, "CT_NUM34X32");
							sprites.ResultFsNum = findSprite(*sprResult, "FS_NUM34X32");
							sprites.ResultScoNum34 = findSprite(*sprResult, "SCO_NUM34X32");
							sprites.ResultScoNum46 = findSprite(*sprResult, "SCO_NUM46X44");
							sprites.ResultVpNum = findSprite(*sprResult, "VP_NUM58X58");
						}

						if (anyCommonChanged || anyGameSprChanged || anyGameAetChanged ||
							anyAdvAetChanged || anyCmnBgAetChanged || anyMenuAetChanged ||
							anyOptAetChanged || anyOptSprChanged || anyResultSprChanged ||
							anySprChanged || !modFont36Path.empty())
						{
							hasCustomUiMod = true;
						}

						if (anySprChanged || anyCommonChanged)
						{
							sprLookupValid = false;
							SetAetSprGetter(renderer);
						}
					}
				}
			}

			// Optional New Classics 2D assets (aet_gam_extra/spr_gam_extra + aet_ncgam_tz/spr_ncgam_tz + built-in/mod F2X aet_gam_cmn/spr_gam_cmn)
			if (hasAppliedCommon)
			{
				const auto roots = PortableDsc::GetGlobalModRoots();
				const auto lang = PortableDsc::GetAssetLanguage();
				const bool rootsChanged = (!ncAssetsChecked || roots != ncCheckedRoots);
				if (rootsChanged && (!roots.empty() || IO::File::Exists("dev_rom/2d/aet_gam_extra.bin") || IO::File::Exists("dev_rom/2d_f2x/aet_gam_cmn.bin")))
				{
					ncAssetsChecked = true;
					ncCheckedRoots = roots;
					auto loadNcExtraPair = [&](const std::string& aetP, const std::string& sprP) -> bool {
						if (aetP.empty() || sprP.empty() || !IO::File::Exists(aetP) || !IO::File::Exists(sprP)) return false;
						auto a = IO::File::Load<AetSet>(aetP);
						auto s = LoadSprSetAuto(sprP);
						if (!a || !s || a->GetScenes().empty()) return false;
						PrefixSprites(*s, "GAM_EXTRA_");
						renderer.UploadToGPUFreeCPUMemory(*s);
						aetGameNC = std::move(a);
						sprGameNC = std::move(s);
						ApplyNcLayers();
						SetAetSprGetter(renderer);
						return true;
					};
					auto loadNcTzPair = [&](const std::string& aetP, const std::string& sprP) -> bool {
						if (aetP.empty() || sprP.empty() || !IO::File::Exists(aetP) || !IO::File::Exists(sprP)) return false;
						auto a = IO::File::Load<AetSet>(aetP);
						auto s = LoadSprSetAuto(sprP);
						if (!a || !s || a->GetScenes().empty()) return false;
						PrefixSprites(*s, "NCGAM_TZ_");
						renderer.UploadToGPUFreeCPUMemory(*s);
						aetGameNcTz = std::move(a);
						sprGameNcTz = std::move(s);
						ApplyNcLayers();
						SetAetSprGetter(renderer);
						return true;
					};
					auto loadNcSelPvPair = [&](const std::string& aetP, const std::string& sprP) -> bool {
						if (aetP.empty() || sprP.empty() || !IO::File::Exists(aetP) || !IO::File::Exists(sprP)) return false;
						auto a = IO::File::Load<AetSet>(aetP);
						if (!a || a->GetScenes().empty()) return false;
						auto s = LoadSprSetAuto(sprP);
						if (!s) return false;
						PrefixSprites(*s, "SEL_PV_NC_");
						renderer.UploadToGPUFreeCPUMemory(*s);
						aetSelPvNc = std::move(a);
						sprSelPvNc = std::move(s);
						ApplyNcLayers();
						SetAetSprGetter(renderer);
						return true;
					};
					auto loadNcCmnOverlay = [&](const std::string& aetP, const std::string& sprP) -> bool {
						if (aetP.empty() || sprP.empty() || !IO::File::Exists(aetP) || !IO::File::Exists(sprP)) return false;
						auto a = IO::File::Load<AetSet>(aetP);
						if (!a || a->GetScenes().empty()) return false;
						if (!findLayer(*a, "target_touch") && !findLayer(*a, "target_up_w") && !findLayer(*a, "target_sankaku_long"))
							return false;
						auto s = LoadSprSetAuto(sprP);
						if (!s) return false;
						PrefixSprites(*s, "GAM_CMN_");
						renderer.UploadToGPUFreeCPUMemory(*s);
						aetGameNcCmn = std::move(a);
						sprGameNcCmn = std::move(s);
						ApplyNcLayers();
						SetAetSprGetter(renderer);
						return true;
					};
					// Check mounted mods FIRST (priority order) so UI/NC mods can override bundled NC assets too!
					if (!aetGameNC)
					{
						for (const auto& r : roots)
						{
							if (r.empty()) continue;
							if (loadNcExtraPair(PortableDsc::FindMod2DFile(r, "aet_gam_extra.bin", lang), PortableDsc::FindMod2DFile(r, "spr_gam_extra.farc", lang)))
								break;
						}
						if (!aetGameNC)
							loadNcExtraPair("dev_rom/2d/aet_gam_extra.bin", "dev_rom/2d/spr_gam_extra.farc");
					}
					if (!aetGameNcTz)
					{
						for (const auto& r : roots)
						{
							if (r.empty()) continue;
							if (loadNcTzPair(PortableDsc::FindMod2DFile(r, "aet_ncgam_tz.bin", lang), PortableDsc::FindMod2DFile(r, "spr_ncgam_tz.farc", lang)))
								break;
						}
						if (!aetGameNcTz)
							loadNcTzPair("dev_rom/2d/aet_ncgam_tz.bin", "dev_rom/2d/spr_ncgam_tz.farc");
					}
					if (!aetSelPvNc)
					{
						for (const auto& r : roots)
						{
							if (r.empty()) continue;
							if (loadNcSelPvPair(PortableDsc::FindMod2DFile(r, "aet_sel_pv_nc.bin", lang), PortableDsc::FindMod2DFile(r, "spr_sel_pv_nc.farc", lang)))
								break;
						}
						if (!aetSelPvNc)
							loadNcSelPvPair("dev_rom/2d/aet_sel_pv_nc.bin", "dev_rom/2d/spr_sel_pv_nc.farc");
					}
					if (!aetGameNcCmn)
					{
						bool loadedF2xCmn = false;
						for (const auto& r : roots)
						{
							if (r.empty()) continue;
							if (loadNcCmnOverlay(PortableDsc::FindMod2DFile(r, "aet_gam_cmn.bin", lang), PortableDsc::FindMod2DFile(r, "spr_gam_cmn.farc", lang)))
							{
								loadedF2xCmn = true;
								break;
							}
						}
						if (!loadedF2xCmn)
							loadNcCmnOverlay("dev_rom/2d_f2x/aet_gam_cmn.bin", "dev_rom/2d_f2x/spr_gam_cmn.farc");
					}
				}
			}
		}

		void SetGameTheme(GameTheme theme) { gameTheme = theme; }

		void EnsureSprLookupCache() const
		{
			const std::array<const SprSet*, 18> sets = {
				sprGameCommon.get(), mixCommon.spr.get(), ps4Common.spr.get(), sprNswGame.get(),
				sprGame.get(), sprAdv.get(), sprMenu.get(), sprSongSort.get(), sprCmnBg.get(),
				sprOpt.get(), sprCmn.get(), sprResult.get(), frontendFtOption.get(),
				frontendCustomSpr.get(), sprGameNC.get(), sprGameNcCmn.get(), sprGameNcTz.get(), sprSelPvNc.get()
			};
			size_t totalSprites = 0;
			for (const SprSet* s : sets)
				if (s) totalSprites += s->Sprites.size();

			if (sprLookupValid && sprLookupSets == sets && sprLookupTotalSprites == totalSprites)
				return;

			sprLookupCache.clear();
			sprLookupCache.reserve(totalSprites + 64);
			for (const SprSet* s : sets)
			{
				if (!s) continue;
				const auto& textures = s->TexSet.Textures;
				for (const auto& spr : s->Sprites)
				{
					if (spr.TextureIndex < textures.size())
						sprLookupCache.emplace(std::string_view(spr.Name), Render::TexSprView { textures[spr.TextureIndex].get(), &spr });
				}
			}
			sprLookupSets = sets;
			sprLookupTotalSprites = totalSprites;
			sprLookupValid = true;
		}

		void SetAetSprGetter(Render::Renderer2D& renderer) const
		{
			EnsureSprLookupCache();
			renderer.Aet().SetSprGetter([this](const Aet::VideoSource& source) -> Render::TexSprView
			{
				EnsureSprLookupCache();
				const std::string_view name(source.Name);
				if (auto it = sprLookupCache.find(name); it != sprLookupCache.end())
					return it->second;
				// Cross-alias fallback for Mega Mix+ Mix Mode (GAM_CMNMIX_ <-> GAM_CMN_)
				if (name.size() > 11 && name.substr(0, 11) == "GAM_CMNMIX_")
				{
					const std::string alt = "GAM_CMN_" + std::string(name.substr(11));
					if (auto it = sprLookupCache.find(std::string_view(alt)); it != sprLookupCache.end())
						return it->second;
				}
				else if (name.size() > 8 && name.substr(0, 8) == "GAM_CMN_")
				{
					const std::string alt = "GAM_CMNMIX_" + std::string(name.substr(8));
					if (auto it = sprLookupCache.find(std::string_view(alt)); it != sprLookupCache.end())
						return it->second;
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
				const f32 startFrame = layers.SuccessInfo->StartFrame;
				const f32 frame = startFrame + elapsedSeconds * 60.0f;
				const f32 maxFrame = std::max(startFrame + 1.0f, layers.SuccessInfo->EndFrame - 1.0f);
				if (frame <= maxFrame)
					DrawNativeGraph(renderer, layers.SuccessInfo, frame);
			}
			else if (elapsedSeconds < 1.35f)
			{
				if (const auto* font = GetFont36())
				{
					const f32 alpha = (elapsedSeconds > 1.0f) ? Clamp(1.0f - (elapsedSeconds - 1.0f) / 0.35f, 0.0f, 1.0f) : 1.0f;
					Graphics::Transform2D tf(vec2(820.0f, 220.0f));
					tf.Scale = vec2(1.0f);
					tf.Opacity = alpha;
					renderer.Font().DrawBorder(*font, "SUCCESS!", tf, vec3(1.0f, 0.92f, 0.30f));
				}
			}
		}

		void DrawSegmentQuad(Render::Renderer2D& renderer, vec2 a, vec2 b, f32 thickness, vec4 color) const
		{
			const vec2 delta = b - a;
			const f32 len = glm::length(delta);
			if (len < 1.0f) return;
			const vec2 mid = (a + b) * 0.5f;
			const f32 deg = std::atan2(delta.y, delta.x) * (180.0f / 3.14159265f);
			Render::RenderCommand2D cmd {};
			cmd.Origin = vec2(len * 0.5f, thickness * 0.5f);
			cmd.Position = mid;
			cmd.Rotation = deg;
			cmd.Scale = vec2(1.0f);
			cmd.SourceRegion = vec4(0.0f, 0.0f, len, thickness);
			cmd.CornerColors = { color, color, color, color };
			renderer.Draw(cmd);
		}

		void DrawNewClassicsChanceFrame(Render::Renderer2D& renderer, const PortableDsc::RenderFrame& frame, const PortableDsc::AdaptiveViewport* vp = nullptr) const
		{
			const f32 slideRaw = Clamp(frame.chanceTime.slideProgress, 0.0f, 1.0f);
			if (!frame.chanceTime.active && slideRaw <= 0.001f)
				return;
			const f32 s = (slideRaw > 0.0f) ? slideRaw : (frame.chanceTime.active ? 1.0f : 0.0f);
			const f32 inv = 1.0f - s;
			const f32 eased = 1.0f - inv * inv * inv; // Smooth cubic ease-out slide in/out
			const f32 screenLeft = vp ? vp->left : 0.0f;
			const f32 screenRight = (vp && vp->right > vp->left + 100.0f) ? vp->right : 1920.0f;
			const f32 screenW = screenRight - screenLeft;
			const f32 topBase = vp ? vp->top : 0.0f;
			const f32 botBase = vp ? (vp->bottom - 1080.0f) : 0.0f;
			const f32 topOffY = topBase - (1.0f - eased) * 90.0f;
			const f32 botOffY = botBase + (1.0f - eased) * 150.0f;
			SetAetSprGetter(renderer);
			const Transform2D ncTopTf(vec2(0.0f), vec2(0.0f, topOffY), 0.0f, vec2(ncExtraScale), 1.0f);
			const Transform2D ncBotTf(vec2(0.0f), vec2(screenLeft, botOffY), 0.0f, vec2(ncExtraScale), 1.0f);
			auto clampLayerFrame = [&](const std::shared_ptr<Aet::Layer>& ly) -> f32 {
				const f32 startF = ly->StartFrame;
				const f32 endF = std::max(startF, ly->EndFrame - 1.0f);
				return std::clamp(startF + frame.chanceTime.activeElapsed * 60.0f, startF, endF);
			};
			auto loopLayerFrame = [&](const std::shared_ptr<Aet::Layer>& ly) -> f32 {
				const f32 startF = ly->StartFrame;
				const f32 span = std::max(1.0f, ly->EndFrame - startF);
				return startF + static_cast<f32>(std::fmod(std::max(0.0, frame.hud.playbackTime) * 60.0, static_cast<double>(span)));
			};
			// Full-bleed black backing across ultrawide side wings so there are never transparent side gaps on 21:9 phones
			if (screenW > 1921.0f || !layers.NcChanceFrameTop)
				renderer.Draw(Render::RenderCommand2D(vec2(screenLeft, topOffY), vec2(screenW, 74.0f), vec4(0.0f, 0.0f, 0.0f, 1.0f)));
			if (layers.NcChanceFrameTop)
				DrawNativeGraph(renderer, layers.NcChanceFrameTop, clampLayerFrame(layers.NcChanceFrameTop), ncTopTf);
			if (screenW > 1921.0f || !layers.NcChanceFrameBottom)
				renderer.Draw(Render::RenderCommand2D(vec2(screenLeft, 954.0f + botOffY), vec2(screenW, 128.0f), vec4(0.0f, 0.0f, 0.0f, 1.0f)));
			if (layers.NcChanceFrameBottom)
				DrawNativeGraph(renderer, layers.NcChanceFrameBottom, clampLayerFrame(layers.NcChanceFrameBottom), ncBotTf);
			// Draw Chance Star Gauge (priority 13) right on top of chance_frame_bottom (priority 12)
			// with the EXACT same transform (matching nc-main/src/game/chance_time.cpp:18-19, 57-58)
			// so the yellow star fill sits pixel-aligned inside its dark star socket under the Clear Gauge %.
			const size_t gIdx = static_cast<size_t>(std::clamp(frame.chanceTime.fillRate, 0, 15));
			if (layers.NcChanceGauge[gIdx])
				DrawNativeGraph(renderer, layers.NcChanceGauge[gIdx], loopLayerFrame(layers.NcChanceGauge[gIdx]), ncBotTf);
		}

		void DrawNewClassicsUnderlay(Render::Renderer2D& renderer, const PortableDsc::RenderFrame& frame, f32 chartScale, f32 inset) const
		{
			auto cx = [chartScale, inset](f32 x) { return inset + x * chartScale; };
			// 1. Long Note curved Kiseki ribbons (matching nc-main/src/game/target.cpp)
			// Color index mapping: 0=Green, 1=Pink, 2=Blue, 3=Red, 4=Yellow, 5=Orange
			static constexpr std::array<vec3, 7> kLongColors = {
				vec3(0.35f, 0.95f, 0.45f), // Triangle (green)
				vec3(0.98f, 0.42f, 0.78f), // Square (pink)
				vec3(0.32f, 0.72f, 1.00f), // Cross (blue)
				vec3(1.00f, 0.35f, 0.35f), // Circle (red)
				vec3(1.00f, 0.85f, 0.25f), // SlideL
				vec3(1.00f, 0.85f, 0.25f), // SlideR
				vec3(1.00f, 0.92f, 0.30f), // Star (gold)
			};
			auto kisekiColorIndexFor = [&](PortableDsc::ButtonType bt) -> size_t {
				const int plat =
					(activeIconStyle == PortableDsc::NoteIconStyle::SwitchABXY ||
					 activeIconStyle == PortableDsc::NoteIconStyle::ArrowsColor) ? 1 : 0;
				static constexpr u8 kLookup[3][4] = {
					{ 0, 1, 2, 3 }, // PS:   Tri=Green, Sq=Pink, Cross=Blue, Cir=Red
					{ 2, 0, 5, 3 }, // NSW:  X=Blue, Y=Green, B=Orange, A=Red
					{ 4, 2, 0, 3 }, // XBOX: Y=Yellow, X=Blue, A=Green, B=Red
				};
				switch (bt)
				{
				case PortableDsc::ButtonType::Triangle: return kLookup[plat][0];
				case PortableDsc::ButtonType::Square:   return kLookup[plat][1];
				case PortableDsc::ButtonType::Cross:    return kLookup[plat][2];
				case PortableDsc::ButtonType::Circle:   return kLookup[plat][3];
				default:                                return 4; // Yellow (Star)
				}
			};
			for (const auto& rib : frame.longRibbons)
			{
				if (rib.opacity <= 0.001f || rib.progressHead <= rib.progressTail + 0.001f)
					continue;
				TargetProperties props {};
				props.Position = vec2(cx(rib.properties.x), rib.properties.y);
				props.Angle = rib.properties.angle;
				props.Frequency = rib.properties.frequency;
				props.Amplitude = rib.properties.amplitude * chartScale;
				props.Distance = rib.properties.distance * chartScale;
				const vec2 yOffset = (rib.type == PortableDsc::ButtonType::Triangle) ? vec2(0.0f, 8.0f) : vec2(0.0f, 0.0f);

				constexpr i32 segmentCount = 48;
				std::array<vec2, segmentCount> pts {};
				for (i32 i = 0; i < segmentCount; ++i)
				{
					const f32 frac = static_cast<f32>(i) / static_cast<f32>(segmentCount - 1);
					const f32 prog = rib.progressHead + (rib.progressTail - rib.progressHead) * frac;
					pts[i] = GetButtonPathSinePoint(prog, props) + yOffset;
				}
				std::array<vec2, segmentCount> norms {};
				vec2 lastValidNormal(0.0f, 1.0f);
				for (i32 i = 0; i < segmentCount; ++i)
				{
					vec2 tangent(0.0f);
					if (i == 0)
						tangent = pts[1] - pts[0];
					else if (i == segmentCount - 1)
						tangent = pts[i] - pts[i - 1];
					else
						tangent = (pts[i] - pts[i - 1]) + (pts[i + 1] - pts[i]);
					const f32 len = glm::length(tangent);
					if (len > 1e-4f)
					{
						lastValidNormal = vec2(tangent.y / len, -tangent.x / len);
					}
					norms[i] = lastValidNormal;
				}

				// Authentic New Classics long note kiseki half-width: 7.2 in 480x272 => 28.8px in 1920x1080 (~58px total width)
				const f32 halfWidth = 28.8f * chartScale;
				const size_t kIdx = kisekiColorIndexFor(rib.type);
				Spr* kisekiSpr = sprites.NcLongKiseki[kIdx];
				const Tex* kisekiTex = (kisekiSpr && sprGameNC && InBounds(kisekiSpr->TextureIndex, sprGameNC->TexSet.Textures))
					? sprGameNC->TexSet.Textures[kisekiSpr->TextureIndex].get() : nullptr;
				const Spr* f2xKisekiSpr = (!kisekiTex && sprites.F2xLongKiseki && sprGameNcCmn &&
					InBounds(sprites.F2xLongKiseki->TextureIndex, sprGameNcCmn->TexSet.Textures))
					? sprites.F2xLongKiseki : nullptr;
				const Tex* f2xKisekiTex = f2xKisekiSpr
					? sprGameNcCmn->TexSet.Textures[f2xKisekiSpr->TextureIndex].get() : nullptr;

				if (kisekiTex && kisekiSpr)
				{
					const vec2 texSz = vec2(kisekiTex->GetSize());
					const vec4 pr = kisekiSpr->PixelRegion;
					const bool fullTex = (pr.x <= 1.0f && pr.y <= 1.0f && pr.z >= texSz.x - 1.5f && pr.w >= texSz.y - 1.5f);
					const f32 uMin = (texSz.x > 0.0f) ? (pr.x / texSz.x) : 0.0f;
					const f32 uMax = (texSz.x > 0.0f) ? ((pr.x + pr.z) / texSz.x) : 1.0f;
					const f32 vMin = (texSz.y > 0.0f) ? (pr.y / texSz.y) : 0.0f;
					const f32 vMax = (texSz.y > 0.0f) ? ((pr.y + pr.w) / texSz.y) : 1.0f;
					// Bottom half of the 256x128 Kiseki texture contains the opaque glowing long-note ribbon
					const f32 vTop = vMin + (vMax - vMin) * 0.5f;
					const f32 vBot = vMax;
					const f32 uPeriodPx = std::max(64.0f, pr.z * 1.5f);

					std::array<Render::PositionTextureColorVertex, segmentCount * 2> verts {};
					f32 arcPx = 0.0f;
					const vec4 col(1.0f, 1.0f, 1.0f, Clamp(rib.opacity, 0.0f, 1.0f));
					for (i32 i = 0; i < segmentCount; ++i)
					{
						if (i > 0)
							arcPx += glm::distance(pts[i], pts[i - 1]);
						const f32 rawU = (arcPx / uPeriodPx) - rib.uvScroll * 1.15f;
						const f32 uCoord = fullTex
							? rawU
							: (uMin + (uMax - uMin) * (0.05f + 0.90f * (static_cast<f32>(i) / static_cast<f32>(segmentCount - 1))));
						verts[i * 2 + 0].Position = pts[i] + norms[i] * halfWidth;
						verts[i * 2 + 0].TextureCoordinates = vec2(uCoord, vTop);
						verts[i * 2 + 0].Color = col;
						verts[i * 2 + 1].Position = pts[i] - norms[i] * halfWidth;
						verts[i * 2 + 1].TextureCoordinates = vec2(uCoord, vBot);
						verts[i * 2 + 1].Color = col;
					}
					renderer.DrawVertices(
						verts.data(),
						verts.size(),
						Render::TexSamplerView(kisekiTex,
							fullTex ? TextureAddressMode::WrapRepeat : TextureAddressMode::ClampBorder,
							TextureAddressMode::ClampBorder,
							TextureFilter::Linear),
						AetBlendMode::Normal,
						PrimitiveType::TriangleStrip);
				}
				else if (f2xKisekiTex && f2xKisekiSpr)
				{
					// Comfy F2X KISEKI_LONG_ALL (256x512): 64px-tall strips ordered 0=Green(Tri), 1=Pink(Sq), 2=Blue(Cross), 3=Red(Cir), 4=Yellow(Star)
					const vec2 texSz = vec2(f2xKisekiTex->GetSize());
					const size_t strip = std::min<size_t>(kIdx, 4);
					const f32 stripH = 64.0f;
					const f32 vTop = (texSz.y > 0.0f) ? ((strip * stripH + 1.0f) / texSz.y) : 0.0f;
					const f32 vBot = (texSz.y > 0.0f) ? (((strip + 1) * stripH - 1.0f) / texSz.y) : 0.125f;
					const f32 uPeriodPx = std::max(64.0f, texSz.x * 1.5f);

					std::array<Render::PositionTextureColorVertex, segmentCount * 2> verts {};
					f32 arcPx = 0.0f;
					const vec4 col(1.0f, 1.0f, 1.0f, Clamp(rib.opacity, 0.0f, 1.0f));
					for (i32 i = 0; i < segmentCount; ++i)
					{
						if (i > 0)
							arcPx += glm::distance(pts[i], pts[i - 1]);
						const f32 uCoord = (arcPx / uPeriodPx) - rib.uvScroll * 1.15f;
						verts[i * 2 + 0].Position = pts[i] + norms[i] * halfWidth;
						verts[i * 2 + 0].TextureCoordinates = vec2(uCoord, vTop);
						verts[i * 2 + 0].Color = col;
						verts[i * 2 + 1].Position = pts[i] - norms[i] * halfWidth;
						verts[i * 2 + 1].TextureCoordinates = vec2(uCoord, vBot);
						verts[i * 2 + 1].Color = col;
					}
					renderer.DrawVertices(
						verts.data(),
						verts.size(),
						Render::TexSamplerView(f2xKisekiTex,
							TextureAddressMode::WrapRepeat,
							TextureAddressMode::ClampBorder,
							TextureFilter::Linear),
						AetBlendMode::Normal,
						PrimitiveType::TriangleStrip);
				}
				else
				{
					// Curved thick dual-layer fallback when spr_gam_extra.farc is absent
					const vec3 base = kLongColors[std::min<size_t>(static_cast<size_t>(rib.type), 6)];
					const f32 alpha = Clamp(rib.opacity * (rib.holding ? 0.95f : 0.78f), 0.0f, 1.0f);
					std::array<Render::PositionTextureColorVertex, segmentCount * 2> outerVerts {};
					std::array<Render::PositionTextureColorVertex, segmentCount * 2> innerVerts {};
					const vec4 outerCol(base, alpha * 0.55f);
					const vec4 innerCol(glm::mix(base, vec3(1.0f), 0.45f), alpha);
					for (i32 i = 0; i < segmentCount; ++i)
					{
						outerVerts[i * 2 + 0] = { pts[i] + norms[i] * halfWidth, vec2(0.0f), outerCol };
						outerVerts[i * 2 + 1] = { pts[i] - norms[i] * halfWidth, vec2(0.0f), outerCol };
						innerVerts[i * 2 + 0] = { pts[i] + norms[i] * (halfWidth * 0.52f), vec2(0.0f), innerCol };
						innerVerts[i * 2 + 1] = { pts[i] - norms[i] * (halfWidth * 0.52f), vec2(0.0f), innerCol };
					}
					renderer.DrawVertices(outerVerts.data(), outerVerts.size(), Render::TexSamplerView(nullptr), AetBlendMode::Normal, PrimitiveType::TriangleStrip);
					renderer.DrawVertices(innerVerts.data(), innerVerts.size(), Render::TexSamplerView(nullptr), AetBlendMode::Normal, PrimitiveType::TriangleStrip);
				}
			}

			// 2. Link Star connector beams (authentic LINK_LINE_01 / LINK_LINE_02 sprites when loaded)
			for (const auto& ln : frame.linkLines)
			{
				const vec2 p0(cx(ln.x0), ln.y0);
				const vec2 p1(cx(ln.x1), ln.y1);
				const vec2 delta = p1 - p0;
				const f32 len = glm::length(delta);
				if (len < 1.0f || ln.alpha <= 0.001f)
					continue;
				Spr* linkSpr = ln.glow
					? (sprites.NcLinkLineGlow ? sprites.NcLinkLineGlow : sprites.NcLinkLineNormal)
					: sprites.NcLinkLineNormal;
				const Tex* linkTex = (linkSpr && sprGameNC && InBounds(linkSpr->TextureIndex, sprGameNC->TexSet.Textures))
					? sprGameNC->TexSet.Textures[linkSpr->TextureIndex].get() : nullptr;
				if (linkTex && linkSpr)
				{
					const vec2 dir = delta / len;
					const vec2 nrm(dir.y, -dir.x);
					const f32 halfW = 40.0f * chartScale;
					const f32 edge = halfW * 0.375f;
					const vec2 a = p0 - dir * edge;
					const vec2 b = p1 + dir * edge;
					const vec2 texSz = vec2(linkTex->GetSize());
					const vec4 pr = linkSpr->PixelRegion;
					const f32 u0 = (texSz.x > 0.0f) ? (pr.x / texSz.x) : 0.0f;
					const f32 u1 = (texSz.x > 0.0f) ? ((pr.x + pr.z) / texSz.x) : 1.0f;
					const f32 v0 = (texSz.y > 0.0f) ? (pr.y / texSz.y) : 0.0f;
					const f32 v1 = (texSz.y > 0.0f) ? ((pr.y + pr.w) / texSz.y) : 1.0f;
					const vec4 col(1.0f, 1.0f, 1.0f, Clamp(ln.alpha, 0.0f, 1.0f));
					std::array<Render::PositionTextureColorVertex, 4> q {{
						{ a + nrm * halfW, vec2(u0, v0), col },
						{ a - nrm * halfW, vec2(u0, v1), col },
						{ b + nrm * halfW, vec2(u1, v0), col },
						{ b - nrm * halfW, vec2(u1, v1), col },
					}};
					renderer.DrawVertices(
						q.data(), q.size(),
						Render::TexSamplerView(linkTex, TextureAddressMode::ClampBorder, TextureAddressMode::ClampBorder, TextureFilter::Linear),
						AetBlendMode::Normal,
						PrimitiveType::TriangleStrip);
				}
				else
				{
					const vec3 col = ln.glow ? vec3(1.0f, 0.92f, 0.45f) : vec3(0.45f, 0.90f, 1.0f);
					DrawSegmentQuad(renderer, p0, p1, 32.0f * chartScale, vec4(col, ln.alpha * 0.38f));
					DrawSegmentQuad(renderer, p0, p1, 14.0f * chartScale, vec4(glm::mix(col, vec3(1.0f), 0.55f), ln.alpha * 0.95f));
				}
			}
		}

		void DrawNewClassicsOverlay(Render::Renderer2D& renderer, const PortableDsc::RenderFrame& frame, f32 chartScale, f32 inset, const PortableDsc::AdaptiveViewport* vp = nullptr, bool isMixUi = false) const
		{
			auto cx = [chartScale, inset](f32 x) { return inset + x * chartScale; };
			const f32 screenLeft = vp ? vp->left : 0.0f;
			const f32 screenRight = (vp && vp->right > vp->left + 100.0f) ? vp->right : 1920.0f;
			const f32 topOffset = vp ? vp->top : 0.0f;
			const f32 leftEdgeDx = screenLeft;
			const f32 tzExtraY = isMixUi ? 52.0f : 0.0f; // Avoid overlapping lower Mix/Tap Mode difficulty badge
			const Transform2D tzShift(vec2(leftEdgeDx, topOffset + tzExtraY));
			SetAetSprGetter(renderer);

			// 1. Active Rush Notes & Mash/Pop Effects (1:1 with nc-main/src/game/target.cpp + nc_state.cpp)
			const Transform2D ncFullTf(vec2(0.0f), vec2(0.0f), 0.0f, vec2(ncExtraScale), 1.0f);

			// 1a. Per-mash shockwave rings (hit_eff00) and final pop burst (bal_hit_eff)
			for (const auto& eff : frame.rushEffects)
			{
				const vec2 pos(cx(eff.x), eff.y);
				if (eff.pop)
				{
					if (layers.NcBalHitEff)
					{
						Transform2D tf(pos);
						tf.Scale = vec2(eff.scale * ncExtraScale);
						const f32 fr = eff.elapsed * 60.0f;
						if (fr < layers.NcBalHitEff->EndFrame)
							renderer.Aet().DrawLayer(*layers.NcBalHitEff, fr, tf);
					}
				}
				else if (layers.HitEffects[0])
				{
					Transform2D tf(pos);
					tf.Scale = vec2(eff.scale);
					const f32 fr = eff.elapsed * 60.0f;
					if (fr < layers.HitEffects[0]->EndFrame)
						renderer.Aet().DrawLayer(*layers.HitEffects[0], fr, tf);
				}
			}

			// 1b. Active Rush Note: floating mini-button particles (target_balloon_eff layout) + scaling button_*_bal AET + arcade +SCORE digits
			for (const auto& rn : frame.rushNotes)
			{
				const vec2 pos(cx(rn.x), rn.y);
				const f32 rushScale = 1.0f + rn.scale; // grows smoothly from 1.0x -> 2.0x as hits increase
				const size_t bKind =
					(rn.type == PortableDsc::ButtonType::Triangle) ? 0 :
					(rn.type == PortableDsc::ButtonType::Square) ? 1 :
					(rn.type == PortableDsc::ButtonType::Cross) ? 2 :
					(rn.type == PortableDsc::ButtonType::Circle) ? 3 : 4;

				// DrawBalloonEffect (nc_target.cpp:678-705): target_balloon_eff provides layout positions/scales/opacities for flying mini-buttons
				if (layers.NcBalloonEff && sprGameNC)
				{
					const Spr* noteSpr = sprites.NcBalloonNote[bKind];
					const Tex* noteTex = (noteSpr && InBounds(noteSpr->TextureIndex, sprGameNC->TexSet.Textures))
						? sprGameNC->TexSet.Textures[noteSpr->TextureIndex].get() : nullptr;
					if (noteSpr && noteTex)
					{
						const f32 span = std::max(1.0f, layers.NcBalloonEff->EndFrame - layers.NcBalloonEff->StartFrame);
						const f32 effFrame = layers.NcBalloonEff->StartFrame + std::fmod(std::max(0.0f, rn.elapsed) * 60.0f, span);
						Aet::Util::ObjCache balloonObjs;
						Aet::Util::GetAddObjectsAt(balloonObjs, *layers.NcBalloonEff, effFrame);
						for (const auto& obj : balloonObjs)
						{
							if (!obj.IsVisible || obj.Transform.Opacity <= 0.005f) continue;
							// FT_BUTTON_* / N_BUTTON_TOUCH in spr_gam_extra are 1080p-sized (100x94), while target_balloon_eff
							// is authored at 720p (1/ncExtraScale matches button_*_bal's internal 0.667 sprite scale).
							const vec2 drawPos = pos + obj.Transform.Position * rushScale;
							const vec2 drawScale = obj.Transform.Scale * (1.0f / ncExtraScale);
							const vec2 origin = noteSpr->GetSize() * 0.5f;
							renderer.Draw(Render::RenderCommand2D(
								Render::TexSamplerView(noteTex), origin, drawPos, 0.0f, drawScale,
								noteSpr->PixelRegion, Graphics::AetBlendMode::Normal,
								Clamp(obj.Transform.Opacity, 0.0f, 1.0f)));
						}
					}
				}

				// Active Rush Button AET (button_sankaku_bal / maru / batsu / shikaku / touch_bal)
				// Frame holds at "bal" (369) until length_remaining <= flying_time, then advances "bal_start" (480) -> "bal_end" (840) with rotating hand & RUSH label!
				const size_t btnIdx = static_cast<size_t>(rn.type);
				const auto& rushBtnLayer = (btnIdx < layers.ButtonsRush.size()) ? layers.ButtonsRush[btnIdx] : nullptr;
				if (rushBtnLayer)
				{
					const f32 balF = rushBtnLayer->FindMarkerFrame("bal").value_or(369.0f);
					const f32 startF = rushBtnLayer->FindMarkerFrame("bal_start").value_or(480.0f);
					const f32 endF = rushBtnLayer->FindMarkerFrame("bal_end").value_or(840.0f);
					const f32 frameF = (rn.handProgress >= 0.0f)
						? (startF + (endF - startF) * Clamp(rn.handProgress, 0.0f, 0.998f))
						: balF;
					Transform2D tf(pos);
					tf.Scale = vec2(rushScale * ncExtraScale);
					renderer.Aet().DrawLayer(*rushBtnLayer, frameF, tf);
				}
				else if (btnIdx < layers.Buttons.size() && layers.Buttons[btnIdx])
				{
					Transform2D tf(pos);
					tf.Scale = vec2(rushScale);
					renderer.Aet().DrawLayer(*layers.Buttons[btnIdx], 360.0f, tf);
				}

				// Baked white/silver arcade +SCORE popup right above the Rush Note (CHANCE_NUM_00..09 + PLUS, matching SetBonusText in nc_game.cpp:217,233)
				if (rn.scoreBonus > 0)
				{
					char buf[16] = {};
					std::snprintf(buf, sizeof(buf), "+%d", Clamp(rn.scoreBonus, 0, 99999));
					const size_t len = std::strlen(buf);
					const f32 digitScale = 0.85f;
					const f32 digitStep = 31.0f * digitScale;
					const f32 totalW = static_cast<f32>(len) * digitStep;
					const vec2 basePos(pos.x - totalW * 0.5f + digitStep * 0.5f, pos.y - (134.0f + rn.scale * 24.0f));
					bool drewBaked = false;
					for (size_t i = 0; i < len; ++i)
					{
						const int idx = (buf[i] == '+') ? 10 : (buf[i] >= '0' && buf[i] <= '9' ? (buf[i] - '0') : -1);
						if (idx >= 0 && InBounds(idx, sprites.ChanceNumbers) && sprites.ChanceNumbers[idx])
						{
							DrawSpriteCentered(renderer, sprites.ChanceNumbers[idx], vec2(basePos.x + static_cast<f32>(i) * digitStep, basePos.y), vec2(digitScale));
							drewBaked = true;
						}
						else if (idx >= 0 && InBounds(idx, layers.MaxSlideNumbers) && layers.MaxSlideNumbers[idx])
						{
							Transform2D ntf(vec2(basePos.x + static_cast<f32>(i) * digitStep, basePos.y));
							ntf.Scale = vec2(digitScale);
							renderer.Aet().DrawLayer(*layers.MaxSlideNumbers[idx], 35.0f, ntf);
							drewBaked = true;
						}
					}
					if (!drewBaked)
					{
						if (const auto* font = GetFont36())
						{
							Graphics::Transform2D tf(vec2(pos.x - totalW * 0.5f, basePos.y - 18.0f));
							tf.Scale = vec2(0.75f);
							renderer.Font().DrawBorder(*font, buf, tf, vec3(0.95f, 0.98f, 1.0f));
						}
					}
				}
			}

			// 2. Chance Time HUD (fallback bar if aet_gam_extra is absent + Start/Success/End banners)
			const auto& ct = frame.chanceTime;
			const f32 ctSlideRaw = Clamp(ct.slideProgress, 0.0f, 1.0f);
			if (ct.active || ctSlideRaw > 0.001f)
			{
				const size_t gIdx = static_cast<size_t>(std::clamp(ct.fillRate, 0, 15));
				if (!layers.NcChanceGauge[gIdx])
				{
					// Crisp fallback Chance Time star gauge bar along top-center when aet_gam_extra is not mounted
					const f32 barW = 420.0f, barH = 18.0f;
					const f32 midX = (screenLeft + screenRight) * 0.5f;
					const vec2 barPos(midX - barW * 0.5f, topOffset + 96.0f);
					renderer.Draw(Render::RenderCommand2D(barPos - vec2(4.0f), vec2(barW + 8.0f, barH + 8.0f), vec4(0.05f, 0.08f, 0.18f, 0.78f)));
					const f32 fillFrac = static_cast<f32>(ct.fillRate) / 15.0f;
					const vec4 fillCol = (ct.fillRate >= 15) ? vec4(1.0f, 0.88f, 0.25f, 0.98f) : vec4(0.32f, 0.82f, 1.0f, 0.95f);
					renderer.Draw(Render::RenderCommand2D(barPos, vec2(barW * fillFrac, barH), fillCol));
					if (const auto* font = GetFont36())
					{
						Graphics::Transform2D tf(vec2(midX - 125.0f, topOffset + 64.0f));
						tf.Scale = vec2(0.62f);
						renderer.Font().DrawBorder(*font, ct.fillRate >= 15 ? "CHANCE TIME MAX!" : "CHANCE TIME", tf, vec3(1.0f, 0.92f, 0.35f));
					}
				}
			}
			if (ct.bannerElapsed >= 0.0f && ct.bannerKind > 0)
			{
				const auto& bannerLayer = (ct.bannerKind == 1) ? layers.NcChanceStartTxt
					: (ct.bannerKind == 2 ? layers.NcChanceSuccessTxt : layers.NcChanceEndTxt);
				if (bannerLayer)
				{
					const f32 f = ct.bannerElapsed * 60.0f;
					if (f <= std::max(1.0f, bannerLayer->EndFrame - 1.0f))
						DrawNativeGraph(renderer, bannerLayer, f, ncFullTf);
				}
				else if (const auto* font = GetFont36())
				{
					const char* msg = (ct.bannerKind == 1) ? "CHANCE TIME START!"
						: (ct.bannerKind == 2 ? "CHANCE TIME SUCCESS!" : "CHANCE TIME END");
					const vec3 col = (ct.bannerKind == 2) ? vec3(1.0f, 0.92f, 0.25f) : vec3(0.45f, 0.92f, 1.0f);
					Graphics::Transform2D tf(vec2(730.0f, 220.0f));
					tf.Scale = vec2(0.95f);
					renderer.Font().DrawBorder(*font, msg, tf, col);
				}
			}

			// 3. Technical Zone HUD + banners
			const auto& tz = frame.techZone;
			if (tz.active)
			{
				if (layers.NcTzBonusZone)
				{
					const char* stMarker = tz.failed ? "st_fail_lp" : "st_lp";
					const char* edMarker = tz.failed ? "ed_fail_lp" : "ed_lp";
					const auto lpStart = layers.NcTzBonusZone->FindMarkerFrame(stMarker)
						.value_or(layers.NcTzBonusZone->FindMarkerFrame("st_lp").value_or(0.0f));
					const auto lpEnd = layers.NcTzBonusZone->FindMarkerFrame(edMarker)
						.value_or(layers.NcTzBonusZone->FindMarkerFrame("ed_lp").value_or(layers.NcTzBonusZone->EndFrame));
					const f32 span = std::max(1.0f, lpEnd - lpStart);
					const f32 f = lpStart + static_cast<f32>(std::fmod(std::max(0.0, frame.hud.playbackTime) * 60.0, static_cast<double>(span)));
					DrawNativeGraph(renderer, layers.NcTzBonusZone, f, tzShift);

					// Draw remaining note count right-aligned inside the native NOTES LEFT: anchor slot
					// using the baked New Classics sprite font (NUM33X42 / NUM37X41 / NUM60X64, matching nc-main/src/game/tech_zone.cpp)!
					vec2 numPos(300.0f + leftEdgeDx, 160.0f + topOffset + tzExtraY);
					Spr* tzNumSpr = sprites.NcTzNumFT;
					vec2 glyphSize(33.0f, 42.0f);
					vec2 drawSize(33.0f, 42.0f);
					if (auto comp = layers.NcTzBonusZone->GetCompItem())
					{
						std::shared_ptr<Aet::Layer> anchor;
						if ((anchor = comp->FindLayer("p_notes_num_ft_rt")) != nullptr)
						{
							tzNumSpr = sprites.NcTzNumFT;
							glyphSize = vec2(33.0f, 42.0f);
							drawSize = vec2(33.0f, 42.0f);
						}
						else if ((anchor = comp->FindLayer("p_notes_num_mm_rt")) != nullptr)
						{
							tzNumSpr = sprites.NcTzNumMM;
							glyphSize = vec2(37.0f, 41.0f);
							drawSize = vec2(37.0f, 41.0f);
						}
						else if ((anchor = comp->FindLayer("p_notes_num_rt")) != nullptr)
						{
							tzNumSpr = sprites.NcTzNumF;
							glyphSize = vec2(60.0f, 64.0f);
							drawSize = vec2(45.0f, 48.0f);
						}
						if (anchor && anchor->LayerVideo && layers.NcTzBonusZone->LayerVideo)
						{
							const f32 subF = f - layers.NcTzBonusZone->StartFrame;
							auto subTf = Aet::Util::GetTransformAt(anchor->LayerVideo->Transform, subF);
							const auto parentTf = Aet::Util::GetTransformAt(layers.NcTzBonusZone->LayerVideo->Transform, f);
							Aet::Util::CombineTransforms(parentTf, subTf);
							numPos = subTf.Position + vec2(leftEdgeDx, topOffset + tzExtraY);
						}
					}
					const Tex* tzNumTex = (tzNumSpr && sprGameNcTz && InBounds(tzNumSpr->TextureIndex, sprGameNcTz->TexSet.Textures))
						? sprGameNcTz->TexSet.Textures[tzNumSpr->TextureIndex].get() : nullptr;
					if (tzNumTex && tzNumSpr)
					{
						i32 value = std::clamp(tz.remaining, 0, 999);
						const vec4 tint = tz.failed ? vec4(0.5f, 0.5f, 0.5f, 1.0f) : vec4(1.0f, 1.0f, 1.0f, 1.0f);
						const vec4 pr = tzNumSpr->PixelRegion;
						for (i32 i = 0; i < 3; ++i)
						{
							const i32 digit = value % 10;
							value /= 10;
							if (digit == 0 && value == 0 && i > 0)
								break;
							const vec4 srcRegion(pr.x + glyphSize.x * static_cast<f32>(digit), pr.y, glyphSize.x, glyphSize.y);
							// SPR_ATTR_CTR_RT: right-top aligned at (numPos.x - drawSize.x * i, numPos.y)
							const vec2 dstPos(numPos.x - drawSize.x * static_cast<f32>(i + 1), numPos.y);
							Render::RenderCommand2D cmd(
								Render::TexSamplerView(tzNumTex), vec2(0.0f), dstPos, 0.0f,
								vec2(drawSize.x / glyphSize.x, drawSize.y / glyphSize.y),
								srcRegion, AetBlendMode::Normal, 1.0f);
							cmd.CornerColors = { tint, tint, tint, tint };
							renderer.Draw(cmd);
						}
					}
					else if (const auto* font = GetFont36())
					{
						char buf[16];
						std::snprintf(buf, sizeof(buf), "%d", std::max(0, tz.remaining));
						const f32 scale = 0.85f;
						const vec2 textSz = renderer.Font().Measure(*font, buf) * scale;
						Graphics::Transform2D tf(vec2(numPos.x - textSz.x, numPos.y));
						tf.Scale = vec2(scale);
						renderer.Font().DrawBorder(*font, buf, tf, tz.failed ? vec3(0.55f, 0.55f, 0.55f) : vec3(1.0f, 1.0f, 1.0f));
					}
				}
				else
				{
					// Clean Future Tone-styled Technical Zone pill at top-right under score (fallback when aet_ncgam_tz is absent)
					const vec2 boxPos(screenRight - 440.0f, topOffset + 118.0f);
					const vec2 boxSize(390.0f, 64.0f);
					const vec4 bgCol = tz.failed ? vec4(0.32f, 0.12f, 0.16f, 0.82f) : vec4(0.06f, 0.18f, 0.34f, 0.84f);
					const vec4 barCol = tz.failed ? vec4(0.85f, 0.25f, 0.30f, 0.95f) : vec4(0.22f, 0.88f, 1.0f, 0.95f);
					renderer.Draw(Render::RenderCommand2D(boxPos, boxSize, bgCol));
					renderer.Draw(Render::RenderCommand2D(boxPos, vec2(8.0f, boxSize.y), barCol));
					if (const auto* font = GetFont36())
					{
						char buf[64];
						if (tz.failed)
							std::snprintf(buf, sizeof(buf), "TECH ZONE  MISS");
						else
							std::snprintf(buf, sizeof(buf), "TECH ZONE  %d", tz.remaining);
						Graphics::Transform2D tf(vec2(boxPos.x + 25.0f, boxPos.y + 16.0f));
						tf.Scale = vec2(0.72f);
						renderer.Font().DrawBorder(*font, buf, tf, tz.failed ? vec3(1.0f, 0.55f, 0.55f) : vec3(0.65f, 0.96f, 1.0f));
					}
				}
			}
			if (tz.bannerElapsed >= 0.0f && tz.bannerKind > 0)
			{
				const auto& tzLayer = (tz.bannerKind == 1) ? layers.NcTzStartTxt
					: (tz.bannerKind == 2 ? layers.NcTzCompleteTxt : layers.NcTzEndTxt);
				if (tzLayer)
				{
					const f32 f = tz.bannerElapsed * 60.0f;
					if (f <= std::max(1.0f, tzLayer->EndFrame - 1.0f))
						DrawNativeGraph(renderer, tzLayer, f);
				}
				else if (const auto* font = GetFont36())
				{
					const char* msg = (tz.bannerKind == 1) ? "TECHNICAL ZONE START!"
						: (tz.bannerKind == 2 ? "TECHNICAL ZONE COMPLETE!" : "TECHNICAL ZONE END");
					const vec3 col = (tz.bannerKind == 2) ? vec3(0.45f, 1.0f, 0.65f) : vec3(0.45f, 0.90f, 1.0f);
					Graphics::Transform2D tf(vec2(700.0f, 170.0f));
					tf.Scale = vec2(0.88f);
					renderer.Font().DrawBorder(*font, msg, tf, col);
				}
			}
		}

		void DrawArcadeHUD(Render::Renderer2D& renderer, const PortableDsc::ArcadeHUDData& hud) const
		{
			const bool tapMode = hud.Modifiers.tapMode || hud.ClassicControls;
			ApplyGameCommonMode(tapMode, &renderer);
			if (aetGameCommon == nullptr || sprGameCommon == nullptr || aetGame == nullptr || sprGame == nullptr || sprFont36 == nullptr)
				return;

			const auto playbackFrame = hud.PlaybackTime.ToFrames();
			const bool isMixUi = appliedMixMode;
			const bool inDanger = (hud.SafetyTimeRemaining <= 0.0 && hud.Life > 0 && hud.Life <= 64);
			// Future Tone / Tap Mode adaptive layout (from reference release 2026-12-21):
			// anchor edge elements to physical screen edges and stretch bottom ribbons on all aspect ratios.
			const f32 screenLeft = hud.ScreenLeft;
			const f32 screenRight = (hud.ScreenRight > hud.ScreenLeft + 100.0f) ? hud.ScreenRight : 1920.0f;
			const f32 topOff = hud.TopOffset;
			const f32 botOff = hud.BottomOffset;
			const f32 leftEdgeDx = screenLeft;
			const f32 rightEdgeDx = screenRight - 1920.0f;
			const Graphics::Transform2D topLeftShift(vec2(leftEdgeDx, topOff));
			const Graphics::Transform2D topRightShift(vec2(rightEdgeDx, topOff));
			Graphics::Transform2D bottomShift(vec2(screenLeft, botOff));
			bottomShift.Scale.x = (screenRight - screenLeft) / 1920.0f;
			// Match SetNormalFrameAction(ui, false, 1.0f) from nc-main/src/game/chance_time.cpp:13:
			// slide out & fade normal FrameUp / FrameBottom (LYRICS watermark + wave ribbons) during Console Chance Time
			// so they never overlap the black Chance Time frames or Chance Star gauge.
			const f32 ctSlide = Clamp(hud.ChanceTimeSlide, 0.0f, 1.0f);
			if (ctSlide < 0.999f)
			{
				const f32 inv = 1.0f - ctSlide;
				const f32 ctEased = 1.0f - inv * inv * inv;
				Graphics::Transform2D frameTopShift = topLeftShift;
				Graphics::Transform2D frameBottomShift = bottomShift;
				frameTopShift.Position.y -= ctEased * 90.0f;
				frameTopShift.Opacity = 1.0f - ctEased;
				frameBottomShift.Position.y += ctEased * 150.0f;
				frameBottomShift.Opacity = 1.0f - ctEased;
				DrawThemeFrames(renderer, playbackFrame, inDanger, !isMixUi, frameTopShift, frameBottomShift, rightEdgeDx);
			}

			// 1. Life Gauge: anchored to top-left of screen without changing proportions.
			TryDrawActiveLayerLooped(renderer, layers.LifeGauge, playbackFrame, topLeftShift);
			const auto startTf = (layers.LifeGaugeStartL != nullptr) ? TryGetTransform(layers.LifeGaugeStartL, playbackFrame) : Transform2D(vec2(135.0f, 60.0f));
			const auto endTf = (layers.LifeGaugeEndR != nullptr) ? TryGetTransform(layers.LifeGaugeEndR, playbackFrame) : Transform2D(vec2(1321.0f, 60.0f));
			const f32 barScaleX = (startTf.Scale.x > 0.01f) ? startTf.Scale.x : 1.0f;
			const f32 barScaleY = (startTf.Scale.y > 0.01f) ? startTf.Scale.y : 1.0f;
			const f32 startX = (startTf.Position.x - startTf.Origin.x * barScaleX) + leftEdgeDx;
			const f32 endScaleX = (endTf.Scale.x > 0.01f) ? endTf.Scale.x : barScaleX;
			const f32 endX = endTf.Position.x + leftEdgeDx;
			const f32 totalBarWidth = std::max(24.0f, endX - startX);
			const f32 barTopY = (startTf.Position.y - startTf.Origin.y * barScaleY) + topOff;
			const f32 nativeGaugeH = (sprites.GaugeEdgeNormal != nullptr && sprites.GaugeEdgeNormal->PixelRegion.w > 0.5f)
				? sprites.GaugeEdgeNormal->PixelRegion.w : 22.0f;
			const f32 barCenterY = barTopY + (nativeGaugeH * 0.5f) * barScaleY;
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
					const f32 midH = std::max(1.0f, mSpr->PixelRegion.w);
					const f32 drawH = sprH * barScaleY;
					const f32 edgeW = eSpr->PixelRegion.z * barScaleX;
					const f32 fillW = std::max(edgeW * 2.0f, width);
					const f32 midW = std::max(0.0f, fillW - edgeW * 2.0f);
					const vec2 eOrigin(0.0f, sprH * 0.5f);
					const vec2 mOrigin(0.0f, midH * 0.5f);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(eTex), eOrigin, vec2(startX, barCenterY), 0.0f, vec2(barScaleX, barScaleY), eSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
					if (midW > 0.0f)
						renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(mTex), mOrigin, vec2(startX + edgeW, barCenterY), 0.0f, vec2(midW / std::max(1.0f, mSpr->PixelRegion.z), drawH / midH), mSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(eTex), eOrigin, vec2(startX + fillW, barCenterY), 0.0f, vec2(-endScaleX, barScaleY), eSpr->PixelRegion, Graphics::AetBlendMode::Normal, opacity));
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
			DrawDifficultyBadge(renderer, hud.Difficulty, playbackFrame, vec2(leftEdgeDx, topOff));
			if (const auto* font = GetFont36(); font != nullptr && !hud.SongTitle.empty() && IsLayerActive(layers.SongTitle))
			{
				auto titleTf = TryGetTransform(layers.SongTitle, playbackFrame);
				titleTf.Position.x += leftEdgeDx;
				titleTf.Position.y += topOff;
				if (const auto& vid = layers.SongTitle->GetVideoItem(); vid != nullptr && vid->Size.x > 0 && vid->Size.y > 0)
				{
					const f32 nativeFontH = std::max(1.0f, static_cast<f32>(font->GetFontSize().y));
					const vec2 measured = renderer.Font().Measure(*font, hud.SongTitle);
					if (static_cast<f32>(vid->Size.y) < nativeFontH - 1.5f)
					{
						// 720p-authored / compact UI mod placeholders (e.g. X UI vid=(720,24) @ scale=1.5):
						// normalize font36 scale to match the sleek placeholder height instead of overscaling to 54px!
						const f32 boxW = static_cast<f32>(vid->Size.x) * std::abs(titleTf.Scale.x);
						const f32 boxH = static_cast<f32>(vid->Size.y) * std::abs(titleTf.Scale.y);
						const vec2 topLeft = titleTf.Position - titleTf.Origin * titleTf.Scale;
						const f32 targetH = std::min(boxH * 0.84f, 30.0f);
						f32 sc = targetH / nativeFontH;
						if (measured.x * sc > boxW)
							sc *= (boxW / std::max(1.0f, measured.x * sc));
						titleTf.Origin = vec2(0.0f);
						const f32 drawTextH = nativeFontH * sc;
						const f32 centerY = std::max(topLeft.y + boxH * 0.5f, topOff + 25.0f);
						titleTf.Position = vec2(topLeft.x, centerY - drawTextH * 0.5f);
						titleTf.Scale = vec2(sc);
					}
					else
					{
						const f32 maxW = static_cast<f32>(vid->Size.x);
						if (measured.x > maxW)
							titleTf.Scale *= (maxW / std::max(1.0f, measured.x));
					}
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
						? vec2((screenLeft + screenRight) * 0.5f, topOff + 18.0f)
						: vec2(screenRight - 215.0f, topOff + 92.0f);
					renderer.Font().DrawBorder(*font, "AUTOPLAY", ScaledTextTransform(autoPos, 0.68f), vec3(0.45f, 0.95f, 1.0f));
				}
			}

			// 3. Top-right Score (locked onto native frame_up_ft SCORE plate placeholders)
			DrawScoreDigits(renderer, hud.TotalScore, vec2(1868.0f + rightEdgeDx, topOff + 40.0f), 48.0f, 1.0f, playbackFrame, true, topOff, rightEdgeDx);

			// Integrated engine top-center semi-transparent Pause notch (double-tap activated, flush to top edge)
			if (hud.ShowTouchPauseButton)
			{
				EnsureCustomUiIcons(renderer);
				const f32 cx = (screenLeft + screenRight) * 0.5f;
				const f32 py = topOff;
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
					lyricTf.Position.y += botOff;
					if (std::abs(lyricTf.Scale.x) > 0.01f && std::abs(lyricTf.Scale.y) > 0.01f && lyricTf.Position.y < 1075.0f)
					{
						if (const auto& vid = layers.SongLyric->GetVideoItem(); vid != nullptr && vid->Size.x > 0 && vid->Size.y > 0)
						{
							const f32 nativeFontH = std::max(1.0f, static_cast<f32>(font->GetFontSize().y));
							if (static_cast<f32>(vid->Size.y) < nativeFontH - 1.5f)
							{
								const f32 boxW = static_cast<f32>(vid->Size.x) * std::abs(lyricTf.Scale.x);
								const f32 boxH = static_cast<f32>(vid->Size.y) * std::abs(lyricTf.Scale.y);
								const vec2 topLeft = lyricTf.Position - lyricTf.Origin * lyricTf.Scale;
								const f32 targetH = std::min(boxH * 0.70f, 29.0f);
								f32 sc = targetH / nativeFontH;
								const vec2 measured = renderer.Font().Measure(*font, hud.CurrentLyric);
								if (measured.x * sc > boxW)
									sc *= (boxW / std::max(1.0f, measured.x * sc));
								lyricTf.Origin = vec2(0.0f);
								lyricTf.Position = vec2(topLeft.x, topLeft.y + (boxH - nativeFontH * sc) * 0.5f);
								lyricTf.Scale = vec2(sc);
							}
						}
						renderer.Font().DrawBorder(*font, hud.CurrentLyric, lyricTf);
					}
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
				// The red vertical marker (song_energy_edge_line02 / song_energy_edge_line) stays fixed on the Stage Clear border.
				const auto& edgeLineLayer = IsLayerActive(layers.SongEnergyEdgeLine02) ? layers.SongEnergyEdgeLine02 : layers.SongEnergyEdgeLine;
				if (border > 0.0f && border < 100.0f)
					TryDrawActiveLayer(renderer, edgeLineLayer, border, energyShift);

				if (hud.CannotClear)
				{
					TryDrawActiveLayerLooped(renderer, layers.SongEnergyNotClear, playbackFrame, energyShift);
					TryDrawActiveLayer(renderer, layers.SongEnergyNotClearText, border, energyShift);
				}
				else
				{
					TryDrawActiveLayer(renderer, layers.SongEnergyClearText, border, energyShift);
				}

				// Border / Great / Excellent pace markers advance with evaluated progress.
				const f32 evalScale = Clamp(static_cast<f32>(hud.EvaluatedPercent) / 100.0f, 0.0f, 1.0f);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorderExcellent, excellentBorder * evalScale, energyShift);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorderGreat, greatBorder * evalScale, energyShift);
				TryDrawActiveLayer(renderer, layers.SongEnergyBorder, border * evalScale, energyShift);

				const auto& numArr = reached ? sprites.EnergyReachNumbers : sprites.EnergyNumbers;
				Spr* dotSpr = reached ? sprites.EnergyReachDot : sprites.EnergyDot;
				Spr* perSpr = reached ? sprites.EnergyReachPercent : sprites.EnergyPercent;

				const bool hasDecimalSlots = (layers.EnergyDigits[3] != nullptr && layers.EnergyDigits[4] != nullptr && layers.EnergyDigits[5] != nullptr && layers.EnergyDigits[6] != nullptr); // all 7 slots exist in PS4, omitted in Mix Mode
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
					// Keep Mix Mode whole-% counter comfortably inside the right screen edge on ultrawide phones
					auto drawMixSlot = [&](size_t idx, Spr* spr, vec2 fallbackPos)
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
						pos.x = energyShift.Position.x + pos.x * energyShift.Scale.x - 16.0f;
						pos.y += energyShift.Position.y;
						sc.x *= energyShift.Scale.x;
						DrawSpriteCentered(renderer, spr, pos, sc);
					};
					if (d100 > 0) drawMixSlot(6, numArr[Clamp(d100, 0, 9)], vec2(1836.0f, 88.0f));
					if (d100 > 0 || d10 > 0) drawMixSlot(5, numArr[d10], vec2(1856.0f, 88.0f));
					drawMixSlot(4, numArr[d1], vec2(1877.0f, 88.0f));
					drawMixSlot(0, perSpr, vec2(1891.0f, 95.0f));
				}
			}

			if (hud.DrawTouchControls)
				DrawGameplayTouchControls(renderer, hud);
		}

		void DrawGameplayTouchControls(Render::Renderer2D& renderer, const PortableDsc::ArcadeHUDData& hud) const
		{
			const bool tapMode = hud.Modifiers.tapMode || hud.ClassicControls;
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
			// Apply UI mod overlays for PS4 Option menu (lowest -> highest priority).
			const auto uniqueRoots = DeduplicateModRootsInPriorityOrder(PortableDsc::GetGlobalModRoots());
			const auto lang = PortableDsc::GetAssetLanguage();
			for (auto rit = uniqueRoots.rbegin(); rit != uniqueRoots.rend(); ++rit)
			{
				if (frontendFtOption)
				{
					const std::string ps4OptSpr = PortableDsc::FindMod2DFile(*rit, "spr_ps4_option.farc", lang);
					const std::string nswOptSpr = PortableDsc::FindMod2DFile(*rit, "spr_nswgam_option.farc", lang);
					if (!ps4OptSpr.empty())
					{
						if (auto modSpr = LoadSprSetAuto(ps4OptSpr))
							MergeModSprSet(*frontendFtOption, *modSpr, "PS4_OPTION_", renderer, true);
					}
					else if (!nswOptSpr.empty())
					{
						if (auto modSpr = LoadSprSetAuto(nswOptSpr))
							MergeModSprSet(*frontendFtOption, *modSpr, "PS4_OPTION_", renderer, false);
					}
				}
				if (const std::string ps4OptAet = PortableDsc::FindMod2DFile(*rit, "aet_ps4_option.bin", lang); !ps4OptAet.empty())
				{
					if (auto modAet = IO::File::Load<AetSet>(ps4OptAet); modAet && !modAet->GetScenes().empty())
						frontendFtOptionAet = std::move(modAet);
				}
			}
			sprLookupValid = false;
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
				// Apply UI mod overlays for Customization / Module Select (lowest -> highest priority),
				// keeping VRAM bounded by only uploading textures for sprites actually rendered by our Custom UI.
				const auto uniqueRoots = DeduplicateModRootsInPriorityOrder(PortableDsc::GetGlobalModRoots());
				const auto lang = PortableDsc::GetAssetLanguage();
				if (!uniqueRoots.empty() && frontendCustomSpr)
				{
					std::unordered_set<std::string> allowedCustomSprs;
					for (const auto& sp : frontendCustomSpr->Sprites)
					{
						if (sp.TextureIndex >= 0 && static_cast<size_t>(sp.TextureIndex) < frontendCustomSpr->TexSet.Textures.size())
						{
							const auto& t = frontendCustomSpr->TexSet.Textures[sp.TextureIndex];
							if (t && (sp.Name.find("CUSTOM_SOUND_") != std::string::npos ||
								sp.Name.find("CUSTOM_MENU_") != std::string::npos ||
								sp.Name.find("CUSTOM_CONFIG_CTRL_ICON_BASE") != std::string::npos ||
								!t->MipMapsArray.empty()))
								allowedCustomSprs.insert(sp.Name);
						}
					}
					for (auto rit = uniqueRoots.rbegin(); rit != uniqueRoots.rend(); ++rit)
					{
						if (const std::string p = PortableDsc::FindMod2DFile(*rit, "aet_nswgam_custom.bin", lang); !p.empty())
						{
							if (auto modAet = IO::File::Load<AetSet>(p); modAet && !modAet->GetScenes().empty())
								frontendCustomAet = std::move(modAet);
						}
						if (const std::string p = PortableDsc::FindMod2DFile(*rit, "spr_nswgam_custom.farc", lang); !p.empty())
						{
							if (auto modSpr = LoadSprSetAuto(p))
								MergeModSprSet(*frontendCustomSpr, *modSpr, "NSWGAM_CUSTOM_", renderer, false, {}, allowedCustomSprs.empty() ? nullptr : &allowedCustomSprs);
						}
					}
					sprLookupValid = false;
				}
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

			if (data.mode == PortableDsc::FrontendMode::Options && data.optionCursor == PortableDsc::OptionMenu::ModsList) {
				using ML = PortableDsc::RenderFrontendData::ModListLayout;
				const i32 total = static_cast<i32>(data.mountLabels.size());
				const i32 scroll = ML::ClampScroll(data.modScrollOffset, total);
				const i32 visCount = std::min(total - scroll, ML::kVisibleRows);
				if (point.x >= ML::kLeftX - 24.0f && point.x <= ML::kLeftX + ML::kWidth + 24.0f &&
					point.y >= ML::kTopY - 8.0f && point.y <= ML::kTopY + visCount * ML::kStride + 8.0f)
				{
					const i32 row = Clamp(static_cast<i32>(std::floor((point.y - ML::kTopY) / ML::kStride)), 0, std::max(0, visCount - 1));
					if (row >= 0 && row < visCount)
						return { Kind::ModItem, scroll + row, 0 };
				}
				// Scroll up / down buttons on the right side of the mod list when > 9 mods
				if (total > ML::kVisibleRows && point.x >= ML::kLeftX + ML::kWidth + 14.0f && point.x <= ML::kLeftX + ML::kWidth + 78.0f)
				{
					if (point.y >= ML::kTopY && point.y <= ML::kTopY + 70.0f)
						return { Kind::ModScroll, 0, -1 };
					if (point.y >= ML::kTopY + ML::kVisibleRows * ML::kStride - 82.0f && point.y <= ML::kTopY + ML::kVisibleRows * ML::kStride - 12.0f)
						return { Kind::ModScroll, 0, 1 };
				}
				return {};
			}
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
				// Closed Modifiers plate directly underneath the Start Rhythm Game button
				if (point.x >= 895.0f && point.x <= 1215.0f && point.y >= 870.0f && point.y <= 994.0f)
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
				// Generous touch-friendly Favorite toggle on top-right corner of selected jacket (below GAMEPLAY STYLE plate)
				if (!data.songs.empty() && point.x >= 1762.0f && point.x <= 1874.0f &&
					point.y >= 254.0f && point.y <= 346.0f)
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
				// Start Rhythm Game button (slightly lowered above Modifiers plate) — hit-test both AET bounds & generous rect!
				if (!data.songs.empty()) {
					if (point.x >= 855.0f && point.x <= 1255.0f && point.y >= 714.0f && point.y <= 864.0f)
						return { Kind::Start, 0, 1 };
					if (layers.ConfStartBtnGame) {
						const vec2 startBase(1055.0f, 790.0f);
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
				// Authentic New Classics chart style plate positioned to the right of Default / Extra pill
				if (data.playStyleToggleable)
				{
					if (point.x >= 1626.0f && point.x <= 1888.0f && point.y >= 156.0f && point.y <= 252.0f)
						return { Kind::PlayStyle, -1, 1 };
				}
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
					// Draw ONLY rights_bg01 (single uniform 890x110 dark plate) so there is no stacked
					// double-dark seam at x=664 and long song titles fit cleanly inside the highlighted bar.
					draw(layer(aetCmn.get(), "rights_bg01"));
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
					EnsureFrontendCustomAet(renderer, data.moduleRomRoots);
					static constexpr const char* kDiffNames[] = { "EASY", "NORMAL", "HARD", "EXTREME", "EXTRA EXTREME" };
					vec2 titleTopLeft(202.0f, 944.0f);
					renderer.Aet().SetObjCallback([&](const Aet::Util::Obj& obj, const Transform2D& extra) {
						const auto& n = obj.SourceLayer->GetName();
						if (n == "p_rights_song_lt" && !data.loadingSongTitle.empty()) {
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							titleTopLeft = tf.Position - tf.Origin * tf.Scale;
							titleTopLeft.x = std::max(titleTopLeft.x, 200.0f);
							// Keep the original Future Tone bitmap font, scaled cleanly to stay inside rights_bg01
							tf.Position = vec2(titleTopLeft.x, titleTopLeft.y + 4.0f);
							tf.Origin = vec2(0.0f);
							textAt(data.loadingSongTitle, tf, vec2(530.0f, 34.0f), false);
							return true;
						}
						if (n == "p_rights_name01_lt") {
							auto tf = Aet::Util::CombineTransformsCopy(obj.Transform, extra);
							const i32 dIdx = Clamp(data.loadingDifficulty, 0, 4);
							if (font) {
								const std::string diffText = kDiffNames[dIdx];
								const auto sz = renderer.Font().Measure(*font, diffText);
								const float sc = std::min(300.0f / std::max(1.0f, sz.x), 22.0f / std::max(1.0f, sz.y));
								tf.Position = vec2(titleTopLeft.x, titleTopLeft.y + 46.0f);
								tf.Origin = vec2(0.0f);
								tf.Scale *= sc;
								renderer.Font().DrawBorder(*font, diffText, tf, vec3(0.84f, 0.86f, 0.90f));
							}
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
			// Authentic New Classics GAMEPLAY STYLE plate positioned in the Default / Extra row (slightly to the right,
			// completely clear of the Cover / Alternate Vocal plate below!).
			{
				const int activeStyle = Clamp(static_cast<int>(data.settings.playStyle), 0, 2);
				const bool toggleable = data.playStyleToggleable;
				const bool isJp = (data.language == PortableDsc::UiLanguage::Japanese);
				const auto& ncWin = layers.NcSelStyleWin;
				const auto& ncTxt = (isJp && layers.NcSelStyleTxtJp) ? layers.NcSelStyleTxtJp : layers.NcSelStyleTxtEn;
				const auto& ncStyleLayer = (isJp && layers.NcSelStyleNamesJp[activeStyle])
					? layers.NcSelStyleNamesJp[activeStyle] : layers.NcSelStyleNamesEn[activeStyle];

				constexpr f32 kNcStyleScale = 0.84f;
				const vec2 kNcStyleOrigCenter(1135.0f, 393.5f);
				const vec2 kNcStyleTargetCenter(1756.0f, 204.0f);
				const Transform2D ncStyleBaseTf(
					vec2(0.0f),
					kNcStyleTargetCenter - kNcStyleOrigCenter * kNcStyleScale,
					0.0f,
					vec2(kNcStyleScale),
					1.0f);

				if (ncWin && sprSelPvNc)
				{
					auto markerLoopFrame = [&](const Aet::Layer& ly, const char* stM, const char* edM, double tSec) -> frame_t {
						const frame_t st = ly.FindMarkerFrame(stM).value_or(ly.StartFrame);
						const frame_t ed = ly.FindMarkerFrame(edM).value_or(ly.EndFrame - 1.0f);
						const frame_t span = std::max(1.0f, ed - st);
						return st + static_cast<frame_t>(std::fmod(std::max(0.0, tSec) * 60.0, static_cast<double>(span)));
					};
					const char* stMarker = toggleable ? "st_on" : "st_off";
					const char* edMarker = toggleable ? "ed_on" : "ed_off";

					// 1. Base Future Tone style window (ps4_game_style_win)
					DrawNativeGraph(renderer, ncWin, markerLoopFrame(*ncWin, stMarker, edMarker, data.animElapsed), ncStyleBaseTf);

					// 2. "GAMEPLAY STYLE" header text (ps4_game_style_txt_en / _jp)
					if (ncTxt)
						DrawNativeGraph(renderer, ncTxt, markerLoopFrame(*ncTxt, stMarker, edMarker, data.animElapsed), ncStyleBaseTf);

					// 3. Key prompt icon at p_key_icon_c transformed into the relocated plate
					if (toggleable)
					{
						Spr* keySpr = data.gamepadActive
							? (sprites.NcSelKeyIconPs ? sprites.NcSelKeyIconPs : sprites.NcSelKeyIconPc)
							: (sprites.NcSelKeyIconPc ? sprites.NcSelKeyIconPc : sprites.NcSelKeyIconPs);
						if (keySpr && InBounds(keySpr->TextureIndex, sprSelPvNc->TexSet.Textures))
						{
							const auto* keyTex = sprSelPvNc->TexSet.Textures[keySpr->TextureIndex].get();
							const vec2 sz(keySpr->PixelRegion.z, keySpr->PixelRegion.w);
							const vec2 keyPos = kNcStyleTargetCenter + (vec2(1094.0f, 411.0f) - kNcStyleOrigCenter) * kNcStyleScale;
							renderer.Draw(Render::RenderCommand2D(
								Render::TexSamplerView(keyTex),
								sz * 0.5f,
								keyPos,
								0.0f,
								vec2(0.78f * kNcStyleScale),
								keySpr->PixelRegion,
								Graphics::AetBlendMode::Normal,
								1.0f));
						}
					}

					// 4. Active style label (ARCADE / CONSOLE / MIXED) with smooth st_in -> st_lp and center shift when off
					if (ncStyleLayer)
					{
						const frame_t stIn = ncStyleLayer->FindMarkerFrame("st_in").value_or(0.0f);
						const frame_t stLp = ncStyleLayer->FindMarkerFrame("st_lp").value_or(10.0f);
						const frame_t edLp = ncStyleLayer->FindMarkerFrame("ed_lp").value_or(49.0f);
						const frame_t rawF = stIn + static_cast<frame_t>(std::max(0.0, data.playStyleElapsed) * 60.0);
						const frame_t styleF = (rawF < stLp)
							? rawF
							: (stLp + static_cast<frame_t>(std::fmod(static_cast<double>(rawF - stLp), static_cast<double>(std::max(1.0f, edLp - stLp)))));
						Transform2D styleTf = ncStyleBaseTf;
						if (!toggleable) styleTf.Position.x -= 18.0f * kNcStyleScale;
						DrawNativeGraph(renderer, ncStyleLayer, styleF, styleTf);
					}
				}
				else if (toggleable)
				{
					// Fallback plate when New Classics aet_sel_pv_nc.bin is not mounted
					static constexpr const char* kStyleNames[3] = { "ARCADE", "CONSOLE", "MIXED" };
					static constexpr vec4 kStyleFill[3] = {
						vec4(0.84f, 0.06f, 0.56f, 0.94f),
						vec4(0.06f, 0.68f, 0.72f, 0.94f),
						vec4(0.56f, 0.24f, 0.86f, 0.94f),
					};
					const vec2 plateCenter = kNcStyleTargetCenter;
					const vec2 hdrPos(plateCenter.x - 56.0f, plateCenter.y - 44.0f);
					const vec2 hdrSize(112.0f, 24.0f);
					renderer.Draw(Render::RenderCommand2D(hdrPos - vec2(2.0f), hdrSize + vec2(4.0f), vec4(0.84f, 0.14f, 0.60f, 0.90f)));
					renderer.Draw(Render::RenderCommand2D(hdrPos, hdrSize, vec4(0.98f, 0.99f, 1.0f, 0.96f)));
					const vec2 bodyPos(plateCenter.x - 102.0f, plateCenter.y - 16.0f);
					const vec2 bodySize(204.0f, 44.0f);
					renderer.Draw(Render::RenderCommand2D(bodyPos - vec2(3.0f), bodySize + vec2(6.0f), vec4(0.98f, 0.99f, 1.0f, 0.95f)));
					renderer.Draw(Render::RenderCommand2D(bodyPos, bodySize, kStyleFill[activeStyle]));
					if (rodinFont.IsLoaded()) {
						rodinFont.Draw(renderer, "STYLE", hdrPos + hdrSize * 0.5f, 18.0f, vec3(0.76f, 0.08f, 0.52f), 1.0f, true, hdrSize.x - 8.0f);
						rodinFont.Draw(renderer, kStyleNames[activeStyle], bodyPos + bodySize * 0.5f, 27.0f, vec3(1.0f, 1.0f, 1.0f), 1.0f, true, bodySize.x - 12.0f);
					} else if (font) {
						const vec2 s1 = renderer.Font().Measure(*font, "STYLE");
						const f32 t1 = std::min(0.45f, (hdrSize.x - 8.0f) / std::max(1.0f, s1.x));
						renderer.Font().Draw(*font, "STYLE", ScaledTextTransform(hdrPos + (hdrSize - s1 * t1) * 0.5f, t1), vec3(0.76f, 0.08f, 0.52f));
						const vec2 s2 = renderer.Font().Measure(*font, kStyleNames[activeStyle]);
						const f32 t2 = std::min(0.68f, (bodySize.x - 12.0f) / std::max(1.0f, s2.x));
						renderer.Font().Draw(*font, kStyleNames[activeStyle], ScaledTextTransform(bodyPos + (bodySize - s2 * t2) * 0.5f, t2), vec3(1.0f, 1.0f, 1.0f));
					}
				}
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
				enum Kind { Base, Title, Rating, Percent, Clear, Other } kind = Other;
				if (std::sscanf(name.c_str(), "p_song_list_base%d_c", &slot) == 1) kind = Base;
				else if (std::sscanf(name.c_str(), "p_song_name%d_lt", &slot) == 1) kind = Title;
				else if (std::sscanf(name.c_str(), "p_song_level%d_c", &slot) == 1) kind = Rating;
				else if (std::sscanf(name.c_str(), "p_achieve_num%d_%d_rt", &digit, &slot) == 2) kind = Percent;
				else if (std::sscanf(name.c_str(), "p_song_clear%d_c", &slot) == 1) kind = Clear;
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
				} else if (kind == Clear) {
					if (song.clearRank < 1 || song.clearRank > 5) return true;
					char sprite[64];
					std::snprintf(sprite, sizeof(sprite), "PS4_MENU_SORT_CLEAR_ICON%02d", song.clearRank);
					const auto view = FrontendSprite(sprMenu.get(), sprite);
					if (!view) return true;
					auto clearTf = tf;
					if (listScrolling && selWeight > 0.0f) {
						// In song_list_up/down, p_song_clear05_c sits at scale 0.80 & (-60, -5) relative to song_list_loop slot 5.
						const f32 s = glm::mix(0.80f, 1.0f, selWeight);
						clearTf.Scale = vec2(s, s);
						clearTf.Position += vec2(60.0f, 5.0f) * selWeight;
					}
					const auto native = vec2(obj.Video->Size);
					const auto actual = view.Spr->GetSize();
					clearTf.Origin *= actual / glm::max(native, vec2(1));
					clearTf.Scale *= native / glm::max(actual, vec2(1));
					DrawFrontendSprite(renderer, view, clearTf);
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

			// Baked Modifiers plate placed directly UNDERNEATH the Start Rhythm Game button
			{
				const f32 openT = Clamp(data.modifiersOpenAnim, 0.0f, 1.0f);
				const f32 closedAlpha = Clamp(1.0f - openT * 1.4f, 0.0f, 1.0f);
				if (closedAlpha > 0.01f && modClosedTex && !modClosedTex->MipMapsArray.empty() && !modClosedTex->MipMapsArray.front().empty())
				{
					const vec2 native = vec2(modClosedTex->MipMapsArray.front().front().Size);
					const f32 sc = 0.275f * (1.0f - 0.06f * openT);
					renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(modClosedTex.get()),
						native * 0.5f, vec2(1055.0f, 932.0f), 0.0f, vec2(sc, sc),
						vec4(0.0f, 0.0f, native.x, native.y), Graphics::AetBlendMode::Normal, closedAlpha));

					if (data.modifiers.noFail || data.autoplay)
					{
						std::string modPreview;
						if (data.modifiers.noFail) modPreview += "- No fail";
						if (data.autoplay) {
							if (!modPreview.empty()) modPreview += " ";
							modPreview += "- Autoplay";
						}
						const vec2 tagPos(955.0f, 956.0f);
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

			// Clean Future Tone Favorite heart badge on top-right of selected jacket (clear of GAMEPLAY STYLE plate above!)
			if (selected)
			{
				if (const auto favSpr = FrontendSprite(sprMenu.get(), "PS4_MENU_SORT_FAV"))
				{
					Transform2D favTf(favSpr.Spr->GetSize() * 0.5f, vec2(1818.0f, 294.0f), 0.0f,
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
					const Transform2D startBtnTf(vec2(0.0f), vec2(1055.0f, 790.0f), 0.0f, vec2(0.82f), 1.0f);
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
				const vec2 panelCenter = vec2(1055.0f, 932.0f) + (vec2(960.0f, 540.0f) - vec2(1055.0f, 932.0f)) * ease;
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
			if (data.optionCursor == PortableDsc::OptionMenu::ModsList) {
				using ML = PortableDsc::RenderFrontendData::ModListLayout;
				const i32 total = static_cast<i32>(data.mountLabels.size());
				const i32 scroll = ML::ClampScroll(data.modScrollOffset, total);
				const i32 dragIdx = (data.modDragIndex >= 0 && data.modDragIndex < total) ? data.modDragIndex : -1;
				const i32 dragDst = (dragIdx >= 0) ? Clamp(data.modDragTarget, 0, std::max(0, total - 1)) : -1;

				// Clean Future Tone white instruction plate with black text
				renderer.Draw(Render::RenderCommand2D(
					vec2(ML::kLeftX, 98.0f), vec2(ML::kWidth, 52.0f), vec4(1.0f, 1.0f, 1.0f, 0.92f)));
				renderer.Draw(Render::RenderCommand2D(
					vec2(ML::kLeftX, 148.0f), vec2(ML::kWidth, 2.0f), vec4(0.0f, 0.0f, 0.0f, 0.16f)));
				rodinAt(total > 0
						? "Drag mods to reorder priority (restart to apply)"
						: "No mods mounted (place mods in mods/ or mounts.txt)",
					Transform2D(vec2(ML::kLeftX + 24.0f, 111.0f)), vec2(ML::kWidth - 48.0f, 26.0f), false, vec3(0.08f));

				// Build visual slot order while dragging so cards shift around the drop target
				std::vector<i32> visualOrder;
				visualOrder.reserve(static_cast<size_t>(total));
				if (dragIdx >= 0) {
					for (i32 i = 0; i < total; ++i) if (i != dragIdx) visualOrder.push_back(i);
					visualOrder.insert(visualOrder.begin() + Clamp(dragDst, 0, static_cast<i32>(visualOrder.size())), -1);
				} else {
					for (i32 i = 0; i < total; ++i) visualOrder.push_back(i);
				}

				auto drawModCard = [&](i32 modIdx, i32 priorityNum, f32 x, f32 y, bool isDragged, bool isSelected) {
					const f32 w = ML::kWidth;
					const f32 h = ML::kCardH;
					// Subtle drop shadow matching Future Tone white option plates
					renderer.Draw(Render::RenderCommand2D(
						vec2(x + (isDragged ? 6.0f : 2.0f), y + (isDragged ? 8.0f : 3.0f)), vec2(w, h),
						vec4(0.0f, 0.0f, 0.0f, isDragged ? 0.28f : 0.14f)));
					// Clean white plate
					renderer.Draw(Render::RenderCommand2D(
						vec2(x, y), vec2(w, h), vec4(1.0f, 1.0f, 1.0f, isDragged ? 0.99f : 0.96f)));
					// Crisp Future Tone border (pink outline on selected/dragged, light gray idle)
					const vec4 borderCol = (isDragged || isSelected)
						? vec4(0.95f, 0.18f, 0.56f, 1.0f)
						: vec4(0.78f, 0.80f, 0.84f, 0.90f);
					const f32 b = (isDragged || isSelected) ? 3.0f : 1.5f;
					renderer.Draw(Render::RenderCommand2D(vec2(x, y), vec2(w, b), borderCol));
					renderer.Draw(Render::RenderCommand2D(vec2(x, y + h - b), vec2(w, b), borderCol));
					renderer.Draw(Render::RenderCommand2D(vec2(x, y), vec2(b, h), borderCol));
					renderer.Draw(Render::RenderCommand2D(vec2(x + w - b, y), vec2(b, h), borderCol));
					// Minimal dark grip lines on left
					const vec4 gripCol = isDragged ? vec4(0.95f, 0.18f, 0.56f, 1.0f) : vec4(0.28f, 0.30f, 0.34f, 0.72f);
					for (int g = 0; g < 3; ++g)
						renderer.Draw(Render::RenderCommand2D(vec2(x + 24.0f, y + 25.0f + g * 10.0f), vec2(22.0f, 3.0f), gripCol));
					// Simple black text: "1.  Mod Name"
					char numBuf[16];
					std::snprintf(numBuf, sizeof(numBuf), "%d.", priorityNum);
					rodinAt(numBuf, Transform2D(vec2(x + 62.0f, y + 22.0f)), vec2(60.0f, 30.0f), false, vec3(0.06f));
					rodinAt(data.mountLabels[static_cast<size_t>(modIdx)],
						Transform2D(vec2(x + 124.0f, y + 22.0f)), vec2(w - 152.0f, 30.0f), false, vec3(0.06f));
				};

				const i32 visCount = std::min(total - scroll, ML::kVisibleRows);
				for (i32 row = 0; row < visCount; ++row) {
					const i32 slotIdx = scroll + row;
					const i32 itemIdx = visualOrder[static_cast<size_t>(slotIdx)];
					const f32 y = ML::kTopY + static_cast<f32>(row) * ML::kStride;
					if (itemIdx < 0) {
						// Clean translucent Future Tone drop target slot
						renderer.Draw(Render::RenderCommand2D(
							vec2(ML::kLeftX + 4.0f, y + 4.0f), vec2(ML::kWidth - 8.0f, ML::kCardH - 8.0f),
							vec4(1.0f, 1.0f, 1.0f, 0.45f)));
						const vec4 slotCol(0.95f, 0.18f, 0.56f, 0.85f);
						renderer.Draw(Render::RenderCommand2D(vec2(ML::kLeftX + 4.0f, y + 4.0f), vec2(ML::kWidth - 8.0f, 2.5f), slotCol));
						renderer.Draw(Render::RenderCommand2D(vec2(ML::kLeftX + 4.0f, y + ML::kCardH - 6.5f), vec2(ML::kWidth - 8.0f, 2.5f), slotCol));
					} else {
						drawModCard(itemIdx, slotIdx + 1, ML::kLeftX, y, false, dragIdx < 0 && itemIdx == data.modSelectedIndex);
					}
				}
				// Clean white/gray scrollbar when > 9 mods are mounted
				if (total > ML::kVisibleRows) {
					const f32 sbX = ML::kLeftX + ML::kWidth + 20.0f;
					const f32 sbTop = ML::kTopY + 72.0f;
					const f32 sbH = ML::kVisibleRows * ML::kStride - 158.0f;
					renderer.Draw(Render::RenderCommand2D(vec2(sbX + 16.0f, sbTop), vec2(10.0f, sbH), vec4(1.0f, 1.0f, 1.0f, 0.72f)));
					const f32 frac = static_cast<f32>(ML::kVisibleRows) / static_cast<f32>(total);
					const f32 thumbH = std::max(44.0f, sbH * frac);
					const f32 maxScroll = static_cast<f32>(std::max(1, total - ML::kVisibleRows));
					const f32 thumbY = sbTop + (sbH - thumbH) * (static_cast<f32>(scroll) / maxScroll);
					renderer.Draw(Render::RenderCommand2D(vec2(sbX + 16.0f, thumbY), vec2(10.0f, thumbH), vec4(0.20f, 0.22f, 0.26f, 0.90f)));
					// Clean white Up / Down scroll buttons with black symbols
					renderer.Draw(Render::RenderCommand2D(vec2(sbX, ML::kTopY + 4.0f), vec2(44.0f, 54.0f), vec4(1.0f, 1.0f, 1.0f, 0.94f)));
					rodinAt("^", Transform2D(vec2(sbX + 22.0f, ML::kTopY + 31.0f)), vec2(32.0f, 26.0f), true, vec3(0.08f));
					renderer.Draw(Render::RenderCommand2D(vec2(sbX, ML::kTopY + ML::kVisibleRows * ML::kStride - 72.0f), vec2(44.0f, 54.0f), vec4(1.0f, 1.0f, 1.0f, 0.94f)));
					rodinAt("v", Transform2D(vec2(sbX + 22.0f, ML::kTopY + ML::kVisibleRows * ML::kStride - 45.0f)), vec2(32.0f, 26.0f), true, vec3(0.08f));
				}
				// Floating dragged white card rendered on top, directly following pointer Y
				if (dragIdx >= 0) {
					const f32 minY = ML::kTopY - 12.0f;
					const f32 maxY = ML::kTopY + std::max(0, visCount - 1) * ML::kStride + 12.0f;
					const f32 floatY = Clamp(data.modDragCursorY - data.modDragGrabOffsetY - ML::kCardH * 0.5f, minY, maxY);
					drawModCard(dragIdx, dragDst + 1, ML::kLeftX + 10.0f, floatY, true, true);
				}
			} else {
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
			}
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
			// Compact Credits card cleanly placed below Future Tone logo on bottom-right
			if (creditsTex && !creditsTex->MipMapsArray.empty() && !creditsTex->MipMapsArray.front().empty()) {
				const vec2 native = vec2(creditsTex->MipMapsArray.front().front().Size);
				constexpr f32 sc = 0.62f;
				renderer.Draw(Render::RenderCommand2D(Render::TexSamplerView(creditsTex.get()),
					native * 0.5f, vec2(1545.0f, 882.0f), 0.0f, vec2(sc, sc),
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
							if (s.clearRank >= 1 && s.clearRank <= 5) {
								char clrSpr[64], clrSlot[40];
								std::snprintf(clrSpr, sizeof(clrSpr), "PS4_MENU_SORT_CLEAR_ICON%02d", s.clearRank);
								std::snprintf(clrSlot, sizeof(clrSlot), "p_song_clear%02d_c", slotIdx);
								DrawFrontendSlot(renderer, layers.SongListLoop, clrSlot, FrontendSprite(sprMenu.get(), clrSpr));
							}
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

		bool IsTargetHandVideo(const Aet::Video* vid) const
		{
			if (vid == nullptr) return false;
			if (vid == videos.TargetHand.get()) return true;
			for (const Aet::Video* extra : videos.ExtraTargetHands)
				if (extra == vid) return true;
			return false;
		}

		void PushHideHandLayers(const Aet::Layer& baseLayer) const
		{
			auto push = [&](Aet::Layer& layer)
			{
				if (IsTargetHandVideo(layer.GetVideoItem().get()))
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
				if (IsTargetHandVideo(layer.GetVideoItem().get()))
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
				if (d.Rush && layers.TargetsRush[static_cast<size_t>(d.Type)])
					return layers.TargetsRush;
				if (d.Double && layers.TargetsDouble[static_cast<size_t>(d.Type)])
					return layers.TargetsDouble;
				if (d.Long && layers.TargetsLong[static_cast<size_t>(d.Type)])
					return layers.TargetsLong;
				if (d.Link && layers.TargetsLink[static_cast<size_t>(d.Type)])
					return layers.TargetsLink;
				if (d.ChainHit) return !d.ChainStart ? layers.TargetsFragHit : layers.TargetsHit;
				if (d.Chain && !d.ChainStart) return d.Sync ? layers.TargetsFragSync : layers.TargetsFrag;
				if (d.Double) return layers.TargetsSync;
				if (d.Long) return layers.TargetsHold;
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

			const Aet::Layer* layer = nullptr;
			if (data.Chance && data.Type == ButtonType::Star && !data.ChanceGold && layers.TargetChanceStarMiss)
				layer = layers.TargetChanceStarMiss.get();
			else
				layer = getLayerArray(data)[static_cast<size_t>(data.Type)].get();
			if (layer == nullptr)
				return;

			if (data.NoScale) PushSetScaleKeyFrames(*layer);
			if (data.NoHand) PushHideHandLayers(*layer);

			auto transform = Transform2D(data.Position);
			transform.Scale = vec2(data.Scale);
			if (!ncExtraLayers.empty() && ncExtraLayers.count(layer) != 0)
				transform.Scale *= ncExtraScale;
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
				if (d.Rush && layers.ButtonsRush[static_cast<size_t>(d.Type)])
					return layers.ButtonsRush;
				if (d.Double && layers.ButtonsDouble[static_cast<size_t>(d.Type)])
					return layers.ButtonsDouble;
				if (d.Long && layers.ButtonsLong[static_cast<size_t>(d.Type)])
					return layers.ButtonsLong;
				if (d.Chance && d.Type == ButtonType::Star && layers.ButtonsChance[static_cast<size_t>(d.Type)])
					return layers.ButtonsChance;
				if (d.Link && layers.ButtonsLink[static_cast<size_t>(d.Type)])
					return layers.ButtonsLink;
				if (d.Chain && !d.ChainStart)
					return d.Sync ? layers.ButtonsFragSync : layers.ButtonsFrag;
				if (d.Double)
					return layers.ButtonsSync;
				return d.Sync ? layers.ButtonsSync : layers.Buttons;
			};

			if (data.Scale <= 0.0f)
				return;

			const Aet::Layer* layer = nullptr;
			if (data.Chance && data.Type == ButtonType::Star && !data.ChanceGold && layers.ButtonChanceStarMiss)
				layer = layers.ButtonChanceStarMiss.get();
			else
				layer = getLayerArray(data)[static_cast<size_t>(data.Type)].get();
			if (layer == nullptr)
				return;

			auto transform = Transform2D(data.Position);
			transform.Scale = vec2(data.Scale);
			if (!ncExtraLayers.empty() && ncExtraLayers.count(layer) != 0)
				transform.Scale *= ncExtraScale;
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
			constexpr auto texCoordOffsetU = -0.02f;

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
				vec3(0.90f, 0.90f, 0.10f),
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
					coordDistU += (glm::distance(vertices[vertex - 1].Position, vertices[vertex].Position) / sprSize.x) * -1.28f;
				vertices[vertex + 0].TextureCoordinates = vec2(coordDistU, texCoordsV.x);
				vertices[vertex + 1].TextureCoordinates = vec2(coordDistU, texCoordsV.y);
			}

			const auto buttonColor = data.Chance ? chanceTrailColor : trailButtonColors[static_cast<size_t>(data.Type)];
			const f32 alphaBoost = data.Chance ? 1.55f : 1.0f;
			for (i32 segment = 0, vertex = 0; segment < segmentCount; segment++)
			{
				const auto segmentAlpha = Clamp(trailSegmentAlphaValues[segment] * (1.0f / static_cast<f32>(std::numeric_limits<u8>::max())) * alphaBoost, 0.0f, 1.0f);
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
		std::unique_ptr<AetSet> aetGameNC = nullptr;
		std::unique_ptr<SprSet> sprGameNC = nullptr;
		std::unique_ptr<AetSet> aetGameNcCmn = nullptr;
		std::unique_ptr<SprSet> sprGameNcCmn = nullptr;
		std::unique_ptr<AetSet> aetGameNcTz = nullptr;
		std::unique_ptr<SprSet> sprGameNcTz = nullptr;
		std::unique_ptr<AetSet> aetSelPvNc = nullptr;
		std::unique_ptr<SprSet> sprSelPvNc = nullptr;
		bool ncAssetsChecked = false;
		std::vector<std::string> ncCheckedRoots;
		mutable f32 ncExtraScale = 1.5f;
		mutable std::unordered_set<const Aet::Layer*> ncExtraLayers;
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
				TargetsDouble, TargetsLong, TargetsLink, TargetsRush,
				Buttons, ButtonsFrag, ButtonsSync, ButtonsFragSync,
				ButtonsChance, ButtonsDouble, ButtonsLong, ButtonsLink, ButtonsRush,
				ButtonShadowsBlack, ButtonShadowsBlackFrag, ButtonShadowsWhite, ButtonShadowsWhiteFrag;
			std::shared_ptr<Aet::Layer>
				TargetChanceStarMiss, ButtonChanceStarMiss, NcBalloonEff, NcBalHitEff,
				NcChanceFrameTop, NcChanceFrameBottom, NcChanceStartTxt, NcChanceSuccessTxt, NcChanceEndTxt,
				NcTzBonusZone, NcTzStartTxt, NcTzCompleteTxt, NcTzEndTxt,
				NcSelStyleWin, NcSelStyleTxtEn, NcSelStyleTxtJp;
			std::array<std::shared_ptr<Aet::Layer>, 3> NcSelStyleNamesEn, NcSelStyleNamesJp;
			std::array<std::shared_ptr<Aet::Layer>, 16> NcChanceGauge;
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
			std::vector<const Aet::Video*> ExtraTargetHands;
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
			std::array<Spr*, 11> ChanceNumbers;
			std::array<Spr*, EnumCount<ButtonType>()> SyncInfoHoldButtonIcons;
			std::array<std::array<Spr*, 4>, 4> SyncInfoHoldButtonIconsByStyle {};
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
			std::array<Spr*, 6> NcLongKiseki {};
			std::array<Spr*, 5> NcBalloonNote {};
			Spr* F2xLongKiseki = nullptr;
			Spr* NcLinkLineNormal = nullptr;
			Spr* NcLinkLineGlow = nullptr;
			Spr* NcTzNumFT = nullptr;
			Spr* NcTzNumMM = nullptr;
			Spr* NcTzNumF = nullptr;
			Spr* NcSelKeyIconPc = nullptr;
			Spr* NcSelKeyIconPs = nullptr;
			Spr* NcSelKeyIconXb = nullptr;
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
		mutable bool hasAppliedIconStyle = false;
		mutable bool uiModsApplied = false;
		mutable bool hasCustomUiMod = false;
		mutable bool inUiModReload = false;
		mutable std::vector<std::string> uiModAppliedRoots;
		mutable PortableDsc::AssetLanguage uiModAppliedLang = PortableDsc::AssetLanguage::English;
		mutable std::vector<std::shared_ptr<AetSet>> uiModAetStorage;
		mutable bool sprLookupValid = false;
		mutable std::array<const SprSet*, 18> sprLookupSets {};
		mutable size_t sprLookupTotalSprites = 0;
		mutable std::unordered_map<std::string_view, Render::TexSprView> sprLookupCache;
	};

	namespace
	{
		std::unordered_map<const TargetRenderHelper*, TargetRenderHelper::Impl*> g_helperImpls;

		inline TargetRenderHelper::Impl* GetHelperImpl(const TargetRenderHelper& helper)
		{
			auto it = g_helperImpls.find(&helper);
			return (it != g_helperImpls.end()) ? it->second : nullptr;
		}
	}

	TargetRenderHelper::TargetRenderHelper() : impl(std::make_unique<Impl>())
	{
		g_helperImpls[this] = impl.get();
	}
	TargetRenderHelper::~TargetRenderHelper()
	{
		g_helperImpls.erase(this);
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
		if (auto* raw = GetHelperImpl(helper))
			return raw->WaitUntilLoaded(renderer);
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
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawTapModeOverlay(renderer, vp, lanePressed);
	}

	void DrawGameplayTouchControls(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawGameplayTouchControls(renderer, hud);
	}

	void DrawArcadeHUD(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const ArcadeHUDData& hud)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawArcadeHUD(renderer, hud);
	}

	void DrawPauseMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderPauseMenu& menu)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawPauseMenu(renderer, menu);
	}

	void DrawResultMenu(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderResultMenu& menu)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawResultMenu(renderer, menu);
	}

	void DrawFrontendUI(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrontendData& data)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawFrontendUI(renderer, data);
	}

	bool ReloadTargetRenderHelperAssets(
		Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			return raw->ReloadAssets(renderer);
		return false;
	}

	void SetTargetRenderHelperMixMode(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		Render::Renderer2D& renderer,
		bool enabled)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->ApplyGameCommonMode(enabled, &renderer);
	}

	void SetTargetRenderHelperIconStyle(
		const Studio::Editor::TargetRenderHelper& renderHelper,
		NoteIconStyle style)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->ApplyIconStyle(style);
	}

	void DrawChanceSuccessBanner(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		f32 elapsedSeconds)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawChanceSuccessBanner(renderer, elapsedSeconds);
	}

	void DrawNewClassicsChanceFrame(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		const AdaptiveViewport* vp)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawNewClassicsChanceFrame(renderer, frame, vp);
	}

	void DrawNewClassicsUnderlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		f32 chartScale,
		f32 inset)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawNewClassicsUnderlay(renderer, frame, chartScale, inset);
	}

	void DrawNewClassicsOverlay(
		Render::Renderer2D& renderer,
		const Studio::Editor::TargetRenderHelper& renderHelper,
		const RenderFrame& frame,
		f32 chartScale,
		f32 inset,
		const AdaptiveViewport* vp,
		bool isMixUi)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(renderHelper))
			raw->DrawNewClassicsOverlay(renderer, frame, chartScale, inset, vp, isMixUi);
	}

	double GetFrontendExitDuration(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(helper))
			return raw->FrontendExitDuration(data);
		return 0.0;
	}

	FrontendHit HitTestFrontendUI(const Studio::Editor::TargetRenderHelper& helper, const RenderFrontendData& data, vec2 point)
	{
		if (auto* raw = Studio::Editor::GetHelperImpl(helper))
			return raw->HitTestFrontend(data, point);
		return {};
	}
}
