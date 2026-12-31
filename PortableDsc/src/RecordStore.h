#pragma once
#include "PlaySession.h"
#include "PortablePath.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <tuple>
#include <unordered_set>
#include <utility>

namespace Comfy::PortableDsc
{
    // Strip ephemeral iOS container UUIDs (/.../Documents/...) and Android app storage
    // prefixes (/.../files/...) so favorites, records, and song-specific modules NEVER
    // reset across app restarts, IPA updates, or reinstalls!
    // STRICTLY IDEMPOTENT: NormalizePersistenceRoot(NormalizePersistenceRoot(x)) == NormalizePersistenceRoot(x).
    inline std::string NormalizePersistenceRoot(std::string_view raw)
    {
        std::string s(raw);
        std::replace(s.begin(), s.end(), '\\', '/');
        while (!s.empty() && s.back() == '/') s.pop_back();
        if (s.empty()) return {};
        for (char& c : s)
            if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');

        // 1. Prefer canonical "mods/<pack>/..." anchor regardless of container prefix
        if (s.rfind("mods/", 0) == 0)
            return s;
        if (const auto mpos = s.rfind("/mods/"); mpos != std::string::npos)
            return s.substr(mpos + 1); // keep "mods/<pack>..."

        // 2. Strip ephemeral mobile app container prefixes
        for (const char* marker : { "/documents/", "/files/" })
        {
            const auto pos = s.rfind(marker);
            if (pos != std::string::npos)
            {
                std::string tail = s.substr(pos + std::strlen(marker));
                if (tail.rfind("mods/", 0) == 0) return tail;
                return tail;
            }
        }
        if (s.size() >= 10 && s.compare(s.size() - 10, 10, "/documents") == 0)
            return {};
        if (s.size() >= 6 && s.compare(s.size() - 6, 6, "/files") == 0)
            return {};

        // 3. Only trim to last 2 segments for absolute paths (starts with '/' or drive 'c:');
        // NEVER truncate an already-relative normalized key on reload!
        const bool isAbsolute = (!s.empty() && s.front() == '/') || (s.size() >= 2 && s[1] == ':');
        if (isAbsolute)
        {
            const auto slash1 = s.rfind('/');
            if (slash1 != std::string::npos && slash1 > 0)
            {
                const auto slash2 = s.rfind('/', slash1 - 1);
                if (slash2 != std::string::npos)
                    return s.substr(slash2 + 1);
            }
        }
        return s;
    }

    inline std::string LegacyLastTwoSegments(std::string_view norm)
    {
        const auto s1 = norm.rfind('/');
        if (s1 == std::string_view::npos || s1 == 0) return {};
        const auto s2 = norm.rfind('/', s1 - 1);
        if (s2 == std::string_view::npos) return {};
        return std::string(norm.substr(s2 + 1));
    }

