#pragma once
#include <memory>
#include <string>
namespace Comfy::Diva3D {
class MobileStageVideo {
public:
    virtual ~MobileStageVideo() = default;
    virtual bool Open(const std::string& path) = 0;
    virtual unsigned Frame(double seconds) = 0;
};
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo();
}
