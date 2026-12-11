#pragma once
#include "PlaySession.h"
#include <algorithm>
#include <cstdio>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <unordered_set>
#include <utility>

namespace Comfy::PortableDsc
{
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
            std::ifstream in(path);
            if (!in) return;
            std::string line;
            while (std::getline(in, line))
            {
                if (line.empty() || line[0] == '#') continue;
                i32 pvId = -1, diff = 0, rank = 0;
                long long score = 0;
                double pct = 0.0;
                if (std::sscanf(line.c_str(), "%d\t%d\t%lld\t%lf\t%d", &pvId, &diff, &score, &pct, &rank) == 5 && pvId >= 0)
                {
                    records[{ pvId, diff }] = { static_cast<i64>(score), pct, std::clamp(rank, 0, 5) };
                }
            }
        }

        void Save() const
        {
            if (path.empty()) return;
            std::ofstream out(path, std::ios::trunc);
            if (!out) return;
            out << "# pvId\tdifficulty\tbestScore\tbestPercent\tclearRank\n";
            for (const auto& [key, rec] : records)
            {
                char buf[128] = {};
                std::snprintf(buf, sizeof(buf), "%d\t%d\t%lld\t%.2f\t%d\n",
                    key.first, key.second, static_cast<long long>(rec.bestScore), rec.bestPercent, rec.clearRank);
                out << buf;
            }
        }

        bool RecordResult(i32 pvId, i32 difficulty, const PlayScore& sc, bool cleared)
        {
            if (pvId < 0) return false;
            const i32 rank = ComputeClearRank(sc, cleared);
            auto& rec = records[{ pvId, difficulty }];
            bool improved = false;
            if (sc.totalScore > rec.bestScore) { rec.bestScore = sc.totalScore; improved = true; }
            if (sc.completionPercent > rec.bestPercent) { rec.bestPercent = sc.completionPercent; improved = true; }
            if (rank > rec.clearRank) { rec.clearRank = rank; improved = true; }
            if (rec.clearRank == 0) { rec.clearRank = rank; improved = true; }
            Save();
            return improved;
        }

        const SongRecord* Find(i32 pvId, i32 difficulty) const
        {
            const auto it = records.find({ pvId, difficulty });
            return it == records.end() ? nullptr : &it->second;
        }

    private:
        std::string path;
        std::map<std::pair<i32, i32>, SongRecord> records;
    };

    class FavoriteStore
    {
    public:
        FavoriteStore() = default;
        explicit FavoriteStore(std::string filePath) { SetPath(std::move(filePath)); }

        static std::string Key(i32 pvId, std::string_view artworkRoot)
        {
            return std::to_string(pvId) + "|" + std::string(artworkRoot);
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
            std::ifstream in(path);
            if (!in) return;
            std::string line;
            while (std::getline(in, line))
            {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (!line.empty()) keys.insert(line);
            }
        }

        void Save() const
        {
            if (path.empty()) return;
            std::ofstream out(path, std::ios::trunc);
            if (!out) return;
            for (const auto& k : keys) out << k << '\n';
        }

        bool Contains(i32 pvId, std::string_view artworkRoot) const
        {
            return keys.count(Key(pvId, artworkRoot)) != 0;
        }

        bool Toggle(i32 pvId, std::string_view artworkRoot)
        {
            const std::string k = Key(pvId, artworkRoot);
            bool nowFav = false;
            if (!keys.erase(k)) { keys.insert(k); nowFav = true; }
            Save();
            return nowFav;
        }

    private:
        std::string path;
        std::unordered_set<std::string> keys;
    };
}
