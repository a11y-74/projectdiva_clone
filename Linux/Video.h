#pragma once
#include "UsmPlayer.h"
#include <memory>
#include <string>

namespace Comfy::LinuxVideo {
class Player {
public:
    virtual ~Player() = default;
    virtual void Seek(double seconds) = 0;
    virtual void Pause() = 0;
    virtual void Resume() = 0;
    virtual bool Frame(double seconds) = 0;
    virtual void Draw(int sw, int sh, int mode) = 0;
    virtual bool Ready() const = 0;
    virtual bool Failed() const = 0;
    virtual std::string Error() const = 0;
};

std::unique_ptr<Player> open(const std::string& path);
}
