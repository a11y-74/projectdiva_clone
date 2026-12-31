#include "Dsc.h"
#include "PlaySession.h"
#include "ButtonAudio.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "SoftwareRender2DBackend.h"
#include "PortableRenderSession.h"
#include "PortableSfxEngine.h"
#include "ModSongPack.h"
#include "FrontendAet.h"
#include "TextureDecode.h"
#include "UsmDemux.h"
#include "NewClassicsDb.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <vector>

// This harness must also work in optimized builds where assert() is compiled
// out, so every call with side effects is made outside of a check.
#define CHECK(condition)                                                          \
    do                                                                            \
    {                                                                             \
        if (!(condition))                                                         \
        {                                                                         \
            std::fprintf(stderr, "CHECK failed: %s (%s:%d)\n", #condition,        \
                         __FILE__, __LINE__);                                     \
            return 1;                                                             \
        }                                                                         \
    } while (0)

int main(int argc, char** argv)
{
    using namespace Comfy;
    using namespace Comfy::PortableDsc;
    using E = Studio::Editor::HitEvaluation;
    if (argc >= 7 && std::strcmp(argv[1], "--nc-shot") == 0)
    {
        std::string err;
        Chart ch;
        ImportedGameChart imp;
        std::vector<PlayPair> pairs;
        CHECK(LoadFile(argv[2], ch, err));
        CHECK(ImportChart(ch, imp, err));
        CHECK(BuildPlayPairs(imp, pairs, err));
        SetDevRomRoot(argv[3]);
        SetGlobalModRoots({ argv[4] });
        auto software = std::make_shared<SoftwareRender2DBackend>();
        Render::Renderer2D renderer;
        SetRenderer2DBackend(renderer, software);
        Studio::Editor::TargetRenderHelper helper;
        Studio::Editor::TargetRenderHelperEx helperEx;
        CHECK(WaitTargetRenderHelperLoaded(helper, renderer));
        PlaySession session(std::move(pairs), "NC Preview", 3, imp.duration.TotalSeconds());
        session.ConfigureNewClassics(imp, PlayStyleMode::Console);
        auto mods = session.Modifiers();
        mods.tapMode = false;
        session.SetModifiers(mods);
        session.SetAutoplay(true);
        const double targetTime = std::atof(argv[5]);
        for (double t = 0.0; t <= targetTime; t += 1.0 / 60.0)
            session.Update(t, 1.0 / 60.0);
        auto rt = Render::Renderer2D::CreateRenderTarget();
        rt->Param.Resolution = ivec2(1920, 1080);
        rt->Param.Clear = true;
        rt->Param.ClearColor = vec4(0.06f, 0.07f, 0.11f, 1.0f);
        Render::Camera2D cam;
        cam.ProjectionSize = vec2(1920.0f, 1080.0f);
        renderer.Begin(cam, *rt);
        RenderPlaySessionFrame(session, renderer, helper, helperEx, true);
        renderer.End();
        CHECK(software->SavePNG(argv[6]));
        std::printf("Saved NC preview @%.2fs -> %s (longRibbons=%zu linkLines=%zu targets=%zu buttons=%zu)\n",
            targetTime, argv[6], session.Frame().longRibbons.size(), session.Frame().linkLines.size(),
            session.Frame().targets.size(), session.Frame().buttons.size());
        return 0;
    }
    {
        std::vector<ModSong> songs;
        std::string err;
        CHECK(ParseModPvDatabase(
            "\xEF\xBB\xBFpv_013.song_name=A=B\n"
            "pv_013.difficulty.easy.length=0\n"
            "pv_013.difficulty.easy.0.script_file_name=rom/script/stale.dsc\n"
            "pv_013.difficulty.hard.length=1\n"
            "pv_013.difficulty.hard.0.level=PV_LV_08_5\n"
            "pv_013.difficulty.hard.0.script_file_name=rom/script/pv_013_extreme.dsc\n"
            "pv_013.difficulty.extreme.length=2\n"
            "pv_013.difficulty.extreme.0.edition=0\n"
            "pv_013.difficulty.extreme.0.script_file_name=rom/script/extreme.dsc\n"
            "pv_013.difficulty.extreme.1.edition=1\n"
            "pv_013.difficulty.extreme.1.script_file_name=rom/script/extra.dsc\n"
            "pv_013.song_file_name=rom/../outside.ogg\n"
            "pv_013.lyric_en.001=one=two\n", "test-rom", songs, err));
        CHECK(songs.size() == 1 && songs[0].title == "A=B");
        CHECK(!songs[0].charts[0].enabled);
        CHECK(songs[0].charts[2].enabled && songs[0].charts[2].rating == 8.5f);
        CHECK(songs[0].charts[3].enabled && songs[0].charts[4].enabled);
        CHECK(songs[0].audio.empty() && songs[0].lyricsEnglish[1] == "one=two");
        std::array<bool, 5> available { false, false, true, true, true };
        CHECK(NextAvailableDifficulty(available, 2, -1) == 4);
        CHECK(NextAvailableDifficulty(available, 4, 1) == 2);
        CHECK(NextAvailableDifficulty({}, 3, 1) == 3);
        Graphics::Aet::Layer layer;
        layer.StartFrame = 0; layer.EndFrame = 200;
        auto marker = [&](const char* name, float frame) {
            auto m = std::make_shared<Graphics::Aet::Marker>();
            m->Name = name; m->Frame = frame; layer.Markers.push_back(m);
        };
        marker("st_in", 0); marker("ed_in", 10);
        marker("st_lp", 20); marker("ed_lp", 29);
        marker("st_out", 40); marker("ed_out", 49);
        CHECK(FrontendAetFrame(layer, 5.0 / 60) == 5);
        CHECK(FrontendAetFrame(layer, 11.0 / 60) == 20);
        CHECK(FrontendAetFrame(layer, 21.0 / 60) == 20);
        CHECK(FrontendAetFrame(layer, 5.0 / 60, true) == 45);
        CHECK(FrontendAetFrame(layer, 100, true) == 49);
    }
    std::vector<u8> data;
    auto word = [&](u32 value)
    {
        for (int i = 0; i < 4; ++i)
            data.push_back(static_cast<u8>(value >> (i * 8)));
    };
    word(static_cast<u32>(PVScriptVersion::Current));
    word(static_cast<u32>(PVCommandType::Time)); word(200000);
    word(static_cast<u32>(PVCommandType::BarTimeSet)); word(120); word(3);
    word(static_cast<u32>(PVCommandType::Target));
    word(1); word(250); word(500); word(1000); word(20); word(30); word(40);
    word(static_cast<u32>(PVCommandType::TargetFlyingTime)); word(500);
    word(static_cast<u32>(PVCommandType::Target));
    word(2); word(0); word(0); word(0); word(0); word(0); word(0);
    word(static_cast<u32>(PVCommandType::End));

    Chart chart;
    std::string error;
    const bool parsed = Parse(data.data(), data.size(), chart, error);
    CHECK(parsed);
    CHECK(chart.version == static_cast<u32>(PVScriptVersion::Current));
    CHECK(chart.commands.size() == 6 && chart.notes.size() == 2);
    CHECK(std::abs(chart.notes[0].targetSeconds - 2.0) < 0.00001);
    CHECK(std::abs(chart.notes[0].buttonSeconds - 4.0) < 0.00001);
    CHECK(chart.notes[0].target.PositionX == 250);
    ImportedGameChart imported;
    const bool importedOk = ImportChart(chart, imported, error);
    CHECK(importedOk);
    CHECK(imported.playable.size() == 2);
    std::vector<PlayPair> pairs;
    const bool pairsOk = BuildPlayPairs(imported, pairs, error);
    CHECK(pairsOk);
    CHECK(pairs.size() == 2 && pairs[0].targetCount == 1 && pairs[1].targetCount == 1);
    PlaySession game(pairs);
    game.Update(pairs[0].targetTime, 1.0 / 60.0);
    const auto firstButton = pairs[0].targets[0].game.button;
    game.Press({ 1, static_cast<ButtonFlags>(1u << static_cast<u8>(firstButton)) }, pairs[0].buttonTime);
    CHECK(game.Score().comboCount == 1);
    CHECK(game.Pairs()[0].targets[0].evaluation == E::Cool);
    game.Release(1, pairs[0].buttonTime);
    game.Update(pairs[1].buttonTime + 0.131, 1.0 / 60.0);
    CHECK(game.Pairs()[1].targets[0].evaluation == E::Worst);
    CHECK(game.Score().comboCount == 0);
    game.Restart();
    CHECK(!game.Pairs()[0].added && game.Score().comboCount == 0);
    game.SetAutoplay(true);
    game.Update(pairs[0].targetTime, 1.0 / 60.0);
    game.Update(pairs[0].buttonTime, 1.0 / 60.0);
    CHECK(game.Pairs()[0].targets[0].evaluation == E::Cool);
    game.SetAutoplay(false);
    CHECK(game.HeldTypes() == 0);
    PlayPair holdPair {};
    holdPair.targetCount = 1;
    holdPair.targetTime = 0.0;
    holdPair.buttonTime = 1.0;
    holdPair.flyingTime = 1.0;
    holdPair.targets[0].game.button = ButtonType::Triangle;
    holdPair.targets[0].flags.IsHold = true;
    PlaySession holding({ holdPair });
    holding.Update(0.0, 1.0 / 60.0);
    holding.Press({ 10, 1 }, 1.0);
    CHECK(holding.Score().comboCount == 1 && holding.HeldTypes() == 1);
    CHECK(holding.HoldHistory().size() == 1 &&
          holding.HoldHistory()[0].type == HoldEventType::Start);
    CHECK(holding.HoldScore(1.5) == 300);
    holding.Release(10, 1.5);
    CHECK(holding.HeldTypes() == 0 &&
          holding.HoldHistory().back().type == HoldEventType::Cancel);
    holding.Restart();
    holding.Update(0.0, 1.0 / 60.0);
    holding.Press({ 10, 1 }, 1.0);
    holding.Update(6.01, 1.0 / 60.0);
    CHECK(holding.HoldHistory().back().type == HoldEventType::MaxOut);
    CHECK(holding.MaxHoldScore() == 1500);

    PlayPair slidePair {};
    slidePair.targetCount = 1;
    slidePair.targetTime = 0.0;
    slidePair.buttonTime = 1.0;
    slidePair.flyingTime = 1.0;
    slidePair.targets[0].game.button = ButtonType::SlideL;
    PlaySession sliding({ slidePair });
    sliding.Update(0.0, 1.0 / 60.0);
    sliding.Press({ 11, 1u << 4, SlidePosition::Left }, 1.0);
    CHECK(sliding.Pairs()[0].targets[0].evaluation == E::Cool);
    CHECK(sliding.Score().comboCount == 1);
    GameTarget gameTarget {};
    const bool targetOk = ImportTarget(chart.notes[0], gameTarget);
    CHECK(targetOk);
    CHECK(gameTarget.button == ButtonType::Circle);
    CHECK(gameTarget.x == 1.0f && gameTarget.y == 2.0f);
    CHECK(EvaluateHit(0.0, false, true).evaluation == E::Cool);
    CHECK(EvaluateHit(0.05, false, true).evaluation == E::Fine);
    CHECK(EvaluateHit(0.09, false, true).evaluation == E::Safe);
    CHECK(EvaluateHit(0.12, false, true).evaluation == E::Sad);
    CHECK(EvaluateHit(0.14, false, true).evaluation == E::Worst);
    CHECK(EvaluateHit(0.12, true, true).evaluation == E::Fine);
    CHECK(EvaluateHit(0.0, false, false).evaluation == E::WrongCool);
    CHECK(std::abs(chart.notes[1].buttonSeconds - 2.5) < 0.00001);
    const auto previousNotes = chart.notes.size();
    const bool withoutEndOk = Parse(data.data(), data.size() - 4, chart, error); // Valid without END.
    CHECK(withoutEndOk);
    CHECK(chart.notes.size() == previousNotes);
    const bool oddSizeOk = Parse(data.data(), data.size() - 1, chart, error);
    CHECK(!oddSizeOk);
    CHECK(chart.notes.size() == previousNotes);
    auto invalid = data;
    invalid[4] = 255; invalid[5] = 255; invalid[6] = 255; invalid[7] = 255;
    const bool invalidCommandOk = Parse(invalid.data(), invalid.size(), chart, error);
    CHECK(!invalidCommandOk);
    CHECK(chart.notes.size() == previousNotes);
    const bool truncatedOk = Parse(data.data(), 16, chart, error); // Truncated BAR_TIME_SET.
    CHECK(!truncatedOk);
    CHECK(chart.notes.size() == previousNotes);

    // Render data mirrors TargetRenderHelperEx: sync pairs emit both targets,
    // a sync line and no individual trail.
    PlayPair syncPair {};
    syncPair.targetCount = 2;
    syncPair.targetTime = 0.0;
    syncPair.buttonTime = 1.0;
    syncPair.flyingTime = 1.0;
    syncPair.centerX = 1.0f;
    syncPair.centerY = 1.0f;
    for (int i = 0; i < 2; ++i)
    {
        syncPair.targets[i].game.button = i == 0 ? ButtonType::Triangle : ButtonType::Square;
        syncPair.targets[i].game.x = i == 0 ? 0.0f : 2.0f;
        syncPair.targets[i].game.y = 0.0f;
        syncPair.targets[i].game.distance = 0.0f;
        syncPair.targets[i].flags.IsSync = true;
    }
    PlaySession rendering({ syncPair });
    rendering.Update(0.0, 1.0 / 60.0);
    CHECK(rendering.Frame().targets.size() == 2);
    CHECK(rendering.Frame().buttons.size() == 2);
    CHECK(rendering.Frame().syncLines.size() == 1);
    CHECK(rendering.Frame().trails.empty());
    CHECK(rendering.Frame().syncLines[0].syncPairCount == 2);
    rendering.Press({ 20, 1, SlidePosition::None }, 1.0);
    CHECK(rendering.Score().comboCount == 0); // Only one of two targets hit.
    rendering.Press({ 21, 2, SlidePosition::None }, 1.0);
    CHECK(rendering.Score().comboCount == 1);
    CHECK(!rendering.SoundEvents().empty());
    CHECK(rendering.SoundEvents().back().type == SoundEventType::Button);

    // Pause fade, PS4 pause menu and host commands use the original 95ms / 50%
    // presentation constants.
    rendering.SetPlaying(false);
    rendering.Update(1.1, 1.0 / 60.0);
    CHECK(rendering.Frame().paused);
    CHECK(rendering.Frame().pauseMenu.active);
    CHECK(rendering.Frame().pauseMenu.screen == PauseScreen::Main);
    CHECK(rendering.Frame().pauseFadeOpacity > 0.0f);
    rendering.PauseMenuDown();
    rendering.PauseMenuDown();
    rendering.PauseMenuConfirm();
    rendering.Update(1.1, 1.0 / 60.0);
    CHECK(rendering.Frame().pauseMenu.screen == PauseScreen::Options);
    rendering.PauseMenuLeft();
    CHECK(rendering.Settings().bgmVolume == 90);
    rendering.PauseMenuCancel();
    rendering.Update(1.1, 1.0 / 60.0);
    CHECK(rendering.Frame().pauseMenu.screen == PauseScreen::Main);
    rendering.TogglePause();
    CHECK(rendering.IsPlaying());
    // Authentic PDAFT: 1 simultaneous 2-button pair counts as 1 COOL (matching MaxCombo) and 1000 base points.
    CHECK(rendering.Score().coolCount == 1 && rendering.Score().totalScore == 1000);
    CHECK(rendering.Score().maxCombo >= 1);

    // Song completion activates the Future Tone Result screen and navigation.
    PlaySession finishing({ syncPair }, "Test", 3, 2.0);
    finishing.SetModifiers({ true, true, false });
    finishing.Update(2.8, 1.0 / 60.0);
    CHECK(finishing.Score().completed);
    CHECK(finishing.Frame().resultMenu.active);
    CHECK(!finishing.Frame().resultMenu.failed);
    CHECK(finishing.Frame().hud.modifiers.hiSpeed);
    finishing.ResultMenuDown();
    finishing.ResultMenuConfirm();
    CHECK(finishing.TakeExitRequest() == PlayExitRequest::ReturnCurrentTime);
    finishing.ResultMenuDown();
    finishing.ResultMenuConfirm();
    CHECK(finishing.IsPlaying());
    CHECK(!finishing.Score().completed);

    RenderFrontendData focus {};
    using Hit = FrontendHitKind;
    CHECK(MenuTouchState::Activate(focus, {Hit::Menu, 0}));
    CHECK(!MenuTouchState::Activate(focus, {Hit::Menu, 1}));
    CHECK(focus.mainMenuCursor == 1);
    CHECK(MenuTouchState::Activate(focus, {Hit::Menu, 1}));
    focus.mainMenuCursor = 0;
    CHECK(!MenuTouchState::Activate(focus, {Hit::Menu, 1}));
    CHECK(MenuTouchState::Activate(focus, {Hit::Back}));
    focus.customPage = 1;
    CHECK(!MenuTouchState::Activate(focus, {Hit::CustomOption, 32}));
    CHECK(focus.customCursor == 2);
    CHECK(MenuTouchState::Activate(focus, {Hit::CustomOption, 32}));
    focus.soundCategory = 3;
    focus.soundChoices.resize(2);
    CHECK(!MenuTouchState::Activate(focus, {Hit::CustomOption, 1001}));
    CHECK(focus.soundCursor == 1);
    CHECK(MenuTouchState::Activate(focus, {Hit::CustomOption, 1001}));
    CHECK(finishing.Score().comboCount >= 0);
    bool commandSeen = false;
    for (const auto& command : rendering.Commands())
        commandSeen |= command.type == SessionCommandType::SetSongPlaying && command.flag;
    CHECK(commandSeen);

    // Restarting inside a chain invalidates the whole chain, including its
    // start, exactly like PlayTestCore::RestartInitializeChart.
    std::vector<PlayPair> chain;
    for (int i = 0; i < 3; ++i)
    {
        PlayPair pair {};
        pair.targetCount = 1;
        pair.targetTime = i * 1.0;
        pair.buttonTime = i * 1.0 + 0.5;
        pair.flyingTime = 0.5;
        pair.targets[0].game.button = ButtonType::SlideL;
        pair.targets[0].flags.IsChain = true;
        pair.targets[0].flags.IsChainStart = i == 0;
        pair.targets[0].flags.IsChainEnd = i == 2;
        chain.push_back(pair);
    }
    PlaySession chaining(chain);
    chaining.Restart(0.75);
    CHECK(chaining.Pairs()[0].invalid);
    CHECK(chaining.Pairs()[1].invalid);
    CHECK(chaining.Pairs()[2].invalid);
    CHECK(chaining.ResetPoint() == 0.75);

    // Input/transport events between frames must survive Update exactly once.
    PlaySession queued({ holdPair });
    queued.TakeSoundEvents();
    queued.ClearCommands();
    queued.Update(0.0, 0.01);
    queued.Press({ 55, 1 }, 1.0);
    queued.Update(1.0, 0.01);
    auto queuedSounds = queued.TakeSoundEvents();
    CHECK(queuedSounds.size() == 1 && queuedSounds[0].type == SoundEventType::Button);
    CHECK(queued.TakeSoundEvents().empty());
    queued.TogglePause();
    queued.Release(55, 1.0);
    queued.Update(1.0, 1.0);
    CHECK(queued.HeldTypes() == 1); // Original checks released holds on resume.
    CHECK(queued.Frame().pauseFadeOpacity == 0.5f);
    CHECK(queued.Frame().fadeOpacity >= 0.0f);
    CHECK(!queued.Commands().empty());
    queued.TogglePause();
    queued.Update(1.0, 0.01);
    CHECK(queued.HeldTypes() == 0);
    CHECK(queued.TakeSoundEvents().size() == 4); // open, two chain fades, close

    // PCM-output tests: cancellation before a delayed sub-voice starts must
    // never leave a ghost loop, and a running sub finishes its iteration.
    auto constant = [](i16 sample, std::size_t frames, float volume = 1.0f) {
        PcmSound sound;
        sound.rate = 1000;
        sound.channels = 1;
        sound.baseVolume = volume;
        sound.samples.assign(frames, sample);
        return sound;
    };
    ButtonAudio audio;
    audio.SetSource("slide_long02a", constant(1000, 1000));
    audio.SetSource("slide_button08", constant(2000, 100));
    SoundEvent startSound {};
    startSound.type = SoundEventType::ChainStart;
    SoundEvent fadeSound {};
    fadeSound.type = SoundEventType::ChainFadeOut;
    std::vector<i16> pcm(2400);
    audio.Handle(startSound, 10.0);
    audio.Mix(pcm.data(), 50, 1000);
    CHECK(pcm[0] == 1000 && pcm[1] == 1000);
    audio.Handle(fadeSound, 10.05);
    audio.Mix(pcm.data(), 1200, 1000);
    CHECK(pcm[0] == 1000);
    CHECK(pcm[200] >= 499 && pcm[200] <= 500);
    CHECK(pcm[500] == 0 && pcm[2398] == 0);
    audio.StopAll();
    audio.Handle(startSound, 20.0);
    audio.Mix(pcm.data(), 1050, 1000);
    CHECK(pcm[2000] == 2000);
    audio.Handle(fadeSound, 21.05);
    audio.Mix(pcm.data(), 200, 1000);
    CHECK(pcm[0] == 2000 && pcm[80] == 2000 && pcm[120] == 0);

    // The 35ms suppression is per sound type, not per chain slot; source base
    // volume is applied once. Button and slide use the SAME 24-voice ring.
    audio.StopAll();
    audio.SetSource("01_button1", constant(1000, 1000, 0.6f));
    SoundEvent buttonSound {};
    buttonSound.type = SoundEventType::Button;
    audio.Handle(buttonSound, 30.0);
    audio.Handle(buttonSound, 30.0175);
    audio.Mix(pcm.data(), 1, 1000);
    CHECK(pcm[0] >= 749 && pcm[0] <= 750);
    audio.StopAll();
    audio.SetSource("01_button1", constant(100, 1000));
    audio.SetSource("slide_se13", constant(200, 1000));
    for (int i = 0; i < 24; ++i) audio.Handle(buttonSound, 40.0 + i * 0.1);
    SoundEvent slideSound {};
    slideSound.type = SoundEventType::Slide;
    audio.Handle(slideSound, 43.0);
    audio.Mix(pcm.data(), 1, 1000);
    CHECK(pcm[0] == 2500); // 23 buttons + one slide, oldest button replaced.
    audio.StopAll();
    audio.Mix(pcm.data(), 1, 1000);
    CHECK(pcm[0] == 0);

    // Language asset resolution & Tap Mode input / Y-remapping checks.
    {
        SetAssetLanguage(AssetLanguage::Japanese);
        CHECK(GetAssetLanguage() == AssetLanguage::Japanese);
        SetAssetLanguage(AssetLanguage::English);
        CHECK(GetAssetLanguage() == AssetLanguage::English);
        const std::string resEn = ResolveAssetPath("dev_rom/2d/aet_ps4_game.bin");
        CHECK(resEn.find("aet_ps4_game.bin") != std::string::npos);

        PlayPair tapPair {};
        tapPair.targetCount = 1;
        tapPair.targetTime = 1.0;
        tapPair.buttonTime = 2.0;
        tapPair.flyingTime = 1.0;
        tapPair.targets[0].game.button = ButtonType::Triangle;
        tapPair.targets[0].game.x = 400.0f;
        tapPair.targets[0].game.y = 800.0f;
        tapPair.targets[0].game.distance = 1000.0f;
        PlaySession tapSession({ tapPair }, "tap_test", 0, 5.0);
        GameModifiers tapMods {};
        tapSession.SetModifiers(tapMods);
        PauseSettings classicSettings {};
        classicSettings.classicControls = true;
        tapSession.SetSettings(classicSettings);
        CHECK(tapSession.Settings().classicControls);

        tapSession.Update(1.5, 1.0 / 60.0);
        CHECK(!tapSession.Frame().targets.empty());
        // Classic pads are a presentation overlay: they must not compress or
        // re-map authored chart coordinates, so the note stays where the
        // chart puts it.
        CHECK(tapSession.Frame().targets[0].target.y == 800.0f);

        tapSession.Press({ 900, 1u << 0, SlidePosition::None }, 2.0);
        tapSession.Update(2.0, 1.0 / 60.0);
        tapSession.Release(900, 2.05);
        tapSession.Update(2.05, 1.0 / 60.0);

        // 3-way cycle in Pause Options: Classic (2) -> Standard (0) -> Tap Mode (1) -> Classic (2).
        tapSession.TogglePause();
        tapSession.Update(2.05, 1.0 / 60.0);
        tapSession.PauseMenuDown(); tapSession.PauseMenuDown(); tapSession.PauseMenuConfirm(); // Enter Options
        for (int s = 0; s < 5; ++s) tapSession.PauseMenuDown(); // Bgm->Btn->Se->Vib->Spk->ControlMode
        tapSession.PauseMenuConfirm();
        CHECK(!tapSession.Settings().classicControls && !tapSession.Settings().tapMode);
        tapSession.PauseMenuConfirm();
        CHECK(!tapSession.Settings().classicControls && tapSession.Settings().tapMode);
        tapSession.PauseMenuConfirm();
        CHECK(tapSession.Settings().classicControls && tapSession.Settings().tapMode);
    }

    if (argc > 1)
    {
        Chart realChart;
        const bool realLoaded = LoadFile(argv[1], realChart, error);
        CHECK(realLoaded);
        ImportedGameChart realImport;
        const bool realImported = ImportChart(realChart, realImport, error);
        CHECK(realImported);
        std::vector<PlayPair> realPairs;
        const bool realPairsOk = BuildPlayPairs(realImport, realPairs, error);
        CHECK(realPairsOk);
        CHECK(realChart.commands.size() == 2218);
        CHECK(realImport.targets.size() == 1099);
        CHECK(realImport.lyrics.size() == 50);
        CHECK(realPairs.size() == 998);
        int sync = 0, starts = 0, ends = 0;
        for (const auto& target : realImport.targets)
        {
            sync += target.Flags.IsSync;
            starts += target.Flags.IsChainStart;
            ends += target.Flags.IsChainEnd;
        }
        CHECK(sync == 179 && starts == 9 && ends == 9);
        PlaySession realGame(std::move(realPairs));
        realGame.SetAutoplay(true);
        for (double t = 0; t <= 194.0; t += 1.0 / 60.0)
            realGame.Update(t, 1.0 / 60.0);
        std::size_t hitCount = 0, timedOut = 0;
        for (const auto& pair : realGame.Pairs())
            for (std::size_t i = 0; i < pair.targetCount; ++i)
            {
                hitCount += pair.targets[i].hit;
                timedOut += pair.targets[i].timedOut;
            }
        CHECK(hitCount == 1099 && timedOut == 0);
        CHECK(realGame.Score().life == 255);
        CHECK(realGame.Score().onClearPace);
        CHECK(realGame.Score().evaluatedPercent >= 99.9 && realGame.Score().evaluatedPercent <= 100.0);
        CHECK(realGame.Score().lifeBonusLastAmount >= 10);
        CHECK(realGame.Score().completionPercent >= 100.0 && realGame.Score().completionPercent <= 107.0);
        CHECK(realGame.Score().totalScore > 500000);

        // Verify Safety blocks early death (<20s on Extreme) and non-autoplay misses trigger DROP OUT afterwards
        std::vector<PlayPair> missPairs;
        CHECK(BuildPlayPairs(realImport, missPairs, error));
        PlaySession manualGame(std::move(missPairs), "pv_096", 3, 194.0);
        CHECK(manualGame.Score().life == 127);
        CHECK(manualGame.Score().clearBorderPercent == 70.0);
        double simT = 0.0;
        for (; simT <= 19.0; simT += 1.0 / 60.0)
            manualGame.Update(simT, 1.0 / 60.0);
        CHECK(manualGame.Score().life >= 64);
        CHECK(manualGame.Score().safetyTimeRemaining > 0.0);
        CHECK(!manualGame.Score().failed);
        for (; simT <= 45.0; simT += 1.0 / 60.0)
            manualGame.Update(simT, 1.0 / 60.0);
        CHECK(manualGame.Score().life == 0);
        CHECK(manualGame.Score().failed);
        CHECK(!manualGame.Score().onClearPace);
        CHECK(manualGame.Score().completionPercent == 0.0);

        if (argc > 2)
        {
            SetDevRomRoot(argv[2]);

            // 1. Verify original dev_rom SFX archives + GmBtnSfxDB + HevagDecoder
            ButtonAudio devAudio;
            DevRomSfxBank sfxBank;
            CHECK(sfxBank.LoadFromDevRom(devAudio));
            CHECK(sfxBank.loadedArchiveCount == 6);
            CHECK(sfxBank.decodedSfxCount > 100);
            CHECK(devAudio.HasSource("01_button1"));
            CHECK(devAudio.HasSource("slide_se13"));
            CHECK(devAudio.HasSource("slide_long02a"));
            CHECK(devAudio.HasSource("slide_button08"));
            CHECK(devAudio.HasSource("slide_ok03"));
            CHECK(devAudio.HasSource("slide_ng03"));
            CHECK(devAudio.HasSource("slide_windchime_01"));
            CHECK(devAudio.HasSource("se_ft_practice_restart_01"));
            // Frontend navigation sounds used by the iOS menu layer.
            CHECK(devAudio.HasSource("se_ft_sys_select_01"));
            CHECK(devAudio.HasSource("se_ft_sys_cansel_01"));
            CHECK(devAudio.HasSource("se_ft_sys_enter_01"));
            CHECK(devAudio.HasSource("se_ft_main_enter_01"));
            CHECK(devAudio.HasSource("se_ft_music_selector_select_01"));
            CHECK(devAudio.HasSource("se_ft_music_selector_enter_01"));
            CHECK(devAudio.HasSource("se_ft_music_selector_difficulty_change_01"));

            SoundEvent testBtn {};
            testBtn.type = SoundEventType::Button;
            devAudio.Handle(testBtn, 1.0);
            std::array<i16, 4800 * 2> sfxPcm {};
            devAudio.Mix(sfxPcm.data(), 4800, 48000);
            bool anyNonZeroPcm = false;
            for (i16 s : sfxPcm)
                if (s != 0) { anyNonZeroPcm = true; break; }
            CHECK(anyNonZeroPcm);

            // 2. Verify original AetSet + SprSet + FontMap + TargetRenderHelper + Renderer2D
            auto software = std::make_shared<SoftwareRender2DBackend>();
            Render::Renderer2D renderer;
            SetRenderer2DBackend(renderer, software);
            Studio::Editor::TargetRenderHelper renderHelper;
            Studio::Editor::TargetRenderHelperEx renderHelperEx;
            CHECK(WaitTargetRenderHelperLoaded(renderHelper, renderer));
            bool hasFont36 = false;
            renderHelper.WithFont36([&](const Graphics::BitmapFont& font) { hasFont36 = (font.Texture != nullptr); });
            CHECK(hasFont36);
            CHECK(renderHelper.GetSyncHoldInfoMarkerData().LoopEnd > TimeSpan::Zero());

            std::vector<PlayPair> renderPairs;
            CHECK(BuildPlayPairs(realImport, renderPairs, error));
            const auto nameInfo = DecomposeScriptFileName(argv[1]);
            const double duration = realImport.duration > TimeSpan::Zero()
                ? realImport.duration.TotalSeconds()
                : (renderPairs.empty() ? 60.0 : renderPairs.back().buttonTime);
            PlaySession renderSession(std::move(renderPairs), nameInfo.title, static_cast<i32>(nameInfo.difficulty), duration);
            renderSession.SetAutoplay(true);
            const double sampleTime = renderPairs.empty() ? 8.0 : (renderPairs.size() > 18 ? renderPairs[18].buttonTime - 0.35 : renderPairs[0].targetTime + 0.35);
            for (double t = 0.0; t <= sampleTime; t += 1.0 / 60.0)
                renderSession.Update(t, 1.0 / 60.0);

            auto rt = Render::Renderer2D::CreateRenderTarget();
            rt->Param.Resolution = ivec2(1920, 1080);
            rt->Param.Clear = true;
            rt->Param.ClearColor = vec4(0.08f, 0.09f, 0.12f, 1.0f);
            Render::Camera2D cam;
            cam.ProjectionSize = vec2(1920.0f, 1080.0f);

            renderer.Begin(cam, *rt);
            RenderPlaySessionFrame(renderSession, renderer, renderHelper, renderHelperEx, true);
            renderer.End();

            if (argc > 3)
                CHECK(software->SavePNG(argv[3]));

            const auto& stats = software->Stats();
            std::printf("ComfyEngine render stats @%.2fs: drawCalls=%u quads=%u shapeTris=%u masked=%u fontBorder=%u\n",
                sampleTime, stats.drawCalls, stats.quads, stats.shapeTriangles, stats.maskedDraws, stats.fontBorderDraws);
            CHECK(stats.drawCalls > 0);
            CHECK(stats.quads > 50);
            CHECK(stats.shapeTriangles > 0);
            CHECK(stats.fontBorderDraws > 0);
        }
    }

    // --- New Classics, BC7 Texture Decode, and USM Demux Tests ---
    {
        // 1. BC7 Mode 6 solid-color block decode check (bit 6 = 1 => Mode 6, 7-bit RGBA endpoints + P-bits)
        u8 bc7Block[16] {};
        // Mode 6 marker: bits 0..5 = 0, bit 6 = 1 -> byte 0 = 0x40.
        // Set all remaining bits to 1 so endpoints decode to opaque white (255, 255, 255, 255).
        bc7Block[0] = 0xC0;
        for (int i = 1; i < 16; ++i) bc7Block[i] = 0xFF;
        std::vector<u8> rgba;
        CHECK(DecodeBC7ToRGBA8(bc7Block, sizeof(bc7Block), 4, 4, rgba));
        CHECK(rgba.size() == 4 * 4 * 4);
        CHECK(rgba[0] == 255 && rgba[1] == 255 && rgba[2] == 255 && rgba[3] == 255);

        // 2. Real Shay Song Pack BC7 artwork verification (when installed in build-pc/mods)
        namespace fs = std::filesystem;
        std::error_code ec;
        const fs::path shayRom = fs::path("PortableDsc") / "build-pc" / "mods" / "Shay Song Pack -2nd-" / "rom";
        if (fs::is_directory(shayRom, ec))
        {
            auto sprSet = LoadModSongArtwork(shayRom.string(), 12015);
            CHECK(sprSet != nullptr);
            CHECK(!sprSet->TexSet.Textures.empty());
            CHECK(!sprSet->Sprites.empty());
            bool sawBc7 = false;
            bool sawNonZeroPixel = false;
            for (const auto& tex : sprSet->TexSet.Textures)
            {
                if (!tex || tex->MipMapsArray.empty() || tex->MipMapsArray[0].empty()) continue;
                const auto& mip = tex->MipMapsArray[0][0];
                if (mip.Format == Graphics::TextureFormat::BC7) sawBc7 = true;
                DecodedRGBA8 decoded;
                CHECK(DecodeTexToRGBA8(*tex, decoded));
                CHECK(decoded.width > 0 && decoded.height > 0 && decoded.rgba.size() == static_cast<std::size_t>(decoded.width) * decoded.height * 4);
                for (std::size_t k = 0; k < decoded.rgba.size(); k += 128)
                    if (decoded.rgba[k] != 0) { sawNonZeroPixel = true; break; }
            }
            CHECK(sawBc7);
            CHECK(sawNonZeroPixel);
            std::printf("BC7 Shay Pack spr_sel_pv12015 OK: textures=%zu sprites=%zu\n",
                sprSet->TexSet.Textures.size(), sprSet->Sprites.size());
            // Also test multi-texture BC7 artwork in Shay Song Pack (e.g. pv12023, pv121543, pv121581)
            for (int extraPv : { 12023, 121543, 121581 })
            {
                auto extraSpr = LoadModSongArtwork(shayRom.string(), extraPv);
                CHECK(extraSpr != nullptr);
                CHECK(!extraSpr->TexSet.Textures.empty() && !extraSpr->Sprites.empty());
                for (const auto& tex : extraSpr->TexSet.Textures)
                {
                    if (!tex) continue;
                    DecodedRGBA8 dec;
                    CHECK(DecodeTexToRGBA8(*tex, dec));
                    CHECK(dec.width > 0 && dec.height > 0);
                }
            }

            // 3. Real Shay Song Pack USM demux verification
            const fs::path usmFile = shayRom / "movie" / "pv_12015.usm";
            if (fs::is_regular_file(usmFile, ec))
            {
                CHECK(IsUsmVideoPath(usmFile.string()));
                std::string prepared, usmErr;
                const fs::path tmpCache = fs::temp_directory_path(ec) / "ProjectDivaFT_usm_test";
                CHECK(PrepareUsmVideoFile(usmFile.string(), tmpCache.string(), prepared, usmErr));
                CHECK(!prepared.empty());
                CHECK(fs::is_regular_file(prepared, ec) && fs::file_size(prepared, ec) > 10000);
                // Verify EBML WebM header (0x1A 0x45 0xDF 0xA3)
                std::ifstream wf(prepared, std::ios::binary);
                u8 hdr[4] {};
                wf.read(reinterpret_cast<char*>(hdr), 4);
                CHECK(hdr[0] == 0x1A && hdr[1] == 0x45 && hdr[2] == 0xDF && hdr[3] == 0xA3);
                std::printf("USM Demux pv_12015.usm OK -> %s (%llu bytes)\n",
                    prepared.c_str(), static_cast<unsigned long long>(fs::file_size(prepared, ec)));
            }

            // 4. Real Shay Song Pack New Classics nc_db.toml script_nc fallback + PV 12023 parse
            const auto ncDb = LoadNewClassicsDb({ shayRom.string() });
            const auto itNc = ncDb.find(12023);
            CHECK(itNc != ncDb.end());
            CHECK(itNc->second.charts[3][1].enabled); // Extreme Console
            CHECK(!itNc->second.charts[3][1].scriptPath.empty());
            Chart ncChart;
            ImportedGameChart ncImported;
            std::vector<PlayPair> ncPairs;
            std::string ncErr;
            CHECK(LoadFile(itNc->second.charts[3][1].scriptPath, ncChart, ncErr));
            CHECK(ImportChart(ncChart, ncImported, ncErr));
            CHECK(BuildPlayPairs(ncImported, ncPairs, ncErr));
            CHECK(ncPairs.size() > 500);
            PlaySession ncSession(ncPairs, "Do 7-5 Samba", 3, ncImported.duration.TotalSeconds());
            ncSession.ConfigureNewClassics(ncImported, PlayStyleMode::Console);
            ncSession.SetAutoplay(true);
            for (double t = 0.0; t <= ncImported.duration.TotalSeconds() + 1.0; t += 1.0 / 30.0)
                ncSession.Update(t, 1.0 / 30.0);
            CHECK(ncSession.Score().totalScore > 100000);
            CHECK(ncSession.Score().completionPercent > 95.0);
            std::printf("NC Shay Pack PV 12023 autoplay OK: pairs=%zu score=%lld rate=%.2f%% tz=%zu ct=%d\n",
                ncPairs.size(), static_cast<long long>(ncSession.Score().totalScore), ncSession.Score().completionPercent,
                ncImported.techZones.size(), ncImported.chanceTime.valid ? 1 : 0);

            // 4b. Real New Classics se_nc.farc audio decode check (when New Classics mod is present)
            const fs::path ncModRom = fs::path("PortableDsc") / "build-pc" / "mods" / "New Classics" / "rom";
            const fs::path devRomDir = fs::path("PortableDsc") / "build-pc" / "assets" / "dev_rom";
            if (fs::is_directory(ncModRom, ec) && fs::is_directory(devRomDir, ec))
            {
                SetDevRomRoot(devRomDir.string());
                SetGlobalModRoots({ ncModRom.string() });
                ButtonAudio ncAudio;
                DevRomSfxBank ncBank;
                CHECK(ncBank.LoadFromDevRom(ncAudio));
                CHECK(ncAudio.HasSource("button_w1_mmv"));
                CHECK(ncAudio.HasSource("button_l1_on_mmv"));
                CHECK(ncAudio.HasSource("button_l1_off_mmv"));
                CHECK(ncAudio.HasSource("scratch_l1_mmv"));
                CHECK(ncAudio.HasSource("cymbal_mmv"));
                CHECK(ncAudio.HasSource("se_pv_button_rush1_on"));
                CHECK(ncAudio.HasSource("se_pv_button_rush1_off"));
                SetGlobalModRoots({});
                std::printf("NC se_nc.farc decoded OK: totalCues=%zu\n", ncBank.decodedSfxCount);
            }
        }

        // 5. Synthetic New Classics mechanics unit tests (Long, W-Note, Link Star, Rush, Tech Zone, Chance Time)
        {
            std::vector<u8> ncData;
            auto w32 = [&](u32 v) {
                for (int i = 0; i < 4; ++i) ncData.push_back(static_cast<u8>((v >> (i * 8)) & 0xFF));
            };
            w32(0x12020220u); // Diva F / New Classics format (11-arg TARGET)
            auto addTargetF = [&](u32 type, u32 posX, u32 posY, i32 angle, u32 dist, u32 amp, i32 freq, u32 endFlag, u32 dur = 0) {
                w32(static_cast<u32>(PVCommandType::Target));
                w32(type);
                w32(dur);     // p[1] = longLength (100k units)
                w32(endFlag); // p[2] = isLongEnd
                w32(posX); w32(posY);
                w32(static_cast<u32>(angle));
                w32(static_cast<u32>(freq)); // p[6] = Frequency
                w32(dist);                   // p[7] = Distance
                w32(amp);                    // p[8] = Amplitude
                w32(0);                      // p[9] = flyMs (0 = keep current)
                w32(0);                      // p[10] = unk
            };
            w32(static_cast<u32>(PVCommandType::TargetFlyingTime)); w32(1000);
            // Tech Zone start (mode 8) at t=1.0s
            w32(static_cast<u32>(PVCommandType::Time)); w32(100000);
            w32(static_cast<u32>(PVCommandType::ModeSelect)); w32(0); w32(8);
            using TT = PVCommandLayout::TargetType;
            // W-Note (TriangleW = 29) at t=1.5s -> hit at 2.5s
            w32(static_cast<u32>(PVCommandType::Time)); w32(150000);
            addTargetF(static_cast<u32>(TT::TriangleW), 120000, 120000, 0, 300000, 500, 2, 0);
            // Long Note start (TriangleLong = 33) at t=2.0s -> hit at 3.0s, end at t=3.0s -> hit at 4.0s
            w32(static_cast<u32>(PVCommandType::Time)); w32(200000);
            addTargetF(static_cast<u32>(TT::TriangleLong), 160000, 120000, 0, 300000, 500, 2, 0, 100000);
            w32(static_cast<u32>(PVCommandType::Time)); w32(300000);
            addTargetF(static_cast<u32>(TT::TriangleLong), 240000, 120000, 0, 300000, 500, 2, 1, 0);
            // Tech Zone end (mode 9) at t=4.2s
            w32(static_cast<u32>(PVCommandType::Time)); w32(420000);
            w32(static_cast<u32>(PVCommandType::ModeSelect)); w32(0); w32(9);
            // Chance Time start (mode 1) at t=4.5s
            w32(static_cast<u32>(PVCommandType::Time)); w32(450000);
            w32(static_cast<u32>(PVCommandType::ModeSelect)); w32(0); w32(1);
            // Link Star chain (LinkStar = 39 -> LinkStarEnd = 40)
            w32(static_cast<u32>(PVCommandType::Time)); w32(500000);
            addTargetF(static_cast<u32>(TT::LinkStar), 140000, 140000, 0, 300000, 500, 2, 0);
            w32(static_cast<u32>(PVCommandType::Time)); w32(550000);
            addTargetF(static_cast<u32>(TT::LinkStarEnd), 260000, 140000, 0, 300000, 500, 2, 0);
            // Rush Note (TriangleRush = 44) at t=6.0s -> hit at 7.0s, duration 0.6s
            w32(static_cast<u32>(PVCommandType::Time)); w32(600000);
            addTargetF(static_cast<u32>(TT::TriangleRush), 200000, 120000, 0, 300000, 500, 2, 0, 60000);
            // Chance Star (41) at t=7.0s -> hit at 8.0s
            w32(static_cast<u32>(PVCommandType::Time)); w32(700000);
            addTargetF(static_cast<u32>(TT::ChanceStar), 240000, 120000, 0, 300000, 500, 2, 0);
            // Chance Time end (mode 3) at t=8.5s
            w32(static_cast<u32>(PVCommandType::Time)); w32(850000);
            w32(static_cast<u32>(PVCommandType::ModeSelect)); w32(0); w32(3);
            w32(static_cast<u32>(PVCommandType::End));

            Chart c;
            ImportedGameChart imp;
            std::vector<PlayPair> ps;
            std::string e;
            CHECK(Parse(ncData.data(), ncData.size(), c, e));
            CHECK(ImportChart(c, imp, e));
            CHECK(imp.techZones.size() == 1);
            CHECK(imp.chanceTime.valid);
            CHECK(BuildPlayPairs(imp, ps, e));
            CHECK(ps.size() == 7);
            // Verify Long Note pairing
            CHECK(ps[1].targets[0].game.isLong && !ps[1].targets[0].game.isLongEnd);
            CHECK(ps[1].targets[0].longPartnerPair == 2);
            CHECK(ps[2].targets[0].game.isLong && ps[2].targets[0].game.isLongEnd);
            CHECK(ps[2].targets[0].longPartnerPair == 1);
            // Verify Link Star chain pairing (and NOT Arcade chain!)
            CHECK(ps[3].targets[0].game.isLink && ps[3].targets[0].game.isLinkStart);
            CHECK(!ps[3].targets[0].flags.IsChain);
            CHECK(ps[3].targets[0].linkNextPair == 4);
            CHECK(ps[4].targets[0].game.isLink && ps[4].targets[0].game.isLinkEnd);
            CHECK(ps[4].targets[0].linkPrevPair == 3);
            // Verify Rush Note
            CHECK(ps[5].targets[0].game.isRush && ps[5].targets[0].game.longDurationSeconds > 0.5);

            // Autoplay run through all 7 NC targets + Tech Zone + Chance Time
            PlaySession sim(ps, "NC Synth", 3, 10.0);
            sim.ConfigureNewClassics(imp, PlayStyleMode::Console);
            sim.SetAutoplay(true);
            bool sawLinkLine = false, sawLongRibbon = false, sawRush = false, sawTz = false, sawCt = false;
            for (double t = 0.0; t <= 9.5; t += 1.0 / 60.0)
            {
                sim.Update(t, 1.0 / 60.0);
                const auto& f = sim.Frame();
                if (!f.linkLines.empty()) sawLinkLine = true;
                if (!f.longRibbons.empty()) sawLongRibbon = true;
                if (!f.rushNotes.empty()) sawRush = true;
                if (f.techZone.active) sawTz = true;
                if (f.chanceTime.active) sawCt = true;
            }
            CHECK(sawLinkLine && sawLongRibbon && sawRush && sawTz && sawCt);
            CHECK(sim.Score().totalScore >= 55000); // TZ +5000 & CT +50000 bonuses!
            std::printf("NC Synthetic full mechanics OK: score=%lld rate=%.2f%%\n",
                static_cast<long long>(sim.Score().totalScore), sim.Score().completionPercent);
        }
    }
    return 0;
}
