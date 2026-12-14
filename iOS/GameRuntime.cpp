#include "Diva3DPvPlayer.h"
#include "GameRuntime.h"
#if !defined(COMFY_PS4)
#include "FileSystem_iOS.h"
#endif
#include "Layout.h"
#include "PlaySession.h"
#include "Dsc.h"
#include "ChartImport.h"
#include "PlayPairs.h"
#include "PortableComfyPlatform.h"
#include "PortableRenderer2D.h"
#include "PortableRenderSession.h"
#include "RecordStore.h"
#include "SettingsStore.h"
#include "PortableChrome.h"
#include "ModSongPack.h"
#if defined(COMFY_PS4)
#include "OrbisGlBackend.h"
#else
#include "Gles3Render2DBackend.h"
#endif
#include "Editor/Chart/RenderWindow/TargetRenderHelper.h"
#include "Editor/Chart/RenderWindow/TargetRenderHelperEx.h"
#include "Graphics/TexSet.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <numeric>
#include <unordered_set>
namespace Comfy::IOS {
#if defined(COMFY_PS4)
    // Orbis uses the Piglet GLES2 backend; the app flow is identical.
    using PlatformRenderBackend = PS4::OrbisGlBackend;
#else
    using PlatformRenderBackend = Android::Gles3Render2DBackend;
#endif
namespace {
int AlphabetGroup(std::string_view title) {
    for (unsigned char ch : title) {
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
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
    return 10; // Non-Latin titles remain accessible outside ALL.
}
std::string FavoriteKey(const SongChoice& song) {
    if (song.pvId >= 0)
        return "pv:" + std::to_string(song.pvId) + "|" + song.artworkRoot;
    return "chart:" + song.chart;
}
}
struct GameRuntime::Impl {
    Diva3D::Diva3DPvPlayer pv3d;
    SongChoice pv3dChoice;
    bool pv3dAttempted = false;
    double pv3dSongOffset = 0;
    std::vector<SongChoice> songs;
    std::vector<std::string> hitSoundNames;
    PortableDsc::RecordStore recordStore;
    PortableDsc::SettingsStore settingsStore;
    bool resultRecorded = false;

    void SaveSettings() const {
        PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.pause.language = frontend.language;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        settingsStore.Save(ps);
    }

