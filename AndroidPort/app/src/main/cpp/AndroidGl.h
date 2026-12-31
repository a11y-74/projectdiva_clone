#pragma once
#include <GLES3/gl3.h>
#include <EGL/egl.h>

namespace Comfy::Android {
    extern thread_local bool bundledAngle;
    void* AngleProc(const char* name);
    template<auto native> inline auto SelectGL(const char* name) {
        if (!bundledAngle) return native;
        static const auto entry = reinterpret_cast<decltype(native)>(AngleProc(name));
        return entry;
    }
}
#include "GlesCalls.inc"
