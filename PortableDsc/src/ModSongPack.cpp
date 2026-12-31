#include "ModSongPack.h"
#include "NewClassicsDb.h"
#include "Dsc.h"
#include "IO/File.h"
#include "IO/Archive/FArc.h"
#include "IO/Stream/MemoryStream.h"
#include "IO/Stream/Manipulator/StreamReader.h"
#include "PortablePath.h"
#include "Database/SprDB.h"
#include "Database/Game/GmPvListDB.h"
#include "Graphics/Auth2D/SprSet.h"
#include <algorithm>
#include <cctype>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <set>
#include <sstream>
#include <unordered_map>

namespace Comfy::PortableDsc
{
    namespace
    {
        std::mutex gGlobalModRootsMutex;
        std::vector<std::string> gGlobalModRoots;

        std::string ToLowerAscii(std::string_view text)
        {
            std::string out;
            out.reserve(text.size());
            for (char c : text)
                out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
            return out;
        }

        bool EndsWith(std::string_view s, std::string_view suffix)
        {
            return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
        }

        std::string Trim(std::string_view text)
        {
            const auto first = text.find_first_not_of(" \t\r\n");
            if (first == text.npos) return {};
            return std::string(text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1));
        }

        int Integer(std::string_view text, int fallback = -1)
        {
            int value;
            const auto result = std::from_chars(text.data(), text.data() + text.size(), value);
            return result.ec == std::errc() && result.ptr == text.data() + text.size() ? value : fallback;
        }

        std::string LocalPath(const std::string& root, std::string value)
        {
            std::replace(value.begin(), value.end(), '\\', '/');
            if (value.rfind("rom/", 0) != 0) return {};
            const auto relative = PathFromUtf8(value.substr(4));
            if (relative.is_absolute() || relative.has_root_name()) return {};
            for (const auto& part : relative)
                if (part == "..") return {};
            return PathToUtf8(PathFromUtf8(root) / relative);
        }

        std::vector<std::filesystem::path> CollectLayeredSteamRoots(const std::filesystem::path& input)
        {
            namespace fs = std::filesystem;
            std::error_code ec;
            std::vector<fs::path> layers;
            auto addDir = [&](const fs::path& d) {
                if (!fs::is_directory(d, ec)) return;
                for (const auto& ex : layers)
                    if (fs::equivalent(ex, d, ec)) return;
                layers.push_back(d);
            };
            fs::path steamRom = input;
            if (fs::is_directory(input / "rom", ec))
                steamRom = input / "rom";
            const bool hasSwitchDb = fs::is_regular_file(steamRom / "pv_db_switch.txt", ec);
            const bool hasSongs = fs::is_directory(steamRom / "sound" / "song", ec);
            if (!hasSwitchDb && !hasSongs)
                return {};
            // Check sibling Mega Mix+ unpacked layout (rom_steam, rom_switch, rom_ps4_dlc, rom_ps4_patch, rom_ps4, rom)
            fs::path container = steamRom.parent_path();
            if (PathToUtf8(steamRom.filename()) == "rom")
                container = container.parent_path();
            if (!hasSwitchDb && !fs::is_directory(container / "rom", ec))
                return {};
            addDir(steamRom);
            addDir(container / "rom_steam" / "rom");
            addDir(container / "rom_switch" / "rom");
            addDir(container / "rom_ps4_dlc" / "rom");
            addDir(container / "rom_ps4_patch" / "rom");
            addDir(container / "rom_ps4" / "rom");
            addDir(container / "rom");
            // Optional PDAFT rom fallback for complete Japanese pv_db.txt metadata (lyrics, sabi, ratings)
            addDir(PathFromUtf8("e:\\Новая папка (2)\\PDAFT\\SBZV_6.00\\rom"));
            return layers;
        }

        std::string FindInLayers(const std::vector<std::filesystem::path>& layers, const std::string& rel)
        {
            namespace fs = std::filesystem;
            std::error_code ec;
            std::string clean = rel;
            std::replace(clean.begin(), clean.end(), '\\', '/');
            if (clean.rfind("rom/", 0) == 0) clean.erase(0, 4);
            const auto relPath = PathFromUtf8(clean);
            if (relPath.empty() || relPath.is_absolute() || relPath.has_root_name()) return {};
            for (const auto& layer : layers)
            {
                const auto cand = layer / relPath;
                ec.clear();
                if (fs::is_regular_file(cand, ec))
                    return PathToUtf8(cand);
                // Case-insensitive fallback for Linux/Android filesystems
                fs::path cur = layer;
                bool matched = true;
                for (const auto& part : relPath)
                {
                    const std::string want = ToLowerAscii(PathToUtf8(part));
                    const fs::path exact = cur / part;
                    ec.clear();
                    if (fs::exists(exact, ec)) { cur = exact; continue; }
                    bool foundPart = false;
                    ec.clear();
                    if (fs::is_directory(cur, ec))
                    {
                        for (fs::directory_iterator dit(cur, ec), dend; !ec && dit != dend; dit.increment(ec))
                        {
                            if (ToLowerAscii(PathToUtf8(dit->path().filename())) == want)
                            {
                                cur = dit->path();
                                foundPart = true;
                                break;
                            }
                        }
                    }
                    if (!foundPart) { matched = false; break; }
                }
                ec.clear();
                if (matched && fs::is_regular_file(cur, ec))
                    return PathToUtf8(cur);
            }
            return {};
        }

