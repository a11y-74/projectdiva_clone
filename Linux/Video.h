#pragma once
#include "UsmPlayer.h"
#include <memory>

namespace Comfy::LinuxVideo {
std::unique_ptr<IOS::UsmPlayer> open(const std::string& path);
}
