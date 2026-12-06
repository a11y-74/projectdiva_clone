#include "Layout.h"
#include <algorithm>
namespace Comfy::IOS {
Layout Layout::FromFramebuffer(int w, int h, float l, float r, float t, float b) {
    const float width = h > 0 ? 1080.0f * w / h : 1440.0f;
    return {width, 1080.0f, l, r, t, b};
}
float Layout::ChartX(float x) const {
    // Preliminary transform only; moving trajectories and sprite bounds must
    // be transformed as a group when the runtime is connected.
    const float inset = 64.0f;
    return inset + x / 1920.0f * (width - 2 * inset);
}
float Layout::TouchX(float x, int w) const { return w > 0 ? x * width / w : 0; }
float Layout::TouchY(float y, int h) const { return h > 0 ? y * height / h : 0; }
float Layout::PadCenterX(int i, int count) const {
    return safeLeft + (width - safeLeft - safeRight) * (i + 0.5f) / count;
}
}
