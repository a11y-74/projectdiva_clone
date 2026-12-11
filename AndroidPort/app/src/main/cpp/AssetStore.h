#pragma once
#include <android/asset_manager.h>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace Comfy::Android
{
    // Platform adapter: game resource paths are kept verbatim
    // (e.g. "dev_rom/2d/aet_gam_cmn.bin").
    // Reads from user-installed externalAssetsDir first, then falls back to APK AAssetManager
    // for bundled DMCA-free custom UI assets.
    void SetAssetManager(AAssetManager* manager);
    void SetExternalAssetsDir(std::string directory);
    std::string GetExternalAssetsDir();
    bool ReadAsset(std::string_view path, std::vector<std::uint8_t>& output);
}
