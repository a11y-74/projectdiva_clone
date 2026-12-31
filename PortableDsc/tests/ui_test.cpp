#include "PortableComfyPlatform.h"
#include "PortableRenderSession.h"
#include "PortableRenderer2D.h"
#include "SoftwareRender2DBackend.h"
#include "Graphics/Auth2D/Aet/AetUtil.h"
#include "Graphics/Auth2D/Aet/AetSet.h"
#include "Graphics/Auth2D/SprSet.h"
#include "Graphics/Auth2D/Font/FontMap.h"
#include "IO/Archive/FArc.h"
#include "IO/File.h"
#include "Database/Game/GmPvListDB.h"
#include "ModSongPack.h"
#include "PortablePath.h"
#include <cstdio>
#include <cstring>
#include <sstream>
#include <chrono>
#include <thread>

int main(int argc, char** argv)
{
    using namespace Comfy;
    using namespace Comfy::PortableDsc;
    if (argc < 2) return 2;
    if (std::string(argv[1]) == "--module-inspect" && argc >= 4) {
        SetDevRomRoot(argv[2]);
        SetAssetLanguage(AssetLanguage::English);
        const std::string outPrefix = argv[3];
        // 1. Dump exact AET transforms/children for aet_nswgam_custom.bin
        if (auto aet = IO::File::Load<Graphics::Aet::AetSet>("dev_rom/2d/aet_nswgam_custom.bin")) {
            if (!aet->GetScenes().empty()) {
                const auto scene = aet->GetScenes().front();
                auto dumpLayer = [&](const char* name) {
                    const auto l = scene->FindLayer(name);
                    if (!l) { std::printf("LAYER %s: MISSING\n", name); return; }
                    const frame_t fr = l->FindMarkerFrame("st_lp").value_or(l->FindMarkerFrame("ed_in").value_or(10.0f));
                    std::printf("LAYER %s (end=%.1f st_in=%.1f ed_in=%.1f st_lp=%.1f ed_lp=%.1f use=%.1f):\n",
                        name, l->EndFrame,
                        l->FindMarkerFrame("st_in").value_or(-1.0f),
                        l->FindMarkerFrame("ed_in").value_or(-1.0f),
                        l->FindMarkerFrame("st_lp").value_or(-1.0f),
                        l->FindMarkerFrame("ed_lp").value_or(-1.0f), fr);
                    Graphics::Aet::Util::ObjCache cache;
                    Graphics::Aet::Util::GetAddObjectsAt(cache, *l, fr);
                    for (const auto& o : cache) {
                        std::printf("  obj %-34s pos=(%.1f,%.1f) sc=(%.2f,%.2f) op=%.2f sz=(%d,%d) vis=%d\n",
                            o.SourceLayer->GetName().c_str(),
                            o.Transform.Position.x, o.Transform.Position.y,
                            o.Transform.Scale.x, o.Transform.Scale.y, o.Transform.Opacity,
                            o.Video ? o.Video->Size.x : 0, o.Video ? o.Video->Size.y : 0, (int)o.IsVisible);
                    }
                };
                for (const char* ln : { "bg_image_01", "mdl_chara_list_loop", "choice_list_loop",
                    "choice_list_mdl_base_f", "choice_list_mdl_base_t_sel", "choice_list_mdl_base_f_sel",
                    "info_song", "info_set", "info_set_2", "info_custom", "info_vp",
                    "name_plate_module", "chara_vocal", "chara_guest_01", "filter_txt_all" })
                    dumpLayer(ln);
            }
        }
        // 2. Render ModuleSelect & SongSelect PNGs
        auto software = std::make_shared<SoftwareRender2DBackend>();
        Render::Renderer2D renderer;
        SetRenderer2DBackend(renderer, software);
        Studio::Editor::TargetRenderHelper helper;
        helper.SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
        if (!WaitTargetRenderHelperLoaded(helper, renderer)) { std::fprintf(stderr, "WaitLoaded failed\n"); return 1; }
        auto rt = Render::Renderer2D::CreateRenderTarget();
        rt->Param.Resolution = ivec2(1920, 1080);
        rt->Param.Clear = true;
        Render::Camera2D camera;
        camera.ProjectionSize = vec2(1920, 1080);
        RenderFrontendData data;
        data.showMobileNav = true;
        data.showAlphabetTabs = true;
        data.animElapsed = 1.5;
        data.selectionElapsed = 1.5;
        data.moduleSongTitle = "Abnormality Dancin Girl";
        data.modulePerformerCount = 2;
        data.modulePerformerSlot = 0;
        data.moduleCharaFilter = 1; // Miku
        data.recommendedModules[0] = { "MIK", 1, 1, "Hatsune Miku" };
        data.selectedModules[0] = { "MIK", 1, 1, "Hatsune Miku" };
        data.recommendedModules[1] = { "RIN", 1, 14, "Kagamine Rin" };
        data.selectedModules[1] = { "RIN", 1, 14, "Kagamine Rin" };
        for (int i = 0; i < 15; ++i) {
            data.moduleCatalog.push_back({ i + 1, i + 1, "MIK", "Module " + std::to_string(i + 1) });
            data.filteredModuleIndices.push_back(i);
        }
        data.moduleCursor = 4;
        data.mode = FrontendMode::ModuleSelect;
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        software->SavePNG(outPrefix + "_module.png");

        SongSelectorEntry s;
        s.pvId = 96; s.difficulty = 3; s.displayTitle = "Abnormality Dancin Girl"; s.hasRecord = true;
        s.bestScore = 482310; s.bestPercent = 96.42; s.clearRank = 4; s.isFavorite = true;
        for (int d = 0; d < 5; ++d) { s.availableDifficulties[d] = true; s.ratings[d] = 7.5f + d * 0.5f; }
        data.songs.push_back(s);
        data.selectedFavorite = true;
        data.mode = FrontendMode::SongSelect;
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        software->SavePNG(outPrefix + "_songselect.png");
        std::printf("Saved %s_module.png and %s_songselect.png\n", outPrefix.c_str(), outPrefix.c_str());
        return 0;
    }
    if ((std::string(argv[1]) == "--mod" || std::string(argv[1]) == "--mod-list") && argc > 2) {
        std::string root = argv[2];
        if (std::string(argv[1]) == "--mod-list") {
            std::istringstream config(IO::File::ReadAllText(root));
            root.clear();
            std::string line;
            while (std::getline(config, line)) {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty() && line[0] != '#') { root = line; break; }
            }
        }
        std::vector<ModSong> songs;
        std::string error;
        if (!LoadModSongPack(root, songs, error)) {
            std::fprintf(stderr, "%s\n", error.c_str());
            return 1;
        }
        int charts = 0, failed = 0, missing = 0, artwork = 0;
        for (const auto& song : songs) {
            for (int d = 0; d < 5; ++d) {
                if (!song.charts[d].enabled) continue;
                std::error_code ec;
                if (!std::filesystem::is_regular_file(PathFromUtf8(song.charts[d].path), ec)) {
                    std::printf("MOD missing PV %d difficulty=%d: %s\n", song.id, d, song.charts[d].path.c_str());
                    ++missing;
                    continue;
                }
                Chart chart;
                ImportedGameChart imported;
                std::vector<PlayPair> pairs;
                if (!LoadFile(song.charts[d].path, chart, error) ||
                    !ImportChart(chart, imported, error) || !BuildPlayPairs(imported, pairs, error)) {
                    std::fprintf(stderr, "PV %d difficulty=%d: %s\n", song.id, d, error.c_str());
                    ++failed;
                } else ++charts;
            }
            char name[64];
            std::snprintf(name, sizeof(name), "/2d/spr_sel_pv%03d.farc", song.id);
            if (IO::File::Exists(song.romRoot + name)) {
                auto spr = LoadModSongArtwork(song.romRoot, song.id);
                if (spr) {
                    ++artwork;
                    if (artwork == 1) for (const auto& s : spr->Sprites)
                        std::printf("MOD SPR %s\n", s.Name.c_str());
                    char expected[64];
                    std::snprintf(expected, sizeof(expected), "SONG_JK%03d", song.id);
                    if (std::none_of(spr->Sprites.begin(), spr->Sprites.end(), [&](const auto& s) { return s.Name == expected; })) {
                        std::fprintf(stderr, "PV %d sprite DB remapping failed\n", song.id);
                        if (failed < 2) for (const auto& s : spr->Sprites) std::printf("UNMAPPED SPR %s\n", s.Name.c_str());
                        ++failed;
                    }
                } else { std::fprintf(stderr, "PV %d artwork failed\n", song.id); ++failed; }
            }
        }
        std::printf("MOD songs=%zu parsedCharts=%d artwork=%d missingCharts=%d failed=%d\n", songs.size(), charts, artwork, missing, failed);
        if (argc > 3 && !songs.empty()) {
            SetDevRomRoot(argv[3]);
            auto software = std::make_shared<SoftwareRender2DBackend>();
            Render::Renderer2D renderer;
            SetRenderer2DBackend(renderer, software);
            Studio::Editor::TargetRenderHelper helper;
            helper.SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
            if (!WaitTargetRenderHelperLoaded(helper, renderer)) return 1;
            RenderFrontendData data;
            data.mode = FrontendMode::SongSelect;
            data.animElapsed = data.selectionElapsed = 1.0;
            for (const auto& song : songs) {
                SongSelectorEntry ui;
                ui.pvId = song.id;
                ui.artworkRoot = song.romRoot;
                ui.displayTitle = song.titleEnglish.empty() ? song.title : song.titleEnglish;
                for (int d = 0; d < 5; ++d) {
                    ui.ratings[d] = song.charts[d].rating;
                    ui.availableDifficulties[d] = song.charts[d].enabled;
                }
                ui.difficulty = NextAvailableDifficulty(ui.availableDifficulties, 4, 1);
                data.songs.push_back(std::move(ui));
            }
            auto rt = Render::Renderer2D::CreateRenderTarget();
            rt->Param.Resolution = ivec2(1920,1080);
            rt->Param.Clear = true;
            Render::Camera2D camera;
            camera.ProjectionSize = vec2(1920,1080);
            renderer.Begin(camera, *rt);
            DrawFrontendUI(renderer, helper, data);
            renderer.End();
            if (!software->SavePNG("build-pc/mod-song-select.png")) return 1;
        }
        return failed ? 1 : 0;
    }
    SetDevRomRoot(argv[1]);
    // Screenshots use the same portable renderer and asset loaders as the app.
    if (argc > 2) {
        std::setvbuf(stdout, nullptr, _IONBF, 0);
        std::puts("UI: loading renderer assets");
        auto software = std::make_shared<SoftwareRender2DBackend>();
        Render::Renderer2D renderer;
        SetRenderer2DBackend(renderer, software);
        Studio::Editor::TargetRenderHelper helper;
        helper.SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
        if (!WaitTargetRenderHelperLoaded(helper, renderer)) return 1;
        std::puts("UI: core loaded");
        auto rt = Render::Renderer2D::CreateRenderTarget();
        rt->Param.Resolution = ivec2(1920,1080);
        rt->Param.Clear = true;
        Render::Camera2D camera;
        camera.ProjectionSize = vec2(1920,1080);
        auto db = IO::File::Load<Database::GmPvListDB>("dev_rom/gm_pv_list_tbl.farc<gm_pv_list.bin>");
        if (!db || db->Entries.empty()) return 1;
        RenderFrontendData data;
        SongSelectorEntry song;
        song.pvId = 96;
        song.difficulty = 3;
        song.displayTitle = "pv_096";
        for (const auto& entry : db->Entries)
            if (entry.ID == 96) song.displayTitle = entry.Name;
        std::printf("PV096 title=%s table entries=%zu\n", song.displayTitle.c_str(), db->Entries.size());
        data.songs.push_back(song);
        std::vector<u8> baseline;
        for (int language = 0; language < 2; ++language) {
            SetAssetLanguage(language ? AssetLanguage::Japanese : AssetLanguage::English);
            if (!ReloadTargetRenderHelperAssets(helper, renderer)) {
                std::fprintf(stderr, "UI asset reload failed for language %d\n", language);
                return 1;
            }
            data.language = language ? UiLanguage::Japanese : UiLanguage::English;
            for (int mode = 0; mode < 4; ++mode) {
                data.mode = static_cast<FrontendMode>(mode);
                data.animElapsed = 1.0;
                data.selectionElapsed = 1.0;
                renderer.Begin(camera, *rt);
                DrawFrontendUI(renderer, helper, data);
                renderer.End();
                if (mode == 2) {
                    // Artwork FARC is decoded on a worker; verify the final
                    // image rather than taking a transient placeholder frame.
                    for (int retry = 0; software->Stats().quads < 360 && retry < 200; ++retry) {
                        std::this_thread::sleep_for(std::chrono::milliseconds(10));
                        renderer.Begin(camera, *rt);
                        DrawFrontendUI(renderer, helper, data);
                        renderer.End();
                    }
                    if (software->Stats().quads < 360) {
                        std::fprintf(stderr, "Song artwork did not finish loading\n");
                        return 1;
                    }
                }
                std::printf("UI language=%d mode=%d quads=%u\n", language, mode, software->Stats().quads);
                if (software->Stats().quads == 0) return 1;
                const std::string path = std::string(argv[2]) + (language ? "_jp_" : "_en_") + std::to_string(mode) + ".png";
                if (!software->SavePNG(path)) return 1;
                if (language == 0 && mode == 2) {
                    ivec2 size;
                    auto pixels = software->TakeScreenshot(size);
                    if (!pixels || size != ivec2(1920,1080)) return 1;
                    baseline.assign(pixels.get(), pixels.get() + size.x * size.y * 4);
                }
            }
        }
        data.mode = FrontendMode::SongSelect;
        data.sortMode = 1;
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_sort_level.png")) return 1;
        data.sortMode = 0;
        data.showAlphabetTabs = true;
        data.alphabetGroup = 0;
        auto nativeSort = IO::File::Load<Graphics::Aet::AetSet>("dev_rom/2d/aet_nswgam_songselector.bin");
        auto nativeSortSpr = IO::File::Load<Graphics::SprSet>("dev_rom/2d/spr_nswgam_songselector.farc<spr_nswgam_songselector.bin>");
        std::printf("Native sort aet=%d spr=%d ab=%d all=%d\n", !!nativeSort, !!nativeSortSpr,
            nativeSort && nativeSort->GetScenes().front()->FindLayer("nswgam_songselector_sort_name_ab") != nullptr,
            nativeSort && nativeSort->GetScenes().front()->FindLayer("nswgam_songselector_sort_all_sel") != nullptr);
        if (nativeSort && nativeSortSpr) {
            auto tab = nativeSort->GetScenes().front()->FindLayer("nswgam_songselector_sort_name_ab");
            Graphics::Aet::Util::ObjCache cache;
            Graphics::Aet::Util::GetAddObjectsAt(cache, *tab, 45.0f);
            std::printf("Sort tab frames=%.1f..%.1f objects=%zu sprites=%zu\n",
                tab->StartFrame, tab->EndFrame, cache.size(), nativeSortSpr->Sprites.size());
            for (size_t i = 0; i < std::min<size_t>(6, nativeSortSpr->Sprites.size()); ++i)
                std::printf("Sort sprite %s\n", nativeSortSpr->Sprites[i].Name.c_str());
            for (const auto& obj : cache)
                if (obj.Video) std::printf("Sort source %s at %.1f, %.1f\n",
                    obj.Video->Sources.empty() ? "?" : obj.Video->Sources.front().Name.c_str(),
                    obj.Transform.Position.x, obj.Transform.Position.y);
            for (const char* name : { "nswgam_songselector_sort_name", "nswgam_songselector_sort_all",
                "p_sort_name_01_c", "nswgam_songselector_sort_name_base" }) {
                auto parent = nativeSort->GetScenes().front()->FindLayer(name);
                if (!parent) continue;
                cache.clear();
                Graphics::Aet::Util::GetAddObjectsAt(cache, *parent, 45.0f);
                std::printf("Sort layer %s objects=%zu\n", name, cache.size());
                for (const auto& obj : cache)
                    if (obj.Video) std::printf("  %s at %.1f, %.1f\n",
                        obj.Video->Sources.empty() ? "?" : obj.Video->Sources.front().Name.c_str(),
                        obj.Transform.Position.x, obj.Transform.Position.y);
            }
        }
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_sort_categories.png")) return 1;
        data.showAlphabetTabs = false;
        // Selection changes to an unknown/custom chart must not retain old artwork.
        data.mode = FrontendMode::SongSelect;
        data.songs[0].pvId = -1;
        data.songs[0].displayTitle = "Custom chart";
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_custom.png")) return 1;
        data.songs.clear();
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_empty.png")) return 1;
        data.songs.push_back(song);
        data.language = UiLanguage::English;
        SetAssetLanguage(AssetLanguage::English);
        if (!ReloadTargetRenderHelperAssets(helper, renderer)) return 1;
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        for (int retry = 0; software->Stats().quads < 360 && retry < 200; ++retry) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            renderer.Begin(camera, *rt);
            DrawFrontendUI(renderer, helper, data);
            renderer.End();
        }
        ivec2 size;
        auto pixels = software->TakeScreenshot(size);
        if (!pixels || baseline.empty() || std::memcmp(pixels.get(), baseline.data(), baseline.size()) != 0) {
            std::fprintf(stderr, "UI pixels changed after EN -> JP -> custom -> empty -> EN reload\n");
            return 1;
        }
        std::puts("UI asset/language reload pixel regression: OK");
        data.mode = FrontendMode::Loading;
        data.loadingPvId = 96;
        data.loadingSongTitle = song.displayTitle;
        data.loadingDifficulty = 3;
        data.loadingProgress = 0.55f;
        data.animElapsed = 0.90;
        for (int retry = 0; retry < 40; ++retry) {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            renderer.Begin(camera, *rt);
            DrawFrontendUI(renderer, helper, data);
            renderer.End();
        }
        if (!software->SavePNG(std::string(argv[2]) + "_loading.png")) return 1;

        data.mode = FrontendMode::MainMenu;
        data.mainMenuCursor = 5;
        data.animElapsed = data.selectionElapsed = 1.0;
        renderer.Begin(camera, *rt);
        DrawFrontendUI(renderer, helper, data);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_menu_option.png")) return 1;
        const auto menuOptionHit = HitTestFrontendUI(helper, data, vec2(580, 900));
        if (menuOptionHit.kind != FrontendHitKind::Menu || menuOptionHit.index != 5) {
            std::fprintf(stderr, "Future Tone menu option missing from native AET list\n");
            return 1;
        }
        data.mainMenuCursor = 0;
        data.mode = FrontendMode::Options;
        const auto optionHit = HitTestFrontendUI(helper, data, vec2(480, 420));
        if (optionHit.kind != FrontendHitKind::Option || optionHit.index != 2) {
            std::fprintf(stderr, "Native AET settings hit-test failed\n");
            return 1;
        }
        data.mode = FrontendMode::SongSelect;
        const auto sortHit = HitTestFrontendUI(helper, data, vec2(1083, 276));
        if (sortHit.kind != FrontendHitKind::Sort) {
            std::fprintf(stderr, "Future Tone AET sort button hit-test failed\n");
            return 1;
        }
        const auto songHit = HitTestFrontendUI(helper, data, vec2(430, 437));
        if (songHit.kind != FrontendHitKind::Song || songHit.index != 0) return 1;
        for (int mode = 0; mode < 4; ++mode) {
            data.mode = static_cast<FrontendMode>(mode);
            data.animElapsed = data.selectionElapsed = 0.08;
            renderer.Begin(camera, *rt);
            DrawFrontendUI(renderer, helper, data);
            renderer.End();
            if (!software->SavePNG(std::string(argv[2]) + "_entry_" + std::to_string(mode) + ".png")) return 1;
            const auto duration = GetFrontendExitDuration(helper, data);
            if (duration <= 0.0) return 1;
            data.exiting = true;
            data.exitElapsed = duration * 0.5;
            renderer.Begin(camera, *rt);
            DrawFrontendUI(renderer, helper, data);
            renderer.End();
            if (!software->SavePNG(std::string(argv[2]) + "_exit_" + std::to_string(mode) + ".png")) return 1;
            data.exiting = false;
        }
        std::puts("Native AET hit-tests and entry/exit marker renders: OK");
        // Test Standard PS4 HUD vs Mix Mode (Tap Mode) HUD
        ArcadeHUDData hud {};
        hud.SongTitle = song.displayTitle;
        hud.Difficulty = Studio::Editor::Difficulty::Extreme;
        hud.PlaybackTime = TimeSpan::FromSeconds(12.5);
        hud.Duration = TimeSpan::FromSeconds(180.0);
        hud.Life = 200;
        hud.MaxLife = 255;
        hud.TotalScore = 1234500;
        hud.CompletionPercent = 82.45;
        hud.ClearBorderPercent = 70.0;
        hud.GreatBorderPercent = 85.0;
        hud.ExcellentBorderPercent = 95.0;
        hud.EvaluatedPercent = 85.0;
        hud.OnClearPace = true;
        hud.CurrentLyric = "Test lyric line in standard PS4 HUD";
        renderer.Begin(camera, *rt);
        renderer.Draw(Render::RenderCommand2D(vec2(0.0f), vec2(1920.0f, 1080.0f), vec4(0.12f, 0.14f, 0.20f, 1.0f)));
        DrawArcadeHUD(renderer, helper, hud);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_hud_ps4.png")) return 1;

        hud.ClassicControls = true;
        renderer.Begin(camera, *rt);
        renderer.Draw(Render::RenderCommand2D(vec2(0.0f), vec2(1920.0f, 1080.0f), vec4(0.12f, 0.14f, 0.20f, 1.0f)));
        DrawArcadeHUD(renderer, helper, hud);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_hud_classic.png")) return 1;
        hud.ClassicControls = false;
        // Restore standard mode before menus
        SetTargetRenderHelperMixMode(helper, renderer, false);

        RenderPauseMenu pause {};
        pause.active = true;
        pause.animElapsed = 1.0;
        renderer.Begin(camera, *rt);
        DrawPauseMenu(renderer, helper, pause);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_pause.png")) return 1;
        pause.screen = PauseScreen::Options;
        pause.optionCursor = static_cast<i32>(PauseOptionItem::TimingCommon);
        renderer.Begin(camera, *rt);
        DrawPauseMenu(renderer, helper, pause);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_pause_options.png")) return 1;

        RenderResultMenu result {};
        result.active = true;
        result.cleared = true;
        result.pvId = 96;
        result.animElapsed = 2.0; // eff_clear opening fanfare
        result.songTitle = song.displayTitle;
        result.difficulty = 3;
        result.score.completionPercent = 79.25;
        result.score.clearBorderPercent = 70.0;
        result.score.greatBorderPercent = 85.0;
        result.score.excellentBorderPercent = 95.0;
        result.score.totalScore = 654321;
        result.score.coolCount = 100;
        result.score.fineCount = 20;
        result.score.safeCount = 3;
        result.score.maxCombo = 75;
        result.score.holdBonusTotal = 2800;
        result.score.slideBonusTotal = 1200;
        result.score.lifeBonusTotal = 900;
        renderer.Begin(camera, *rt);
        DrawResultMenu(renderer, helper, result);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_result_clear.png")) return 1;

        result.animElapsed = 8.0; // Post win_st (260f) settled PS4 breakdown + jacket/logo
        // Pre-pump async song artwork load cleanly
        DrawResultMenu(renderer, helper, result);
        for (int waitIdx = 0; waitIdx < 100; ++waitIdx)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
            renderer.Begin(camera, *rt);
            DrawResultMenu(renderer, helper, result);
            renderer.End();
        }
        if (!software->SavePNG(std::string(argv[2]) + "_result.png")) return 1;

        result.cleared = false;
        result.failed = true;
        result.score.completionPercent = 42.10;
        renderer.Begin(camera, *rt);
        DrawResultMenu(renderer, helper, result);
        renderer.End();
        if (!software->SavePNG(std::string(argv[2]) + "_result_fail.png")) return 1;

        // Verify PlaySession ClickPauseMenu (Classic row at y=72) & ClickResultMenu (y=1005)
        {
            std::vector<PlayPair> dummyPairs;
            PlayPair p {};
            p.targetTime = 8.0;
            p.buttonTime = 10.0;
            p.flyingTime = 2.0;
            p.targetCount = 1;
            p.targets[0].game.button = ButtonType::Circle;
            p.targets[0].game.hitSeconds = 10.0;
            p.targets[0].game.spawnSeconds = 8.0;
            p.targets[0].game.x = 960.0f;
            p.targets[0].game.y = 540.0f;
            dummyPairs.push_back(p);
            PlaySession ps(std::move(dummyPairs), "Test", 3, 20.0);
            ps.TogglePause(); // paused
            ps.PauseMenuDown(); // Retry
            ps.PauseMenuDown(); // Option
            ps.PauseMenuConfirm(); // enter Options
            ps.ClickPauseMenu(960.0f, 72.0f);
            if (!ps.Settings().tapMode || !ps.Settings().classicControls) {
                std::fprintf(stderr, "Pause Options Classic click hit-test failed\n");
                return 1;
            }
            ps.ClickPauseMenu(960.0f, 72.0f);
            if (ps.Settings().tapMode || ps.Settings().classicControls) {
                std::fprintf(stderr, "Pause Options Standard toggle click hit-test failed\n");
                return 1;
            }
            ps.SetAutoplay(true);
            ps.TogglePause(); // unpause
            ps.Update(10.0, 0.016);
            ps.Update(21.0, 0.016); // complete song -> Result menu
            if (!ps.Frame().resultMenu.active || !ps.ClickResultMenu(380.0f, 1005.0f) || !ps.IsPlaying()) {
                std::fprintf(stderr, "Result Menu button click hit-test failed\n");
                return 1;
            }
        }
        std::puts("HUD (PS4 & Mix), Pause, Result & HitTest verification: OK");
        return 0;
    }
    for (const char* name : {"ps4_adv", "ps4_menu", "ps4_option"})
    {
        auto aet = IO::File::Load<Graphics::AetSet>(std::string("dev_rom/2d/aet_") + name + ".bin");
        auto spr = IO::File::Load<Graphics::SprSet>(std::string("dev_rom/2d/spr_") + name + ".farc<spr_" + name + ".bin>");
        if (!aet || !spr) return 1;
        std::printf("SET %s sprites=%zu\n", name, spr->Sprites.size());
        for (const auto& s : spr->Sprites)
            std::printf("SPR %s %.0fx%.0f\n", s.Name.c_str(), s.PixelRegion.z, s.PixelRegion.w);
        for (const auto& scene : aet->GetScenes())
            scene->ForEachComp([](const auto& comp) {
                for (const auto& l : comp->GetLayers()) {
                    if (!l->LayerVideo) continue;
                    const auto tf = Graphics::Aet::Util::GetTransformAt(l->LayerVideo->Transform, 30.0f);
                    std::printf("LAYER %s / %s [%.0f,%.0f] pos=%.1f,%.1f scale=%.2f,%.2f origin=%.1f,%.1f\n",
                        std::string(comp->GetName()).c_str(), l->GetName().c_str(), l->StartFrame, l->EndFrame,
                        tf.Position.x, tf.Position.y, tf.Scale.x, tf.Scale.y, tf.Origin.x, tf.Origin.y);
                    for (const auto& m : l->Markers)
                        std::printf("MARKER %s %s %.1f\n", l->GetName().c_str(), m->Name.c_str(), m->Frame);
                }
            });
    }
    for (const char* name : {"sel_pv096", "fnt_bold36", "sel_mdrmikcmn"})
    {
        auto spr = IO::File::Load<Graphics::SprSet>(std::string("dev_rom/2d/spr_") + name + ".farc<spr_" + name + ".bin>");
        if (!spr) return 1;
        for (const auto& s : spr->Sprites)
            std::printf("EXTRA %s %s %.0fx%.0f\n", name, s.Name.c_str(), s.PixelRegion.z, s.PixelRegion.w);
    }
    auto arc = IO::FArc::Open("dev_rom/gm_pv_list_tbl.farc");
    if (arc) for (const auto& e : arc->GetEntries()) {
        auto bytes = e.ReadArray();
        std::printf("DB %s\n%.*s\n", e.Name.c_str(), static_cast<int>(std::min<size_t>(e.OriginalSize, 1000)), bytes.get());
    }
    auto fm = IO::File::Load<Graphics::FontMap>("dev_rom/fontmap.farc<fontmap.bin>");
    if (fm) for (const auto& font : fm->Fonts)
        std::printf("FONT %d %d\n", font.GetFontSize().x, font.GetFontSize().y);
    return 0;
}
