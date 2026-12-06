#pragma once
#include <string>
#include <vector>
namespace Comfy::IOS {
// The Android port keeps channel 0/1 as the instrumental and channel 2/3 as
// the guide vocal track, so four channel OGG files must stay split here too.
bool DecodeOgg(const std::string& path, int outputRate, std::vector<float>& stereo,
               std::vector<float>* vocals = nullptr);
}
