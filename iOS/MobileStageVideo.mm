#include "MobileStageVideo.h"
#include "VideoPlayer.h"
#include <cmath>
namespace Comfy::Diva3D {
class AppleStageVideo final : public MobileStageVideo {
    IOS::VideoPlayer video;
    double previous = -1;
public:
    bool Open(const std::string& path) override {
        return video.Open([NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]],
            EAGLContext.currentContext);
    }
    unsigned Frame(double seconds) override {
        if (previous<0 || seconds<previous || std::abs(seconds-previous)>.25) video.Seek(seconds);
        if (seconds==previous) video.Pause(); else video.Resume();
        previous=seconds;
        int width=0,height=0;
        return video.Frame(seconds,width,height);
    }
};
std::unique_ptr<MobileStageVideo> CreateMobileStageVideo() { return std::make_unique<AppleStageVideo>(); }
}
