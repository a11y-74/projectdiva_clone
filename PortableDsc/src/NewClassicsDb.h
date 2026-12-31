#pragma once
#include "Gameplay.h"
#include "PortablePath.h"
#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace Comfy::PortableDsc
{
    struct NcChartEntry
    {
        PlayStyleMode style = PlayStyleMode::Arcade;
        float rating = -1.0f;
        std::string scriptPath; // Resolved filesystem path (or empty if "(NULL)" / base)
        bool enabled = false;
    };

    struct NcSongDbEntry
    {
        int pvId = -1;
        std::string starSeName = "scratch1_mmv";
        std::string doubleSeName = "(TARGET)";
        std::string longSeName = "(TARGET)";
        std::string starWSeName = "scratch_w1_mmv";
        std::string starLongSeName = "scratch1_mmv";
        std::string linkSeName = "scratch_l1_mmv";
        // [difficulty 0..4: Easy, Normal, Hard, Extreme, ExExtreme][style 0..2: Arcade, Console, Mixed]
        std::array<std::array<NcChartEntry, 3>, 5> charts {};
    };

    namespace Detail
    {
        inline std::string NcTrim(std::string_view s)
        {
            const auto first = s.find_first_not_of(" \t\r\n");
            if (first == std::string_view::npos) return {};
            return std::string(s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1));
        }

        inline std::string NcUnquote(std::string_view s)
        {
            std::string t = NcTrim(s);
            if (t.size() >= 2 && ((t.front() == '"' && t.back() == '"') || (t.front() == '\'' && t.back() == '\'')))
                return t.substr(1, t.size() - 2);
            return t;
        }

        inline std::string NcStripComment(std::string_view line)
        {
            bool inStr = false;
            char q = 0;
            for (size_t i = 0; i < line.size(); ++i)
            {
                const char c = line[i];
                if (inStr)
                {
                    if (c == '\\' && i + 1 < line.size()) { ++i; continue; }
                    if (c == q) inStr = false;
                }
                else
                {
                    if (c == '"' || c == '\'') { inStr = true; q = c; }
                    else if (c == '#') return std::string(line.substr(0, i));
                }
            }
            return std::string(line);
        }

        inline float NcParseLevel(std::string_view level)
        {
            if (level.rfind("PV_LV_", 0) != 0) return -1.0f;
            const auto split = level.find('_', 6);
            if (split == std::string_view::npos) return -1.0f;
            const int whole = std::atoi(std::string(level.substr(6, split - 6)).c_str());
            const int half = std::atoi(std::string(level.substr(split + 1)).c_str());
            if (whole >= 0 && whole <= 10 && (half == 0 || half == 5) && (whole < 10 || half == 0))
                return static_cast<float>(whole) + static_cast<float>(half) * 0.1f;
            return -1.0f;
        }

        inline int NcParseStyle(std::string_view style)
        {
            std::string up;
            up.reserve(style.size());
            for (char c : style) up.push_back(static_cast<char>(std::toupper(static_cast<unsigned char>(c))));
            if (up == "ARCADE") return 0;
            if (up == "CONSOLE") return 1;
            if (up == "MIXED") return 2;
            return -1;
        }

        inline int NcDiffIndex(std::string_view key)
        {
            if (key == "easy") return 0;
            if (key == "normal") return 1;
            if (key == "hard") return 2;
            if (key == "extreme") return 3;
            if (key == "ex_extreme" || key == "encore" || key == "ex_encore") return 4;
            return -1;
        }

        inline std::string NcResolveScriptPath(
            const std::string& rawScript,
            const std::filesystem::path& primaryRomRoot,
            const std::vector<std::string>& allRomRoots)
        {
            namespace fs = std::filesystem;
            if (rawScript.empty() || rawScript == "(NULL)") return {};
            std::string rel = rawScript;
            std::replace(rel.begin(), rel.end(), '\\', '/');
            if (rel.rfind("rom/", 0) == 0) rel.erase(0, 4);

            auto findCaseInsensitive = [](const fs::path& baseDir, const fs::path& relPath) -> std::string {
                std::error_code ec;
                const fs::path exact = baseDir / relPath;
                if (fs::is_regular_file(exact, ec)) return PathToUtf8(exact);
                fs::path cur = baseDir;
                if (!fs::is_directory(cur, ec)) return {};
                for (const auto& part : relPath)
                {
                    const fs::path direct = cur / part;
                    if (fs::exists(direct, ec)) { cur = direct; continue; }
                    std::string targetLow = PathToUtf8(part);
                    for (char& c : targetLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    bool matched = false;
                    for (fs::directory_iterator it(cur, ec), end; !ec && it != end; it.increment(ec))
                    {
                        std::string candLow = PathToUtf8(it->path().filename());
                        for (char& c : candLow) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                        if (candLow == targetLow)
                        {
                            cur = it->path();
                            matched = true;
                            break;
                        }
                    }
                    if (!matched) return {};
                }
                return fs::is_regular_file(cur, ec) ? PathToUtf8(cur) : std::string{};
            };

            auto tryRel = [&](const std::string& candidateRel) -> std::string {
                const fs::path relPath = PathFromUtf8(candidateRel);
                if (relPath.empty() || relPath.is_absolute() || relPath.has_root_name()) return {};
                for (const auto& part : relPath)
                    if (part == "..") return {};
                if (!primaryRomRoot.empty())
                {
                    if (auto found = findCaseInsensitive(primaryRomRoot, relPath); !found.empty())
                        return found;
                }
                for (const auto& r : allRomRoots)
                {
                    if (r.empty()) continue;
                    const fs::path base = PathFromUtf8(r);
                    if (auto found = findCaseInsensitive(base, relPath); !found.empty())
                        return found;
                    if (auto found = findCaseInsensitive(base / "rom", relPath); !found.empty())
                        return found;
                }
                return {};
            };

            if (auto found = tryRel(rel); !found.empty()) return found;
            // Some mod packs (e.g. Shay Song Pack -2nd-) put NC scripts in script_nc/ without _nc suffix
            if (rel.rfind("script/", 0) == 0)
            {
                std::string alt = "script_nc/" + rel.substr(7);
                if (auto found = tryRel(alt); !found.empty()) return found;
                const auto ncPos = alt.rfind("_nc.dsc");
                if (ncPos != std::string::npos)
                {
                    alt.erase(ncPos, 3);
                    if (auto found = tryRel(alt); !found.empty()) return found;
                }
            }
            return {};
        }

        inline void NcParseInlineChartTable(
            std::string_view body,
            NcSongDbEntry& song,
            int diffIdx,
            const std::filesystem::path& romRoot,
            const std::vector<std::string>& allRomRoots)
        {
            if (diffIdx < 0 || diffIdx > 4) return;
            std::string styleStr = "ARCADE", levelStr, scriptStr;
            size_t pos = 0;
            while (pos < body.size())
            {
                // Split by comma outside quotes
                size_t end = pos;
                bool inStr = false;
                char q = 0;
                while (end < body.size())
                {
                    const char c = body[end];
                    if (inStr)
                    {
                        if (c == '\\' && end + 1 < body.size()) { end += 2; continue; }
                        if (c == q) inStr = false;
                    }
                    else
                    {
                        if (c == '"' || c == '\'') { inStr = true; q = c; }
                        else if (c == ',') break;
                    }
                    ++end;
                }
                const std::string_view pair = body.substr(pos, end - pos);
                const auto eq = pair.find('=');
                if (eq != std::string_view::npos)
                {
                    const std::string k = NcTrim(pair.substr(0, eq));
                    const std::string v = NcUnquote(pair.substr(eq + 1));
                    if (k == "style") styleStr = v;
                    else if (k == "level") levelStr = v;
                    else if (k == "script_file_name") scriptStr = v;
                }
                pos = (end < body.size()) ? (end + 1) : body.size();
            }
            const int st = NcParseStyle(styleStr);
            if (st < 0 || st > 2) return;
            auto& entry = song.charts[diffIdx][st];
            entry.style = static_cast<PlayStyleMode>(st);
            const float lvl = NcParseLevel(levelStr);
            if (lvl >= 0.0f) entry.rating = lvl;
            const std::string resolved = NcResolveScriptPath(scriptStr, romRoot, allRomRoots);
            if (!resolved.empty())
            {
                entry.scriptPath = resolved;
                entry.enabled = true;
            }
            else if (scriptStr == "(NULL)")
            {
                // References base song's script for this style
                entry.enabled = true;
            }
        }

        inline void ParseNcDbTomlText(
            const std::string& text,
            const std::filesystem::path& romRoot,
            const std::vector<std::string>& allRomRoots,
            std::map<int, NcSongDbEntry>& db)
        {
            // Collect raw song blocks split by [[songs]]
            std::istringstream ss(text);
            std::string rawLine;
            std::vector<std::string> lines;
            while (std::getline(ss, rawLine))
            {
                if (rawLine.rfind("\xEF\xBB\xBF", 0) == 0) rawLine.erase(0, 3);
                const std::string clean = NcTrim(NcStripComment(rawLine));
                if (!clean.empty()) lines.push_back(clean);
            }

            NcSongDbEntry cur {};
            bool inSong = false;
            int activeSubDiff = -1;
            std::string subStyle, subLevel, subScript;

            auto flushSubTable = [&]() {
                if (inSong && activeSubDiff >= 0 && activeSubDiff <= 4 && !subStyle.empty())
                {
                    const int st = NcParseStyle(subStyle);
                    if (st >= 0 && st <= 2)
                    {
                        auto& entry = cur.charts[activeSubDiff][st];
                        entry.style = static_cast<PlayStyleMode>(st);
                        const float lvl = NcParseLevel(subLevel);
                        if (lvl >= 0.0f) entry.rating = lvl;
                        const std::string resolved = NcResolveScriptPath(subScript, romRoot, allRomRoots);
                        if (!resolved.empty()) { entry.scriptPath = resolved; entry.enabled = true; }
                        else if (subScript == "(NULL)") { entry.enabled = true; }
                    }
                }
                subStyle.clear(); subLevel.clear(); subScript.clear();
            };

            auto flushSong = [&]() {
                flushSubTable();
                if (!inSong || cur.pvId <= 0) return;
                auto& dst = db[cur.pvId];
                dst.pvId = cur.pvId;
                if (!cur.starSeName.empty()) dst.starSeName = cur.starSeName;
                if (!cur.doubleSeName.empty()) dst.doubleSeName = cur.doubleSeName;
                if (!cur.longSeName.empty()) dst.longSeName = cur.longSeName;
                if (!cur.starWSeName.empty()) dst.starWSeName = cur.starWSeName;
                if (!cur.starLongSeName.empty()) dst.starLongSeName = cur.starLongSeName;
                if (!cur.linkSeName.empty()) dst.linkSeName = cur.linkSeName;
                for (int d = 0; d < 5; ++d)
                {
                    for (int s = 0; s < 3; ++s)
                    {
                        if (cur.charts[d][s].enabled)
                            dst.charts[d][s] = cur.charts[d][s];
                    }
                }
            };

            for (size_t i = 0; i < lines.size(); ++i)
            {
                const std::string& line = lines[i];
                if (line == "[[songs]]")
                {
                    flushSong();
                    cur = NcSongDbEntry {};
                    inSong = true;
                    activeSubDiff = -1;
                    continue;
                }
                if (line.rfind("[[songs.", 0) == 0 && line.size() > 10 && line.substr(line.size() - 2) == "]]")
                {
                    flushSubTable();
                    const std::string diffName = line.substr(8, line.size() - 10);
                    activeSubDiff = NcDiffIndex(diffName);
                    continue;
                }
                if (line.front() == '[')
                {
                    flushSubTable();
                    activeSubDiff = -1;
                    continue;
                }
                if (!inSong) continue;

                const auto eq = line.find('=');
                if (eq == std::string::npos) continue;
                const std::string key = NcTrim(std::string_view(line).substr(0, eq));
                std::string val = NcTrim(std::string_view(line).substr(eq + 1));

                // Accumulate multi-line [...] arrays
                if (!val.empty() && val.front() == '[')
                {
                    int depth = 0;
                    bool inStr = false;
                    char q = 0;
                    auto scanDepth = [&](const std::string& chunk) {
                        for (size_t k = 0; k < chunk.size(); ++k)
                        {
                            const char c = chunk[k];
                            if (inStr) { if (c == '\\' && k + 1 < chunk.size()) { ++k; continue; } if (c == q) inStr = false; }
                            else { if (c == '"' || c == '\'') { inStr = true; q = c; } else if (c == '[') ++depth; else if (c == ']') --depth; }
                        }
                    };
                    scanDepth(val);
                    while (depth > 0 && i + 1 < lines.size())
                    {
                        ++i;
                        val += ' ';
                        val += lines[i];
                        scanDepth(lines[i]);
                    }
                    const int diffIdx = NcDiffIndex(key);
                    if (diffIdx >= 0)
                    {
                        size_t p = 0;
                        while (p < val.size())
                        {
                            const size_t open = val.find('{', p);
                            if (open == std::string::npos) break;
                            size_t close = open + 1;
                            bool sIn = false; char sq = 0;
                            while (close < val.size())
                            {
                                const char c = val[close];
                                if (sIn) { if (c == '\\' && close + 1 < val.size()) { close += 2; continue; } if (c == sq) sIn = false; }
                                else { if (c == '"' || c == '\'') { sIn = true; sq = c; } else if (c == '}') break; }
                                ++close;
                            }
                            if (close < val.size())
                                NcParseInlineChartTable(std::string_view(val).substr(open + 1, close - open - 1), cur, diffIdx, romRoot, allRomRoots);
                            p = close + 1;
                        }
                    }
                    continue;
                }

                if (activeSubDiff >= 0)
                {
                    const std::string u = NcUnquote(val);
                    if (key == "style") subStyle = u;
                    else if (key == "level") subLevel = u;
                    else if (key == "script_file_name") subScript = u;
                }
                else
                {
                    if (key == "id") cur.pvId = std::atoi(NcUnquote(val).c_str());
                    else if (key == "star_se_name") cur.starSeName = NcUnquote(val);
                    else if (key == "double_se_name") cur.doubleSeName = NcUnquote(val);
                    else if (key == "long_se_name") cur.longSeName = NcUnquote(val);
                    else if (key == "star_w_se_name") cur.starWSeName = NcUnquote(val);
                    else if (key == "star_long_se_name") cur.starLongSeName = NcUnquote(val);
                    else if (key == "link_se_name") cur.linkSeName = NcUnquote(val);
                }
            }
            flushSong();
        }
    }

    inline std::map<int, NcSongDbEntry> LoadNewClassicsDb(const std::vector<std::string>& romRoots)
    {
        namespace fs = std::filesystem;
        std::map<int, NcSongDbEntry> db;
        std::error_code ec;
        std::vector<fs::path> seenFiles;
        auto tryFile = [&](const fs::path& tomlPath, const fs::path& romRoot) {
            if (!fs::is_regular_file(tomlPath, ec)) return;
            for (const auto& s : seenFiles)
                if (fs::equivalent(s, tomlPath, ec)) return;
            seenFiles.push_back(tomlPath);
            std::ifstream in(tomlPath, std::ios::binary);
            if (!in) return;
            std::ostringstream buf;
            buf << in.rdbuf();
            Detail::ParseNcDbTomlText(buf.str(), romRoot, romRoots, db);
        };
        auto scanRoot = [&](const fs::path& r) {
            tryFile(r / "nc_db.toml", r);
            tryFile(r / "rom" / "nc_db.toml", r / "rom");
            tryFile(r / "mod_nc_db.toml", r);
            tryFile(r / "rom" / "mod_nc_db.toml", r / "rom");
        };
        for (const auto& rootStr : romRoots)
        {
            if (rootStr.empty()) continue;
            const fs::path r = PathFromUtf8(rootStr);
            scanRoot(r);
            // Also scan 1-level nested wrapper subdirectories (e.g. mods/X_Charts_Pack/X Charts Pack/rom/nc_db.toml)
            std::error_code dec;
            if (fs::is_directory(r, dec))
            {
                for (fs::directory_iterator it(r, dec), end; !dec && it != end; it.increment(dec))
                {
                    if (!it->is_directory(dec)) continue;
                    std::string low = PathToUtf8(it->path().filename());
                    for (char& c : low) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                    if (low == "2d" || low == "script" || low == "script_nc" || low == "sound" ||
                        low == "movie" || low == "objset" || low == "auth_3d" || low == "rob")
                        continue;
                    scanRoot(it->path());
                }
            }
        }
        return db;
    }
}
