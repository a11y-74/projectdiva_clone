#pragma once
#include <string>

namespace Comfy::Android
{
    struct AngleReport
    {
        bool angleActive = false;
        bool angleVulkanAvailable = false;
        bool hasColorBufferFloat = false;
        bool hasColorBufferHalfFloat = false;
        bool hasFloatLinear = false;
        bool hasEtc2 = false;
        bool hasProgramBinary = false;
        int majorVersion = 0;
        int minorVersion = 0;
        int maxTextureSize = 0;
        std::string vendor;
        std::string renderer;
        std::string version;
        std::string eglExtensions;
    };

    // Inspects the currently bound OpenGL ES / EGL context (call on GL thread).
    AngleReport InspectCurrentContext();

    // Runs a standalone off-screen EGL probe (preferring ANGLE Vulkan if available,
    // falling back to default EGL display) and returns a human-readable report.
    std::string RunAngleGraphicsCheck(bool preferAngleVulkan = true);

    // Precompiles core Future Tone 3D shaders on-device into cacheDir using an off-screen
    // ANGLE/GLES3 context so first gameplay has zero shader compilation stutters.
    int PrecompileDeviceShaders(const std::string& cacheDir, bool preferAngleVulkan = true);
}
