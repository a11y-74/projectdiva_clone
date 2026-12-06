#include "GameRuntime.h"
#include "Layout.h"
#include "PlaySession.h"
#include "Dsc.h"
#include "ChartImport.h"
#include "PlayPairs.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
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
    Render::Camera2D camera;
    Layout layout = Layout::FromFramebuffer(2160, 1620);
    int width = 2160, height = 1620;
    const SongChoice* CurrentChoice() const {
        if (frontend.songCursor < 0 ||
            frontend.songCursor >= static_cast<int>(visibleSongs.size())) return nullptr;
        return &songs[visibleSongs[frontend.songCursor]];
    }
    // On-screen controls for the 360-unit band below the 1080 stage. The
    // Android port puts the same actions on a side rail; a 4:3 iPad has no
    // controller, so without these the AET menus are unplayable.
    struct Control { float x0, y0, x1, y1; const char* label; int action; };
    std::vector<Control> Controls() const {
        std::vector<Control> out;
        const auto add = [&out](float x0, float x1, float y0, float y1,
                                const char* label, int action) {
            out.push_back({x0, y0, x1, y1, label, action});
        };
        using Mode = PortableDsc::FrontendMode;
        switch (frontend.mode) {
        case Mode::Title:
            add(1600, 1880, 1100, 1240, "START", 22);
            break;
        case Mode::MainMenu:
            add(40, 240, 1100, 1240, "BACK", 5);
            add(700, 880, 1100, 1165, "UP", 20);
            add(700, 880, 1175, 1240, "DOWN", 21);
            add(1600, 1880, 1100, 1240, "OK", 22);
            break;
        case Mode::SongSelect:
            add(40, 240, 1100, 1240, "BACK", 5);
            add(700, 880, 1100, 1165, "UP", 20);
            add(700, 880, 1175, 1240, "DOWN", 21);
            if (!frontend.alternateSongLabel.empty())
                add(920, 1200, 1100, 1240, "VOCAL", 8);
            add(1600, 1880, 1100, 1240, "START", 23);
            break;
        case Mode::Options:
            add(40, 240, 1100, 1240, "BACK", 5);
            add(700, 880, 1100, 1165, "UP", 20);
            add(700, 880, 1175, 1240, "DOWN", 21);
            add(1600, 1880, 1100, 1240, "OK", 22);
            break;
        default:
            break;
        }
        return out;
    }
    int HitControl(float x, float y) const {
        for (const auto& control : Controls())
            if (x >= control.x0 && x <= control.x1 && y >= control.y0 && y <= control.y1)
                return control.action;
        return -1;
    }
    void DrawControls(Render::Renderer2D& target,
                      Studio::Editor::TargetRenderHelper& helper) const {
        const auto controls = Controls();
        if (controls.empty()) return;
        target.Draw(Render::RenderCommand2D(vec2(0.0f, 1080.0f), vec2(1920.0f, 180.0f),
            vec4(0.004f, 0.035f, 0.075f, 0.94f)));
        for (const auto& control : controls) {
            const vec2 origin(control.x0, control.y0);
            const vec2 size(control.x1 - control.x0, control.y1 - control.y0);
            target.Draw(Render::RenderCommand2D(origin, size, vec4(0.20f, 0.62f, 0.68f, 0.90f)));
            target.Draw(Render::RenderCommand2D(origin + vec2(3.0f), size - vec2(6.0f),
                vec4(0.03f, 0.10f, 0.15f, 0.96f)));
            helper.WithFont36([&](const auto& font) {
                const std::string label = control.label;
                constexpr f32 scale = 1.15f;
                const vec2 text = target.Font().Measure(font, label) * scale;
                const vec2 center = origin + size * 0.5f;
                target.Font().DrawBorder(font, label,
                    Graphics::Transform2D(vec2(0.0f), center - text * 0.5f, 0.0f, vec2(scale), 1.0f));
            });
        }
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
    // The sample chart is usable even before importing a user-owned mod pack.
    const std::string sample = bundle + "/pv_096_extreme.dsc";
    if (std::filesystem::is_regular_file(sample))
        p.songs.insert(p.songs.begin(), {"Bundled sample 096", sample,
            bundle + "/pv_096.ogg", bundle + "/pv_096.mp4", 3, 96});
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
    if (!Studio::Editor::WaitTargetRenderHelperLoaded(*p.helper, *p.renderer)) {
        error = "Missing renderer resources (dev_rom)";
        return false;
    }
    if (p.songs.empty()) { error = "No charts found in Documents or bundle"; return false; }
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
    switch (p.HitControl(x, y)) {
    case 5: MenuAction(5); return 5;
    case 20: MenuScroll(-1); return 4;
    case 21: MenuScroll(1); return 4;
    case 8: MenuAction(8); return 6;
    case 23: return 1;
    case 22: MenuAction(4); return f.mode == Mode::Title ? 7 : 4;
    default: break;
    }
    if (f.mode == Mode::Title) { MenuAction(4); return 7; }
    if (y >= 1015 && x >= 1730) { MenuAction(5); return 5; }
    const auto hit = PortableDsc::HitTestFrontendUI(*p.helper, f, vec2(x, y));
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
    p.target->Param.Clear = drawBackground;
    p.target->Param.ClearColor = vec4(0.004f, 0.035f, 0.075f, 1.0f);
    // The 1920x1080 stage is centred vertically in the taller 4:3 surface for
    // gameplay, frontend and result screens alike, so the chart, the PV and the
    // HUD keep their original relative positions. The free band above and below
    // the stage only holds the touch controls.
    const bool frontendMode = p.game == nullptr || p.loadingScreen;
    const vec2 savedCamera = p.camera.Position;
    p.camera.Position.y -= std::max(0.0f, p.layout.height - 1080.0f) * 0.5f;
    p.renderer->Begin(p.camera, *p.target);
    if (frontendMode) {
        PortableDsc::DrawFrontendUI(*p.renderer, *p.helper, p.frontend);
        p.DrawControls(*p.renderer, *p.helper);
    } else {
        PortableDsc::RenderPlaySessionFrame(*p.game, *p.renderer, *p.helper, *p.helperEx,
            drawBackground, [&](Render::Renderer2D& target) {
                for (int i = 0; i < 4; ++i) {
                    if (!p.pads[i]) continue;
                    const float size = std::min(p.layout.width / 4.0f - 28.0f, 182.0f);
                    target.Draw(Render::RenderCommand2D(
                        Render::TexSamplerView(p.pads[i].get()), vec2(122),
                        vec2(p.layout.PadCenterX(i, 4), 1080.0f - 155.0f),
                        0.0f, vec2(size / 244.0f), vec4(0, 0, 244, 244),
                        Graphics::AetBlendMode::Normal, 0.88f));
                }
            }, 1920.0f, 0.0f);
        // Visible pause affordance in the free band under the stage.
        const float band = std::max(0.0f, p.layout.height - 1080.0f) * 0.5f;
        if (band > 0.0f) {
            const vec2 origin(1780.0f, 1100.0f);
            const vec2 size(126.0f, 140.0f);
            p.renderer->Draw(Render::RenderCommand2D(origin, size, vec4(0.20f, 0.62f, 0.68f, 0.90f)));
            p.renderer->Draw(Render::RenderCommand2D(origin + vec2(3.0f), size - vec2(6.0f),
                vec4(0.03f, 0.10f, 0.15f, 0.96f)));
            p.helper->WithFont36([&](const auto& font) {
                const std::string label = "II";
                constexpr f32 scale = 1.25f;
                const vec2 text = p.renderer->Font().Measure(font, label) * scale;
                p.renderer->Font().DrawBorder(font, label,
                    Graphics::Transform2D(vec2(0.0f), origin + size * 0.5f - text * 0.5f,
                        0.0f, vec2(scale), 1.0f));
            });
        }
    }
    p.renderer->End();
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
    if (!impl_->game) return;
    if (!began) { Release(id, time); return; }
    // The gameplay stage is anchored to the top of the 1920x1440 virtual
    // screen; the extra 360 units below hold the anchored bottom HUD.
    const float stageY = y;
    if (impl_->game->Frame().pauseMenu.active) {
        impl_->game->ClickPauseMenu(x, stageY); return;
    }
    if (impl_->game->Frame().resultMenu.active) {
        impl_->game->ClickResultMenu(x, stageY); return;
    }
    if (stageY < 110 && x > 1920 - 170) { Pause(); return; }
    // Visible pause button drawn at the right end of the bottom band.
    if (stageY >= 1080.0f && x >= 1770.0f) { Pause(); return; }
    // Note lanes live inside the 1080 stage, which is centred on screen; the
    // band below it only holds the pause button.
    if (stageY >= 432.0f && stageY <= 1080.0f) {
        const int lane = std::clamp(static_cast<int>(x * 4 / 1920.0f), 0, 3);
        Press(id, 1 << lane, time);
        return;
    }
    float best = 95.0f * 95.0f;
    int type = -1;
    for (const auto& item : impl_->game->Frame().targets) {
        const float dx = x - impl_->layout.ChartX(item.target.x);
        const float dy = stageY - item.target.y;
        const float squared = dx * dx + dy * dy;
        if (squared < best) { best = squared; type = static_cast<int>(item.target.type); }
    }
    if (type >= 0 && type <= 5) Press(id, 1 << type, time);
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
