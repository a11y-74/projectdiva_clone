#pragma once
#include <cstdint>
#include <string>
#include <vector>
namespace Comfy::IOS {
struct IvfFrame {
    uint64_t fileOffset = 0;
    uint32_t size = 0;
    double seconds = 0;
    bool keyframe = false;
};
struct IvfIndex {
    int width = 0, height = 0;
    std::vector<IvfFrame> frames;
};
// Extracts clear @SFV stream 0 from CRI USM into an IVF file. Does not
// decrypt encrypted USM and rejects malformed/oversize chunks.
bool ExtractUsmIvf(const std::string& source, const std::string& output,
                   IvfIndex& index, std::string& error);
bool IndexIvf(const std::string& path, IvfIndex& index, std::string& error);
}
