#include "ModSongPack.h"
#include "IO/File.h"
#include "PortablePath.h"
#include "Database/SprDB.h"
#include "Database/Game/GmPvListDB.h"
#include "Graphics/Auth2D/SprSet.h"
#include <algorithm>
#include <charconv>
#include <cstdio>
#include <filesystem>
#include <set>
#include <sstream>

namespace Comfy::PortableDsc
{
    namespace
    {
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
                if (fs::is_regular_file(cand, ec))
                    return PathToUtf8(cand);
            }
            return {};
        }

        bool LoadLayeredSteamSongPack(const std::vector<std::filesystem::path>& layers, std::vector<ModSong>& songs)
        {
            namespace fs = std::filesystem;
            if (layers.empty()) return false;
            std::error_code ec;
            const std::string primaryRoot = PathToUtf8(layers.front());

            // 1. Parse pv_db.txt (metadata, lyrics, sabi, ratings, alt songs) from any layer that has it
            std::map<int, ModSong> byId;
            for (auto it = layers.rbegin(); it != layers.rend(); ++it)
            {
                for (const char* dbName : { "pv_db.txt", "mod_pv_db.txt" })
                {
                    const auto dbPath = *it / dbName;
                    if (!fs::is_regular_file(dbPath, ec)) continue;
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
                    if (id < 0 || id > 9999) continue;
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
                    if (id >= 0 && id <= 9999)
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

                // Resolve movie fallback (.mp4 or .usm) across layers
                if (song.movie.empty() || !fs::is_regular_file(PathFromUtf8(song.movie), ec))
                {
                    char movMp4[64], movUsm[64];
                    std::snprintf(movMp4, sizeof(movMp4), "movie/pv_%03d.mp4", id);
                    std::snprintf(movUsm, sizeof(movUsm), "movie/pv_%03d.usm", id);
                    std::string foundMov = FindInLayers(layers, movMp4);
                    if (foundMov.empty()) foundMov = FindInLayers(layers, movUsm);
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
                }
                if (anyChart)
                    songs.push_back(std::move(song));
            }
            return !songs.empty();
        }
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
            if (id < 0 || id > 9999) continue;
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
            song.movie = LocalPath(root, get("movie_file_name"));
            // MegaMix+ PVDBs often name an MP4 while the actual movie is a
            // CRI USM. Prefer the actual file; Android prepares it as WebM.
            if (!song.movie.empty() && !std::filesystem::is_regular_file(PathFromUtf8(song.movie)))
            {
                auto alternative = PathFromUtf8(song.movie);
                alternative.replace_extension(".usm");
                if (std::filesystem::is_regular_file(alternative))
                    song.movie = PathToUtf8(alternative);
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

    bool LoadModSongPack(const std::string& root, std::vector<ModSong>& songs, std::string& error)
    {
        namespace fs = std::filesystem;
        songs.clear();
        const auto base = PathFromUtf8(root);
        // Support Mega Mix+ unpacked rom_steam (with sibling rom_switch / rom_ps4* / rom layers)
        if (const auto steamLayers = CollectLayeredSteamRoots(base); !steamLayers.empty())
        {
            if (LoadLayeredSteamSongPack(steamLayers, songs))
                return true;
        }
        auto readFolder = [&](const fs::path& folder)
        {
            std::error_code ec;
            std::vector<fs::path> databases;
            for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                const auto name = PathToUtf8(it->path().filename());
                if (it->is_regular_file(ec) && (name == "pv_db.txt" || (name.size() >= 10 &&
                    name.compare(name.size() - 10, 10, "_pv_db.txt") == 0)))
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
                songs.insert(songs.end(), std::make_move_iterator(parsed.begin()),
                    std::make_move_iterator(parsed.end()));
        };
        readFolder(base);
        std::error_code romError;
        if (fs::is_regular_file(base / "stage_data.bin",romError) && fs::is_regular_file(base / "pv_db.txt",romError)) {
            for (auto& song : songs) song.isBaseGamePack = true;
            if (songs.empty()) error = "No arcade PV records";
            return !songs.empty();
        }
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
            std::istringstream order(IO::File::ReadAllText(PathToUtf8(container / "order.txt")));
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
                const auto name = PathToUtf8(folder.filename());
                if (name == "mods" || name == "2d" || name == "script" || name == "sound" ||
                    name == "movie" || name == "Assets" || name == "config" || name == "songs")
                    continue;
                const auto nestedRom = folder / "rom";
                std::error_code romEc;
                readFolder(fs::is_directory(nestedRom, romEc) && !romEc ? nestedRom : folder);
            }
        };
        scanSubdirMods(base / "mods");
        scanSubdirMods(base);

        // Scan PPD song folders (containing easy/normal/hard/extreme.ppd + data.ini + audio/movie)
        int nextPpdId = 9000;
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

    std::unique_ptr<Graphics::SprSet> LoadModSongArtwork(const std::string& root, int pvId)
    {
        namespace fs = std::filesystem;
        char stem[64];
        std::snprintf(stem, sizeof(stem), "spr_sel_pv%03d", pvId);
        std::vector<fs::path> twoDDirs;
        auto add2D = [&](const fs::path& d) {
            std::error_code ec;
            if (fs::is_directory(d, ec)) twoDDirs.push_back(d);
        };
        const fs::path rootPath = PathFromUtf8(root);
        add2D(rootPath / "2d");
        add2D(rootPath / "rom" / "2d");
        // If this is a Mega Mix+ rom_steam pack, also probe sibling rom_switch/rom/2d (247 song jackets!) & localized 2d dirs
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

        fs::path base;
        std::string archive;
        for (const auto& candDir : twoDDirs)
        {
            const auto candArch = PathToUtf8(candDir / (std::string(stem) + ".farc"));
            if (IO::File::Exists(candArch))
            {
                base = candDir;
                archive = candArch;
                break;
            }
        }
        if (archive.empty()) return nullptr;
        auto sprites = IO::File::Load<Graphics::SprSet>(archive + "<" + stem + ".bin>");
        if (!sprites) return nullptr;
        std::error_code ec;
        std::vector<std::filesystem::path> paths;
        for (std::filesystem::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = PathToUtf8(it->path().filename());
            if (name == "spr_db.bin" || (name.size() >= 11 && name.compare(name.size() - 11, 11, "_spr_db.bin") == 0))
                paths.push_back(it->path());
        }
        std::sort(paths.begin(), paths.end());
        auto eqIgnoreCase = [](std::string_view a, std::string_view b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i)
                if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
                    return false;
            return true;
        };
        const std::string targetBin = std::string(stem) + ".bin";
        for (const auto& path : paths) {
            auto db = IO::File::Load<Database::SprDB>(PathToUtf8(path));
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
            if (std::any_of(sprites->Sprites.begin(), sprites->Sprites.end(),
                [&](const auto& s) { return s.Name == expected; })) continue;
            for (auto& s : sprites->Sprites) {
                const auto at = s.Name.rfind(role);
                if (at == std::string::npos) continue;
                const auto suffix = s.Name.substr(at + std::string(role).size());
                if (suffix.empty() || !std::all_of(suffix.begin(), suffix.end(),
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
