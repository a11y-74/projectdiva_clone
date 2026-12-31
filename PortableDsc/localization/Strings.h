#pragma once
#include "PlaySession.h"
#include <string_view>

namespace Comfy::PortableDsc
{
    inline std::string_view UiText(UiLanguage /*language*/, std::string_view key)
    {
        if (key == "start") return "START RHYTHM GAME";
        if (key == "vocal") return "VOCAL: ";
        if (key == "rhythm") return "RHYTHM GAME";
        if (key == "customize") return "CUSTOMIZATION";
        if (key == "playlists") return "CUSTOM PLAYLISTS";
        if (key == "gallery") return "GALLERY";
        if (key == "open_chart") return "OPEN .DSC FILE...";
        if (key == "options") return "OPTIONS";
        if (key == "language") return "LANGUAGE";
        if (key == "controls") return "CONTROLS";
        if (key == "visual_theme") return "VISUAL THEME";
        if (key == "bgm_volume") return "BGM VOLUME";
        if (key == "button_volume") return "BUTTON SFX VOL";
        if (key == "hit_sound") return "HIT SOUND";
        if (key == "system_volume") return "SYSTEM SE VOL";
        if (key == "timing_offset") return "TIMING OFFSET";
        if (key == "back") return "BACK TO MENU";
        if (key == "standard") return "STANDARD BUTTONS";
        if (key == "arcade") return "ARCADE: FOUR LANES";
        if (key == "classic") return "CLASSIC: EIGHT BUTTONS";
        if (key == "success") return "SUCCESS";
        if (key == "classic_controls") return "CLASSIC";
        return key;
    }
}
