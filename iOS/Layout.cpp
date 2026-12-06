#include "Layout.h"
#include <algorithm>
namespace Comfy::IOS {
Layout Layout::FromFramebuffer(int w, int h, float l, float r, float t, float b) {
    // Keep the source game's 1920 horizontal units and uniform pixel scale.
    // A 4:3 iPad has 1440 vertical units, not a squeezed 1440x1080 game.
    const float height = w > 0 ? 1920.0f * h / w : 1080.0f;
    return {1920.0f, height, l, r, t, b};
}
float Layout::ChartX(float x) const {
    return x;
}
float Layout::TouchX(float x, int w) const { return w > 0 ? x * width / w : 0; }
float Layout::TouchY(float y, int h) const { return h > 0 ? y * height / h : 0; }
float Layout::PadCenterX(int i, int count) const {
    return safeLeft + (width - safeLeft - safeRight) * (i + 0.5f) / count;
}
}
