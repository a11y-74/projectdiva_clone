# Editable UI text

The port-owned translated strings live in `Strings.h`. Translate the values,
not the keys. The English/Japanese fallback currently uses the English column.

| Key | English | Russian |
| --- | --- | --- |
| start | START RHYTHM GAME | НАЧАТЬ РИТМ-ИГРУ |
| vocal | VOCAL: | ВОКАЛ: |
| rhythm | RHYTHM GAME | РИТМ-ИГРА |
| customize | CUSTOMIZATION | НАСТРОЙКА |
| playlists | CUSTOM PLAYLISTS | ПЛЕЙЛИСТЫ |
| gallery | GALLERY | ГАЛЕРЕЯ |
| open_chart | OPEN .DSC FILE... | ОТКРЫТЬ .DSC |
| options | OPTIONS | НАСТРОЙКИ |
| language | LANGUAGE | ЯЗЫК |
| controls | TOUCH LAYOUT | СХЕМА КАСАНИЙ |
| visual_theme | VISUAL THEME | ОФОРМЛЕНИЕ |
| bgm_volume | BGM VOLUME | ГРОМКОСТЬ МУЗЫКИ |
| button_volume | BUTTON SFX VOL | ЗВУК КНОПОК |
| hit_sound | HIT SOUND | ЗВУК ПОПАДАНИЯ |
| system_volume | SYSTEM SE VOL | СИСТЕМНЫЕ ЗВУКИ |
| timing_offset | TIMING OFFSET | ЗАДЕРЖКА |
| back | BACK TO MENU | НАЗАД |
| standard | STANDARD BUTTONS | ОБЫЧНЫЕ КНОПКИ |
| arcade | ARCADE: FOUR LANES | АРКЕЙД: 4 ПОЛОСЫ |
| classic | CLASSIC: EIGHT BUTTONS | КЛАССИКА: 8 КНОПОК |
| success | SUCCESS | УСПЕХ |
| tap_mode | TOUCH LAYOUT | СХЕМА КАСАНИЙ |

Original game artwork (`aet_*.bin`, `spr_*.farc`) contains additional text
baked into image assets; it cannot be translated by changing `Strings.h`.
Those archives are deliberately left in place so their loader paths remain valid.
