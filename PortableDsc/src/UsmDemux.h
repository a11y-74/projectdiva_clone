#pragma once
#include <string>

namespace Comfy::PortableDsc
{
    // Checks whether the given path has a .usm extension (case-insensitive).
    bool IsUsmVideoPath(const std::string& path);

    // Demuxes a CRI USM file into a playable cached container (.webm for VP9/VP8 IVF,
    // or .ts for H.264/MPEG-2 Annex-B) stored in cacheDir (or system temp if empty).
    // Returns true and sets outPreparedPath on success.
    bool PrepareUsmVideoFile(const std::string& usmPath, const std::string& cacheDir,
                             std::string& outPreparedPath, std::string& outError);
}
