#pragma once
#include "PlaySession.h"
#include <string_view>

namespace Comfy::PortableDsc
{
    // Text drawn by the port is kept separate from baked AET/sprite artwork.
    // UTF-8 literals allow adding more languages without changing layout code.
    inline std::string_view UiText(UiLanguage language, std::string_view key)
    {
        const bool ru = language == UiLanguage::Russian;
        if (key == "start") return ru ? "НАЧАТЬ РИТМ-ИГРУ" : "START RHYTHM GAME";
        if (key == "vocal") return ru ? "ВОКАЛ: " : "VOCAL: ";
        if (key == "rhythm") return ru ? "РИТМ-ИГРА" : "RHYTHM GAME";
        if (key == "customize") return ru ? "НАСТРОЙКА" : "CUSTOMIZATION";
        if (key == "playlists") return ru ? "ПЛЕЙЛИСТЫ" : "CUSTOM PLAYLISTS";
        if (key == "gallery") return ru ? "ГАЛЕРЕЯ" : "GALLERY";
        if (key == "open_chart") return ru ? "ОТКРЫТЬ .DSC" : "OPEN .DSC FILE...";
        if (key == "options") return ru ? "НАСТРОЙКИ" : "OPTIONS";
        if (key == "language") return ru ? "ЯЗЫК" : "LANGUAGE";
        if (key == "controls") return ru ? "СХЕМА КАСАНИЙ" : "TOUCH LAYOUT";
        if (key == "visual_theme") return ru ? "ОФОРМЛЕНИЕ" : "VISUAL THEME";
        if (key == "bgm_volume") return ru ? "ГРОМКОСТЬ МУЗЫКИ" : "BGM VOLUME";
        if (key == "button_volume") return ru ? "ЗВУК КНОПОК" : "BUTTON SFX VOL";
        if (key == "system_volume") return ru ? "СИСТЕМНЫЕ ЗВУКИ" : "SYSTEM SE VOL";
        if (key == "timing_offset") return ru ? "ЗАДЕРЖКА" : "TIMING OFFSET";
        if (key == "back") return ru ? "НАЗАД" : "BACK TO MENU";
        if (key == "standard") return ru ? "ОБЫЧНЫЕ КНОПКИ" : "STANDARD BUTTONS";
        if (key == "arcade") return ru ? "АРКЕЙД: 4 ПОЛОСЫ" : "ARCADE: FOUR LANES";
        if (key == "classic") return ru ? "КЛАССИКА: 8 КНОПОК" : "CLASSIC: EIGHT BUTTONS";
        if (key == "success") return ru ? "УСПЕХ" : "SUCCESS";
        if (key == "tap_mode") return ru ? "СХЕМА КАСАНИЙ" : "TOUCH LAYOUT";
        return key;
    }
}
