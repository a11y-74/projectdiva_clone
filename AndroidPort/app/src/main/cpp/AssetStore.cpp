#include "AssetStore.h"
#include <android/asset_manager.h>
#include <array>
#include <fstream>
#include <mutex>
#include <string>

namespace Comfy::Android
{
    namespace
    {
        std::mutex assetMutex;
        AAssetManager* assetManager = nullptr;
        std::string externalAssetsDir;
    }

    void SetAssetManager(AAssetManager* manager)
    {
        std::lock_guard<std::mutex> lock(assetMutex);
        assetManager = manager;
    }

    void SetExternalAssetsDir(std::string directory)
    {
        while (!directory.empty() && (directory.back() == '/' || directory.back() == '\\'))
            directory.pop_back();
        std::lock_guard<std::mutex> lock(assetMutex);
        externalAssetsDir = std::move(directory);
    }

    std::string GetExternalAssetsDir()
    {
        std::lock_guard<std::mutex> lock(assetMutex);
        return externalAssetsDir;
    }

    bool ReadAsset(std::string_view path, std::vector<std::uint8_t>& output)
    {
        if (path.empty() || path.find("..") != std::string_view::npos ||
            path.front() == '/' || path.find('\\') != std::string_view::npos)
            return false;

        std::string extDir;
        AAssetManager* mgr = nullptr;
        {
            std::lock_guard<std::mutex> lock(assetMutex);
            extDir = externalAssetsDir;
            mgr = assetManager;
        }

        // 1. User-installed external assets directory (all SEGA/third-party assets)
        if (!extDir.empty())
        {
            const std::string fullPath = extDir + "/" + std::string(path);
            std::ifstream in(fullPath, std::ios::binary | std::ios::ate);
            if (in.is_open())
            {
                const std::streamsize size = in.tellg();
                if (size >= 0)
                {
                    in.seekg(0, std::ios::beg);
                    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
                    if (size == 0 || in.read(reinterpret_cast<char*>(bytes.data()), size))
                    {
                        output = std::move(bytes);
                        return true;
                    }
                }
            }
        }

        // 2. Fallback to APK assets (only custom DMCA-free ui_*.png plates/icons)
        if (!mgr)
            return false;
        const std::string name(path);
        AAsset* asset = AAssetManager_open(mgr, name.c_str(), AASSET_MODE_STREAMING);
        if (!asset)
            return false;
        std::vector<std::uint8_t> bytes;
        std::array<std::uint8_t, 32768> chunk {};
        int count = 0;
        while ((count = AAsset_read(asset, chunk.data(), chunk.size())) > 0)
            bytes.insert(bytes.end(), chunk.begin(), chunk.begin() + count);
        AAsset_close(asset);
        if (count < 0)
            return false;
        output = std::move(bytes);
        return true;
    }
}
