#pragma once
namespace Comfy::IOS {
struct Layout {
    float width, height, safeLeft, safeRight, safeTop, safeBottom;
    static Layout FromFramebuffer(int pixelsWide, int pixelsHigh,
        float left = 0, float right = 0, float top = 0, float bottom = 0);
    // Chart-space x (0..1920) into the visible playfield; preserve original Y.
    float ChartX(float x) const;
    float TouchX(float framebufferX, int framebufferWidth) const;
    float TouchY(float framebufferY, int framebufferHeight) const;
    float PadCenterX(int index, int count) const;
};
}
