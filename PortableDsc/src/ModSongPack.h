#pragma once
#include "PortableRenderSession.h"
#include <map>

namespace Comfy::PortableDsc
{
    struct ModChart
    {
        std::string path;
        float rating = -1.0f;
        bool enabled = false;
    };

    struct ModSong
    {
        struct AlternateSong { std::string name, nameEnglish, audio, vocalName, vocalNameEnglish; };
        int id = -1;
        std::string title, titleEnglish, audio, movie, romRoot;
        std::string defaultVocalName, defaultVocalNameEnglish;
        std::string music, lyricsAuthor, illustrator;
        double previewStart = -1.0;
        double previewDuration = 25.0;
        bool isBaseGamePack = false;
        int performerCount = 1;
        std::array<std::string, 3> performerChara { "MIK", "", "" };
        std::array<int, 3> performerCostume { 1, 1, 1 };
        std::array<ModChart, 5> charts;
        std::map<int, std::string> lyrics, lyricsEnglish;
        std::vector<AlternateSong> alternateSongs;
    };

    // Global mounted mod/ROM roots shared across all packs (by pv_id, stage, module, 2D artwork).
    void SetGlobalModRoots(const std::vector<std::string>& roots);
    std::vector<std::string> GetGlobalModRoots();
    bool IsPvDbFileName(std::string_view fileName);

    // PVDB slots/editions are authoritative, even if a HARD slot references
    // a file named "_extreme.dsc". First '=' only; UTF-8 values are untouched.
    bool ParseModPvDatabase(std::string_view text, const std::string& romRoot,
        std::vector<ModSong>& songs, std::string& error);
    bool LoadModSongPack(const std::string& romRoot, std::vector<ModSong>& songs, std::string& error,
                         const std::vector<std::string>& additionalRoots = {});
    std::unique_ptr<Graphics::SprSet> LoadModSongArtwork(const std::string& romRoot, int pvId);
    int NextAvailableDifficulty(const std::array<bool, 5>& available, int current, int direction);
}