    void LoadSavedSettings() {
        PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        if (!settingsStore.Load(ps)) return;
        frontend.language = ps.language;
        frontend.theme = ps.theme;
        frontend.settings = ps.pause;
        frontend.settings.language = ps.language;
        frontend.modifiers.tapMode = frontend.settings.tapMode;
        frontend.modifiers.noFail = ps.noFail;
        frontend.autoplay = ps.autoplay;
        PortableDsc::SetAssetLanguage(frontend.language == PortableDsc::UiLanguage::Japanese
            ? PortableDsc::AssetLanguage::Japanese : PortableDsc::AssetLanguage::English);
        if (helper) {
            helper->SetGameTheme(frontend.theme);
            PortableDsc::SetTargetRenderHelperIconStyle(*helper, frontend.settings.noteIconStyle);
        }
    }
    std::vector<size_t> visibleSongs;
    std::unordered_set<std::string> favorites;
    std::string favoritesPath;
    PortableDsc::RenderFrontendData frontend;
    int optionsReturnScreen = 1;
    int alternateIndex = 0;
    int alternatePv = -1;
    std::string alternateRoot;
    bool openDocumentsRequested = false;
    bool vocalActive = true;
    bool loadingScreen = false;
    std::unique_ptr<PortableDsc::PlaySession> game;
    std::shared_ptr<PlatformRenderBackend> backend;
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
    void SaveFavorites() const {
        if (favoritesPath.empty()) return;
        std::ofstream out(favoritesPath + ".tmp", std::ios::binary | std::ios::trunc);
        if (!out) return;
        for (const auto& chart : favorites) out << chart << '\n';
        out.close();
        if (!out) return;
        std::error_code ec;
        std::filesystem::rename(favoritesPath + ".tmp", favoritesPath, ec);
        if (ec) {
            std::filesystem::remove(favoritesPath, ec);
            ec.clear();
            std::filesystem::rename(favoritesPath + ".tmp", favoritesPath, ec);
        }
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
            state.BackAtBottom = true;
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
        const int total = static_cast<int>(song->alternateAudio.size()) + 1;
        alternateIndex = ((alternateIndex % total) + total) % total;
        if (alternateIndex == 0) {
            frontend.alternateSongLabel = "Original";
        } else {
            const std::string& name = song->alternateNames[alternateIndex - 1];
            frontend.alternateSongLabel = name.empty() ? ("Cover " + std::to_string(alternateIndex)) : name;
        }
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
            if (frontend.alphabetGroup == 11) {
                if (!favorites.count(FavoriteKey(song))) continue;
            } else if (frontend.alphabetGroup != 0 &&
                AlphabetGroup(song.title) != frontend.alphabetGroup) continue;
            PortableDsc::SongSelectorEntry row;
            row.displayTitle = song.title;
            row.pvId = song.pvId;
            row.artworkRoot = song.artworkRoot;
            row.difficulty = song.difficulty;
            row.hasOgg = !song.audio.empty();
            row.hasVocal = row.hasOgg;
            row.hasMp4 = !song.video.empty();
            row.isFavorite = favorites.count(FavoriteKey(song)) != 0;
            for (const auto& other : songs)
                if (other.pvId == song.pvId && other.artworkRoot == song.artworkRoot) {
                    row.availableDifficulties[other.difficulty] = true;
                    row.ratings[other.difficulty] = other.rating;
                }
            if (const auto* rec = recordStore.Find(row.pvId, row.difficulty)) {
                row.hasRecord = true;
                row.bestScore = rec->bestScore;
                row.bestPercent = rec->bestPercent;
                row.clearRank = rec->clearRank;
            }
            frontend.songs.push_back(std::move(row));
            visibleSongs.push_back(i);
        }
        std::vector<size_t> order(visibleSongs.size());
        std::iota(order.begin(), order.end(), 0);
        auto alphabetKey = [](std::string_view title) {
            std::string key;
            key.reserve(title.size());
            for (unsigned char ch : title)
                key.push_back(ch < 128 ? static_cast<char>(std::toupper(ch)) : static_cast<char>(ch));
            const auto first = key.find_first_of("ABCDEFGHIJKLMNOPQRSTUVWXYZ");
            // Group titles without a Latin initial after the A–Z sections.
            const char category = first == std::string::npos ? '[' : key[first];
            return std::pair(category, key);
        };
        std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
            const auto& x = frontend.songs[a];
            const auto& y = frontend.songs[b];
            if (frontend.sortMode == 2) return x.pvId < y.pvId;
            if (frontend.sortMode == 1) return x.ratings[x.difficulty] < y.ratings[y.difficulty];
            return alphabetKey(x.displayTitle) < alphabetKey(y.displayTitle);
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
    impl_->pv3d.DestroyGL();
    if (impl_->backend) impl_->backend->DestroyGL();
}
bool GameRuntime::Initialize(const std::string& bundle, const std::string& documents, std::string& error) {
    auto& p = *impl_;
#if !defined(COMFY_PS4)
    PrepareDocuments();
    const std::string assetsRoot = ResolveAssetsRoot();
    if (!HasRequiredAssets(assetsRoot)) {
        error = MissingAssetsMessage();
        return false;
    }
    PortableDsc::SetDevRomRoot(assetsRoot + "/dev_rom");
    // Read user-installed SEGA assets from Files -> Project Diva FT -> Assets first,
    // then fall back to app bundle for DMCA-free custom UI assets (dev_rom/2d/ui_*.png).
    PortableDsc::SetAssetReader([assetsRoot, bundle](std::string_view relPath, std::vector<u8>& out) -> bool {
        if (relPath.empty() || relPath.front() == '/' || relPath.find("..") != std::string_view::npos)
            return false;
        auto tryRead = [&out](const std::string& fullPath) -> bool {
            std::ifstream in(fullPath, std::ios::binary | std::ios::ate);
            if (!in.is_open()) return false;
            const auto sz = in.tellg();
            if (sz < 0) return false;
            in.seekg(0, std::ios::beg);
            out.resize(static_cast<size_t>(sz));
            return sz == 0 || static_cast<bool>(in.read(reinterpret_cast<char*>(out.data()), sz));
        };
        const std::string rel(relPath);
        if (tryRead(assetsRoot + "/" + rel)) return true;
        if (tryRead(bundle + "/" + rel)) return true;
        return false;
    });
#else
    const std::string assetsRoot = bundle;
    PortableDsc::SetDevRomRoot(bundle + "/dev_rom");
#endif
    PortableDsc::SetAssetLanguage(PortableDsc::AssetLanguage::English);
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
            const std::string& v = !alternate.vocalNameEnglish.empty() ? alternate.vocalNameEnglish : alternate.vocalName;
            const std::string& n = !alternate.nameEnglish.empty() ? alternate.nameEnglish : alternate.name;
            choice.alternateNames.push_back(!v.empty() ? v : n);
        }
        p.songs.push_back(std::move(choice));
    };
    std::set<std::string> seenSongCharts;
    auto scanModRoot = [&](const std::string& root) {
        std::vector<PortableDsc::ModSong> found;
        std::string scanErr;
        if (!PortableDsc::LoadModSongPack(root, found, scanErr)) return;
        for (const auto& song : found)
            for (int difficulty = 0; difficulty < 5; ++difficulty)
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path) &&
                    seenSongCharts.insert(song.charts[difficulty].path).second)
                    addPackSong(song, difficulty);
    };
    scanModRoot(documents + "/Mods");
    scanModRoot(documents + "/mods");
    scanModRoot(documents);
    scanModRoot(documents + "/songs");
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
    p.favoritesPath = documents + "/favorites.txt";
    p.favorites.clear();
    {
        std::ifstream saved(p.favoritesPath, std::ios::binary);
        std::string chart;
        while (std::getline(saved, chart))
            if (!chart.empty()) p.favorites.insert(chart);
    }
    p.frontend.settings.tapMode = true;
    p.frontend.settings.classicControls = false;
    p.frontend.selectedDifficulty = 3;
    if (std::none_of(p.songs.begin(), p.songs.end(), [](const auto& song) {
            return song.difficulty == 3;
        }) && !p.songs.empty())
        p.frontend.selectedDifficulty = p.songs.front().difficulty;
    p.RefreshCatalog();
    p.backend = std::make_shared<PlatformRenderBackend>();
    p.renderer = std::make_unique<Render::Renderer2D>();
    PortableDsc::SetRenderer2DBackend(*p.renderer, p.backend);
    p.helper = std::make_unique<Studio::Editor::TargetRenderHelper>();
    p.helper->SetGameTheme(Studio::Editor::GameTheme::PS4FutureTone);
    p.helperEx = std::make_unique<Studio::Editor::TargetRenderHelperEx>();
    p.target = Render::Renderer2D::CreateRenderTarget();
    p.backend->InitGL();
    const std::array<const char*, 4> names = {"triangle", "square", "cross", "circle"};
    for (size_t i = 0; i < names.size(); ++i) {
        std::ifstream input(assetsRoot + "/classic/" + names[i] + ".rgba", std::ios::binary);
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
    if (!PortableDsc::LoadChromeAssets(assetsRoot + "/classic", *p.renderer, p.chrome, chromeError)) {
        error = chromeError;
        return false;
    }
    if (!Studio::Editor::WaitTargetRenderHelperLoaded(*p.helper, *p.renderer)) {
        error = "Missing renderer resources (dev_rom)";
        return false;
    }
    p.recordStore.SetPath(documents + "/records.tsv");
    p.settingsStore.SetPath(documents + "/settings.cfg");
    p.LoadSavedSettings();
    p.RefreshCatalog();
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
    // Match Android & PC exactly: fit 1920x1080 uniformly so both 4:3 iPads and
    // ultrawide iPhones map pixel-for-pixel to AdaptiveViewport::FromFramebuffer!
    p.camera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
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
        if (action <= 1) {
            const int next = (f.mainMenuCursor + (action == 0 ? 5 : 1)) % 6;
            if (next != f.mainMenuCursor) {
                f.mainMenuCursor = next;
                f.selectionElapsed = 0;
            }
        }
        else if (action == 5) p.SetScreen(Mode::Title);
        else if (action == 4) {
            if (f.mainMenuCursor == 0) p.SetScreen(Mode::SongSelect);
            else if (f.mainMenuCursor == 1) { f.customCursor = 0; p.SetScreen(Mode::Customization); }
            else if (f.mainMenuCursor == 5) {
                p.optionsReturnScreen = 1; p.SetScreen(Mode::Options);
            }
            // Tabs 2..4 are visible Future Tone stubs (no-op on confirm).
        }
        return;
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
        } else if (action == 5) {
            if (f.modifiersOpen) { f.modifiersOpen = false; return; }
            p.SetScreen(Mode::MainMenu);
        }
        else if (action == 6) { f.sortMode = (f.sortMode + 1) % 3; p.RefreshCatalog(); }
        else if (action == 7) { p.optionsReturnScreen = 2; p.SetScreen(Mode::Options); }
        else if (action == 9 || action == 10) {
            f.sortMode = 0;
            f.alphabetGroup = (f.alphabetGroup + (action == 9 ? 11 : 1)) % 12;
            p.RefreshCatalog();
            f.animElapsed = 0;
            f.selectionDirection = 0;
        }
    } else if (f.mode == Mode::Options) {
        if (action <= 1) f.optionCursor = (f.optionCursor + (action == 0 ? 8 : 1)) % 9;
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
                s.tapMode = (mode != 0);
                s.classicControls = (mode == 2);
                break;
            }
            case 2:
                f.theme = static_cast<Studio::Editor::GameTheme>(
                    (static_cast<int>(f.theme) + (direction < 0 ? 2 : 1)) % 3);
                p.helper->SetGameTheme(f.theme); break;
            case 3: s.bgmVolume = std::clamp(s.bgmVolume + direction * 10, 0, 100); break;
            case 4: s.buttonVolume = std::clamp(s.buttonVolume + direction * 10, 0, 100); break;
            case 5: s.seVolume = std::clamp(s.seVolume + direction * 10, 0, 100); break;
            case 6: s.timingCommonMs = std::clamp(s.timingCommonMs + direction, -50, 50); break;
            case 7:
                if (!p.hitSoundNames.empty())
                    s.hitSoundIndex = (s.hitSoundIndex + direction +
                        static_cast<int>(p.hitSoundNames.size())) % static_cast<int>(p.hitSoundNames.size());
                break;
            case 8: p.SetScreen(p.optionsReturnScreen == 2 ? Mode::SongSelect : Mode::MainMenu); break;
            }
            p.SaveSettings();
        }
    } else if (f.mode == Mode::Customization) {
        if (action <= 1) f.customCursor = (f.customCursor + (action == 0 ? 9 : 1)) % 10;
        else if (action == 5) p.SetScreen(Mode::MainMenu);
        else if (action >= 2 && action <= 4) {
            const int direction = action == 2 ? -1 : 1;
            auto& s = f.settings;
            switch (f.customCursor) {
            case 0:
                s.noteIconStyle = static_cast<PortableDsc::NoteIconStyle>(
                    (static_cast<int>(s.noteIconStyle) + direction + 4) % 4);
                if (p.helper)
                    PortableDsc::SetTargetRenderHelperIconStyle(*p.helper, s.noteIconStyle);
                break;
            case 1:
                if (!p.hitSoundNames.empty())
                    s.hitSoundIndex = (s.hitSoundIndex + direction +
                        static_cast<int>(p.hitSoundNames.size())) % static_cast<int>(p.hitSoundNames.size());
                break;
            case 4:
                s.tapPadOpacity = std::clamp(s.tapPadOpacity + direction * 10, 0, 100);
                break;
            case 5: p.SetScreen(Mode::MainMenu); break;
            case 6:
            case 7:
            case 8:
            case 9: {
                auto* slot = (f.customCursor == 6) ? &s.bindL1
                    : (f.customCursor == 7) ? &s.bindR1
                    : (f.customCursor == 8) ? &s.bindL2
                    : &s.bindR2;
                const int cnt = static_cast<int>(PortableDsc::TriggerBind::Count);
                *slot = static_cast<PortableDsc::TriggerBind>((static_cast<int>(*slot) + direction + cnt) % cnt);
                break;
            }
            default: break;
            }
            p.SaveSettings();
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
    // Touch coordinates are already mapped into AdaptiveViewport world space.
    const auto vp = PortableDsc::AdaptiveViewport::FromFramebuffer(p.width, p.height);
    f.viewportLeft = vp.left;
    f.viewportRight = vp.right;
    f.viewportTop = vp.top;
    f.viewportBottom = vp.bottom;
    f.showMobileNav = true;
    const vec2 stagePoint(x, y);
    if (f.mode == Mode::SongSelect) {
        if (x >= 1740.0f && x <= 1900.0f &&
            stagePoint.y >= 300.0f && stagePoint.y <= 440.0f) {
            if (const auto* song = p.CurrentChoice()) {
                const std::string key = FavoriteKey(*song);
                if (!p.favorites.erase(key)) p.favorites.insert(key);
                p.SaveFavorites();
                if (f.alphabetGroup == 11) p.RefreshCatalog();
            }
            return 2;
        }
    }
    if (f.mode == Mode::Options && stagePoint.x >= 150.0f && stagePoint.x <= 920.0f) {
        const int row = static_cast<int>(std::round((stagePoint.y - 145.0f) / 100.0f));
        if (row >= 0 && row < 9 &&
            std::abs(stagePoint.y - (145.0f + row * 100.0f)) <= 45.0f) {
            f.optionCursor = row;
            MenuAction(4);
            return 4;
        }
    }
    if (f.mode == Mode::SongSelect &&
        stagePoint.y >= 900.0f && stagePoint.y <= 1040.0f) {
        if (x >= 1470.0f && x <= 1630.0f) { MenuScroll(-1); return 2; }
        if (x >= 1660.0f && x <= 1820.0f) { MenuScroll(1); return 2; }
    }
    const auto chrome = p.MenuChrome();
    switch (PortableDsc::HitTestChrome(chrome, stagePoint, false)) {
    case PortableDsc::ChromeButton::Back: MenuAction(5); return 5;
    case PortableDsc::ChromeButton::Start: return 1;
    case PortableDsc::ChromeButton::Cover: MenuAction(8); return 6;
    default: break;
    }
    if (f.mode == Mode::Title) { MenuAction(4); return 7; }
    const auto hit = PortableDsc::HitTestFrontendUI(*p.helper, f, stagePoint);
    if (f.mode == Mode::SongSelect && hit.kind == Kind::None &&
        stagePoint.y >= 120.0f && stagePoint.y <= 235.0f) {
        int group = -1;
        if (x >= 810.0f && x <= 942.0f) group = 0;
        else if (x >= 960.0f && x <= 1092.0f) group = 11;
        else if (x >= 36.0f && x < 796.0f)
            group = std::clamp(static_cast<int>((x - 36.0f) / 76.0f) + 1, 1, 10);
        if (group >= 0) {
            if (f.alphabetGroup != group) {
                f.alphabetGroup = group;
                p.RefreshCatalog();
                f.selectionElapsed = 0;
                f.selectionDirection = 0;
            }
            return 2;
        }
    }
    switch (hit.kind) {
    case Kind::Favorite:
        if (const auto* song = p.CurrentChoice()) {
            const std::string key = FavoriteKey(*song);
            if (!p.favorites.erase(key)) p.favorites.insert(key);
            p.SaveFavorites();
            p.RefreshCatalog();
        }
        return 2;
    case Kind::Back:
        MenuAction(5);
        return 5;
    case Kind::Category:
        if (hit.index >= 0 && hit.index <= 11 && f.alphabetGroup != hit.index) {
            f.alphabetGroup = hit.index;
            p.RefreshCatalog();
            f.animElapsed = 0;
            f.selectionElapsed = 0;
            f.selectionDirection = 0;
        }
        return 2;
    case Kind::Menu:
        if (hit.index >= 0 && hit.index <= 5) {
            if (f.mainMenuCursor != hit.index) {
                f.mainMenuCursor = hit.index;
                f.selectionElapsed = 0;
                return 2;
            }
            if (hit.index == 0 || hit.index == 1 || hit.index == 5) {
                MenuAction(4);
                return 4;
            }
            return 5;
        }
        return 0;
    case Kind::Song:
        if (hit.index != f.songCursor) {
            const int count = std::max(1, static_cast<int>(f.songs.size()));
            f.selectionDirection = (hit.index - f.songCursor + count) % count <= count / 2 ? 1 : -1;
            f.songCursor = hit.index;
            f.selectionElapsed = 0;
            p.RefreshAlternate();
            return 2;
        }
        return 1;
    case Kind::ModifiersToggle:
        f.modifiersOpen = !f.modifiersOpen;
        return 4;
    case Kind::ModifierAutoplay:
        f.autoplay = !f.autoplay;
        p.SaveSettings();
        return 4;
    case Kind::ModifierNoFail:
        f.modifiers.noFail = !f.modifiers.noFail;
        p.SaveSettings();
        return 4;
    case Kind::AlternateSong: {
        p.RefreshAlternate();
        if (const auto* song = p.CurrentChoice(); song && !song->alternateAudio.empty()) {
            const int total = static_cast<int>(song->alternateAudio.size()) + 1;
            p.alternateIndex = ((p.alternateIndex + (hit.direction < 0 ? -1 : 1)) % total + total) % total;
        }
        p.RefreshAlternate();
        return 6;
    }
    case Kind::Start: return 1;
    case Kind::Difficulty:
        f.selectedDifficulty = std::clamp(hit.index, 0, 4);
        p.RefreshCatalog(); f.animElapsed = 0;
        p.RefreshAlternate();
        return 3;
    case Kind::Option:
        if (f.optionCursor != hit.index) { f.optionCursor = hit.index; f.selectionElapsed = 0; return 2; }
        if (hit.direction != 0) { MenuAction(hit.direction < 0 ? 2 : 3); return 4; }
        return 0;
    case Kind::CustomOption:
        if (f.customCursor != hit.index) { f.customCursor = hit.index; f.selectionElapsed = 0; return 2; }
        if (hit.index == 5) { MenuAction(4); return 5; }
        if (hit.direction != 0) { MenuAction(hit.direction < 0 ? 2 : 3); return 4; }
        return 0;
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
    impl_->pv3dChoice = choice;
    impl_->pv3dAttempted = false;
    impl_->pv3dSongOffset = offsets.song;
    offsets.movie = imported.movieOffset.TotalSeconds();
    offsets.duration = imported.duration.TotalSeconds();
    impl_->game = std::make_unique<PortableDsc::PlaySession>(
        std::move(pairs), choice.title, choice.difficulty, offsets.duration);
    impl_->vocalActive = true;
    if (choice.pvId >= 0)
        impl_->game->SetArtworkInfo(choice.pvId, choice.artworkRoot);
    impl_->frontend.settings.language = impl_->frontend.language;
    impl_->game->SetModifiers(impl_->frontend.modifiers);
    impl_->game->SetSettings(impl_->frontend.settings);
    impl_->game->SetAutoplay(impl_->frontend.autoplay);
    impl_->game->Update(0, 0);
    return true;
}
void GameRuntime::Update(double time, double dt) {
    if (impl_->game && !impl_->loadingScreen) {
        impl_->game->Update(time, std::clamp(dt, 0.0, 0.25));
        const auto& frame = impl_->game->Frame();
        if (frame.resultMenu.active && !impl_->resultRecorded && !frame.autoplay) {
            impl_->resultRecorded = true;
            impl_->recordStore.RecordResult(frame.resultMenu.pvId, frame.resultMenu.difficulty,
                frame.resultMenu.score, frame.resultMenu.cleared);
            impl_->RefreshCatalog();
        } else if (!frame.resultMenu.active) {
            impl_->resultRecorded = false;
        }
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
        const double clamped = std::clamp(dt, 0.0, 0.1);
        impl_->frontend.animElapsed += clamped;
        impl_->frontend.selectionElapsed += clamped;
        const float targetOpen = (impl_->frontend.mode == PortableDsc::FrontendMode::SongSelect && impl_->frontend.modifiersOpen) ? 1.0f : 0.0f;
        const float step = static_cast<float>(clamped) * 5.5f;
        if (impl_->frontend.modifiersOpenAnim < targetOpen) impl_->frontend.modifiersOpenAnim = std::min(targetOpen, impl_->frontend.modifiersOpenAnim + step);
        else if (impl_->frontend.modifiersOpenAnim > targetOpen) impl_->frontend.modifiersOpenAnim = std::max(targetOpen, impl_->frontend.modifiersOpenAnim - step);
    }
}
bool GameRuntime::VocalsActive() const { return impl_->vocalActive; }
int GameRuntime::Screen() const { return static_cast<int>(impl_->frontend.mode); }
std::string GameRuntime::PreviewAudio() const {
    const auto* song = impl_->CurrentChoice();
    if (!song) return {};
    if (impl_->alternatePv == song->pvId && impl_->alternateRoot == song->artworkRoot &&
        impl_->alternateIndex > 0 && impl_->alternateIndex <= static_cast<int>(song->alternateAudio.size()))
        return song->alternateAudio[impl_->alternateIndex - 1];
    return song->audio;
}
float GameRuntime::ButtonVolume() const {
    return std::clamp(impl_->frontend.settings.buttonVolume / 100.0f, 0.0f, 1.0f);
}
float GameRuntime::SeVolume() const {
    return std::clamp(impl_->frontend.settings.seVolume / 100.0f, 0.0f, 1.0f);
}
void GameRuntime::SetHitSoundNames(std::vector<std::string> names) {
    impl_->hitSoundNames = std::move(names);
    if (impl_->hitSoundNames.empty())
        impl_->frontend.settings.hitSoundIndex = 0;
    else
        impl_->frontend.settings.hitSoundIndex = std::clamp(
            impl_->frontend.settings.hitSoundIndex, 0,
            static_cast<int>(impl_->hitSoundNames.size()) - 1);
}
int GameRuntime::HitSoundIndex() const { return impl_->frontend.settings.hitSoundIndex; }
void GameRuntime::SetSongAudioDuration(double endChartTimeSeconds) {
    if (impl_->game && endChartTimeSeconds > 0.0)
        impl_->game->SetSongAudioDuration(endChartTimeSeconds);
}
void GameRuntime::Draw(bool drawBackground) {
    auto& p = *impl_;
    if (!p.backend || !p.renderer || !p.target) return;
    const bool frontendMode = p.game == nullptr || p.loadingScreen;
    p.frontend.hitSoundLabel = p.hitSoundNames.empty() ? "DEFAULT" :
        p.hitSoundNames[std::clamp(p.frontend.settings.hitSoundIndex, 0,
            static_cast<int>(p.hitSoundNames.size()) - 1)];
    p.frontend.alphabetCategory = '#';
    p.frontend.showAlphabetTabs = true;
    p.frontend.selectedFavorite = p.CurrentChoice() &&
        p.favorites.count(FavoriteKey(*p.CurrentChoice())) != 0;
    if (const auto* selected = p.CurrentChoice()) {
        for (unsigned char ch : selected->title)
            if (ch < 128 && std::isalpha(ch)) {
                p.frontend.alphabetCategory = static_cast<char>(std::toupper(ch));
                break;
            }
    }
    const auto vp = PortableDsc::AdaptiveViewport::FromFramebuffer(p.width, p.height);
    p.frontend.viewportLeft = vp.left;
    p.frontend.viewportRight = vp.right;
    p.frontend.viewportTop = vp.top;
    p.frontend.viewportBottom = vp.bottom;
    p.frontend.showMobileNav = true;

    p.camera.ProjectionSize = vec2(static_cast<f32>(p.width), static_cast<f32>(p.height));
    p.camera.CenterAndZoomToFit(vec2(1920.0f, 1080.0f));
    bool rendered3d = false;
    if (p.game && !p.game->Frame().resultMenu.active) {
        if (!p.pv3dAttempted) {
            p.pv3dAttempted = true;
            p.pv3d.UnloadPV();
            const auto& song = p.pv3dChoice;
            p.pv3d.SetShaderCacheDirectory(song.artworkRoot+"/.shader_cache");
            p.pv3d.SetRomRoots({song.artworkRoot});
            if (song.pvId >= 0 && p.pv3d.Has3DPv(song.pvId,song.artworkRoot,true)) {
                if (p.pv3d.IsInitialized() || p.pv3d.InitGL(p.width,p.height,p.backend,p.renderer.get())) {
                    p.pv3d.SetRomRoots({song.artworkRoot});
                    p.pv3d.LoadPV(song.pvId,song.artworkRoot,song.chart);
                }
            }
        }
        if (!frontendMode && p.pv3d.IsLoaded()) {
            p.pv3d.RenderAtSongTime(p.game->PlaybackTime()+p.pv3dSongOffset,p.width,p.height);
            p.backend->SetViewport(p.width,p.height);
            rendered3d = true;
        }
    }
    p.target->Param.Clear = !rendered3d && drawBackground;
    p.target->Param.ClearColor = vec4(0.004f, 0.035f, 0.075f, 1.0f);
    p.renderer->Begin(p.camera, *p.target);
    if (frontendMode) {
        PortableDsc::DrawFrontendUI(*p.renderer, *p.helper, p.frontend);
    } else {
        const float bottomExt = vp.bottom - 1080.0f;
        auto hud = PortableDsc::MakeArcadeHudData(*p.game, bottomExt);
        hud.ScreenLeft = vp.left;
        hud.ScreenRight = vp.right;
        hud.TopOffset = vp.top;
        hud.ShowTouchPauseButton = !p.game->Frame().pauseMenu.active;
        hud.PauseDoubleTapArmed = p.pauseTapPending &&
            std::chrono::duration<double>(std::chrono::steady_clock::now() - p.lastPauseTap).count() <= 0.45;
        // Pass 1: Stage/video -> Tap/Classic Touch Controls (STRICTLY UNDERNEATH chart notes!) -> Chart Notes/Trails/Buttons
        PortableDsc::RenderPlaySessionFrame(*p.game, *p.renderer, *p.helper, *p.helperEx,
            !rendered3d && drawBackground, [&](Render::Renderer2D& target) {
                if (!p.game->Frame().resultMenu.active)
                    PortableDsc::DrawGameplayTouchControls(target, *p.helper, hud);
            }, 1920.0f, bottomExt, false, true);

        // Pass 2: Full-width top-pinned proportional HUD & Pause notch (skipped on Result screen!)
        if (!p.game->Frame().resultMenu.active) {
            hud.DrawTouchControls = false;
            PortableDsc::DrawArcadeHUD(*p.renderer, *p.helper, hud);
        }
        // Pass 3: Pause fade + Pause Menu strictly ON TOP of gameplay, HUD, and Tap/Classic pads.
        PortableDsc::RenderPlaySessionPauseOverlay(*p.game, *p.renderer, *p.helper, vp);
    }
    p.renderer->End();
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
void GameRuntime::Press(int id, int flags, double time, uint16_t classicMask) {
    if (impl_->game) impl_->game->Press(
        {id, static_cast<u8>(flags), PortableDsc::SlidePosition::None, classicMask}, time);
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
void GameRuntime::SetStandardModeForGamepad() {
    auto& f = impl_->frontend;
    f.settings.tapMode = false;
    f.settings.classicControls = false;
    f.modifiers.tapMode = false;
}
void GameRuntime::TriggerBindInput(int triggerIndex, bool pressed, double time) {
    if (!impl_->game || triggerIndex < 0 || triggerIndex > 3) return;
    const int id = 40020 + triggerIndex;
    if (!pressed) {
        impl_->game->Release(id, time);
        return;
    }
    const auto& curSet = impl_->game->Settings();
    const PortableDsc::TriggerBind bind =
        (triggerIndex == 0) ? curSet.bindL1 :
        (triggerIndex == 1) ? curSet.bindR1 :
        (triggerIndex == 2) ? curSet.bindL2 : curSet.bindR2;
    const bool rightSide = (triggerIndex == 1 || triggerIndex == 3);
    PortableDsc::ButtonFlags bf = 0;
    PortableDsc::SlidePosition sp = PortableDsc::SlidePosition::None;
    u16 cm = 0;
    if (PortableDsc::ResolveTriggerBind(bind, bf, sp, cm, rightSide))
        impl_->game->Press({id, bf, sp, cm}, time);
}
bool GameRuntime::ClassicControlsEnabled() const {
    const auto& s = impl_->game ? impl_->game->Settings() : impl_->frontend.settings;
    return s.classicControls;
}
int GameRuntime::Touch(float x, float y, int id, bool began, double time) {
    auto& p = *impl_;
    if (!p.game) return 0;
    if (!began) { Release(id, time); return 0; }
    if (p.game->Frame().pauseMenu.active) {
        p.game->ClickPauseMenu(x, y); return 1;
    }
    if (p.game->Frame().resultMenu.active) {
        p.game->ClickResultMenu(x, y); return 1;
    }
    // Integrated top-center semi-transparent Pause notch (double-tap within 0.45s to pause)
    const auto vp = PortableDsc::AdaptiveViewport::FromFramebuffer(p.width, p.height);
    if (PortableDsc::HitTestTopCenterPauseButton(vp, vec2(x, y))) {
        const auto now = std::chrono::steady_clock::now();
        const double elapsed = p.pauseTapPending
            ? std::chrono::duration<double>(now - p.lastPauseTap).count() : 99.0;
        if (p.pauseTapPending && elapsed <= 0.45) {
            p.pauseTapPending = false;
            Pause();
        } else {
            p.pauseTapPending = true;
            p.lastPauseTap = now;
        }
        return 1;
    }
    // Classic Gamepad Mode: exact match with DrawGameplayTouchControls (AdaptiveViewport vp)
    if (p.game->Settings().classicControls) {
        const auto gp = PortableDsc::ClassicGamepadLayout::FromViewport(vp);
        const auto hit = gp.hitTest(x, y, p.game->HasActiveComboNoteOnScreen());
        if (hit.noteFlags != 0) {
            Press(id, hit.noteFlags, time, hit.classicMask);
            return 1;
        }
        return gp.isSlideZone(x, y) ? 2 : 0;
    }
    // Full-width proportional Tap Mode lanes + upper/overlap slide zone
    const auto tap = PortableDsc::TapModeLayout::FromViewport(vp);
    const int lane = tap.hitTestLane(x, y);
    if (lane >= 0) {
        Press(id, 1 << lane, time);
        return 2;
    }
    return tap.isSlideZone(x, y) ? 2 : 0;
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
double GameRuntime::TimingOffsetSeconds() const {
    const auto& s = impl_->game ? impl_->game->Settings() : impl_->frontend.settings;
    return static_cast<double>(s.timingCommonMs + s.timingSongMs) * 0.001;
}
bool GameRuntime::Paused() const {
    return impl_->game && impl_->game->Frame().pauseMenu.active;
}
bool GameRuntime::Finished() const {
    return impl_->game && impl_->game->Frame().resultMenu.active;
}
bool GameRuntime::ResultFailed() const {
    if (!impl_->game) return false;
    const auto& rm = impl_->game->Frame().resultMenu;
    return rm.active && (rm.failed || !rm.cleared);
}
}
