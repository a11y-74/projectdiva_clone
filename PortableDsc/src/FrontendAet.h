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
        const float introLen = std::max(0.0f, end - start + 1.0f);
        if (elapsed < introLen) return start + elapsed;
        const auto loopStart = layer.FindMarkerFrame("st_lp");
        const auto loopEnd = layer.FindMarkerFrame("ed_lp");
        if (loopStart && loopEnd)
        {
            const float intoLoop = std::max(0.0f, elapsed - introLen);
            const float span = *loopEnd - *loopStart + 1.0f;
            if (span <= 0.5f) return *loopStart;
            return *loopStart + std::fmod(intoLoop, span);
        }
        return end;
    }

    // Evaluates a sub-range [inStart..inEnd] followed by looping [loopStart..loopEnd]
    // for multi-segment AET layers (e.g. nsw_menu_selector_selecting, lv_tab_arcade).
    inline frame_t FrontendAetRangeFrame(frame_t inStart, frame_t inEnd, frame_t loopStart, frame_t loopEnd, double seconds)
    {
        const float elapsed = static_cast<float>(std::max(0.0, seconds) * 60.0);
        const float introLen = std::max(0.0f, inEnd - inStart);
        if (elapsed <= introLen) return inStart + elapsed;
        const float span = loopEnd - loopStart;
        if (span <= 0.5f) return loopStart;
        return loopStart + std::fmod(elapsed - introLen, span);
    }
}
