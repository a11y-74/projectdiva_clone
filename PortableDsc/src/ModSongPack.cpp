#include "ModSongPack.h"
#include "IO/File.h"
#include "PortablePath.h"
#include "Database/SprDB.h"
#include "Graphics/Auth2D/SprSet.h"
#include <algorithm>
#include <charconv>
#include <filesystem>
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
        const auto base = PathFromUtf8(root);
        readFolder(base);
        auto scanSubdirMods = [&](const fs::path& container)
        {
            std::error_code dirEc;
            if (!fs::is_directory(container, dirEc) || dirEc) return;
            std::error_code ec;
            for (fs::directory_iterator it(container, ec), end; !ec && it != end; it.increment(ec))
            {
                std::error_code entryEc;
                if (!it->is_directory(entryEc) || entryEc) continue;
                const auto name = PathToUtf8(it->path().filename());
                if (name == "mods" || name == "2d" || name == "script" || name == "sound" ||
                    name == "movie" || name == "Assets" || name == "config" || name == "songs")
                    continue;
                const auto nestedRom = it->path() / "rom";
                std::error_code romEc;
                readFolder(fs::is_directory(nestedRom, romEc) && !romEc ? nestedRom : it->path());
            }
        };
        scanSubdirMods(base / "mods");
        scanSubdirMods(base);
        if (songs.empty()) { error = "No PV records found in rom or rom/mods/*"; return false; }
        return true;
    }

    std::unique_ptr<Graphics::SprSet> LoadModSongArtwork(const std::string& root, int pvId)
    {
        char stem[64];
        std::snprintf(stem, sizeof(stem), "spr_sel_pv%03d", pvId);
        const auto base = PathFromUtf8(root) / "2d";
        const auto archive = PathToUtf8(base / (std::string(stem) + ".farc"));
        if (!IO::File::Exists(archive)) return nullptr;
        auto sprites = IO::File::Load<Graphics::SprSet>(archive + "<" + stem + ".bin>");
        if (!sprites) return nullptr;
        std::error_code ec;
        std::vector<std::filesystem::path> paths;
        for (std::filesystem::directory_iterator it(base, ec), end; !ec && it != end; it.increment(ec)) {
            const auto name = PathToUtf8(it->path().filename());
            if (name.size() >= 11 && name.compare(name.size() - 11, 11, "_spr_db.bin") == 0)
                paths.push_back(it->path());
        }
        std::sort(paths.begin(), paths.end());
        for (const auto& path : paths) {
            auto db = IO::File::Load<Database::SprDB>(PathToUtf8(path));
            if (!db) continue;
            for (const auto& entry : db->Entries)
                if (entry.FileName == std::string(stem) + ".bin") {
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
        for (const char* role : { "SONG_BG", "SONG_JK", "SONG_LOGO" }) {
            const std::string expected = std::string(role) + (stem + 10);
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
        return sprites;
    }
}
