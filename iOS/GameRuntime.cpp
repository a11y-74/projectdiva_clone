#include "GameRuntime.h"
#include "Layout.h"
#include "PlaySession.h"
#include "Dsc.h"
#include "ChartImport.h"
#include "PlayPairs.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "PortableChrome.h"
#include "ModSongPack.h"
#include "Gles3Render2DBackend.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include "Graphics/TexSet.h"
#include <algorithm>
#include <array>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <numeric>
namespace Comfy::IOS {
struct GameRuntime::Impl {
    std::vector<SongChoice> songs;
    std::vector<size_t> visibleSongs;
    PortableDsc::RenderFrontendData frontend;
    int optionsReturnScreen = 1;
    int alternateIndex = 0;
    int alternatePv = -1;
    std::string alternateRoot;
    bool openDocumentsRequested = false;
    bool vocalActive = true;
    bool loadingScreen = false;
    std::unique_ptr<PortableDsc::PlaySession> game;
    std::shared_ptr<Android::Gles3Render2DBackend> backend;
    std::unique_ptr<Render::Renderer2D> renderer;
    std::unique_ptr<Studio::Editor::TargetRenderHelper> helper;
    std::unique_ptr<Studio::Editor::TargetRenderHelperEx> helperEx;
    std::shared_ptr<Render::RenderTarget2D> target;
    std::array<std::unique_ptr<Graphics::Tex>, 4> pads;
    PortableDsc::ChromeAssets chrome;
    Render::Camera2D camera;
    Layout layout = Layout::FromFramebuffer(2160, 1620);
    int width = 2160, height = 1620;
    std::chrono::steady_clock::time_point lastPauseTap;
    bool pauseTapPending = false;
    float pauseTapX = 0.0f, pauseTapY = 0.0f;
    const SongChoice* CurrentChoice() const {
        if (frontend.songCursor < 0 ||
            frontend.songCursor >= static_cast<int>(visibleSongs.size())) return nullptr;
        return &songs[visibleSongs[frontend.songCursor]];
    }
    // The game draws its own menus, so the port only contributes the four
    // actions a touch device needs: back, start, cover selection and pause.
    // They are placed on the game's pixel grid and use the game's own art.
    PortableDsc::ChromeState MenuChrome() const {
        PortableDsc::ChromeState state;
        using Mode = PortableDsc::FrontendMode;
        switch (frontend.mode) {
        case Mode::MainMenu:
        case Mode::Options:
            state.ShowBack = true;
            break;
        case Mode::SongSelect: {
            state.ShowBack = true;
            state.ShowStart = true;
            state.ShowCover = true;
            const auto* song = CurrentChoice();
            state.CoverEnabled = song != nullptr && !song->alternateAudio.empty();
            state.CoverLabel = state.CoverEnabled ? frontend.alternateSongLabel : std::string();
            break;
        }
        default:
            break;
        }
        return state;
    }
    void RefreshAlternate() {
        const auto* song = CurrentChoice();
        if (!song) { frontend.alternateSongLabel.clear(); alternateIndex = 0; return; }
        if (alternatePv != song->pvId || alternateRoot != song->artworkRoot) {
            alternatePv = song->pvId; alternateRoot = song->artworkRoot; alternateIndex = 0;
        }
        if (song->alternateAudio.empty()) { frontend.alternateSongLabel.clear(); return; }
        alternateIndex %= static_cast<int>(song->alternateAudio.size()) + 1;
        const std::string& name = alternateIndex == 0 ? song->title :
            song->alternateNames[alternateIndex - 1];
        frontend.alternateSongLabel = "VOCAL: " + name;
    }
    void RefreshCatalog() {
        const int oldId = frontend.songCursor >= 0 &&
            frontend.songCursor < static_cast<int>(visibleSongs.size()) ?
            songs[visibleSongs[frontend.songCursor]].pvId : -1;
        const std::string oldRoot = oldId >= 0 ?
            songs[visibleSongs[frontend.songCursor]].artworkRoot : "";
        frontend.songs.clear();
        visibleSongs.clear();
        for (size_t i = 0; i < songs.size(); ++i) {
            const auto& song = songs[i];
            if (song.difficulty != frontend.selectedDifficulty) continue;
            PortableDsc::SongSelectorEntry row;
            row.displayTitle = song.title;
            row.pvId = song.pvId;
            row.artworkRoot = song.artworkRoot;
            row.difficulty = song.difficulty;
            row.hasOgg = !song.audio.empty();
            row.hasVocal = row.hasOgg;
            row.hasMp4 = !song.video.empty();
            for (const auto& other : songs)
                if (other.pvId == song.pvId && other.artworkRoot == song.artworkRoot) {
                    row.availableDifficulties[other.difficulty] = true;
                    row.ratings[other.difficulty] = other.rating;
                }
            frontend.songs.push_back(std::move(row));
            visibleSongs.push_back(i);
        }
        std::vector<size_t> order(visibleSongs.size());
        std::iota(order.begin(), order.end(), 0);
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const auto& x = frontend.songs[a];
            const auto& y = frontend.songs[b];
            if (frontend.sortMode == 2) return x.pvId < y.pvId;
            if (frontend.sortMode == 1) return x.ratings[x.difficulty] < y.ratings[y.difficulty];
            return x.displayTitle < y.displayTitle;
        });
        auto rows = std::move(frontend.songs);
        auto indices = std::move(visibleSongs);
        for (size_t i : order) {
            frontend.songs.push_back(std::move(rows[i]));
            visibleSongs.push_back(indices[i]);
        }
        frontend.songCursor = 0;
        if (oldId >= 0)
            for (size_t i = 0; i < visibleSongs.size(); ++i)
                if (songs[visibleSongs[i]].pvId == oldId &&
                    songs[visibleSongs[i]].artworkRoot == oldRoot) {
                    frontend.songCursor = static_cast<int>(i); break;
                }
        RefreshAlternate();
    }
    void SetScreen(PortableDsc::FrontendMode mode) {
        frontend.mode = mode;
        frontend.animElapsed = frontend.selectionElapsed = 0;
    }
};
GameRuntime::GameRuntime() : impl_(std::make_unique<Impl>()) {}
GameRuntime::~GameRuntime() {
    // Must be destroyed while the EAGLContext is current on the foreground GL thread.
    for (auto& pad : impl_->pads) {
        if (pad && impl_->backend) impl_->backend->FreeTexture(pad.get());
        pad.reset();
    }
    auto& chrome = impl_->chrome;
    if (chrome.Back && impl_->backend) impl_->backend->FreeTexture(chrome.Back.get());
    if (chrome.StartPlate && impl_->backend) impl_->backend->FreeTexture(chrome.StartPlate.get());
    if (chrome.StartLabel && impl_->backend) impl_->backend->FreeTexture(chrome.StartLabel.get());
    if (chrome.Cover && impl_->backend) impl_->backend->FreeTexture(chrome.Cover.get());
    chrome.Reset();
    impl_->helperEx.reset(); impl_->helper.reset();
    impl_->target.reset(); impl_->renderer.reset();
    if (impl_->backend) impl_->backend->DestroyGL();
}
bool GameRuntime::Initialize(const std::string& bundle, const std::string& documents, std::string& error) {
    auto& p = *impl_;
    PortableDsc::SetDevRomRoot(bundle + "/dev_rom");
    PortableDsc::SetAssetLanguage(PortableDsc::AssetLanguage::English);
    std::vector<PortableDsc::ModSong> songs;
    auto addPackSong = [&p](const PortableDsc::ModSong& song, int difficulty) {
        SongChoice choice;
        choice.title = song.titleEnglish.empty() ? song.title : song.titleEnglish;
        choice.chart = song.charts[difficulty].path;
        choice.audio = song.audio;
        choice.video = song.movie;
        choice.difficulty = difficulty;
        choice.pvId = song.id;
        choice.artworkRoot = song.romRoot;
        choice.rating = song.charts[difficulty].rating;
        for (const auto& alternate : song.alternateSongs) {
            choice.alternateAudio.push_back(alternate.audio);
            choice.alternateNames.push_back(alternate.nameEnglish.empty() ?
                alternate.name : alternate.nameEnglish);
        }
        p.songs.push_back(std::move(choice));
    };
    if (PortableDsc::LoadModSongPack(documents, songs, error)) {
        for (const auto& song : songs)
            for (int difficulty = 0; difficulty < 5; ++difficulty)
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path))
                    addPackSong(song, difficulty);
    }
    std::vector<PortableDsc::ModSong> songPacks;
    std::string songError;
    if (PortableDsc::LoadModSongPack(documents + "/songs", songPacks, songError))
        for (const auto& song : songPacks)
            for (int difficulty = 0; difficulty < 5; ++difficulty)
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path))
                    addPackSong(song, difficulty);
    std::error_code scanError;
    for (std::filesystem::directory_iterator it(documents + "/songs", scanError), end;
         !scanError && it != end; it.increment(scanError)) {
        if (!it->is_regular_file(scanError) || it->path().extension() != ".dsc") continue;
        const auto chart = it->path();
        const auto stem = chart.stem().string();
        const auto base = stem.substr(0, stem.rfind('_'));
        const auto audio = chart.parent_path() / (base + ".ogg");
        const auto video = chart.parent_path() / (base + ".mp4");
        const auto usm = chart.parent_path() / (base + ".usm");
        if (std::filesystem::is_regular_file(audio, scanError))
            p.songs.push_back({stem, chart.string(), audio.string(),
                std::filesystem::is_regular_file(video, scanError) ? video.string() :
                    std::filesystem::is_regular_file(usm, scanError) ? usm.string() : "", 3});
    }
    // No preinstalled song: the song list comes only from the user's Documents.
    // The bundled chart/OGG/MP4 stay in the app for CI asset checks but are
    // never added to the selectable catalogue.
    p.frontend = {};
    p.frontend.settings.tapMode = true;
    p.frontend.settings.classicControls = false;
    p.frontend.selectedDifficulty = 3;
    if (std::none_of(p.songs.begin(), p.songs.end(), [](const auto& song) {
            return song.difficulty == 3;
        }) && !p.songs.empty())
        p.frontend.selectedDifficulty = p.songs.front().difficulty;
    p.RefreshCatalog();
    p.backend = std::make_shared<Android::Gles3Render2DBackend>();
    p.renderer = std::make_unique<Render::Renderer2D>();
    PortableDsc::SetRenderer2DBackend(*p.renderer, p.backend);
    p.helper = std::make_unique<Studio::Editor::TargetRenderHelper>();
    p.helper->SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
    p.helperEx = std::make_unique<Studio::Editor::TargetRenderHelperEx>();
    p.target = Render::Renderer2D::CreateRenderTarget();
    p.backend->InitGL();
    const std::array<const char*, 4> names = {"triangle", "square", "cross", "circle"};
    for (size_t i = 0; i < names.size(); ++i) {
        std::ifstream input(bundle + "/classic/" + names[i] + ".rgba", std::ios::binary);
        std::vector<u8> rgba((std::istreambuf_iterator<char>(input)),
                             std::istreambuf_iterator<char>());
        if (rgba.size() != 244 * 244 * 4) continue;
        auto tex = std::make_unique<Graphics::Tex>();
        tex->Name = names[i];
        auto& mip = tex->MipMapsArray.emplace_back().emplace_back();
        mip.Size = ivec2(244);
        mip.Format = Graphics::TextureFormat::RGBA8;
        mip.DataSize = static_cast<u32>(rgba.size());
        mip.Data = std::make_unique<u8[]>(rgba.size());
        std::memcpy(mip.Data.get(), rgba.data(), rgba.size());
        p.renderer->UploadToGPUFreeCPUMemory(*tex);
        p.pads[i] = std::move(tex);
    }
    Resize(p.width, p.height);
    std::string chromeError;
    if (!PortableDsc::LoadChromeAssets(bundle + "/classic", *p.renderer, p.chrome, chromeError)) {
        error = chromeError;
        return false;
    }
    if (!Studio::Editor::WaitTargetRenderHelperLoaded(*p.helper, *p.renderer)) {
        error = "Missing renderer resources (dev_rom)";
        return false;
    }
    if (p.songs.empty()) { error = "No charts found in Documents"; return false; }
    error.clear();
    return true;
}
void GameRuntime::Resize(int w, int h, float safeLeft, float safeRight,
                         float safeTop, float safeBottom) {
    auto& p = *impl_;
    p.width = std::max(w, 1); p.height = std::max(h, 1);
    p.layout = Layout::FromFramebuffer(p.width, p.height,
        safeLeft, safeRight, safeTop, safeBottom);
    if (p.backend) p.backend->SetViewport(p.width, p.height);
    if (p.target) p.target->Param.Resolution = ivec2(p.width, p.height);
    p.camera.ProjectionSize = vec2(p.width, p.height);
    p.camera.CenterAndZoomToFit(vec2(p.layout.width, p.layout.height));
}
std::vector<SongChoice> GameRuntime::Songs() const { return impl_->songs; }
SongChoice GameRuntime::SelectedSong() const {
    const auto& p = *impl_;
    if (p.frontend.mode != PortableDsc::FrontendMode::SongSelect ||
        p.frontend.songCursor < 0 ||
        p.frontend.songCursor >= static_cast<int>(p.visibleSongs.size())) return {};
    SongChoice choice = p.songs[p.visibleSongs[p.frontend.songCursor]];
    if (p.alternateIndex > 0 &&
        p.alternateIndex <= static_cast<int>(choice.alternateAudio.size()))
        choice.audio = choice.alternateAudio[p.alternateIndex - 1];
    return choice;
}
void GameRuntime::SetLoading() {
    auto& p = *impl_;
    const auto* choice = p.CurrentChoice();
    if (choice) {
        p.frontend.loadingPvId = choice->pvId;
        p.frontend.loadingArtworkRoot = choice->artworkRoot;
        p.frontend.loadingSongTitle = choice->title;
        p.frontend.loadingDifficulty = choice->difficulty;
    }
    p.loadingScreen = true;
    p.SetScreen(PortableDsc::FrontendMode::Loading);
}
void GameRuntime::EndLoading() {
    impl_->loadingScreen = false;
    impl_->frontend.animElapsed = 0.0;
}
bool GameRuntime::LoadingScreen() const { return impl_->loadingScreen; }
bool GameRuntime::TakeOpenDocumentsRequest() {
    const bool value = impl_->openDocumentsRequested;
    impl_->openDocumentsRequested = false;
    return value;
}
void GameRuntime::MenuAction(int action) {
    auto& p = *impl_;
    auto& f = p.frontend;
    using Mode = PortableDsc::FrontendMode;
    if (f.mode == Mode::Title) {
        if (action == 4) p.SetScreen(Mode::MainMenu);
    } else if (f.mode == Mode::MainMenu) {
        if (action <= 1) f.mainMenuCursor = (f.mainMenuCursor + (action == 0 ? 5 : 1)) % 6;
        else if (action == 5) p.SetScreen(Mode::Title);
        else if (action == 4) {
            if (f.mainMenuCursor == 1 || f.mainMenuCursor == 5) {
                p.optionsReturnScreen = 1; p.SetScreen(Mode::Options);
            } else p.SetScreen(Mode::SongSelect);
        }
    } else if (f.mode == Mode::SongSelect) {
        if (action == 8) {
            p.RefreshAlternate();
            if (const auto* song = p.CurrentChoice(); song && !song->alternateAudio.empty())
                p.alternateIndex = (p.alternateIndex + 1) %
                    (static_cast<int>(song->alternateAudio.size()) + 1);
            p.RefreshAlternate();
        }
        if (action <= 1) MenuScroll(action == 0 ? -1 : 1);
        else if (action == 2 || action == 3) {
            f.selectedDifficulty = (f.selectedDifficulty + (action == 2 ? 4 : 1)) % 5;
            p.RefreshCatalog(); f.animElapsed = 0;
        } else if (action == 5) p.SetScreen(Mode::MainMenu);
        else if (action == 6) { f.sortMode = (f.sortMode + 1) % 3; p.RefreshCatalog(); }
        else if (action == 7) { p.optionsReturnScreen = 2; p.SetScreen(Mode::Options); }
    } else if (f.mode == Mode::Options) {
        if (action <= 1) f.optionCursor = (f.optionCursor + (action == 0 ? 6 : 1)) % 7;
        else if (action == 5) p.SetScreen(p.optionsReturnScreen == 2 ? Mode::SongSelect : Mode::MainMenu);
        else if (action >= 2 && action <= 4) {
            const int direction = action == 2 ? -1 : 1;
            auto& s = f.settings;
            switch (f.optionCursor) {
            case 0:
                f.language = f.language == PortableDsc::UiLanguage::Russian ?
                    PortableDsc::UiLanguage::English : PortableDsc::UiLanguage::Russian;
                p.RefreshCatalog(); break;
            case 1: {
                int mode = !s.tapMode ? 0 : (s.classicControls ? 2 : 1);
                mode = (mode + (direction < 0 ? 2 : 1)) % 3;
                s.tapMode = mode != 0; s.classicControls = mode == 2; break;
            }
            case 2:
                f.theme = static_cast<Studio::Editor::GameTheme>(
                    (static_cast<int>(f.theme) + (direction < 0 ? 2 : 1)) % 3);
                p.helper->SetGameTheme(f.theme); break;
            case 3: s.bgmVolume = std::clamp(s.bgmVolume + direction * 10, 0, 100); break;
            case 4: s.buttonVolume = std::clamp(s.buttonVolume + direction * 10, 0, 100); break;
            case 5: s.seVolume = std::clamp(s.seVolume + direction * 10, 0, 100); break;
            case 6: s.timingCommonMs = std::clamp(s.timingCommonMs + direction, -50, 50); break;
            }
        }
    }
    f.selectionElapsed = 0;
    if (f.mode == Mode::SongSelect) p.RefreshAlternate();
}
void GameRuntime::MenuScroll(int steps) {
    auto& f = impl_->frontend;
    if (f.mode != PortableDsc::FrontendMode::SongSelect || f.songs.empty() || !steps) return;
    const int count = static_cast<int>(f.songs.size());
    f.songCursor = (f.songCursor + steps % count + count) % count;
    impl_->RefreshAlternate();
    f.selectionDirection = steps < 0 ? -1 : 1;
    f.selectionElapsed = 0;
}
void GameRuntime::MenuBack() { MenuAction(5); }
int GameRuntime::MenuTouch(float x, float y) {
    auto& p = *impl_;
    auto& f = p.frontend;
    using Mode = PortableDsc::FrontendMode;
    using Kind = PortableDsc::FrontendHitKind;
    // Frontend stages are centred, so convert the virtual touch position
    // back into the game's own 1920x1080 interface coordinates.
    const float band = std::max(0.0f, p.layout.height - 1080.0f) * 0.5f;
    if (f.mode == Mode::SongSelect && band >= 150.0f &&
        y >= p.layout.height - band + 20.0f && y <= p.layout.height - band + 150.0f) {
        if (x >= 760.0f && x <= 900.0f) { MenuScroll(-1); return 2; }
        if (x >= 1020.0f && x <= 1160.0f) { MenuScroll(1); return 2; }
    }
    const vec2 stagePoint(x, y - band);
    const auto chrome = p.MenuChrome();
    switch (PortableDsc::HitTestChrome(chrome, stagePoint, false)) {
    case PortableDsc::ChromeButton::Back: MenuAction(5); return 5;
    case PortableDsc::ChromeButton::Start: return 1;
    case PortableDsc::ChromeButton::Cover: MenuAction(8); return 6;
    default: break;
    }
    if (f.mode == Mode::Title) { MenuAction(4); return 7; }
    const auto hit = PortableDsc::HitTestFrontendUI(*p.helper, f, stagePoint);
    switch (hit.kind) {
    case Kind::Menu:
        f.mainMenuCursor = hit.index;
        if (f.mode == Mode::MainMenu && hit.index == 4) {
            // PlayStation Store entry: expose the writable Documents/mods root.
            p.openDocumentsRequested = true;
            return 9;
        }
        MenuAction(4);
        return 4;
    case Kind::Song:
        if (hit.index != f.songCursor) { f.songCursor = hit.index; f.selectionElapsed = 0; }
        p.RefreshAlternate();
        return 2;
    case Kind::AlternateSong:
        MenuAction(8);
        return 6;
    case Kind::Start: return 1;
    case Kind::Difficulty:
        f.selectedDifficulty = std::clamp(hit.index, 0, 4);
        p.RefreshCatalog(); f.animElapsed = 0;
        p.RefreshAlternate();
        return 3;
    case Kind::Option:
        f.optionCursor = hit.index; MenuAction(4); return 4;
    case Kind::Sort: MenuAction(6); return 4;
    default: break;
    }
    return 0;
}
bool GameRuntime::Start(const SongChoice& choice, GameOffsets& offsets, std::string& error) {
    std::ifstream file(choice.chart, std::ios::binary);
    if (!file) { error = "Cannot open .dsc"; return false; }
    std::vector<u8> bytes((std::istreambuf_iterator<char>(file)),
                          std::istreambuf_iterator<char>());
    PortableDsc::Chart script;
    PortableDsc::ImportedGameChart imported;
    std::vector<PortableDsc::PlayPair> pairs;
    if (!PortableDsc::Parse(bytes.data(), bytes.size(), script, error) ||
        !PortableDsc::ImportChart(script, imported, error) ||
        !PortableDsc::BuildPlayPairs(imported, pairs, error)) return false;
    offsets.song = imported.songOffset.TotalSeconds();
    offsets.movie = imported.movieOffset.TotalSeconds();
    offsets.duration = imported.duration.TotalSeconds();
    impl_->game = std::make_unique<PortableDsc::PlaySession>(
        std::move(pairs), choice.title, choice.difficulty, offsets.duration);
    impl_->vocalActive = true;
    if (choice.pvId >= 0)
        impl_->game->SetArtworkInfo(choice.pvId, choice.artworkRoot);
    impl_->frontend.settings.language = impl_->frontend.language;
    impl_->game->SetSettings(impl_->frontend.settings);
    impl_->game->SetAutoplay(impl_->frontend.autoplay);
    impl_->game->Update(0, 0);
    return true;
}
void GameRuntime::Update(double time, double dt) {
    if (impl_->game && !impl_->loadingScreen) {
        impl_->game->Update(time, std::clamp(dt, 0.0, 0.25));
        const auto& frame = impl_->game->Frame();
        if (frame.autoplay) impl_->vocalActive = true;
        else if (frame.hasComboText) {
            using Eval = Studio::Editor::HitEvaluation;
            const auto evaluation = frame.comboText.evaluation;
            if (evaluation == Eval::Cool || evaluation == Eval::Fine || evaluation == Eval::Safe)
                impl_->vocalActive = true;
            else if (evaluation != Eval::None)
                impl_->vocalActive = false;
        }
    } else {
        impl_->frontend.animElapsed += std::clamp(dt, 0.0, 0.1);
        impl_->frontend.selectionElapsed += std::clamp(dt, 0.0, 0.1);
    }
}
bool GameRuntime::VocalsActive() const { return impl_->vocalActive; }
int GameRuntime::Screen() const { return static_cast<int>(impl_->frontend.mode); }
std::string GameRuntime::PreviewAudio() const {
    const auto* song = impl_->CurrentChoice();
    return song ? song->audio : std::string();
}
float GameRuntime::ButtonVolume() const {
    return std::clamp(impl_->frontend.settings.buttonVolume / 100.0f, 0.0f, 1.0f);
}
float GameRuntime::SeVolume() const {
    return std::clamp(impl_->frontend.settings.seVolume / 100.0f, 0.0f, 1.0f);
}
void GameRuntime::Draw(bool drawBackground) {
    auto& p = *impl_;
    if (!p.backend || !p.renderer || !p.target) return;
    const bool frontendMode = p.game == nullptr || p.loadingScreen;
    const float band = std::max(0.0f, p.layout.height - 1080.0f) * 0.5f;
    const vec2 savedCamera = p.camera.Position;

    // Pass 1: the 1920x1080 stage (menus, PV, chart, pause/result menus) is
    // shifted down so it is vertically centred in the 4:3 frame. Camera2D
    // applies Position in framebuffer pixels after the zoom scale, so the
    // world-space band must be converted with camera.Zoom.
    p.target->Param.Clear = drawBackground;
    // Menus keep classic black letterbox bars; gameplay keeps the themed band.
    p.target->Param.ClearColor = frontendMode ? vec4(0.0f, 0.0f, 0.0f, 1.0f) :
        vec4(0.004f, 0.035f, 0.075f, 1.0f);
    p.camera.Position.y -= band * p.camera.Zoom;
    p.renderer->Begin(p.camera, *p.target);
    if (frontendMode) {
        PortableDsc::DrawFrontendUI(*p.renderer, *p.helper, p.frontend);
        const auto chrome = p.MenuChrome();
        PortableDsc::DrawChrome(*p.renderer, *p.helper, chrome, p.chrome, true);
        if (p.frontend.mode == PortableDsc::FrontendMode::MainMenu)
            PortableDsc::DrawMenuBgmPlate(*p.renderer, p.chrome);
        // Force the letterbox bands to pure black even if the AET backdrop
        // bleeds past the centred 1920x1080 stage.
        p.renderer->Draw(Render::RenderCommand2D(
            vec2(0.0f, -band), vec2(p.layout.width, band),
            vec4(0.0f, 0.0f, 0.0f, 1.0f)));
        p.renderer->Draw(Render::RenderCommand2D(
            vec2(0.0f, 1080.0f), vec2(p.layout.width, band),
            vec4(0.0f, 0.0f, 0.0f, 1.0f)));
    } else {
        // The HUD is drawn in pass 2 pinned to the physical top of the
        // screen; this pass keeps only the centred chart/video/menus.
        PortableDsc::RenderPlaySessionFrame(*p.game, *p.renderer, *p.helper, *p.helperEx,
            drawBackground, [&](Render::Renderer2D& target) {
                if (p.game->Settings().classicControls) {
                    for (int i = 0; i < 4; ++i) {
                        if (!p.pads[i]) continue;
                        const float size = std::min(p.layout.width / 4.0f - 32.0f, 260.0f);
                        target.Draw(Render::RenderCommand2D(
                            Render::TexSamplerView(p.pads[i].get()), vec2(122),
                            vec2(p.layout.PadCenterX(i, 4), 1180.0f),
                            0.0f, vec2(size / 244.0f), vec4(0, 0, 244, 244),
                            Graphics::AetBlendMode::Normal, 0.88f));
                    }
                }
                // AET's native pad position shows almost the entire circles.
                // On the tablet reference only their upper portion peeks out
                // from the bottom edge: lower them by 350 virtual pixels.
                // Cancel the chart camera's band shift to keep that placement
                // relative to the physical screen on every aspect ratio.
                // Queue pads before notes and menus, never in the later HUD pass.
                auto padsHud = PortableDsc::MakeArcadeHudData(*p.game, 350.0f - band);
                padsHud.PadsOnly = true;
                PortableDsc::DrawArcadeHUD(target, *p.helper, padsHud);
            }, 1920.0f, 0.0f, false, true);
    }
    p.renderer->End();

    // Song navigation stays in the physical black letterbox, not the
    // centred 1080-high AET menu. Its hit rectangles match MenuTouch().
    if (frontendMode && p.frontend.mode == PortableDsc::FrontendMode::SongSelect && band >= 150.0f) {
        p.camera.Position = savedCamera;
        p.target->Param.Clear = false;
        p.renderer->Begin(p.camera, *p.target);
        const float top = p.layout.height - band + 20.0f;
        for (int i = 0; i < 2; ++i) {
            const float left = i == 0 ? 760.0f : 1020.0f;
            p.renderer->Draw(Render::RenderCommand2D(
                vec2(left, top), vec2(140.0f, 130.0f),
                vec4(0.12f, 0.17f, 0.24f, 0.96f)));
            const vec4 ink(0.72f, 0.91f, 1.0f, 1.0f);
            const float cy = top + 65.0f;
            const float tip = cy + (i == 0 ? -23.0f : 23.0f);
            p.renderer->DrawLine(vec2(left + 38.0f, cy), vec2(left + 70.0f, tip), ink, 9.0f);
            p.renderer->DrawLine(vec2(left + 70.0f, tip), vec2(left + 102.0f, cy), ink, 9.0f);
        }
        p.renderer->End();
    }

    // Pass 2: HUD + PAUSE button pinned to the top of the screen. The camera
    // is unshifted and the render target is not cleared so the centred chart
    // and video underneath stay intact.
    if (!frontendMode) {
        p.camera.Position = savedCamera;
        p.target->Param.Clear = false;
        p.renderer->Begin(p.camera, *p.target);
        // With a separate top-pinned HUD pass the energy gauge/progress must
        // keep its original arcade position, not be shifted into the stage.
        auto hud = PortableDsc::MakeArcadeHudData(*p.game);
        hud.DrawPads = false;
        PortableDsc::DrawArcadeHUD(*p.renderer, *p.helper, hud);
        PortableDsc::ChromeState pauseState;
        pauseState.ShowPause = true;
        PortableDsc::DrawChrome(*p.renderer, *p.helper, pauseState, p.chrome, false);
        p.renderer->End();
    }
    p.camera.Position = savedCamera;
}
void GameRuntime::Pause() {
    if (impl_->game && !impl_->game->Frame().pauseMenu.active &&
        !impl_->game->Frame().resultMenu.active) impl_->game->TogglePause();
}
void GameRuntime::Resume() {
    if (impl_->game && impl_->game->Frame().pauseMenu.active)
        impl_->game->TogglePause();
}
void GameRuntime::Retry() { if (impl_->game) impl_->game->Restart(0); }
void GameRuntime::Stop() {
    impl_->game.reset();
    impl_->loadingScreen = false;
    impl_->SetScreen(PortableDsc::FrontendMode::SongSelect);
    impl_->RefreshAlternate();
}
void GameRuntime::Press(int id, int flags, double time) {
    if (impl_->game) impl_->game->Press(
        {id, static_cast<u8>(flags), PortableDsc::SlidePosition::None}, time);
}
void GameRuntime::Release(int id, double time) {
    if (impl_->game) {
        impl_->game->Release(id, time);
        impl_->game->Release(id + 10000, time);
    }
}
void GameRuntime::Slide(int id, bool right, double time) {
    if (!impl_->game) return;
    const int slideId = id + 10000;
    impl_->game->Release(slideId, time);
    impl_->game->Press({slideId, static_cast<u8>(1 << (right ? 5 : 4)),
        right ? PortableDsc::SlidePosition::Right : PortableDsc::SlidePosition::Left}, time);
}
void GameRuntime::Touch(float x, float y, int id, bool began, double time) {
    auto& p = *impl_;
    if (!p.game) return;
    if (!began) { Release(id, time); return; }
    const float band = std::max(0.0f, p.layout.height - 1080.0f) * 0.5f;
    const float stageY = y - band;
    if (p.game->Frame().pauseMenu.active) {
        p.game->ClickPauseMenu(x, stageY); return;
    }
    if (p.game->Frame().resultMenu.active) {
        p.game->ClickResultMenu(x, stageY); return;
    }
    // PAUSE sits in the HUD, which is drawn in the unshifted top pass, so hit
    // testing uses the raw virtual y, not the centred stage y.
    if (y >= 8.0f && y <= 96.0f && x >= 800.0f && x <= 1120.0f) {
        const auto now = std::chrono::steady_clock::now();
        const bool doubleTap = p.pauseTapPending &&
            std::chrono::duration<double>(now - p.lastPauseTap).count() < 0.35 &&
            std::hypot(x - p.pauseTapX, y - p.pauseTapY) < 80.0f;
        p.lastPauseTap = now;
        p.pauseTapX = x;
        p.pauseTapY = y;
        p.pauseTapPending = true;
        if (doubleTap) { Pause(); p.pauseTapPending = false; }
        return;
    }
    // On the 1920x1440 tablet reference the four coloured lanes begin at
    // screen y=756 (stage y=576); the upper yellow region is for slides.
    // The lanes continue through the lower band to the screen edge.
    if (x >= 0.0f && x <= 1920.0f && stageY >= Layout::LaneStartStageY && y <= p.layout.height) {
        const int lane = x < 480.0f ? 0 : x < 960.0f ? 1 : x < 1440.0f ? 2 : 3;
        Press(id, 1 << lane, time);
    }
}
std::vector<RuntimeCommand> GameRuntime::Commands() {
    std::vector<RuntimeCommand> out;
    if (impl_->game) {
        for (const auto& c : impl_->game->Commands())
            out.push_back({static_cast<int>(c.type), c.flag, c.time});
        impl_->game->ClearCommands();
    }
    return out;
}
std::vector<PortableDsc::SoundEvent> GameRuntime::TakeSoundEvents() {
    if (!impl_->game) return {};
    return impl_->game->TakeSoundEvents();
}
int GameRuntime::ExitRequest() { return impl_->game ? static_cast<int>(impl_->game->TakeExitRequest()) : 0; }
bool GameRuntime::Playing() const {
    return impl_->game != nullptr && !impl_->loadingScreen;
}
bool GameRuntime::Paused() const {
    return impl_->game && impl_->game->Frame().pauseMenu.active;
}
bool GameRuntime::Finished() const {
    return impl_->game && impl_->game->Frame().resultMenu.active;
}
}
