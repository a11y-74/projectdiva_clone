#pragma once
#include <string>
#include <vector>
namespace Comfy::IOS {
bool DecodeOgg(const std::string& path, int outputRate, std::vector<float>& stereo);
}