    inline bool WriteFileAtomic(const std::string& path, const std::string& content)
    {
        if (path.empty()) return false;
        std::error_code ec;
        const auto target = PathFromUtf8(path);
        if (target.has_parent_path())
            std::filesystem::create_directories(target.parent_path(), ec);
        const auto tmp = PathFromUtf8(path + ".tmp");
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            if (out)
            {
                out.write(content.data(), static_cast<std::streamsize>(content.size()));
                out.flush();
                if (out.good())
                {
                    out.close();
                    std::filesystem::rename(tmp, target, ec);
                    if (!ec) return true;
                    ec.clear();
                    std::filesystem::remove(target, ec);
                    ec.clear();
                    std::filesystem::rename(tmp, target, ec);
                    if (!ec) return true;
                }
            }
        }
        std::ofstream direct(target, std::ios::binary | std::ios::trunc);
        if (!direct) return false;
        direct.write(content.data(), static_cast<std::streamsize>(content.size()));
        direct.flush();
        return direct.good();
    }

    // Clear rank indices matching nswgam_songselector_clear_icon frames:
    // 0 = unplayed, 1 = Not Clear (5..10), 2 = Standard (10..15),
    // 3 = Great (15..20), 4 = Excellent (20..25), 5 = Perfect (25..30).
    struct SongRecord
    {
        i64 bestScore = 0;
        double bestPercent = 0.0;
        i32 clearRank = 0;
    };

    inline i32 ComputeClearRank(const PlayScore& sc, bool cleared)
    {
        if (sc.failed || !cleared)
            return 1;
        if (sc.coolCount + sc.fineCount > 0 &&
            sc.safeCount == 0 && sc.sadCount == 0 && sc.worstCount == 0 && sc.wrongCount == 0)
            return 5;
        if (sc.completionPercent >= sc.excellentBorderPercent)
            return 4;
        if (sc.completionPercent >= sc.greatBorderPercent)
            return 3;
        if (sc.completionPercent >= sc.clearBorderPercent)
            return 2;
        return 1;
    }

    class RecordStore
    {
    public:
        RecordStore() = default;
        explicit RecordStore(std::string filePath) { SetPath(std::move(filePath)); }

        void SetPath(std::string filePath)
        {
            path = std::move(filePath);
            Load();
        }

        void Load()
        {
            records.clear();
            if (path.empty()) return;
            std::ifstream in(PathFromUtf8(path), std::ios::binary);
            if (!in) return;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                std::istringstream ss(line);
                std::string f0, f1, f2, f3, f4, f5;
                if (!std::getline(ss, f0, '\t') || !std::getline(ss, f1, '\t') ||
                    !std::getline(ss, f2, '\t') || !std::getline(ss, f3, '\t') ||
                    !std::getline(ss, f4, '\t'))
                    continue;
                std::getline(ss, f5);
                const i32 pvId = std::atoi(f0.c_str());
                const i32 diff = std::atoi(f1.c_str());
                const i64 score = std::atoll(f2.c_str());
                const double pct = std::atof(f3.c_str());
                const i32 rank = std::atoi(f4.c_str());
                if (pvId >= 0)
                {
                    const std::string norm = NormalizePersistenceRoot(f5);
                    auto& dst = records[{ pvId, diff, norm }];
                    if (score > dst.bestScore) dst.bestScore = score;
                    if (pct > dst.bestPercent) dst.bestPercent = pct;
                    if (std::clamp(rank, 0, 5) > dst.clearRank) dst.clearRank = std::clamp(rank, 0, 5);
                }
            }
        }

        void Save() const
        {
            if (path.empty()) return;
            std::ostringstream out;
            out << "# pvId\tdifficulty\tbestScore\tbestPercent\tclearRank\tartworkRoot\n";
            for (const auto& [key, rec] : records)
            {
                char buf[128] = {};
                std::snprintf(buf, sizeof(buf), "%d\t%d\t%lld\t%.2f\t%d",
                    std::get<0>(key), std::get<1>(key), static_cast<long long>(rec.bestScore), rec.bestPercent, rec.clearRank);
                out << buf;
                if (!std::get<2>(key).empty())
                    out << '\t' << std::get<2>(key);
                out << '\n';
            }
            WriteFileAtomic(path, out.str());
        }

        bool RecordResult(i32 pvId, i32 difficulty, const PlayScore& sc, bool cleared, std::string_view artworkRoot = {})
        {
            if (pvId < 0) return false;
            const i32 rank = ComputeClearRank(sc, cleared);
            auto& rec = records[{ pvId, difficulty, NormalizePersistenceRoot(artworkRoot) }];
            bool improved = false;
            if (sc.totalScore > rec.bestScore) { rec.bestScore = sc.totalScore; improved = true; }
            if (sc.completionPercent > rec.bestPercent) { rec.bestPercent = sc.completionPercent; improved = true; }
            if (rank > rec.clearRank) { rec.clearRank = rank; improved = true; }
            if (rec.clearRank == 0) { rec.clearRank = rank; improved = true; }
            Save();
            return improved;
        }

        const SongRecord* Find(i32 pvId, i32 difficulty, std::string_view artworkRoot = {}) const
        {
            const std::string norm = NormalizePersistenceRoot(artworkRoot);
            const auto it = records.find({ pvId, difficulty, norm });
            if (it != records.end()) return &it->second;
            if (!norm.empty())
            {
                const auto legacy = records.find({ pvId, difficulty, std::string() });
                if (legacy != records.end()) return &legacy->second;
            }
            return nullptr;
        }

    private:
        std::string path;
        std::map<std::tuple<i32, i32, std::string>, SongRecord> records;
    };

    class FavoriteStore
    {
    public:
        FavoriteStore() = default;
        explicit FavoriteStore(std::string filePath) { SetPath(std::move(filePath)); }

        static std::string Key(i32 pvId, std::string_view artworkRoot)
        {
            return std::to_string(pvId) + "|" + NormalizePersistenceRoot(artworkRoot);
        }

        static std::string KeyForChart(std::string_view chartPath)
        {
            return "chart:" + NormalizePersistenceRoot(chartPath);
        }

        void SetPath(std::string filePath)
        {
            path = std::move(filePath);
            Load();
        }

        void Load()
        {
            keys.clear();
            if (path.empty()) return;
            std::ifstream in(PathFromUtf8(path), std::ios::binary);
            if (!in) return;
            std::string line;
            while (std::getline(in, line))
            {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty()) continue;
                // Migrate legacy iOS ("pv:123|/var/mobile/.../Documents/...") and Android absolute keys!
                if (line.rfind("pv:", 0) == 0)
                {
                    const auto bar = line.find('|', 3);
                    const i32 pvId = std::atoi(line.substr(3, bar == std::string::npos ? std::string::npos : bar - 3).c_str());
                    const std::string_view root = (bar != std::string::npos) ? std::string_view(line).substr(bar + 1) : std::string_view();
                    if (pvId >= 0) keys.insert(Key(pvId, root));
                }
                else if (line.rfind("chart:", 0) == 0)
                {
                    keys.insert(KeyForChart(std::string_view(line).substr(6)));
                }
                else
                {
                    const auto bar = line.find('|');
                    if (bar != std::string::npos)
                    {
                        const i32 pvId = std::atoi(line.substr(0, bar).c_str());
                        keys.insert(Key(pvId, std::string_view(line).substr(bar + 1)));
                    }
                    else
                    {
                        keys.insert(line);
                    }
                }
            }
        }

        void Save() const
        {
            if (path.empty()) return;
            std::ostringstream out;
            for (const auto& k : keys) out << k << '\n';
            WriteFileAtomic(path, out.str());
        }

        bool Contains(i32 pvId, std::string_view artworkRoot, std::string_view chartPath = {}) const
        {
            if (pvId >= 0)
            {
                const std::string norm = NormalizePersistenceRoot(artworkRoot);
                const std::string prefix = std::to_string(pvId) + "|";
                if (keys.count(prefix + norm) != 0) return true;
                if (!norm.empty())
                {
                    if (keys.count(prefix) != 0) return true;
                    const std::string tail = LegacyLastTwoSegments(norm);
                    if (!tail.empty() && keys.count(prefix + tail) != 0) return true;
                }
                return false;
            }
            return !chartPath.empty() && keys.count(KeyForChart(chartPath)) != 0;
        }

        bool Toggle(i32 pvId, std::string_view artworkRoot, std::string_view chartPath = {})
        {
            const std::string norm = NormalizePersistenceRoot(artworkRoot);
            const std::string k = (pvId >= 0) ? (std::to_string(pvId) + "|" + norm) : KeyForChart(chartPath);
            bool removed = (keys.erase(k) > 0);
            if (pvId >= 0 && !norm.empty())
            {
                const std::string prefix = std::to_string(pvId) + "|";
                if (keys.erase(prefix) > 0) removed = true;
                const std::string tail = LegacyLastTwoSegments(norm);
                if (!tail.empty() && keys.erase(prefix + tail) > 0) removed = true;
            }
            bool nowFav = false;
            if (!removed)
            {
                keys.insert(k);
                nowFav = true;
            }
            Save();
            return nowFav;
        }

    private:
        std::string path;
        std::unordered_set<std::string> keys;
    };

    struct SavedModuleSlot
    {
        std::string chara;
        i32 cosId = 0;
        i32 moduleId = -1;
        std::string name;
    };

    // Per-song persistent module overrides ("Song Specific" in Future Tone).
    class SongModuleStore
    {
    public:
        SongModuleStore() = default;
        explicit SongModuleStore(std::string filePath) { SetPath(std::move(filePath)); }

        static std::string SongKey(i32 pvId, std::string_view artworkRoot)
        {
            return std::to_string(pvId) + "|" + NormalizePersistenceRoot(artworkRoot);
        }

        void SetPath(std::string filePath)
        {
            path = std::move(filePath);
            Load();
        }

        void Load()
        {
            overrides.clear();
            if (path.empty()) return;
            std::ifstream in(PathFromUtf8(path), std::ios::binary);
            if (!in) return;
            std::string line;
            while (std::getline(in, line))
            {
                while (!line.empty() && (line.back() == '\r' || line.back() == '\n')) line.pop_back();
                if (line.empty() || line[0] == '#') continue;
                std::istringstream ss(line);
                std::string fKey, fSlot, fChara, fCos, fModId, fName;
                if (!std::getline(ss, fKey, '\t') || !std::getline(ss, fSlot, '\t') ||
                    !std::getline(ss, fChara, '\t') || !std::getline(ss, fCos, '\t') ||
                    !std::getline(ss, fModId, '\t'))
                    continue;
                std::getline(ss, fName);
                const int slot = std::atoi(fSlot.c_str());
                const i32 cosId = std::atoi(fCos.c_str());
                const i32 modId = std::atoi(fModId.c_str());
                if (slot < 0 || slot >= 3 || cosId <= 0 || fChara.empty()) continue;
                // Re-normalize key on load
                std::string normKey = fKey;
                const auto bar = fKey.find('|');
                if (bar != std::string::npos)
                    normKey = SongKey(std::atoi(fKey.substr(0, bar).c_str()), std::string_view(fKey).substr(bar + 1));
                overrides[normKey][slot] = { fChara, cosId, modId, fName };
            }
        }

        void Save() const
        {
            if (path.empty()) return;
            std::ostringstream out;
            out << "# songKey\tslot\tchara\tcosId\tmoduleId\tname\n";
            for (const auto& [k, slots] : overrides)
            {
                for (int s = 0; s < 3; ++s)
                {
                    if (slots[s].cosId <= 0 || slots[s].chara.empty()) continue;
                    out << k << '\t' << s << '\t' << slots[s].chara << '\t'
                        << slots[s].cosId << '\t' << slots[s].moduleId << '\t' << slots[s].name << '\n';
                }
            }
            WriteFileAtomic(path, out.str());
        }

        const std::array<SavedModuleSlot, 3>* Find(i32 pvId, std::string_view artworkRoot) const
        {
            if (pvId < 0) return nullptr;
            const auto it = overrides.find(SongKey(pvId, artworkRoot));
            return (it != overrides.end()) ? &it->second : nullptr;
        }

        void SetSlot(i32 pvId, std::string_view artworkRoot, int slot, const SavedModuleSlot& val)
        {
            if (pvId < 0 || slot < 0 || slot >= 3) return;
            const std::string k = SongKey(pvId, artworkRoot);
            if (val.cosId <= 0 || val.chara.empty())
            {
                auto it = overrides.find(k);
                if (it != overrides.end())
                {
                    it->second[slot] = {};
                    const bool any = std::any_of(it->second.begin(), it->second.end(),
                        [](const SavedModuleSlot& s) { return s.cosId > 0 && !s.chara.empty(); });
                    if (!any) overrides.erase(it);
                }
            }
            else
            {
                overrides[k][slot] = val;
            }
            Save();
        }

    private:
        std::string path;
        std::map<std::string, std::array<SavedModuleSlot, 3>> overrides;
    };
}
