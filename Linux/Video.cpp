#include "Video.h"
#include "MobileStageVideo.h"
#include "UsmStageTexture.h"
#include <SDL2/SDL.h>
#include <cstdlib>
#include <filesystem>

namespace fs = std::filesystem;
namespace Comfy::LinuxVideo {
// USM demuxing writes both a .partial and a completed file. Keep each
// process's files private even if multiple games share the same assets.
struct Cache {
    fs::path directory;
    Cache() {
        std::error_code ec;
        auto temp = fs::temp_directory_path(ec);
        if (ec) return;
        auto pattern = (temp / "pdft-XXXXXX").string();
        if (mkdtemp(pattern.data())) directory = pattern;
    }
    ~Cache() {
        std::error_code ec;
        if (!directory.empty()) fs::remove(directory, ec);
    }
};

static std::string cachePath() {
    static Cache cache;
    static std::atomic<unsigned> next{0};
    if (cache.directory.empty()) return {};
    return (cache.directory / (std::to_string(next++) + ".ivf")).string();
}

static std::string usmPath(const std::string& input) {
    if (input.empty()) return {};
    fs::path path(input);
    if (SDL_strcasecmp(path.extension().c_str(), ".usm") == 0) return input;
    std::error_code ec;
    for (auto ext : {".usm", ".USM"})
        if (fs::is_regular_file(path.replace_extension(ext), ec)) return path.string();
    return {};
}

std::unique_ptr<IOS::UsmPlayer> open(const std::string& path) {
    const auto source = usmPath(path);
    if (source.empty()) return {};
    const auto cache = cachePath();
    std::string error;
    auto player = std::make_unique<IOS::UsmPlayer>();
    if (!cache.empty() && player->Open(source, cache, error)) return player;
    SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO, "Cannot load %s: %s", source.c_str(),
                cache.empty() ? "cannot create cache" : error.c_str());
    return {};
}
}

namespace Comfy::Diva3D {
class LinuxStageVideo final : public MobileStageVideo {
    UsmStageTexture texture;
public:
    bool Open(const std::string& path) override {
        const auto source = LinuxVideo::usmPath(path);
        if (source.empty()) return false;
        const auto cache = LinuxVideo::cachePath();
        return !cache.empty() && texture.Open(source, cache);
    }
    unsigned Frame(double seconds) override { return texture.Frame(seconds); }
};
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() {
    return std::make_unique<LinuxStageVideo>();
}
}
