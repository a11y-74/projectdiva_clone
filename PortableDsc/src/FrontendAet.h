#pragma once
#include "Graphics/Auth2D/Aet/AetSet.h"
#include <cmath>
#include <algorithm>

namespace Comfy::PortableDsc
{
    // AET authoring markers, not hand-picked "good looking" frame numbers.
    inline frame_t FrontendAetFrame(const Graphics::Aet::Layer& layer, double seconds, bool exiting = false)
    {
        if (exiting && !layer.FindMarkerFrame("st_out") && !layer.FindMarkerFrame("st_sp"))
            return layer.FindMarkerFrame("st_lp").value_or(layer.EndFrame - 1.0f);
        const char* startMarker = exiting ? (layer.FindMarkerFrame("st_out") ? "st_out" : "st_sp") : "st_in";
        const char* endMarker = exiting ? (layer.FindMarkerFrame("st_out") ? "ed_out" : "ed_sp") : "ed_in";
        const auto start = layer.FindMarkerFrame(startMarker).value_or(layer.StartFrame);
        const auto end = layer.FindMarkerFrame(endMarker).value_or(layer.EndFrame - 1.0f);
        const float elapsed = static_cast<float>(std::max(0.0, seconds) * 60.0);
        if (exiting) return std::min(start + elapsed, end);
        if (elapsed <= end - start) return start + elapsed;
        const auto loopStart = layer.FindMarkerFrame("st_lp");
        const auto loopEnd = layer.FindMarkerFrame("ed_lp");
        if (loopStart && loopEnd)
        {
            const float intoLoop = std::max(0.0f, elapsed - (end - start + 1.0f));
            const float period = std::max(1.0f, *loopEnd - *loopStart + 1.0f);
            return std::min(*loopEnd, *loopStart + std::fmod(intoLoop, period));
        }
        return end;
    }
}
