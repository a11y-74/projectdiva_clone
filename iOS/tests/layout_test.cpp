#include "Layout.h"
#include <cassert>
int main() {
    using Comfy::IOS::Layout;
    const auto ipad = Layout::FromFramebuffer(2160, 1620);
    assert(ipad.width == 1920.0f && ipad.height == 1440.0f);
    assert(ipad.ChartX(120.0f) == 120.0f);
    assert(ipad.ChartX(1800.0f) == 1800.0f);
    assert(ipad.TouchX(1080.0f, 2160) == 960.0f);
    assert(ipad.TouchY(810.0f, 1620) == 720.0f);
    const auto wide = Layout::FromFramebuffer(1920, 1080);
    assert(wide.width == 1920.0f && wide.height == 1080.0f);
}
