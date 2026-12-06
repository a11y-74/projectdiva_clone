# iPadOS native port — current state

The iOS application is now written in Objective-C++/C++ (no Kotlin or JNI in
the iOS target). `GameViewController.mm` replaces the Android activity for
touch, foreground/background, audio/video transport and the display link.
`GameRuntime.cpp` renders and hit-tests the original `PortableDsc::DrawFrontendUI`
AET menus instead of the temporary UIKit song list, and uses the DSC parser, PlaySession,
TargetRenderHelper, existing GLES3 sprite backend and bundled assets. Song
packs are discovered from `Documents/` and `Documents/mods/<name>/rom/`;
`Documents/songs/` also accepts `pv_db.txt` packs or a `.dsc` next to an
identically prefixed `.ogg` (e.g. `pv_096_extreme.dsc` + `pv_096.ogg`).
The sample chart can be selected without a mod pack. `AudioUnitPlayer.mm`
decodes OGG with the checked-in stb_vorbis and mixes the bundled SFX.

**Not yet validated as a complete, playable iPad 9 port.** GitHub Actions
builds and packages this tree; no iPad is available here. On-device GPU
resource loading, touch/chart scoring, audiovisual latency and background
safety still need device verification.

Gameplay now uses the Android port's tablet layout: the 1920x1080 stage keeps
its native proportions and is anchored to the top of the 1920x1440 virtual
screen, while the bottom HUD (energy gauge, percentage digits, frame bottom and
AET touch pads) is shifted down into the extra 360-unit band by
`ArcadeHUDData::BottomOffset`. Because the stage is not rescaled, note
trajectories and sprite sizes stay identical to the source. Frontend AET
screens remain vertically centered at native proportions. Menu taps, note
lanes, pause/result menus and frontend hit-testing use the same virtual
coordinates as their drawing. This layout still needs visual confirmation on
a real 4:3 iPad.

Alternate vocals from `pv_db.txt` are selectable on the song screen and switch
the decoded guide-vocal track; the guide vocal mutes after Bad/Awful hits and
returns on Cool/Fine/Safe, as on Android. The AET loading composition is shown
while audio/PV warm up. Frontend navigation uses the original
`se_ft_sys_*`/`se_ft_music_selector_*` sounds decoded from `se_ft.farc`, with
the supplied menu WAVs layered on top. The PlayStation Store entry in the main
menu opens the Files app so `Documents/mods` and `Documents/songs` are
reachable without a Mac. Song preview audio and the title-menu voice are still
not implemented, and pixel-exact iPad UI adaptation remains unfinished.
**This is not a full port.**
Audio timeline currently counts submitted samples, not measured DAC output
timestamps. MP4 uses background AVPlayer decode and CVOpenGLESTextureCache
instead of blocking the UI for each VideoToolbox frame. Arbitrary mod codec
support is not guaranteed. These are blockers to calling the port “finished”.
Clear VP9-in-IVF `.usm` files are demultiplexed by `UsmVideo.cpp` and decoded
with a pinned libvpx build on a worker thread, then streamed as GLES3 YUV
textures. Unlike MP4, this is **software decoding**; on iPad 9 PV
frame rate and battery impact must be measured on-device. Encrypted USM,
other codecs and high-bit-depth VP9 are rejected explicitly.
Video defaults to uniform Aspect Fit and is top-anchored to the same
1920x1080 stage as the chart, so notes stay over the PV instead of drifting
against a centered letterbox. No chart/video quad is stretched horizontally.
The temporary `Documents/config/pv_aspect_fit.txt` can be set to `fill` to
explicitly crop the video instead.

Assets under `AndroidPort/app/src/main/assets/{dev_rom,classic,sfx}` plus the
sample PV/chart/OGG are copied to the iOS bundle by CMake. Ship only assets
you have permission to distribute; an unsigned IPA is only a packaging
format and requires AltStore/Sideloadly to sign it with your Apple ID.

## Unsigned build (macOS, Xcode and iOS SDK required)

From the repository root:

```sh
bash iOS/build-libvpx.sh
cmake -B build-ios -G Xcode -DCMAKE_SYSTEM_NAME=iOS \
  -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_OSX_DEPLOYMENT_TARGET=15.0 \
  -DCMAKE_XCODE_ATTRIBUTE_CODE_SIGNING_ALLOWED=NO
xcodebuild -project build-ios/ProjectDiva.xcodeproj -scheme ProjectDiva \
  -configuration Release -sdk iphoneos -arch arm64 build \
  CODE_SIGN_IDENTITY="" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO
app="$(find build-ios -type d -name ProjectDiva.app -print -quit)"
mkdir -p Payload
cp -R "$app" Payload/
zip -qr ProjectDiva-iPadOS.ipa Payload
```

`.github/workflows/build-ios.yml` configures the same build on macOS and,
**if it succeeds**, publishes `ProjectDiva-iPadOS-ipa` under its Actions run.
The GitHub repository is `a11y-74/ios-diva`. After installation, put
user-owned mods under Files → On My iPad → ProjectDiva → mods, then
long-press the title/song screen for 1.5 seconds to refresh (or relaunch).
A free Apple ID
may require periodic re-signing.

Typical Files layout (unzip the mod on iPad first):

```text
ProjectDiva/
  README_MODS.txt
  mods/
    MyMod/
      rom/
        pv_db.txt
        script/pv_3538_extreme.dsc
        sound/pv_3538.ogg
        movie/pv_3538.usm
        2d/spr_sel_pv3538.farc
  songs/
    pv_096_extreme.dsc
    pv_096.ogg
    pv_096.mp4
```

Paths in `pv_db.txt` must match the unpacked files (they normally start with
`rom/`). The loader uses the native `LoadModSongPack` parser; when `pv_db.txt`
names an absent MP4, it tries the same path with `.usm`. Standalone charts in
`Documents/songs/` use the matching audio/movie stem and do not require a PVDB.
