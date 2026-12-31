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
#include "MobileCustomization.h"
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
}
struct GameRuntime::Impl {
    Diva3D::Diva3DPvPlayer pv3d;
    SongChoice pv3dChoice;
    bool pv3dAttempted = false;
    bool externalVideoActive = false;
    double pv3dSongOffset = 0;
    std::vector<SongChoice> songs;
    std::vector<std::string> hitSoundNames;
    PortableDsc::RecordStore recordStore;
    PortableDsc::FavoriteStore favoriteStore;
    PortableDsc::SongModuleStore songModuleStore;
    PortableDsc::SettingsStore settingsStore;
    std::string documentsPath;
    bool refreshModsRequested = false;
    bool resultRecorded = false;

    void RefreshModLabels() {
        frontend.mountLabels.clear();
        if (documentsPath.empty()) return;
        std::vector<std::string> installed;
        std::error_code ec;
        const auto modsUpper = std::filesystem::u8path(documentsPath) / "Mods";
        const auto modsLower = std::filesystem::u8path(documentsPath) / "mods";
        for (const auto& dir : { modsUpper, modsLower }) {
            if (std::filesystem::is_directory(dir, ec)) {
                for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
                    if (!entry.is_directory()) continue;
                    const std::string name = entry.path().filename().u8string();
                    if (std::find(installed.begin(), installed.end(), name) == installed.end())
                        installed.push_back(name);
                }
            }
        }
        std::sort(installed.begin(), installed.end());
        std::vector<std::string> ordered;
        for (const auto& orderPath : { modsUpper / "order.txt", modsLower / "order.txt" }) {
            std::ifstream orderIn(orderPath);
            std::string line;
            while (std::getline(orderIn, line)) {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty()) continue;
                if (std::find(installed.begin(), installed.end(), line) != installed.end() &&
                    std::find(ordered.begin(), ordered.end(), line) == ordered.end())
                    ordered.push_back(line);
            }
        }
        for (const auto& name : installed)
            if (std::find(ordered.begin(), ordered.end(), name) == ordered.end())
                ordered.push_back(name);
        frontend.mountLabels = std::move(ordered);
    }

    void SaveModOrder() {
        if (documentsPath.empty() || frontend.mountLabels.empty()) return;
        const auto modsDir = std::filesystem::u8path(documentsPath) / "Mods";
        std::error_code ec;
        std::filesystem::create_directories(modsDir, ec);
        std::ofstream out(modsDir / "order.txt", std::ios::binary | std::ios::trunc);
        for (const auto& name : frontend.mountLabels)
            out << name << "\n";
        // Also mirror to lowercase mods/order.txt if present; priority applies on restart.
        const auto modsLower = std::filesystem::u8path(documentsPath) / "mods";
        if (std::filesystem::is_directory(modsLower, ec)) {
            std::ofstream outLow(modsLower / "order.txt", std::ios::binary | std::ios::trunc);
            for (const auto& name : frontend.mountLabels)
                outLow << name << "\n";
        }
    }

    bool MoveModItem(int fromIdx, int toIdx) {
        const int n = static_cast<int>(frontend.mountLabels.size());
        if (fromIdx < 0 || fromIdx >= n || toIdx < 0 || toIdx >= n || fromIdx == toIdx)
            return false;
        std::string moved = std::move(frontend.mountLabels[fromIdx]);
        frontend.mountLabels.erase(frontend.mountLabels.begin() + fromIdx);
        frontend.mountLabels.insert(frontend.mountLabels.begin() + toIdx, std::move(moved));
        frontend.modSelectedIndex = toIdx;
        if (toIdx < frontend.modScrollOffset)
            frontend.modScrollOffset = toIdx;
        else if (toIdx >= frontend.modScrollOffset + PortableDsc::RenderFrontendData::ModListLayout::kVisibleRows)
            frontend.modScrollOffset = toIdx - PortableDsc::RenderFrontendData::ModListLayout::kVisibleRows + 1;
        frontend.modScrollOffset = PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(frontend.modScrollOffset, n);
        SaveModOrder();
        return true;
    }

    std::vector<std::string> CollectRomRoots(const std::string& songRoot) const {
        std::vector<std::string> roots;
        auto addRoot = [&](const std::string& path) {
            if (path.empty()) return;
            std::error_code ec;
            const auto fp = std::filesystem::u8path(path);
            if (!std::filesystem::is_directory(fp, ec)) return;
            auto pushIfNew = [&](const std::string& p) {
                if (std::find(roots.begin(), roots.end(), p) == roots.end())
                    roots.push_back(p);
            };
            pushIfNew(path);
            const auto nestedRom = fp / "rom";
            if (std::filesystem::is_directory(nestedRom, ec))
                pushIfNew(nestedRom.u8string());
            else {
                // Support 1-level wrapper subdirectories inside mod folders (e.g. Mods/Pack/Inner/rom)
                for (const auto& sub : std::filesystem::directory_iterator(fp, ec)) {
                    if (!sub.is_directory(ec)) continue;
                    std::string low = sub.path().filename().u8string();
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low == "2d" || low == "2d_en" || low == "script" || low == "script_nc" || low == "sound" ||
                        low == "movie" || low == "objset" || low == "auth_3d" || low == "rob" || low == "mods" ||
                        low == "rom_steam" || low == "rom_steam_en" || low == "rom_switch" || low == "rom_switch_en" ||
                        low == "rom_ps4" || low == "rom_ps4_en")
                        continue;
                    const auto subRom = sub.path() / "rom";
                    if (std::filesystem::is_directory(subRom, ec)) {
                        pushIfNew(sub.path().u8string());
                        pushIfNew(subRom.u8string());
                    } else if (std::filesystem::is_regular_file(sub.path() / "nc_db.toml", ec) ||
                               std::filesystem::is_regular_file(sub.path() / "mod_pv_db.txt", ec) ||
                               std::filesystem::is_regular_file(sub.path() / "config.toml", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_steam_en", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_steam", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_switch_en", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_switch", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_ps4_en", ec) ||
                               std::filesystem::is_directory(sub.path() / "rom_ps4", ec) ||
                               std::filesystem::is_directory(sub.path() / "2d", ec)) {
                        pushIfNew(sub.path().u8string());
                    }
                }
            }
        };
        addRoot(songRoot);
        if (!documentsPath.empty()) {
            const auto modsUpper = std::filesystem::u8path(documentsPath) / "Mods";
            const auto modsLower = std::filesystem::u8path(documentsPath) / "mods";
            for (const auto& name : frontend.mountLabels) {
                addRoot((modsUpper / std::filesystem::u8path(name)).u8string());
                addRoot((modsLower / std::filesystem::u8path(name)).u8string());
            }
            std::error_code ec;
            for (const auto& base : { modsUpper, modsLower }) {
                if (!std::filesystem::is_directory(base, ec)) continue;
                for (const auto& ent : std::filesystem::directory_iterator(base, ec))
                    if (ent.is_directory(ec))
                        addRoot(ent.path().u8string());
            }
            addRoot(modsUpper.u8string());
            addRoot(modsLower.u8string());
            addRoot(documentsPath + "/rom");
            addRoot(documentsPath);
            addRoot(documentsPath + "/Assets");
            for (const auto* name : { "/Assets/rom", "/Assets/MEGA", "/assets/rom", "/assets/MEGA" }) {
                addRoot(documentsPath + name);
                addRoot(documentsPath + name + "/rom");
            }
        }
        return roots;
    }

    void RebuildFilteredModules() {
        auto& f = frontend;
        f.filteredModuleIndices.clear();
        static constexpr const char* kCharaCodes[8] = { "", "MIK", "RIN", "LEN", "LUK", "KAI", "MEI", "EXTRA" };
        const int flt = std::clamp(f.moduleCharaFilter, 0, 7);
        for (i32 i = 0; i < static_cast<i32>(f.moduleCatalog.size()); ++i) {
            const auto& ch = f.moduleCatalog[i].chara;
            bool ok = (flt == 0);
            if (flt >= 1 && flt <= 6) ok = (ch == kCharaCodes[flt]);
            else if (flt == 7) ok = (ch != "MIK" && ch != "RIN" && ch != "LEN" && ch != "LUK" && ch != "KAI" && ch != "MEI");
            if (ok) f.filteredModuleIndices.push_back(i);
        }
        const int total = 1 + static_cast<int>(f.filteredModuleIndices.size());
        f.moduleCursor = std::clamp(f.moduleCursor, 0, std::max(0, total - 1));
    }

    void EnsureModuleCatalogLoaded() {
        if (!frontend.moduleCatalog.empty()) return;
        const auto roots = CollectRomRoots(CurrentChoice() ? CurrentChoice()->artworkRoot : std::string());
        frontend.moduleRomRoots = roots;
        const auto loaded = Diva3D::Diva3DPvPlayer::LoadModuleCatalog(roots);
        frontend.moduleCatalog.clear();
        frontend.moduleCatalog.reserve(loaded.size());
        for (const auto& m : loaded)
            frontend.moduleCatalog.push_back({ m.id, m.cosId, m.chara, m.name });
        RebuildFilteredModules();
    }

    PortableDsc::ModuleUiSlot ResolveRecommendedSlot(const std::string& rawChara, int cosId) const {
        PortableDsc::ModuleUiSlot out {};
        out.chara = rawChara.empty() ? "MIK" : rawChara;
        out.cosId = std::max(1, cosId);
        // 1. Exact (chara, cosId) match in gm_module_tbl catalog
        for (const auto& m : frontend.moduleCatalog) {
            if (m.chara == out.chara && m.cosId == out.cosId) {
                out.moduleId = m.id;
                out.name = m.name;
                return out;
            }
        }
        // 2. Fallback to character's default COS_001 module in catalog
        for (const auto& m : frontend.moduleCatalog) {
            if (m.chara == out.chara && m.cosId == 1) {
                out.moduleId = m.id;
                out.name = m.name;
                return out;
            }
        }
        out.name = out.chara + " Recommended";
        return out;
    }

    void SyncCurrentSongModules() {
        EnsureModuleCatalogLoaded();
        auto& f = frontend;
        const auto* song = CurrentChoice();
        f.selectedModules = {};
        f.recommendedModules = {};
        f.moduleCustomFlags = {};
        f.modulePerformerCount = 1;
        f.moduleSongTitle = song ? song->title : std::string();
        if (!song) return;
        f.modulePerformerCount = std::clamp(song->performerCount, 1, 3);
        const auto* saved = songModuleStore.Find(song->pvId, song->artworkRoot);
        for (int s = 0; s < f.modulePerformerCount; ++s) {
            f.recommendedModules[s] = ResolveRecommendedSlot(song->performerChara[s], song->performerCostume[s]);
            if (saved && (*saved)[s].cosId > 0 && !(*saved)[s].chara.empty()) {
                const auto& ov = (*saved)[s];
                f.selectedModules[s] = { ov.chara, ov.cosId, ov.moduleId, ov.name };
                f.moduleCustomFlags[s] = true;
            } else {
                f.selectedModules[s] = f.recommendedModules[s];
                f.moduleCustomFlags[s] = false;
            }
        }
        if (f.modulePerformerSlot >= f.modulePerformerCount)
            f.modulePerformerSlot = 0;
    }

    void SyncModuleCursorToSlot() {
        auto& f = frontend;
        const int slot = std::clamp(f.modulePerformerSlot, 0, std::max(0, f.modulePerformerCount - 1));
        if (!f.moduleCustomFlags[slot]) {
            f.moduleCursor = 0;
            return;
        }
        const auto& eq = f.selectedModules[slot];
        for (size_t i = 0; i < f.filteredModuleIndices.size(); ++i) {
            const auto& m = f.moduleCatalog[f.filteredModuleIndices[i]];
            if (m.chara == eq.chara && m.cosId == eq.cosId) {
                f.moduleCursor = static_cast<i32>(i + 1);
                return;
            }
        }
        f.moduleCursor = 0;
    }

    void EquipHighlightedModule() {
        auto& f = frontend;
        const int slot = std::clamp(f.modulePerformerSlot, 0, 2);
        const auto* song = CurrentChoice();
        if (f.moduleCursor <= 0 || (f.moduleCursor - 1) >= static_cast<int>(f.filteredModuleIndices.size())) {
            f.selectedModules[slot] = f.recommendedModules[slot];
            f.moduleCustomFlags[slot] = false;
            if (song) songModuleStore.SetSlot(song->pvId, song->artworkRoot, slot, {});
        } else {
            const auto& m = f.moduleCatalog[f.filteredModuleIndices[f.moduleCursor - 1]];
            f.selectedModules[slot] = { m.chara, m.cosId, m.id, m.name };
            f.moduleCustomFlags[slot] = true;
            if (song) songModuleStore.SetSlot(song->pvId, song->artworkRoot, slot, { m.chara, m.cosId, m.id, m.name });
        }
    }

    void SyncIosOptionLabels() {
        frontend.rendererOptions = true;
        frontend.optionSlot10Label = "3D cache";
        if (frontend.optionSlot10Value.empty())
            frontend.optionSlot10Value = "Precompile";
    }

    void SaveSettings() const {
        PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.pause.language = frontend.language;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        ps.enable3d = frontend.enable3d;
        ps.quality3d = frontend.quality3d;
        ps.textureQuality = frontend.textureQuality;
        ps.renderHeight = frontend.renderHeight;
        ps.videoScaling = frontend.videoScaling;
        settingsStore.Save(ps);
    }

    void LoadSavedSettings() {
        PortableDsc::PersistedSettings ps {};
        ps.language = frontend.language;
        ps.theme = frontend.theme;
        ps.pause = frontend.settings;
        ps.autoplay = frontend.autoplay;
        ps.noFail = frontend.modifiers.noFail;
        ps.enable3d = frontend.enable3d;
        ps.quality3d = frontend.quality3d;
        ps.textureQuality = frontend.textureQuality;
        ps.renderHeight = frontend.renderHeight;
        ps.videoScaling = frontend.videoScaling;
        if (settingsStore.Load(ps)) {
            frontend.language = PortableDsc::UiLanguage::English;
            frontend.theme = ps.theme;
            frontend.settings = ps.pause;
            frontend.settings.language = PortableDsc::UiLanguage::English;
            frontend.modifiers.tapMode = frontend.settings.tapMode;
            frontend.modifiers.noFail = ps.noFail;
            frontend.autoplay = ps.autoplay;
            frontend.enable3d = ps.enable3d;
            frontend.quality3d = std::clamp(ps.quality3d, 0, 2);
            frontend.textureQuality = std::clamp(ps.textureQuality, 0, 3);
            frontend.renderHeight = ps.renderHeight;
            frontend.videoScaling = std::clamp(ps.videoScaling, 0, 2);
            pv3d.SetTextureQuality(frontend.textureQuality);
            PortableDsc::SetAssetLanguage(PortableDsc::AssetLanguage::English);
            if (helper) {
                helper->SetGameTheme(frontend.theme);
                PortableDsc::SetTargetRenderHelperIconStyle(*helper, frontend.settings.noteIconStyle);
            }
        }
        SyncIosOptionLabels();
    }
    std::vector<size_t> visibleSongs;
    PortableDsc::RenderFrontendData frontend;
    PortableDsc::MenuTouchState menuInput;
    PortableDsc::MobileCustomization custom;
    int optionsReturnScreen = 1;
    int alternateIndex = 0;
    int alternatePv = -1;
    std::string alternateRoot;
    bool openDocumentsRequested = false;
    bool openStoreRequested = false;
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
        frontend.availablePlayStyles = { false, false, false };
        for (const auto& song : songs) {
            if (song.playStyle >= 0 && song.playStyle < 3)
                frontend.availablePlayStyles[song.playStyle] = true;
        }
        int availStyleCount = 0;
        for (bool av : frontend.availablePlayStyles) if (av) ++availStyleCount;
        if (availStyleCount == 0) {
            frontend.availablePlayStyles[0] = true;
            availStyleCount = 1;
        }
        frontend.playStyleToggleable = (availStyleCount > 1);
        int activeStyle = std::clamp(static_cast<int>(frontend.settings.playStyle), 0, 2);
        if (!frontend.availablePlayStyles[activeStyle]) {
            for (int st = 0; st < 3; ++st) {
                if (frontend.availablePlayStyles[st]) {
                    activeStyle = st;
                    frontend.settings.playStyle = static_cast<PortableDsc::PlayStyleMode>(st);
                    break;
                }
            }
        }
        for (size_t i = 0; i < songs.size(); ++i) {
            const auto& song = songs[i];
            if (song.playStyle != activeStyle || song.difficulty != frontend.selectedDifficulty) continue;
            if (frontend.alphabetGroup == 11) {
                if (!favoriteStore.Contains(song.pvId, song.artworkRoot, song.chart)) continue;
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
            row.isFavorite = favoriteStore.Contains(song.pvId, song.artworkRoot, song.chart);
            for (const auto& other : songs)
                if (other.pvId == song.pvId && other.artworkRoot == song.artworkRoot && other.playStyle == activeStyle) {
                    row.availableDifficulties[other.difficulty] = true;
                    row.ratings[other.difficulty] = other.rating;
                }
            if (const auto* rec = recordStore.Find(row.pvId, row.difficulty, row.artworkRoot)) {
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
        if(frontend.mode==PortableDsc::FrontendMode::Customization || mode==PortableDsc::FrontendMode::Customization) {
            frontend.customPage=frontend.soundCategory=frontend.customCursor=0;
            custom.Preview(frontend);
            custom.Labels(frontend);
        }
        frontend.mode = mode;
        if (mode == PortableDsc::FrontendMode::Options) {
            frontend.optionCursor = PortableDsc::OptionMenu::Sound;
            frontend.modDragIndex = frontend.modDragTarget = -1;
        }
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
    std::string assetsRoot = ResolveAssetsRoot();
    // The release IPA contains the clean dev_rom fallback. Use it when the
    // user has not copied the optional external asset pack yet, so the app
    // reaches the menu instead of stopping during initialization.
    if (!HasRequiredAssets(assetsRoot) && HasRequiredAssets(bundle))
        assetsRoot = bundle;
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
    PortableDsc::SetGlobalModRoots(p.CollectRomRoots({}));
    auto addPackSong = [&p](const PortableDsc::ModSong& song, int difficulty, int style) {
        const auto& mc = song.styleCharts[difficulty][style];
        SongChoice choice;
        choice.title = song.titleEnglish.empty() ? song.title : song.titleEnglish;
        choice.chart = mc.path;
        choice.basePvScript = mc.basePvScriptPath;
        choice.audio = song.audio;
        choice.video = song.movie;
        choice.movieOnly = song.movieOnly;
        choice.difficulty = difficulty;
        choice.playStyle = style;
        choice.pvId = song.id;
        choice.artworkRoot = song.romRoot;
        choice.rating = mc.rating;
        choice.performerCount = song.performerCount;
        choice.performerChara = song.performerChara;
        choice.performerCostume = song.performerCostume;
        for (const auto& alternate : song.alternateSongs) {
            choice.alternateAudio.push_back(alternate.audio);
            const std::string& v = !alternate.vocalNameEnglish.empty() ? alternate.vocalNameEnglish : alternate.vocalName;
            const std::string& n = !alternate.nameEnglish.empty() ? alternate.nameEnglish : alternate.name;
            choice.alternateNames.push_back(!v.empty() ? v : n);
        }
        p.songs.push_back(std::move(choice));
    };
    std::vector<std::filesystem::path> seenModRoots;
    std::vector<std::string> allScannedModRoots;
    std::set<std::string> seenSongCharts;
    std::vector<PortableDsc::ModSong> collectedModSongs;
    std::vector<PortableDsc::ModSong> pendingPatches;
    auto canonicalKey = [](const std::string& path) -> std::string {
        std::error_code ec;
        auto cp = std::filesystem::canonical(path, ec);
        if (ec) cp = std::filesystem::weakly_canonical(path, ec);
        std::string s = ec ? path : cp.string();
        for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    };
    auto scanModRoot = [&](const std::string& root) {
        std::error_code ec;
        const std::filesystem::path rp(root);
        if (!std::filesystem::is_directory(rp, ec)) return;
        for (const auto& ex : seenModRoots)
            if (std::filesystem::equivalent(ex, rp, ec) && !ec) return;
        seenModRoots.push_back(rp);
        allScannedModRoots.push_back(root);
        std::vector<PortableDsc::ModSong> found;
        std::string scanErr;
        if (!PortableDsc::LoadModSongPack(root, found, scanErr)) return;
        for (auto& song : found) {
            bool hadAnyExistingChart = false;
            for (int difficulty = 0; difficulty < 5; ++difficulty) {
                if (song.charts[difficulty].enabled &&
                    std::filesystem::is_regular_file(song.charts[difficulty].path)) {
                    hadAnyExistingChart = true;
                }
            }
            if (hadAnyExistingChart)
                collectedModSongs.push_back(std::move(song));
            else
                pendingPatches.push_back(std::move(song));
        }
    };
    scanModRoot(documents + "/Mods");
    scanModRoot(documents + "/mods");
    scanModRoot(documents);
    for (const auto* name : { "rom", "MEGA" }) {
        auto folder = documents + "/Assets/" + name;
        std::error_code ec;
        if (!std::filesystem::is_directory(folder, ec)) folder = documents + "/assets/" + name;
        if (std::filesystem::is_directory(folder, ec)) scanModRoot(folder);
    }
    scanModRoot(documents + "/songs");
    {
        auto ncRoots = p.CollectRomRoots({});
        for (const auto& r : allScannedModRoots)
            if (std::find(ncRoots.begin(), ncRoots.end(), r) == ncRoots.end())
                ncRoots.push_back(r);
        PortableDsc::ApplyNewClassicsDbToSongs(collectedModSongs, ncRoots);
    }
    for (const auto& song : collectedModSongs) {
        for (int difficulty = 0; difficulty < 5; ++difficulty) {
            for (int st = 0; st < 3; ++st) {
                const auto& mc = song.styleCharts[difficulty][st];
                if (!mc.enabled || mc.path.empty() || !std::filesystem::is_regular_file(mc.path)) continue;
                const std::string key = std::to_string(st) + "|" + canonicalKey(mc.path);
                if (seenSongCharts.insert(key).second)
                    addPackSong(song, difficulty, st);
            }
        }
    }
    PortableDsc::PrioritizeEnglishTitles(pendingPatches);
    for (const auto& patch : pendingPatches) {
        const std::string patchedTitle = !patch.titleEnglish.empty() ? patch.titleEnglish : patch.title;
        if (patchedTitle.empty()) continue;
        for (auto& choice : p.songs) {
            if (choice.pvId == patch.id)
                choice.title = patchedTitle;
        }
    }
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
            p.songs.push_back({stem, chart.string(), "", audio.string(),
                std::filesystem::is_regular_file(video, scanError) ? video.string() :
                    std::filesystem::is_regular_file(usm, scanError) ? usm.string() : "", 3, 0});
    }
    // No preinstalled song: the song list comes only from the user's Documents.
    // The bundled chart/OGG/MP4 stay in the app for CI asset checks but are
    // never added to the selectable catalogue.
    p.frontend = {};
    p.documentsPath = documents;
    p.frontend.rendererOptions = true;
    p.RefreshModLabels();
    PortableDsc::SetGlobalModRoots(p.CollectRomRoots({}));
    p.favoriteStore.SetPath(documents + "/favorites.txt");
    p.songModuleStore.SetPath(documents + "/song_modules.tsv");
    p.recordStore.SetPath(documents + "/records.tsv");
    p.settingsStore.SetPath(documents + "/settings.cfg");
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
#if !defined(COMFY_PS4)
    p.backend->SetTextureCacheDirectory(documents + "/.tex_cache");
#endif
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
    p.LoadSavedSettings();
    p.RefreshCatalog();
    p.SyncCurrentSongModules();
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
    if (p.pv3d.IsInitialized()) p.pv3d.Resize(p.width, p.height);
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
            else if (f.mainMenuCursor == 4) { p.openStoreRequested = true; }
            else if (f.mainMenuCursor == 5) {
                p.optionsReturnScreen = 1; p.SetScreen(Mode::Options);
            }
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
        using Options = Comfy::PortableDsc::OptionMenu;
        if (f.optionCursor == Options::ModsList) {
            const int n = static_cast<int>(f.mountLabels.size());
            using ML = PortableDsc::RenderFrontendData::ModListLayout;
            if (action == 5) {
                f.modDragIndex = f.modDragTarget = -1;
                Options::Back(f.optionCursor);
            } else if (n > 0 && action <= 1) {
                f.modSelectedIndex = std::clamp(f.modSelectedIndex + (action == 0 ? -1 : 1), 0, n - 1);
                if (f.modSelectedIndex < f.modScrollOffset) f.modScrollOffset = f.modSelectedIndex;
                else if (f.modSelectedIndex >= f.modScrollOffset + ML::kVisibleRows)
                    f.modScrollOffset = f.modSelectedIndex - ML::kVisibleRows + 1;
                f.modScrollOffset = ML::ClampScroll(f.modScrollOffset, n);
            } else if (n > 1 && (action == 2 || action == 3)) {
                const int target = std::clamp(f.modSelectedIndex + (action == 2 ? -1 : 1), 0, n - 1);
                p.MoveModItem(f.modSelectedIndex, target);
            }
            f.selectionElapsed = 0;
            return;
        }
        if (action <= 1) f.optionCursor = Options::Move(f.optionCursor, action == 0 ? -1 : 1);
        else if (action == 5) {
            if (!Options::Back(f.optionCursor)) p.SetScreen(p.optionsReturnScreen == 2 ? Mode::SongSelect : Mode::MainMenu);
        } else if (action >= 2 && action <= 4) {
            const int direction = action == 2 ? -1 : 1;
            auto& s = f.settings;
            if (Options::Adjust(f.optionCursor, direction, s)) {
                if (f.optionCursor == Options::ModsList) {
                    f.modDragIndex = f.modDragTarget = -1;
                    f.modSelectedIndex = std::clamp(f.modSelectedIndex, 0, std::max(0, static_cast<int>(f.mountLabels.size()) - 1));
                    f.modScrollOffset = PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(
                        f.modScrollOffset, static_cast<int>(f.mountLabels.size()));
                }
                f.selectionElapsed = 0;
            } else if (f.optionCursor == 0) {
                f.textureQuality = (f.textureQuality + (direction < 0 ? 3 : 1)) % 4;
                p.pv3d.SetTextureQuality(f.textureQuality);
            } else if (f.optionCursor == 1) {
                int mode = !s.tapMode ? 0 : (s.classicControls ? 2 : 1);
                mode = (mode + (direction < 0 ? 2 : 1)) % 3;
                s.tapMode = (mode != 0);
                s.classicControls = (mode == 2);
            } else if (f.optionCursor == 2) {
                f.theme = static_cast<Studio::Editor::GameTheme>(
                    (static_cast<int>(f.theme) + (direction < 0 ? 2 : 1)) % 3);
                p.helper->SetGameTheme(f.theme);
            } else if (f.optionCursor == 3) {
                s.bgmVolume = std::clamp(s.bgmVolume + direction * 10, 0, 100);
            } else if (f.optionCursor == 4) {
                s.buttonVolume = std::clamp(s.buttonVolume + direction * 10, 0, 100);
            } else if (f.optionCursor == 5) {
                s.seVolume = std::clamp(s.seVolume + direction * 10, 0, 100);
            } else if (f.optionCursor == 6) {
                s.timingCommonMs = std::clamp(s.timingCommonMs + direction, -50, 50);
            } else if (f.optionCursor == 7) {
                f.enable3d = !f.enable3d;
            } else if (f.optionCursor == 8) {
                f.quality3d = (f.quality3d + (direction < 0 ? 2 : 1)) % 3;
                p.pv3d.SetQuality(f.quality3d, f.renderHeight);
            } else if (f.optionCursor == 9) {
                static constexpr int kHeights[] = { -1, 0, 540, 720, 900, 1080 };
                const int count = static_cast<int>(std::size(kHeights));
                const auto it = std::find(std::begin(kHeights), std::end(kHeights), f.renderHeight);
                const int idx = (it == std::end(kHeights)) ? 0 : static_cast<int>(it - std::begin(kHeights));
                f.renderHeight = kHeights[(idx + count + (direction < 0 ? -1 : 1)) % count];
                p.pv3d.SetQuality(f.quality3d, f.renderHeight);
            } else if (f.optionCursor == 10) {
                if (!p.documentsPath.empty()) {
                    p.pv3d.SetShaderCacheDirectory(p.documentsPath + "/.shader_cache");
                    p.pv3d.SetTextureCacheDirectory(p.documentsPath + "/.tex_cache");
                }
                p.pv3d.SetQuality(f.quality3d, f.renderHeight);
                if (p.pv3d.IsInitialized() || p.pv3d.InitGL(p.width, p.height, p.backend, p.renderer.get())) {
                    const int count = p.pv3d.PrecompileShaders();
                    f.optionSlot10Value = "Ready (" + std::to_string(count) + ")";
                } else {
                    const std::string& err = p.pv3d.LastError();
                    f.optionSlot10Value = err.empty() ? "GL init fail" : ("GL: " + err.substr(0, 28));
                }
            } else if (f.optionCursor == 11) {
                f.videoScaling = (f.videoScaling + (direction < 0 ? 2 : 1)) % 3;
            }
            p.SaveSettings();
        }
    } else if (f.mode == Mode::ModuleSelect) {
        const int total = 1 + static_cast<int>(f.filteredModuleIndices.size());
        if (action <= 1 && total > 0) {
            f.moduleCursor = (f.moduleCursor + (action == 0 ? total - 1 : 1)) % total;
            f.selectionElapsed = 0;
        } else if (action == 2 || action == 3) {
            f.moduleCharaFilter = (f.moduleCharaFilter + (action == 2 ? 7 : 1)) % 8;
            f.moduleCursor = 0;
            p.RebuildFilteredModules();
            f.selectionElapsed = 0;
        } else if (action == 4) {
            p.EquipHighlightedModule();
            p.SetScreen(Mode::SongSelect);
        } else if (action == 5) {
            p.SetScreen(Mode::SongSelect);
        }
    } else if (f.mode == Mode::Customization) {
        if(!p.custom.Action(f,action)) p.SetScreen(Mode::MainMenu);
        else {
            if(p.helper) PortableDsc::SetTargetRenderHelperIconStyle(*p.helper,f.settings.noteIconStyle);
            p.SaveSettings();
        }
    }
    f.selectionElapsed = 0;
    if (f.mode == Mode::SongSelect) { p.RefreshAlternate(); p.SyncCurrentSongModules(); }
}
void GameRuntime::PlayMenuAction(int action) {
    auto& session = impl_->game;
    if (Finished()) {
        switch (action) {
        case 0: session->ResultMenuUp(); break;
        case 1: session->ResultMenuDown(); break;
        case 4: session->ResultMenuConfirm(); break;
        case 5: session->ResultMenuCancel(); break;
        }
    } else if (Paused()) {
        switch (action) {
        case 0: session->PauseMenuUp(); break;
        case 1: session->PauseMenuDown(); break;
        case 2: session->PauseMenuLeft(); break;
        case 3: session->PauseMenuRight(); break;
        case 4: session->PauseMenuConfirm(); break;
        case 5: session->PauseMenuCancel(); break;
        }
        if (action >= 2 && action <= 4) {
            impl_->frontend.settings = session->PersistableSettings();
            impl_->frontend.modifiers.tapMode = impl_->frontend.settings.tapMode;
            impl_->SaveSettings();
        }
    }
}
void GameRuntime::MenuScroll(int steps) {
    auto& f = impl_->frontend;
    if (!steps) return;
    if (f.mode == PortableDsc::FrontendMode::Options &&
        f.optionCursor == PortableDsc::OptionMenu::ModsList) {
        f.modScrollOffset = PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(
            f.modScrollOffset + steps, static_cast<int>(f.mountLabels.size()));
        return;
    }
    if (f.mode != PortableDsc::FrontendMode::SongSelect || f.songs.empty()) return;
    const int count = static_cast<int>(f.songs.size());
    f.songCursor = (f.songCursor + steps % count + count) % count;
    impl_->RefreshAlternate();
    impl_->SyncCurrentSongModules();
    f.selectionDirection = steps < 0 ? -1 : 1;
    f.selectionElapsed = 0;
}
bool GameRuntime::IsModDragging() const {
    return impl_->frontend.modDragIndex >= 0;
}
bool GameRuntime::MenuPointerDown(float x, float y) {
    auto& p = *impl_;
    auto& f = p.frontend;
    if (f.mode != PortableDsc::FrontendMode::Options ||
        f.optionCursor != PortableDsc::OptionMenu::ModsList ||
        f.mountLabels.empty() || !p.helper)
        return false;
    const auto vp = PortableDsc::AdaptiveViewport::FromFramebuffer(p.width, p.height);
    f.viewportLeft = vp.left; f.viewportRight = vp.right;
    f.viewportTop = vp.top; f.viewportBottom = vp.bottom;
    f.showMobileNav = true;
    const auto hit = PortableDsc::HitTestFrontendUI(*p.helper, f, vec2(x, y));
    if (hit.kind == PortableDsc::FrontendHitKind::ModItem &&
        hit.index >= 0 && hit.index < static_cast<int>(f.mountLabels.size())) {
        using ML = PortableDsc::RenderFrontendData::ModListLayout;
        f.modDragIndex = hit.index;
        f.modDragTarget = hit.index;
        f.modSelectedIndex = hit.index;
        f.modDragCursorY = y;
        const int visRow = hit.index - f.modScrollOffset;
        f.modDragGrabOffsetY = y - ML::RowCenterY(visRow);
        return true;
    }
    return false;
}
void GameRuntime::MenuPointerMove(float x, float y) {
    (void)x;
    auto& f = impl_->frontend;
    if (f.modDragIndex < 0) return;
    using ML = PortableDsc::RenderFrontendData::ModListLayout;
    const int n = static_cast<int>(f.mountLabels.size());
    f.modDragCursorY = y;
    const float listBottom = ML::kTopY + static_cast<float>(ML::kVisibleRows) * ML::kStride;
    static auto lastAutoScroll = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    if (std::chrono::duration<double>(now - lastAutoScroll).count() >= 0.14) {
        if (y < ML::kTopY + 34.0f && f.modScrollOffset > 0) {
            f.modScrollOffset = ML::ClampScroll(f.modScrollOffset - 1, n);
            lastAutoScroll = now;
        } else if (y > listBottom - 34.0f) {
            f.modScrollOffset = ML::ClampScroll(f.modScrollOffset + 1, n);
            lastAutoScroll = now;
        }
    }
    f.modDragTarget = ML::TargetIndexForY(y - f.modDragGrabOffsetY, f.modScrollOffset, n);
}
bool GameRuntime::MenuPointerUp() {
    auto& p = *impl_;
    auto& f = p.frontend;
    if (f.modDragIndex < 0) return false;
    const int fromIdx = f.modDragIndex;
    const int toIdx = f.modDragTarget;
    f.modDragIndex = -1;
    f.modDragTarget = -1;
    if (fromIdx != toIdx)
        p.MoveModItem(fromIdx, toIdx);
    return true;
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
    if (f.mode == Mode::SongSelect &&
        stagePoint.y >= 900.0f && stagePoint.y <= 1040.0f) {
        if (x >= 1470.0f && x <= 1630.0f) { MenuScroll(-1); return 2; }
        if (x >= 1660.0f && x <= 1820.0f) { MenuScroll(1); return 2; }
    }
    if (f.mode == Mode::Title) { MenuAction(4); return 7; }
    auto hit = PortableDsc::HitTestFrontendUI(*p.helper, f, stagePoint);
    if (f.mode == Mode::SongSelect && hit.kind == Kind::None &&
        stagePoint.y >= 120.0f && stagePoint.y <= 235.0f) {
        int group = -1;
        if (x >= 810.0f && x <= 942.0f) group = 0;
        else if (x >= 960.0f && x <= 1092.0f) group = 11;
        else if (x >= 36.0f && x < 796.0f)
            group = std::clamp(static_cast<int>((x - 36.0f) / 76.0f) + 1, 1, 10);
        if (group >= 0) hit={Kind::Category,group,1};
    }
    if (!p.menuInput.Activate(f,hit)) {
        if(hit.kind==Kind::CustomOption && hit.index>=1000) MenuAction(8);
        return hit.kind==Kind::None ? 0 : 2;
    }
    switch (hit.kind) {
    case Kind::Favorite:
        if (const auto* song = p.CurrentChoice()) {
            f.selectedFavorite = p.favoriteStore.Toggle(song->pvId, song->artworkRoot, song->chart);
            p.RefreshCatalog();
            p.SyncCurrentSongModules();
        }
        return 2;
    case Kind::Back:
        MenuAction(5);
        return 5;
    case Kind::Category:
        if (hit.index >= 0 && hit.index <= 11 && (f.alphabetGroup != hit.index || f.sortMode != 0)) {
            f.sortMode = 0;
            f.alphabetGroup = hit.index;
            p.RefreshCatalog();
            p.SyncCurrentSongModules();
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
            if (hit.index == 0 || hit.index == 1 || hit.index == 4 || hit.index == 5) {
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
            p.SyncCurrentSongModules();
            return 2;
        }
        return 0;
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
    case Kind::ModuleCard: {
        p.SyncCurrentSongModules();
        const std::string& ch = f.selectedModules[std::clamp(f.modulePerformerSlot, 0, 2)].chara;
        f.moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
            : (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
        p.RebuildFilteredModules();
        p.SyncModuleCursorToSlot();
        p.SetScreen(Mode::ModuleSelect);
        return 4;
    }
    case Kind::ModuleCharaTab:
        f.moduleCharaFilter = std::clamp(hit.index, 0, 7);
        p.RebuildFilteredModules();
        p.SyncModuleCursorToSlot();
        f.selectionElapsed = 0;
        return 3;
    case Kind::ModuleSlotTab: {
        f.modulePerformerSlot = std::clamp(hit.index, 0, std::max(0, f.modulePerformerCount - 1));
        const std::string& ch = f.selectedModules[f.modulePerformerSlot].chara;
        f.moduleCharaFilter = (ch == "MIK") ? 1 : (ch == "RIN") ? 2 : (ch == "LEN") ? 3
            : (ch == "LUK") ? 4 : (ch == "KAI") ? 5 : (ch == "MEI") ? 6 : 0;
        p.RebuildFilteredModules();
        p.SyncModuleCursorToSlot();
        f.selectionElapsed = 0;
        return 3;
    }
    case Kind::ModuleRow: {
        const int total = 1 + static_cast<int>(f.filteredModuleIndices.size());
        f.moduleCursor = std::clamp(hit.index, 0, std::max(0, total - 1));
        p.EquipHighlightedModule();
        f.selectionElapsed = 0;
        return 2;
    }
    case Kind::ModuleScroll: {
        const int total = 1 + static_cast<int>(f.filteredModuleIndices.size());
        if (total > 0) {
            f.moduleCursor = std::clamp(f.moduleCursor + hit.direction, 0, total - 1);
            f.selectionElapsed = 0;
        }
        return 2;
    }
    case Kind::ModuleConfirm:
        p.EquipHighlightedModule();
        p.SetScreen(Mode::SongSelect);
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
        f.optionCursor = hit.index;
        f.selectionElapsed = 0;
        MenuAction(hit.direction < 0 ? 2 : 3);
        return 4;
    case Kind::CustomOption: {
        int action=p.custom.Tap(f,hit);
        if(action>=0) MenuAction(action);
        else if(f.soundCategory) MenuAction(8);
        return 4;
    }
    case Kind::ModItem:
        if (hit.index >= 0 && hit.index < static_cast<int>(f.mountLabels.size()))
            f.modSelectedIndex = hit.index;
        return 2;
    case Kind::ModScroll:
        f.modScrollOffset = PortableDsc::RenderFrontendData::ModListLayout::ClampScroll(
            f.modScrollOffset + hit.direction, static_cast<int>(f.mountLabels.size()));
        return 2;
    case Kind::Sort: MenuAction(6); return 4;
    case Kind::PlayStyle: {
        if (!f.playStyleToggleable) return 0;
        const int cur = std::clamp(static_cast<int>(f.settings.playStyle), 0, 2);
        const int step = hit.direction < 0 ? 2 : 1;
        int next = cur;
        for (int tries = 1; tries <= 3; ++tries) {
            const int cand = (cur + step * tries) % 3;
            if (f.availablePlayStyles[cand]) { next = cand; break; }
        }
        if (next == cur) return 0;
        f.settings.playStyle = static_cast<PortableDsc::PlayStyleMode>(next);
        f.playStyleElapsed = 0.0;
        p.RefreshCatalog();
        if (p.visibleSongs.empty()) {
            for (int fb : { 3, 2, 4, 1, 0 }) {
                if (std::any_of(p.songs.begin(), p.songs.end(), [fb, next](const auto& s) {
                        return s.playStyle == next && s.difficulty == fb;
                    })) {
                    f.selectedDifficulty = fb;
                    p.RefreshCatalog();
                    break;
                }
            }
        }
        p.SaveSettings();
        f.animElapsed = 0;
        f.selectionElapsed = 0;
        f.selectionDirection = 0;
        p.RefreshAlternate();
        p.SyncCurrentSongModules();
        return 3;
    }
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
    if (!PortableDsc::Parse(bytes.data(), bytes.size(), script, error)) return false;
    if (!choice.basePvScript.empty() && choice.basePvScript != choice.chart) {
        PortableDsc::Chart baseScript;
        std::string baseErr;
        if (PortableDsc::LoadFile(choice.basePvScript, baseScript, baseErr))
            PortableDsc::MergeBaseTimingIntoNcChart(script, baseScript);
    }
    if (!PortableDsc::ImportChart(script, imported, error) ||
        !PortableDsc::BuildPlayPairs(imported, pairs, error)) return false;
    offsets.song = imported.songOffset.TotalSeconds();
    impl_->pv3dChoice = choice;
    impl_->pv3dAttempted = false;
    impl_->pv3dSongOffset = offsets.song;
    offsets.movie = imported.movieOffset.TotalSeconds();
    offsets.duration = imported.duration.TotalSeconds();
    impl_->game = std::make_unique<PortableDsc::PlaySession>(
        std::move(pairs), choice.title, choice.difficulty, offsets.duration);
    const PortableDsc::PlayStyleMode effectiveStyle =
        (impl_->frontend.settings.playStyle != PortableDsc::PlayStyleMode::Arcade)
            ? impl_->frontend.settings.playStyle : imported.detectedStyle;
    impl_->game->ConfigureNewClassics(imported, effectiveStyle);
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
                frame.resultMenu.score, frame.resultMenu.cleared, frame.resultMenu.artworkRoot);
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
        impl_->frontend.playStyleElapsed += clamped;
        impl_->menuInput.Update(impl_->frontend,clamped);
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
    impl_->custom.banks[0]=names;
    impl_->hitSoundNames = std::move(names);
    if (impl_->hitSoundNames.empty())
        impl_->frontend.settings.hitSoundIndex = 0;
    else
        impl_->frontend.settings.hitSoundIndex = std::clamp(
            impl_->frontend.settings.hitSoundIndex, 0,
            static_cast<int>(impl_->hitSoundNames.size()) - 1);
}
void GameRuntime::SetSlideNames(std::vector<std::string> slides,std::vector<std::string> chains) {
    impl_->custom.banks[1]=std::move(slides);
    impl_->custom.banks[2]=std::move(chains);
    impl_->custom.Labels(impl_->frontend);
}
int GameRuntime::SlideIndex() const { return impl_->frontend.settings.slideSoundIndex; }
int GameRuntime::ChainIndex() const { return impl_->frontend.settings.chainSlideSoundIndex; }
bool GameRuntime::TakePreview(PortableDsc::SoundEvent& event) {
    auto& c=impl_->custom;
    if(!c.previewChanged) return false;
    c.previewChanged=false;
    event={};
    event.type=PortableDsc::SoundEventType::Preview;
    if(c.previewCategory>0 && c.previewId>=0)
        event.oneShotName=c.banks[c.previewCategory-1][c.previewId];
    return true;
}
int GameRuntime::HitSoundIndex() const { return impl_->frontend.settings.hitSoundIndex; }
int GameRuntime::SoundTheme() const { return impl_->frontend.settings.soundTheme; }
int GameRuntime::FpsLimit() const { return impl_->frontend.settings.fpsLimit; }
int GameRuntime::VideoScaling() const { return impl_->frontend.videoScaling; }
bool GameRuntime::Using3DPv() const {
    return impl_->game != nullptr && !impl_->loadingScreen &&
        !impl_->game->Frame().resultMenu.active &&
        impl_->frontend.enable3d && impl_->pv3d.IsLoaded();
}
bool GameRuntime::WillPlay3DPv(const SongChoice& song, bool allowCrossRootFallback) const {
    auto& p = *impl_;
    if (!p.frontend.enable3d || song.pvId < 0 || song.movieOnly) return false;
    const auto romRoots = p.CollectRomRoots(song.artworkRoot);
    PortableDsc::SetGlobalModRoots(romRoots);
    p.pv3d.SetRomRoots(romRoots);
    const bool hasVideo = !song.video.empty();
    const bool ownRootOnly = hasVideo && !allowCrossRootFallback;
    return p.pv3d.Has3DPv(song.pvId, song.artworkRoot, ownRootOnly, !hasVideo);
}
void GameRuntime::SetExternalVideoActive(bool active) {
    impl_->externalVideoActive = active;
}
bool GameRuntime::TakeRefreshModsRequest() {
    const bool r = impl_->refreshModsRequested;
    impl_->refreshModsRequested = false;
    return r;
}
bool GameRuntime::TakeOpenStoreRequest() {
    const bool r = impl_->openStoreRequested;
    impl_->openStoreRequested = false;
    return r;
}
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
        p.favoriteStore.Contains(p.CurrentChoice()->pvId, p.CurrentChoice()->artworkRoot, p.CurrentChoice()->chart);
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
    if (p.game && p.game->Frame().resultMenu.active && p.pv3d.IsLoaded()) {
        // Free heavy 3D PV GPU/CPU resources immediately on Result screen to stay well under iOS Jetsam!
        p.pv3d.UnloadPV();
        p.pv3dAttempted = false;
    }
    if (p.game && !p.game->Frame().resultMenu.active) {
        if (!p.pv3dAttempted) {
            p.pv3dAttempted = true;
            p.pv3d.UnloadPV();
            const auto& song = p.pv3dChoice;
            const std::string cacheBase = !p.documentsPath.empty() ? p.documentsPath : song.artworkRoot;
            p.pv3d.SetShaderCacheDirectory(cacheBase + "/.shader_cache");
            p.pv3d.SetTextureCacheDirectory(cacheBase + "/.tex_cache");
            p.pv3d.SetQuality(p.frontend.quality3d, p.frontend.renderHeight);
            p.pv3d.SetTextureQuality(p.frontend.textureQuality);
            const auto romRoots = p.CollectRomRoots(song.artworkRoot);
            p.pv3d.SetRomRoots(romRoots);
            if (p.frontend.enable3d && !song.movieOnly && song.pvId >= 0 && !p.externalVideoActive) {
                const bool ownRootOnly = !song.video.empty();
                if (p.pv3d.Has3DPv(song.pvId, song.artworkRoot, ownRootOnly, !ownRootOnly)) {
                    if (p.pv3d.IsInitialized() || p.pv3d.InitGL(p.width, p.height, p.backend, p.renderer.get())) {
                        p.pv3d.SetQuality(p.frontend.quality3d, p.frontend.renderHeight);
            p.pv3d.SetTextureQuality(p.frontend.textureQuality);
                        p.pv3d.SetRomRoots(romRoots);
                        {
                            std::vector<Diva3D::ModuleOverride> overrides;
                            overrides.reserve(6);
                            for (int s = 0; s < 6; ++s) {
                                if (p.frontend.moduleCustomFlags[s])
                                    overrides.push_back({ p.frontend.selectedModules[s].chara, p.frontend.selectedModules[s].cosId, p.frontend.selectedModules[s].moduleId, p.frontend.selectedModules[s].name });
                                else
                                    overrides.push_back({});
                            }
                            p.pv3d.SetModuleOverrides(overrides);
                        }
                        const i32 memBefore = Diva3D::Diva3DPvPlayer::ProcessMemoryMB();
                        if (!p.documentsPath.empty()) {
                            std::ofstream diag(p.documentsPath + "/pv3d_diag.txt", std::ios::trunc);
                            diag << "PV=" << song.pvId << " title=" << song.title
                                 << " q=" << p.frontend.quality3d << " rh=" << p.frontend.renderHeight
                                 << " fb=" << p.width << "x" << p.height
                                 << " memBeforeMB=" << memBefore << " stage=loading\n";
                            diag.flush();
                        }
                        const std::string& pvScriptPath = !song.basePvScript.empty() ? song.basePvScript : song.chart;
                        if (p.pv3d.LoadPV(song.pvId, song.artworkRoot, pvScriptPath)) {
                            const i32 memAfter = Diva3D::Diva3DPvPlayer::ProcessMemoryMB();
                            p.frontend.optionSlot10Value = "3D OK (" + std::to_string(memAfter) + "MB)";
                            if (!p.documentsPath.empty()) {
                                std::ofstream diag(p.documentsPath + "/pv3d_diag.txt", std::ios::app);
                                diag << "stage=loaded memAfterMB=" << memAfter;
                                if (!p.pv3d.MovieDiag().empty()) diag << " " << p.pv3d.MovieDiag();
                                diag << "\n";
                            }
                        } else {
                            const std::string& err = p.pv3d.LastError();
                            p.frontend.optionSlot10Value = err.empty() ? "LoadPV fail" : ("PV: " + err.substr(0, 28));
                            std::fprintf(stderr, "[iOS 3D] LoadPV(%d) failed: %s\n", song.pvId, err.c_str());
                            if (!p.documentsPath.empty()) {
                                std::ofstream diag(p.documentsPath + "/pv3d_diag.txt", std::ios::app);
                                diag << "stage=failed err=" << err << "\n";
                            }
                        }
                    } else {
                        const std::string& err = p.pv3d.LastError();
                        p.frontend.optionSlot10Value = err.empty() ? "InitGL fail" : ("GL: " + err.substr(0, 28));
                        std::fprintf(stderr, "[iOS 3D] InitGL failed: %s\n", err.c_str());
                    }
                } else {
                    p.frontend.optionSlot10Value = "No CAMPV" + std::to_string(song.pvId);
                    std::fprintf(stderr, "[iOS 3D] Has3DPv(%d, ownOnly=%d) false across %zu roots\n",
                        song.pvId, int(ownRootOnly), romRoots.size());
                }
            }
        }
        if (!frontendMode && p.frontend.enable3d && p.pv3d.IsLoaded()) {
            p.pv3d.SetAntiAliasing(p.frontend.settings.antiAliasing);
            p.pv3d.SetMegaMix(p.frontend.settings.megaMix);
            p.pv3d.RenderAtSongTime(p.game->PlaybackTime()+p.pv3dSongOffset,p.width,p.height);
            p.backend->SetViewport(p.width,p.height);
            rendered3d = true;
            const float fps = p.pv3d.AverageFps();
            const float msVal = p.pv3d.AverageFrameMs();
            if (fps > 1.0f) {
                char buf[64];
                std::snprintf(buf, sizeof(buf), "%.0ffps %.1fms D%d %dM",
                    fps, msVal, p.pv3d.LastDrawCount(), Diva3D::Diva3DPvPlayer::ProcessMemoryMB());
                p.frontend.optionSlot10Value = buf;
            }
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

        // Pass 2: Chance Time black backdrop UNDERNEATH HUD -> Arcade HUD -> NC overlays ON TOP
        if (!p.game->Frame().resultMenu.active) {
            hud.DrawTouchControls = false;
            const bool isMixUi = hud.Modifiers.tapMode || hud.ClassicControls;
            PortableDsc::DrawNewClassicsChanceFrame(*p.renderer, *p.helper, p.game->Frame(), &vp);
            PortableDsc::DrawArcadeHUD(*p.renderer, *p.helper, hud);
            PortableDsc::DrawNewClassicsOverlay(*p.renderer, *p.helper, p.game->Frame(), 1.0f, 0.0f, &vp, isMixUi);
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
    impl_->pv3d.UnloadPV();
    impl_->pv3dAttempted = false;
    impl_->externalVideoActive = false;
    impl_->pauseTapPending = false;
    impl_->game.reset();
    impl_->loadingScreen = false;
    impl_->SetScreen(PortableDsc::FrontendMode::SongSelect);
    impl_->RefreshCatalog();
    impl_->SyncCurrentSongModules();
}
void GameRuntime::Press(int id, int flags, double time, uint16_t classicMask) {
    if(impl_->game && id>=40000 && id<=40007) {
        PortableDsc::ButtonFlags bf=0;
        PortableDsc::SlidePosition sp {};
        u16 cm=0;
        if(PortableDsc::ResolveTriggerBind(impl_->game->Settings().padButtons[id-40000],bf,sp,cm,id<40004))
            impl_->game->Press({id,bf,sp,cm},time);
        return;
    }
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