        bool LoadLayeredSteamSongPack(const std::vector<std::filesystem::path>& layers, std::vector<ModSong>& songs)
        {
            namespace fs = std::filesystem;
            if (layers.empty()) return false;
            std::error_code ec;
            const std::string primaryRoot = PathToUtf8(layers.front());

            // 1. Parse all *_pv_db* files (metadata, lyrics, sabi, ratings, alt songs) from any layer that has them
            std::map<int, ModSong> byId;
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            {
                std::vector<fs::path> dbs;
                for (fs::directory_iterator dit(*it, ec), dend; !ec && dit != dend; dit.increment(ec))
                {
                    if (!dit->is_regular_file(ec)) continue;
                    const std::string fn = PathToUtf8(dit->path().filename());
                    if (ToLowerAscii(fn) == "pv_db_switch.txt") continue;
                    if (IsPvDbFileName(fn)) dbs.push_back(dit->path());
                }
                std::sort(dbs.begin(), dbs.end());
                for (const auto& dbPath : dbs)
                {
                    std::vector<ModSong> parsed;
                    std::string err;
                    if (ParseModPvDatabase(IO::File::ReadAllText(PathToUtf8(dbPath)), PathToUtf8(*it), parsed, err))
                    {
                        for (auto& s : parsed)
                            byId[s.id] = std::move(s);
                    }
                }
            }

            // 2. Also load gm_pv_list_tbl.farc for official song names (covers Mega Mix+ exclusives too)
            std::map<int, std::string> pvListNames;
            for (const auto& layer : layers)
            {
                const auto tbl = layer / "gm_pv_list_tbl.farc";
                if (!fs::is_regular_file(tbl, ec)) continue;
                if (auto list = IO::File::Load<Database::GmPvListDB>(PathToUtf8(tbl) + "<gm_pv_list.bin>"))
                {
                    for (const auto& entry : list->Entries)
                        if (entry.ID >= 0 && !entry.Name.empty())
                            pvListNames[entry.ID] = entry.Name;
                    break;
                }
            }
            if (auto list = IO::File::Load<Database::GmPvListDB>("dev_rom/gm_pv_list_tbl.farc<gm_pv_list.bin>"))
            {
                for (const auto& entry : list->Entries)
                    if (entry.ID >= 0 && !entry.Name.empty() && pvListNames.find(entry.ID) == pvListNames.end())
                        pvListNames[entry.ID] = entry.Name;
            }

            // 3. Parse pv_db_switch.txt to collect Mega Mix+ PV IDs & fallback difficulty ratings
            std::map<int, std::array<float, 5>> switchRatings;
            if (const auto swPath = layers.front() / "pv_db_switch.txt"; fs::is_regular_file(swPath, ec))
            {
                std::istringstream input(IO::File::ReadAllText(PathToUtf8(swPath)));
                std::string line;
                while (std::getline(input, line))
                {
                    if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
                    line = Trim(line);
                    if (line.rfind("pv_", 0) != 0) continue;
                    const auto dot = line.find('.');
                    const auto eq = line.find('=');
                    if (dot == std::string::npos || eq == std::string::npos || dot > eq) continue;
                    const int id = Integer(std::string_view(line).substr(3, dot - 3));
                    if (id < 0) continue;
                    const std::string key = Trim(std::string_view(line).substr(dot + 1, eq - dot - 1));
                    const std::string val = Trim(std::string_view(line).substr(eq + 1));
                    if (key.find(".level") != std::string::npos && val.rfind("PV_LV_", 0) == 0)
                    {
                        int d = -1;
                        if (key.find("easy") != std::string::npos) d = 0;
                        else if (key.find("normal") != std::string::npos) d = 1;
                        else if (key.find("hard") != std::string::npos) d = 2;
                        else if (key.find("extreme") != std::string::npos) d = 3;
                        const auto split = val.find('_', 6);
                        if (d >= 0 && split != std::string::npos)
                        {
                            const int whole = Integer(std::string_view(val).substr(6, split - 6));
                            const int half = Integer(std::string_view(val).substr(split + 1));
                            if (whole >= 0 && whole <= 10 && (half == 0 || half == 5))
                            {
                                auto& arr = switchRatings[id];
                                if (arr[0] == 0.0f && arr[1] == 0.0f && arr[2] == 0.0f && arr[3] == 0.0f && arr[4] == 0.0f)
                                    arr.fill(-1.0f);
                                arr[d] = whole + half * 0.1f;
                            }
                        }
                    }
                }
            }

            // 4. Discover all primary OGG songs in rom_steam/rom/sound/song
            std::set<int> discoveredIds;
            const auto songDir = layers.front() / "sound" / "song";
            if (fs::is_directory(songDir, ec))
            {
                for (fs::directory_iterator it(songDir, ec), end; !ec && it != end; it.increment(ec))
                {
                    if (!it->is_regular_file(ec)) continue;
                    const std::string fn = PathToUtf8(it->path().filename());
                    if (fn.size() < 8 || fn.compare(fn.size() - 4, 4, ".ogg") != 0 || fn.rfind("pv_", 0) != 0) continue;
                    const std::string mid = fn.substr(3, fn.size() - 7);
                    const int id = Integer(mid, -1);
                    if (id >= 0)
                        discoveredIds.insert(id);
                }
            }
            if (discoveredIds.empty()) return false;

            const char* diffSuffix[5] = { "easy", "normal", "hard", "extreme", "extreme_1" };
            for (int id : discoveredIds)
            {
                char audioRel[64];
                std::snprintf(audioRel, sizeof(audioRel), "sound/song/pv_%03d.ogg", id);
                const std::string audioPath = FindInLayers(layers, audioRel);
                if (audioPath.empty()) continue;

                ModSong song;
                if (auto it = byId.find(id); it != byId.end())
                    song = std::move(it->second);
                song.id = id;
                song.romRoot = primaryRoot;
                song.audio = audioPath;
                song.isBaseGamePack = true;

                // Resolve alternate vocal tracks inside the layered ROM stack
                for (auto& alt : song.alternateSongs)
                {
                    if (!alt.audio.empty() && !fs::is_regular_file(PathFromUtf8(alt.audio), ec))
                    {
                        const std::string fn = PathToUtf8(PathFromUtf8(alt.audio).filename());
                        alt.audio = FindInLayers(layers, "sound/song/" + fn);
                    }
                }

                // Resolve title fallback from gm_pv_list_tbl.farc
                if (song.title.empty())
                {
                    if (auto itN = pvListNames.find(id); itN != pvListNames.end())
                        song.title = itN->second;
                    else
                    {
                        char buf[32];
                        std::snprintf(buf, sizeof(buf), "PV %03d", id);
                        song.title = buf;
                    }
                }
                if (song.titleEnglish.empty())
                {
                    if (auto itN = pvListNames.find(id); itN != pvListNames.end())
                        song.titleEnglish = itN->second;
                }

                // Resolve movie fallback (.mp4, .usm, or .wmv) across layers
                if (song.movie.empty() || !fs::is_regular_file(PathFromUtf8(song.movie), ec))
                {
                    char movMp4[64], movUsm[64], movWmv[64];
                    std::snprintf(movMp4, sizeof(movMp4), "movie/pv_%03d.mp4", id);
                    std::snprintf(movUsm, sizeof(movUsm), "movie/pv_%03d.usm", id);
                    std::snprintf(movWmv, sizeof(movWmv), "movie/pv_%03d.wmv", id);
                    std::string foundMov = FindInLayers(layers, movMp4);
                    if (foundMov.empty()) foundMov = FindInLayers(layers, movUsm);
                    if (foundMov.empty()) foundMov = FindInLayers(layers, movWmv);
                    song.movie = foundMov;
                }

                // Resolve DSC charts across all Mega Mix+ layers (steam -> switch -> ps4_dlc -> ps4_patch -> ps4 -> base rom)
                bool anyChart = false;
                for (int d = 0; d < 5; ++d)
                {
                    auto& ch = song.charts[d];
                    std::string resolved;
                    if (!ch.path.empty())
                    {
                        if (fs::is_regular_file(PathFromUtf8(ch.path), ec))
                        {
                            resolved = ch.path;
                        }
                        else
                        {
                            const std::string fn = PathToUtf8(PathFromUtf8(ch.path).filename());
                            resolved = FindInLayers(layers, "script/" + fn);
                        }
                    }
                    if (resolved.empty())
                    {
                        char scriptRel[64];
                        std::snprintf(scriptRel, sizeof(scriptRel), "script/pv_%03d_%s.dsc", id, diffSuffix[d]);
                        resolved = FindInLayers(layers, scriptRel);
                    }
                    ch.path = resolved;
                    ch.enabled = !resolved.empty();
                    if (ch.enabled)
                    {
                        anyChart = true;
                        if (ch.rating < 0.0f)
                        {
                            if (auto itR = switchRatings.find(id); itR != switchRatings.end() && itR->second[d] >= 0.0f)
                                ch.rating = itR->second[d];
                        }
                    }
                    song.styleCharts[d][0] = ch;
                }
                if (anyChart)
                    songs.push_back(std::move(song));
            }
            return !songs.empty();
        }
    }

    void SetGlobalModRoots(const std::vector<std::string>& roots)
    {
        std::lock_guard<std::mutex> lock(gGlobalModRootsMutex);
        gGlobalModRoots = roots;
    }

    std::vector<std::string> GetGlobalModRoots()
    {
        std::lock_guard<std::mutex> lock(gGlobalModRootsMutex);
        return gGlobalModRoots;
    }

    bool IsPvDbFileName(std::string_view fileName)
    {
        const std::string low = ToLowerAscii(fileName);
        if (low.empty()) return false;
        if (EndsWith(low, ".bak") || EndsWith(low, ".tmp") || EndsWith(low, ".orig") || EndsWith(low, ".disabled"))
            return false;
        if (low == "pv_db.txt" || low == "pv_db") return true;
        if (low.find("_pv_db") != std::string::npos) return true;
        if (low.rfind("pv_db_", 0) == 0 && EndsWith(low, ".txt")) return true;
        return false;
    }

    int NextAvailableDifficulty(const std::array<bool, 5>& available, int current, int direction)
    {
        current = std::clamp(current, 0, 4);
        for (int step = 1; step <= 5; ++step) {
            const int candidate = (current + (direction < 0 ? -step : step) + 10) % 5;
            if (available[candidate]) return candidate;
        }
        return current;
    }

    bool ParseModPvDatabase(std::string_view text, const std::string& root,
        std::vector<ModSong>& songs, std::string& error)
    {
        error.clear();
        std::map<int, std::map<std::string, std::string>> records;
        std::istringstream input{std::string(text)};
        std::string line;
        while (std::getline(input, line)) {
            if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
            line = Trim(line);
            if (line.empty() || line[0] == '#') continue;
            const auto equal = line.find('=');
            const auto dot = line.find('.');
            if (equal == line.npos || dot == line.npos || dot > equal || line.rfind("pv_", 0) != 0) continue;
            const int id = Integer(std::string_view(line).substr(3, dot - 3));
            if (id < 0) continue;
            records[id][Trim(std::string_view(line).substr(dot + 1, equal - dot - 1))] =
                Trim(std::string_view(line).substr(equal + 1));
        }
        songs.clear();
        for (const auto& record : records) {
            const int id = record.first;
            const auto& values = record.second;
            auto get = [&](const std::string& key) {
                const auto it = values.find(key);
                return it == values.end() ? std::string() : it->second;
            };
            ModSong song;
            song.id = id;
            song.romRoot = root;
            song.title = get("song_name");
            song.titleEnglish = get("song_name_en");
            song.audio = LocalPath(root, get("song_file_name"));
            const int alternateCount = std::clamp(Integer(get("another_song.length"), 0), 0, 64);
            for (int i = 0; i < alternateCount; ++i) {
                const auto key = "another_song." + std::to_string(i) + ".";
                const auto audio = LocalPath(root, get(key + "song_file_name"));
                const auto vocalName = get(key + "vocal_disp_name");
                const auto vocalNameEn = get(key + "vocal_disp_name_en");
                if (i == 0 && audio.empty()) {
                    song.defaultVocalName = vocalName;
                    song.defaultVocalNameEnglish = vocalNameEn;
                } else if (!audio.empty()) {
                    song.alternateSongs.push_back({
                        get(key + "name"), get(key + "name_en"), audio, vocalName, vocalNameEn
                    });
                }
            }
            std::string rawMovie = get("movie_file_name");
            if (rawMovie.empty()) rawMovie = get("movie_list.0.file_name");
            if (rawMovie.empty()) rawMovie = get("movie_list.0.name");
            if (rawMovie.empty()) rawMovie = get("movie_list.0");
            if (!rawMovie.empty() && rawMovie.rfind("rom/", 0) != 0 && rawMovie.rfind("rom\\", 0) != 0)
            {
                if (rawMovie.find('/') == std::string::npos && rawMovie.find('\\') == std::string::npos)
                    rawMovie = "rom/movie/" + rawMovie;
                else
                    rawMovie = "rom/" + rawMovie;
            }
            song.movie = LocalPath(root, rawMovie);
            const std::string movieSurf = ToLowerAscii(get("movie_surface"));
            song.movieOnly = (ToLowerAscii(get("movie_pv_type")) == "only") || (movieSurf == "front");
            // MegaMix+ PVDBs often name an MP4 while the actual movie is a
            // CRI USM (or WMV in PDAFT). Prefer the actual file on disk, and
            // fall back to rom/movie/pv_<id>.{usm,mp4,wmv} if movie_file_name was omitted.
            {
                std::error_code movEc;
                const std::vector<std::filesystem::path> singleRoot { PathFromUtf8(root) };
                if (!song.movie.empty() && !std::filesystem::is_regular_file(PathFromUtf8(song.movie), movEc))
                {
                    if (!rawMovie.empty())
                    {
                        const std::string ciFound = FindInLayers(singleRoot, rawMovie);
                        if (!ciFound.empty()) song.movie = ciFound;
                    }
                }
                movEc.clear();
                if (!song.movie.empty() && !std::filesystem::is_regular_file(PathFromUtf8(song.movie), movEc))
                {
                    for (const char* ext : { ".usm", ".mp4", ".wmv" })
                    {
                        auto alternative = PathFromUtf8(song.movie);
                        alternative.replace_extension(ext);
                        movEc.clear();
                        if (std::filesystem::is_regular_file(alternative, movEc))
                        {
                            song.movie = PathToUtf8(alternative);
                            break;
                        }
                        if (!rawMovie.empty())
                        {
                            auto rawAlt = PathFromUtf8(rawMovie);
                            rawAlt.replace_extension(ext);
                            const std::string ciFound = FindInLayers(singleRoot, PathToUtf8(rawAlt));
                            if (!ciFound.empty()) { song.movie = ciFound; break; }
                        }
                    }
                }
                movEc.clear();
                if (song.movie.empty() || !std::filesystem::is_regular_file(PathFromUtf8(song.movie), movEc))
                {
                    for (const char* ext : { ".usm", ".mp4", ".wmv" })
                    {
                        char cand[64];
                        std::snprintf(cand, sizeof(cand), "rom/movie/pv_%03d%s", id, ext);
                        const std::string p = LocalPath(root, cand);
                        movEc.clear();
                        if (!p.empty() && std::filesystem::is_regular_file(PathFromUtf8(p), movEc))
                        {
                            song.movie = p;
                            break;
                        }
                        const std::string ciFound = FindInLayers(singleRoot, cand);
                        if (!ciFound.empty())
                        {
                            song.movie = ciFound;
                            break;
                        }
                    }
                }
            }
            song.music = get("songinfo.music");
            song.lyricsAuthor = get("songinfo.lyrics");
            song.illustrator = get("songinfo.illustrator");
            // Parse official per-song recommended performers & costumes (for Song Specific module defaults!)
            {
                const int pNum = std::clamp(Integer(get("performer.num"), 1), 1, 3);
                song.performerCount = pNum;
                for (int pi = 0; pi < pNum; ++pi) {
                    const std::string pk = "performer." + std::to_string(pi) + ".";
                    std::string ch = get(pk + "chara");
                    for (char& c : ch) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
                    if (ch == "MIKU") ch = "MIK";
                    else if (ch == "LUKA") ch = "LUK";
                    else if (ch == "KAITO") ch = "KAI";
                    else if (ch == "MEIKO") ch = "MEI";
                    else if (ch == "SAKINE") ch = "SAK";
                    else if (ch == "HAKU") ch = "HAK";
                    else if (ch == "NERU") ch = "NER";
                    else if (ch == "TETO") ch = "TET";
                    if (ch.size() > 3) ch.resize(3);
                    if (!ch.empty()) song.performerChara[pi] = ch;
                    const int cosVal = Integer(get(pk + "pv_costume"), -1);
                    if (cosVal > 0) song.performerCostume[pi] = cosVal;
                    if (pi && get(pk + "type") == "PSEUDO_SAME") {
                        song.performerChara[pi] = song.performerChara[0];
                        song.performerCostume[pi] = song.performerCostume[0];
                    }
                }
            }
            if (const std::string sabiStart = get("sabi.start_time"); !sabiStart.empty())
                song.previewStart = std::max(0.0, std::strtod(sabiStart.c_str(), nullptr));
            if (const std::string sabiPlay = get("sabi.play_time"); !sabiPlay.empty())
            {
                const double dur = std::strtod(sabiPlay.c_str(), nullptr);
                if (dur >= 5.0 && dur <= 120.0) song.previewDuration = dur;
            }
            const char* names[] = { "easy", "normal", "hard", "extreme", "encore" };
            for (int d = 0; d < 5; ++d) {
                const std::string base = std::string("difficulty.") + names[d] + ".";
                const int count = std::clamp(Integer(get(base + "length"), 0), 0, 2);
                for (int edition = 0; edition < count; ++edition) {
                    const std::string key = base + std::to_string(edition) + ".";
                    const int target = d == 3 && Integer(get(key + "edition"), edition) == 1 ? 4 : d;
                    auto& chart = song.charts[target];
                    chart.path = LocalPath(root, get(key + "script_file_name"));
                    chart.enabled = !chart.path.empty();
                    const std::string level = get(key + "level");
                    if (level.rfind("PV_LV_", 0) == 0) {
                        const auto split = level.find('_', 6);
                        if (split != level.npos) {
                            const int whole = Integer(std::string_view(level).substr(6, split - 6));
                            const int half = Integer(std::string_view(level).substr(split + 1));
                            if (whole >= 0 && whole <= 10 && (half == 0 || half == 5) && (whole < 10 || half == 0))
                                chart.rating = whole + half * 0.1f;
                        }
                    }
                    song.styleCharts[target][0] = chart;
                }
            }
            for (const auto& [key, value] : values)
                for (const auto& prefix : { std::string("lyric."), std::string("lyric_en.") })
                    if (key.rfind(prefix, 0) == 0) {
                        const int index = Integer(std::string_view(key).substr(prefix.size()));
                        if (index >= 0 && index < 100000)
                            (prefix == "lyric." ? song.lyrics : song.lyricsEnglish)[index] = value;
                    }
            songs.push_back(std::move(song));
        }
        if (songs.empty()) { error = "No PV records found"; return false; }
        return true;
    }

    void PrioritizeEnglishTitles(std::vector<ModSong>& patches)
    {
        // Metadata is applied in order, so keep dedicated translations last.
        std::stable_partition(patches.begin(), patches.end(), [](const ModSong& s) {
            auto dir = PathFromUtf8(s.romRoot);
            if (ToLowerAscii(PathToUtf8(dir.filename())) == "rom") dir = dir.parent_path();
            const auto name = ToLowerAscii(PathToUtf8(dir.filename()));
            return name != "rom_en_titles" && name != "arcade_en_titles_patch";
        });
    }

    bool LoadModSongPack(const std::string& root, std::vector<ModSong>& songs, std::string& error,
                         const std::vector<std::string>& additionalRoots)
    {
        namespace fs = std::filesystem;
        songs.clear();
        const auto base = PathFromUtf8(root);
        // Support Mega Mix+ unpacked rom_steam (with sibling rom_switch / rom_ps4* / rom layers)
        const auto steamLayers = CollectLayeredSteamRoots(base);
        const bool layered = !steamLayers.empty() && LoadLayeredSteamSongPack(steamLayers, songs);
        // Layered installations can also have metadata-only patches in mods/.
        std::vector<fs::path> allScannedRoots;
        auto addScannedRoot = [&](const fs::path& folder) -> bool {
            std::error_code ec;
            if (!fs::is_directory(folder, ec)) return false;
            for (const auto& ex : allScannedRoots)
                if (fs::equivalent(ex, folder, ec) && !ec) return false;
            allScannedRoots.push_back(folder);
            return true;
        };
        auto readFolder = [&](const fs::path& folder, bool markBase = false)
        {
            if (!addScannedRoot(folder)) return;
            std::error_code ec;
            std::vector<fs::path> databases;
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                const auto name = PathToUtf8(it->path().filename());
                if (it->is_regular_file(ec) && IsPvDbFileName(name))
                    databases.push_back(it->path());
            }
            if (ec || databases.empty()) return;
            std::sort(databases.begin(), databases.end());
            std::string text;
            for (const auto& db : databases) {
                text += IO::File::ReadAllText(PathToUtf8(db));
                text += '\n';
            }
            std::vector<ModSong> parsed;
            std::string parseError;
            if (ParseModPvDatabase(text, PathToUtf8(folder), parsed, parseError))
            {
                if (markBase)
                    for (auto& s : parsed) s.isBaseGamePack = true;
                songs.insert(songs.end(), std::make_move_iterator(parsed.begin()),
                    std::make_move_iterator(parsed.end()));
            }
        };
        std::error_code romError;
        const bool baseIsFullRom = fs::is_regular_file(base / "stage_data.bin", romError) &&
            fs::is_regular_file(base / "pv_db.txt", romError);
        if (!layered) readFolder(base, baseIsFullRom);
        if (ToLowerAscii(PathToUtf8(base.filename())) == "rom")
            readFolder(base.parent_path() / "rom_en_titles" / "rom");
        auto scanSubdirMods = [&](const fs::path& container)
        {
            std::error_code dirEc;
            if (!fs::is_directory(container, dirEc) || dirEc) return;
            std::error_code ec;
            std::vector<fs::path> folders;
            for (fs::directory_iterator it(container, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entryError;
                if (it->is_directory(entryError)) folders.push_back(it->path());
            }
            std::sort(folders.begin(), folders.end());
            std::vector<fs::path> ordered;
            std::string orderText = IO::File::ReadAllText(PathToUtf8(container / "order.txt"));
            if (orderText.empty() && ToLowerAscii(PathToUtf8(container.filename())) == "mods")
                orderText = IO::File::ReadAllText(PathToUtf8(container.parent_path() / "order.txt"));
            std::istringstream order(orderText);
            std::string nameFromOrder;
            while (std::getline(order, nameFromOrder)) {
                if (!nameFromOrder.empty() && nameFromOrder.back() == '\r') nameFromOrder.pop_back();
                const auto found = std::find_if(folders.begin(), folders.end(), [&](const auto& folder) {
                    return PathToUtf8(folder.filename()) == nameFromOrder;
                });
                if (found == folders.end()) continue;
                ordered.push_back(*found);
                folders.erase(found);
            }
            ordered.insert(ordered.end(), folders.begin(), folders.end());
            for (const auto& folder : ordered)
            {
                const auto lowName = ToLowerAscii(PathToUtf8(folder.filename()));
                if (lowName == "mods" || lowName == "2d" || lowName == "script" || lowName == "sound" ||
                    lowName == "movie" || lowName == "assets" || lowName == "config" || lowName == "songs" ||
                    lowName == "auth_3d" || lowName == "objset" || lowName == "rob" || lowName == "ibl" ||
                    lowName == "light_param" || lowName == "message" || lowName == "osage_play_data" ||
                    lowName == "particle" || lowName == "photo_print" || lowName == "printer" ||
                    lowName == "pv_expression" || lowName == "pv_param" || lowName == "ranking" ||
                    lowName == "skin_param" || lowName == "stage_param")
                    continue;
                const auto nestedRom = folder / "rom";
                std::error_code romEc;
                const size_t beforeCount = songs.size();
                readFolder(fs::is_directory(nestedRom, romEc) && !romEc ? nestedRom : folder);
                // Also support 1-level wrapper subdirectories inside mod folders (e.g. mods/PackName/InnerName/rom/)
                if (songs.size() == beforeCount && !(fs::is_directory(nestedRom, romEc) && !romEc))
                {
                    std::error_code subEc;
                    for (fs::directory_iterator sit(folder, subEc), send; !subEc && sit != send; sit.increment(subEc))
                    {
                        if (!sit->is_directory(subEc)) continue;
                        const auto subRom = sit->path() / "rom";
                        std::error_code sRomEc;
                        readFolder(fs::is_directory(subRom, sRomEc) && !sRomEc ? subRom : sit->path());
                    }
                }
            }
        };
        scanSubdirMods(base / "mods");
        if (!layered) scanSubdirMods(base);
        // Merge before applying title patches and resolving shared audio/chart paths.
        for (const auto& extra : additionalRoots) {
            std::vector<ModSong> pack;
            std::string ignored;
            if (LoadModSongPack(extra, pack, ignored))
                songs.insert(songs.end(), std::make_move_iterator(pack.begin()), std::make_move_iterator(pack.end()));
        }

        // Cross-pack resource fallback: if a mod's *_pv_db references audio/chart/movie hosted in another pack,
        // resolve it globally across all mounted mod/ROM roots!
        {
            std::vector<fs::path> globalSearch = allScannedRoots;
            for (const auto& r : GetGlobalModRoots())
            {
                std::error_code ec;
                const auto p = PathFromUtf8(r);
                if (fs::is_directory(p, ec)) globalSearch.push_back(p);
                if (fs::is_directory(p / "rom", ec)) globalSearch.push_back(p / "rom");
            }
            auto resolveCrossPack = [&](const std::string& songRoot, std::string& fieldPath, bool tryVideoExts = false) {
                if (fieldPath.empty()) return;
                std::error_code ec;
                if (fs::is_regular_file(PathFromUtf8(fieldPath), ec)) return;
                const auto rel = fs::relative(PathFromUtf8(fieldPath), PathFromUtf8(songRoot), ec);
                if (ec || rel.empty()) return;
                const std::string relStr = PathToUtf8(rel);
                if (relStr.rfind("..", 0) == 0) return;
                std::string found = FindInLayers(globalSearch, relStr);
                if (found.empty() && tryVideoExts)
                {
                    for (const char* ext : { ".usm", ".mp4", ".wmv" })
                    {
                        auto altRel = rel;
                        altRel.replace_extension(ext);
                        found = FindInLayers(globalSearch, PathToUtf8(altRel));
                        if (!found.empty()) break;
                    }
                }
                if (!found.empty()) fieldPath = found;
            };
            for (auto& s : songs)
            {
                resolveCrossPack(s.romRoot, s.audio);
                resolveCrossPack(s.romRoot, s.movie, true);
                for (auto& alt : s.alternateSongs) resolveCrossPack(s.romRoot, alt.audio);
                for (auto& ch : s.charts) resolveCrossPack(s.romRoot, ch.path);
            }
        }
        // Merge/deduplicate songs that share the exact same pv_id AND point to the same chart file on disk,
        // and apply metadata-only pv_db patch entries (e.g. English title / lyrics patches in mods/ without .dsc files)
        // in an order-independent second pass.
        {
            auto sameExistingFile = [](const std::string& a, const std::string& b) -> bool {
                if (a.empty() || b.empty()) return false;
                if (a == b) return true;
                std::error_code ec;
                return fs::equivalent(PathFromUtf8(a), PathFromUtf8(b), ec) && !ec;
            };
            auto hasExistingChart = [](const ModSong& s) -> bool {
                std::error_code ec;
                for (int d = 0; d < 5; ++d)
                    if (s.charts[d].enabled && !s.charts[d].path.empty() &&
                        fs::is_regular_file(PathFromUtf8(s.charts[d].path), ec))
                        return true;
                return false;
            };
            auto mergeMetadata = [](ModSong& dst, const ModSong& patch) {
                if (!patch.title.empty()) dst.title = patch.title;
                if (!patch.titleEnglish.empty()) dst.titleEnglish = patch.titleEnglish;
                if (!patch.defaultVocalName.empty()) dst.defaultVocalName = patch.defaultVocalName;
                if (!patch.defaultVocalNameEnglish.empty()) dst.defaultVocalNameEnglish = patch.defaultVocalNameEnglish;
                if (!patch.audio.empty() && fs::is_regular_file(PathFromUtf8(patch.audio))) dst.audio = patch.audio;
                if (!patch.movie.empty() && fs::is_regular_file(PathFromUtf8(patch.movie))) dst.movie = patch.movie;
                if (patch.movieOnly) dst.movieOnly = true;
                if (!patch.music.empty()) dst.music = patch.music;
                if (!patch.lyricsAuthor.empty()) dst.lyricsAuthor = patch.lyricsAuthor;
                if (!patch.illustrator.empty()) dst.illustrator = patch.illustrator;
                if (patch.previewStart >= 0.0) dst.previewStart = patch.previewStart;
                if (!patch.lyrics.empty()) dst.lyrics = patch.lyrics;
                if (!patch.lyricsEnglish.empty()) dst.lyricsEnglish = patch.lyricsEnglish;
                if (!patch.alternateSongs.empty()) dst.alternateSongs = patch.alternateSongs;
                for (int d = 0; d < 5; ++d)
                {
                    if (patch.charts[d].enabled && fs::is_regular_file(PathFromUtf8(patch.charts[d].path)))
                    {
                        dst.charts[d].enabled = true;
                        dst.charts[d].path = patch.charts[d].path;
                        if (patch.charts[d].rating >= 0.0f) dst.charts[d].rating = patch.charts[d].rating;
                        dst.styleCharts[d][0] = dst.charts[d];
                    }
                }
            };

            std::vector<ModSong> playable;
            std::vector<ModSong> patches;
            playable.reserve(songs.size());
            for (auto& s : songs)
            {
                if (hasExistingChart(s))
                {
                    auto existing = std::find_if(playable.begin(), playable.end(), [&](const ModSong& prev) {
                        if (prev.id != s.id) return false;
                        if (sameExistingFile(prev.romRoot, s.romRoot)) return true;
                        for (int d = 0; d < 5; ++d)
                        {
                            if (prev.charts[d].enabled && s.charts[d].enabled &&
                                sameExistingFile(prev.charts[d].path, s.charts[d].path))
                                return true;
                        }
                        return false;
                    });
                    if (existing == playable.end())
                        playable.push_back(std::move(s));
                    else
                        mergeMetadata(*existing, s);
                }
                else
                {
                    patches.push_back(std::move(s));
                }
            }
            // Apply metadata-only patches onto every matching playable song (independent of mod folder order).
            PrioritizeEnglishTitles(patches);
            std::vector<ModSong> unmatchedPatches;
            for (auto& patch : patches)
            {
                bool applied = false;
                for (auto& dst : playable)
                {
                    if (dst.id == patch.id)
                    {
                        mergeMetadata(dst, patch);
                        applied = true;
                    }
                }
                // Keep unmatched patches so callers that load multiple mod roots separately (PC/iOS)
                // can apply them to songs loaded from another root.
                if (!applied)
                    unmatchedPatches.push_back(std::move(patch));
            }
            playable.insert(playable.end(),
                std::make_move_iterator(unmatchedPatches.begin()),
                std::make_move_iterator(unmatchedPatches.end()));
            songs = std::move(playable);
        }
        int nextPpdId = 10000000;
        std::set<std::string> seenPpdDirs;
        auto tryScanPpdDir = [&](const fs::path& dir) {
            std::error_code ec;
            if (!fs::is_directory(dir, ec)) return;
            const std::string key = PathToUtf8(dir);
            if (!seenPpdDirs.insert(key).second) return;
            static constexpr const char* kPpdNames[4] = { "easy.ppd", "normal.ppd", "hard.ppd", "extreme.ppd" };
            bool hasAnyPpd = false;
            std::array<std::string, 5> ppdPaths {};
            for (const auto& ent : fs::directory_iterator(dir, ec))
            {
                if (!ent.is_regular_file(ec)) continue;
                std::string fn = PathToUtf8(ent.path().filename());
                std::string low = fn;
                for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                for (int d = 0; d < 4; ++d)
                {
                    if (low == kPpdNames[d])
                    {
                        ppdPaths[d] = PathToUtf8(ent.path());
                        hasAnyPpd = true;
                    }
                }
            }
            if (!hasAnyPpd) return;

            ModSong song {};
            song.id = nextPpdId++;
            song.romRoot = key;
            song.title = PathToUtf8(dir.filename());
            song.titleEnglish = song.title;

            // Parse optional data.ini metadata (title, authorname, thumbtimestart/end)
            double thumbEnd = -1.0;
            for (const auto& ent : fs::directory_iterator(dir, ec))
            {
                if (!ent.is_regular_file(ec)) continue;
                std::string low = PathToUtf8(ent.path().filename());
                for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                if (low == "data.ini")
                {
                    std::istringstream ini(IO::File::ReadAllText(PathToUtf8(ent.path())));
                    std::string line;
                    while (std::getline(ini, line))
                    {
                        if (line.rfind("\xEF\xBB\xBF", 0) == 0) line.erase(0, 3);
                        line = Trim(line);
                        const auto eq = line.find('=');
                        if (eq == std::string::npos) continue;
                        std::string k = Trim(std::string_view(line).substr(0, eq));
                        for (char& c : k) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        const std::string v = Trim(std::string_view(line).substr(eq + 1));
                        if (k == "thumbtimestart" && !v.empty()) song.previewStart = std::max(0.0, std::strtod(v.c_str(), nullptr));
                        else if (k == "thumbtimeend" && !v.empty()) thumbEnd = std::max(0.0, std::strtod(v.c_str(), nullptr));
                        else if (k == "title" && !v.empty()) { song.title = v; song.titleEnglish = v; }
                        else if (k == "authorname" && !v.empty()) song.music = v;
                    }
                }
                else if (low.size() > 4)
                {
                    const auto ext = low.substr(low.size() - 4);
                    if (ext == ".ogg" || ext == ".wav" || ext == ".mp3")
                    {
                        if (song.audio.empty() || ext == ".ogg") song.audio = PathToUtf8(ent.path());
                    }
                    else if (ext == ".mp4" || ext == ".mkv" || ext == ".avi" || ext == ".wmv")
                    {
                        if (song.movie.empty() || ext == ".mp4") song.movie = PathToUtf8(ent.path());
                    }
                }
            }
            if (song.previewStart >= 0.0 && thumbEnd > song.previewStart + 1.0)
                song.previewDuration = thumbEnd - song.previewStart;
            // Fallback: if PPD folder only ships movie.mp4 (with embedded audio), use it as audio too
            if (song.audio.empty() && !song.movie.empty()) song.audio = song.movie;
            if (song.audio.empty()) return;

            for (int d = 0; d < 4; ++d)
            {
                if (ppdPaths[d].empty()) continue;
                song.charts[d].enabled = true;
                song.charts[d].path = ppdPaths[d];
                song.charts[d].rating = (d == 0) ? 4.0f : (d == 1) ? 6.0f : (d == 2) ? 7.5f : 9.0f;
                song.styleCharts[d][0] = song.charts[d];
            }
            songs.push_back(std::move(song));
        };
        auto scanPpdTree = [&](const fs::path& parent) {
            std::error_code ec;
            if (!fs::is_directory(parent, ec)) return;
            tryScanPpdDir(parent);
            for (const auto& entry : fs::directory_iterator(parent, ec))
            {
                if (!entry.is_directory(ec)) continue;
                tryScanPpdDir(entry.path());
                for (const auto& sub : fs::directory_iterator(entry.path(), ec))
                    if (sub.is_directory(ec)) tryScanPpdDir(sub.path());
            }
        };
        scanPpdTree(base / "mods");
        scanPpdTree(base);

        if (songs.empty()) { error = "No PV records found in rom or rom/mods/*"; return false; }
        return true;
    }

    void ApplyNewClassicsDbToSongs(std::vector<ModSong>& songs, const std::vector<std::string>& roots)
    {
        namespace fs = std::filesystem;
        std::error_code ec;

        // 1. Ensure styleCharts mirrors charts[d], auto-detecting standalone NC/F2nd DSC files
        //    via fast 4-byte magic check (only parses files whose signature is NC or PVSC).
        for (auto& song : songs)
        {
            for (int d = 0; d < 5; ++d)
            {
                const auto& ch = song.charts[d];
                if (!ch.enabled || ch.path.empty()) continue;
                if (!fs::is_regular_file(PathFromUtf8(ch.path), ec)) continue;
                int detectedStyle = 0;
                {
                    std::ifstream in(PathFromUtf8(ch.path), std::ios::binary);
                    u8 hdr[4] {};
                    if (in.read(reinterpret_cast<char*>(hdr), 4))
                    {
                        const u32 magic = u32(hdr[0]) | (u32(hdr[1]) << 8) | (u32(hdr[2]) << 16) | (u32(hdr[3]) << 24);
                        if (magic == static_cast<u32>(PVScriptVersion::NC) ||
                            magic == static_cast<u32>(PVScriptVersion::F2))
                        {
                            Chart parsed;
                            std::string err;
                            if (LoadFile(ch.path, parsed, err))
                                detectedStyle = std::clamp(static_cast<int>(DetectChartStyle(parsed)), 0, 2);
                        }
                    }
                }
                if (detectedStyle != 0)
                {
                    song.styleCharts[d][0] = {};
                    song.styleCharts[d][detectedStyle] = ch;
                }
                else if (!song.styleCharts[d][0].enabled)
                {
                    song.styleCharts[d][0] = ch;
                }
            }
        }

        // 2. Overlay all mounted New Classics nc_db.toml entries (ARCADE / CONSOLE / MIXED)
        const auto ncDb = LoadNewClassicsDb(roots);
        if (ncDb.empty()) return;

        for (auto& song : songs)
        {
            const auto it = ncDb.find(song.id);
            if (it == ncDb.end()) continue;
            const auto& nc = it->second;
            song.ncStarSe = nc.starSeName;
            song.ncDoubleSe = nc.doubleSeName;
            song.ncLongSe = nc.longSeName;

            std::string fallbackBase;
            for (int fd : { 3, 2, 4, 1, 0 })
            {
                if (song.charts[fd].enabled && !song.charts[fd].path.empty())
                {
                    fallbackBase = song.charts[fd].path;
                    break;
                }
            }

            for (int d = 0; d < 5; ++d)
            {
                const std::string baseScript = (song.charts[d].enabled && !song.charts[d].path.empty())
                    ? song.charts[d].path : fallbackBase;
                for (int st = 0; st < 3; ++st)
                {
                    const auto& entry = nc.charts[d][st];
                    if (!entry.enabled) continue;
                    if (!entry.scriptPath.empty())
                    {
                        ModChart mc {};
                        mc.path = entry.scriptPath;
                        mc.basePvScriptPath = baseScript;
                        mc.rating = entry.rating >= 0.0f ? entry.rating : song.charts[d].rating;
                        mc.enabled = true;
                        song.styleCharts[d][st] = std::move(mc);
                    }
                    else if (song.charts[d].enabled && !song.charts[d].path.empty())
                    {
                        // "(NULL)" in nc_db.toml assigns the base song chart to this style
                        ModChart mc = song.charts[d];
                        if (entry.rating >= 0.0f) mc.rating = entry.rating;
                        song.styleCharts[d][st] = std::move(mc);
                    }
                }
            }
        }
    }

    std::unique_ptr<Graphics::SprSet> LoadModSongArtwork(const std::string& root, int pvId)
    {
        namespace fs = std::filesystem;
        char stem[64];
        std::snprintf(stem, sizeof(stem), "spr_sel_pv%03d", pvId);
        std::vector<fs::path> twoDDirs;
        auto add2D = [&](const fs::path& d) {
            std::error_code ec;
            if (!fs::is_directory(d, ec)) return;
            for (const auto& ex : twoDDirs)
                if (fs::equivalent(ex, d, ec)) return;
            twoDDirs.push_back(d);
        };
        if (!root.empty())
        {
            const fs::path rootPath = PathFromUtf8(root);
            add2D(rootPath / "2d");
            add2D(rootPath / "rom" / "2d");
            // If this is a Mega Mix+ rom_steam pack, also probe sibling rom_switch/rom/2d & localized 2d dirs
            fs::path container = rootPath.parent_path();
            if (PathToUtf8(rootPath.filename()) == "rom")
                container = container.parent_path();
            if (fs::exists(rootPath / "pv_db_switch.txt")) {
                add2D(container / "rom_steam_en" / "rom" / "2d");
                add2D(container / "rom_switch_en" / "rom" / "2d");
                add2D(container / "rom_switch" / "rom" / "2d");
                add2D(container / "rom_ps4" / "rom" / "2d");
                add2D(container / "rom" / "2d");
            }
        }
        // Global cross-pack artwork lookup: any PV can use spr_sel_pv<id>.farc from any mounted pack!
        for (const auto& gRoot : GetGlobalModRoots())
        {
            if (gRoot.empty()) continue;
            const fs::path gp = PathFromUtf8(gRoot);
            add2D(gp / "2d");
            add2D(gp / "rom" / "2d");
        }

        fs::path base;
        std::string archive;
        const std::string targetFarcLower = ToLowerAscii(std::string(stem) + ".farc");
        for (const auto& candDir : twoDDirs)
        {
            const auto candArch = PathToUtf8(candDir / (std::string(stem) + ".farc"));
            if (IO::File::Exists(candArch))
            {
                base = candDir;
                archive = candArch;
                break;
            }
            // Case-insensitive fallback for Linux/Android filesystems
            std::error_code dirEc;
            for (fs::directory_iterator dit(candDir, dirEc), dend; !dirEc && dit != dend; dit.increment(dirEc))
            {
                if (!dit->is_regular_file(dirEc)) continue;
                if (ToLowerAscii(PathToUtf8(dit->path().filename())) == targetFarcLower)
                {
                    base = candDir;
                    archive = PathToUtf8(dit->path());
                    break;
                }
            }
            if (!archive.empty()) break;
        }
        if (archive.empty()) return nullptr;
        auto sprites = IO::File::Load<Graphics::SprSet>(archive + "<" + stem + ".bin>");
        if (!sprites)
        {
            if (auto farc = IO::FArc::Open(archive))
            {
                for (const auto& e : farc->GetEntries())
                {
                    if (!EndsWith(ToLowerAscii(e.Name), ".bin")) continue;
                    auto buf = e.ReadArray();
                    if (!buf || e.OriginalSize == 0) continue;
                    IO::MemoryStream ms;
                    ms.FromBuffer(e.OriginalSize, [&](void* dst, size_t sz) { std::memcpy(dst, buf.get(), sz); });
                    IO::StreamReader r(ms);
                    auto spr = std::make_unique<Graphics::SprSet>();
                    if (spr->Read(r) == IO::StreamResult::Success) { sprites = std::move(spr); break; }
                }
            }
        }
        if (!sprites) return nullptr;
        static std::mutex s_sprDbCacheMutex;
        static std::unordered_map<std::string, std::vector<fs::path>> s_dirSprDbListCache;
        static std::unordered_map<std::string, std::shared_ptr<Database::SprDB>> s_sprDbCache;

        std::vector<std::filesystem::path> paths;
        auto collectSprDbs = [&](const fs::path& dir) {
            const std::string dirKey = PathToUtf8(dir);
            std::vector<fs::path> cached;
            {
                std::lock_guard<std::mutex> lock(s_sprDbCacheMutex);
                if (auto it = s_dirSprDbListCache.find(dirKey); it != s_dirSprDbListCache.end())
                {
                    paths.insert(paths.end(), it->second.begin(), it->second.end());
                    return;
                }
            }
            std::error_code dec;
            for (fs::directory_iterator it(dir, dec), end; !dec && it != end; it.increment(dec)) {
                if (!it->is_regular_file(dec)) continue;
                const std::string low = ToLowerAscii(PathToUtf8(it->path().filename()));
                if (low == "spr_db.bin" || (low.find("_spr_db") != std::string::npos && EndsWith(low, ".bin")))
                    cached.push_back(it->path());
            }
            paths.insert(paths.end(), cached.begin(), cached.end());
            std::lock_guard<std::mutex> lock(s_sprDbCacheMutex);
            s_dirSprDbListCache.emplace(dirKey, std::move(cached));
        };
        collectSprDbs(base);
        for (const auto& d : twoDDirs)
            if (d != base) collectSprDbs(d);
        std::sort(paths.begin(), paths.end());
        paths.erase(std::unique(paths.begin(), paths.end()), paths.end());
        auto eqIgnoreCase = [](std::string_view a, std::string_view b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            return true;
        };
        const std::string targetBin = std::string(stem) + ".bin";
        for (const auto& path : paths) {
            const std::string pathKey = PathToUtf8(path);
            std::shared_ptr<Database::SprDB> db;
            {
                std::lock_guard<std::mutex> lock(s_sprDbCacheMutex);
                if (auto it = s_sprDbCache.find(pathKey); it != s_sprDbCache.end())
                    db = it->second;
            }
            if (!db)
            {
                auto loaded = IO::File::Load<Database::SprDB>(pathKey);
                db = std::shared_ptr<Database::SprDB>(std::move(loaded));
                std::lock_guard<std::mutex> lock(s_sprDbCacheMutex);
                s_sprDbCache[pathKey] = db;
            }
            if (!db) continue;
            for (const auto& entry : db->Entries)
                if (eqIgnoreCase(entry.FileName, targetBin)) {
                    // Some mod archives contain extra IMAGE sprites or a
                    // malformed duplicate index. Apply valid DB indices only.
                    bool valid = true;
                    for (const auto& s : entry.SprEntries) {
                        if (s.Index < 0 || static_cast<size_t>(s.Index) >= sprites->Sprites.size()) {
                            valid = false; break;
                        }
                    }
                    if (!valid) continue;
                    // ApplyDBNames silently rejects partial DBs. Explicit
                    // indices remain authoritative; extras retain their names.
                    const std::string prefix = entry.Name + "_";
                    std::vector<bool> renamed(sprites->Sprites.size(), false);
                    for (const auto& s : entry.SprEntries)
                        if (s.Index >= 0 && static_cast<size_t>(s.Index) < renamed.size() && !renamed[s.Index]) {
                            sprites->Sprites[s.Index].Name = s.Name.rfind(prefix, 0) == 0 ? s.Name.substr(prefix.size()) : s.Name;
                            renamed[s.Index] = true;
                        }
                }
        }
        // A number of mod FARCs are copied from another PV and their DB
        // contains no entry for the new archive. Retain the sprite's role,
        // but use the PV ID from the authoritative song database.
        const std::string pvSuffix = stem + 10;
        for (const char* role : { "SONG_BG", "SONG_JK", "SONG_LOGO" }) {
            const std::string expected = std::string(role) + pvSuffix;
            const std::string roleLower = ToLowerAscii(role);
            if (std::any_of(sprites->Sprites.begin(), sprites->Sprites.end(),
                [&](const auto& s) { return eqIgnoreCase(s.Name, expected); })) {
                for (auto& s : sprites->Sprites)
                    if (eqIgnoreCase(s.Name, expected)) { s.Name = expected; break; }
                continue;
            }
            for (auto& s : sprites->Sprites) {
                const std::string lowName = ToLowerAscii(s.Name);
                const auto at = lowName.rfind(roleLower);
                if (at == std::string::npos) continue;
                auto suffix = lowName.substr(at + roleLower.size());
                if (!suffix.empty() && suffix.front() == '_') suffix.erase(0, 1);
                if (!suffix.empty() && !std::all_of(suffix.begin(), suffix.end(),
                    [](unsigned char ch) { return ch >= '0' && ch <= '9'; })) continue;
                s.Name = expected;
                break;
            }
        }
        // Final fallback for mod FARCs missing spr_db.bin: classify unnamed/generic
        // sprites cleanly by pixel aspect ratio so BG and JK are NEVER swapped!
        const std::string expBg = "SONG_BG" + pvSuffix;
        const std::string expJk = "SONG_JK" + pvSuffix;
        const std::string expLogo = "SONG_LOGO" + pvSuffix;
        auto hasRole = [&](const std::string& nm) {
            return std::any_of(sprites->Sprites.begin(), sprites->Sprites.end(),
                [&](const auto& s) { return s.Name == nm; });
        };
        if (!hasRole(expBg)) {
            Graphics::Spr* bestBg = nullptr;
            float bestArea = 0.0f;
            for (auto& s : sprites->Sprites) {
                if (s.Name == expJk || s.Name == expLogo) continue;
                const vec2 sz = s.GetSize();
                if (sz.x >= 800.0f && sz.y >= 400.0f && sz.x > sz.y * 1.25f) {
                    const float area = sz.x * sz.y;
                    if (area > bestArea) { bestArea = area; bestBg = &s; }
                }
            }
            if (bestBg) bestBg->Name = expBg;
        }
        if (!hasRole(expJk)) {
            Graphics::Spr* bestJk = nullptr;
            float bestScore = -1.0f;
            for (auto& s : sprites->Sprites) {
                if (s.Name == expBg || s.Name == expLogo) continue;
                const vec2 sz = s.GetSize();
                const float maxD = std::max(sz.x, sz.y);
                const float minD = std::min(sz.x, sz.y);
                if (minD >= 180.0f && (minD / std::max(1.0f, maxD)) >= 0.78f) {
                    const float sc = sz.x * sz.y;
                    if (sc > bestScore) { bestScore = sc; bestJk = &s; }
                }
            }
            if (bestJk) bestJk->Name = expJk;
        }
        return sprites;
    }
}
