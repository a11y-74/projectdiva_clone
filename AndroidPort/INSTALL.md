# Android game installation

The APK is built from `PortableDsc`'s C++ gameplay/rendering core and the
existing `DrawFrontendUI` / `HitTestFrontendUI` menu renderer. The platform
adapter in `AndroidPort` implements the Android input, media, native catalogue
and filesystem integration; it does not modify the engine's menu architecture.

The local release build is `app/build/outputs/apk/release/app-release.apk`.
It uses the same local Android debug signing key as the previously installed
debug APK so it can be installed with `adb install -r` without deleting song
data. It is **not** signed for Play Store distribution; provide a dedicated
private signing key for public releases.

The movie and GLES UI use one centred 16:9 rectangle, with black bars instead
of stretched or cropped content. A narrow, minimal control rail sits entirely
in the left black bar (Back, Pause, menu Up/Down/Confirm); it does not cover the
game. Native AET touch pads are on by default and have small circular hit
areas near their visible icons. Touch slides remain held until the finger is
released, so chain sliders can advance across frames. Song rows/difficulty
tabs and pause/result menus still respond to taps on their original artwork.
Menu actions use the game's original `se_ft` sound bank, with WAV fallback.
In Tap Mode the area from 40% of the 16:9 game viewport down is split into four
contiguous lanes. Each finger has its own held input: simultaneous notes and
immediate repeated taps work without an input cooldown. The original 35 ms
volume attenuation for fast repeated button/slide sounds is retained.

Android gamepads including DualShock map face buttons to Triangle/Square/
Cross/Circle, L1/R1 or analog sticks/triggers to left/right sliders, Options
to Pause, and D-pad/left stick to menu navigation.

The supplied mod `rom` directory is approximately **9.9 GB**. It cannot fit in
one normal APK. Copy it separately to the application's external-files
directory; no broad-storage permission is needed:

```powershell
cd AndroidPort
.\gradlew.bat :app:assembleRelease
powershell -NoProfile -ExecutionPolicy Bypass -File .\install_with_pack.ps1 -RomPath 'C:\new mod song pack — копия — копия — копия\МОГАЮ ВИКУСЮ\01001CC00FA1A000\romfs\rom_switch_dlc\dlc_patch\rom'
```

ADB and sufficient free storage on the phone are required. The installed
layout is `/sdcard/Android/data/org.comfy.port/files/rom/`, containing
`*_pv_db.txt`, `script/`, `sound/song/`, `movie/`, `2d/`. The APK also includes
the `dev_rom` UI/HUD resources and button sound archives used by `PortableDsc`.
The app reads metadata through `LoadModSongPack` and the selected DSC through
`PlaySession`; audio/video play from the matching files on the device.

Some entries in the supplied database reference missing files. The app
skips unavailable charts; a song without OGG or MP4 can start without that
media but cannot reproduce the original audiovisual experience.
`PortableDsc/test_mod_pack.ps1` found 86 songs, 186 valid charts and three
referenced but missing charts in the supplied pack.
