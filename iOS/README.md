# iPadOS native port — current state

The iOS application is now written in Objective-C++/C++ (no Kotlin or JNI in
the iOS target). `GameViewController.mm` replaces the Android activity for
song selection, touch, foreground/background, audio/video transport and the
display link. `GameRuntime.cpp` uses the real portable DSC parser, PlaySession,
TargetRenderHelper, existing GLES3 sprite backend and bundled assets. Song
packs are discovered from `Documents/` and `Documents/mods/<name>/rom/`;
`Documents/songs/` also accepts `pv_db.txt` packs or a `.dsc` next to an
identically prefixed `.ogg` (e.g. `pv_096_extreme.dsc` + `pv_096.ogg`).
The sample chart can be selected without a mod pack. `AudioUnitPlayer.mm`
decodes OGG with the checked-in stb_vorbis and mixes the bundled SFX.

**Not yet validated as a complete, playable iPad 9 port.** No macOS runner,
iOS SDK or iPad is available in this Windows working directory. Xcode build,
on-device GPU resource loading, touch/chart scoring, audiovisual latency and
background safety still need an actual macOS build and device run. The HUD
has a compact 4:3 variant and the note X positions are remapped; the original
pause/result AET art and trajectories may still need layout corrections.
Song selection and pause controls currently use UIKit rather than the
requested fully engine-rendered, anchored AET menus.
Audio timeline currently counts submitted samples, not measured DAC output
timestamps. Real-time PV texture upload uses VideoToolbox/GL texture cache
for supported MP4 codecs. Arbitrary mod codec support is not guaranteed.
These are blockers to calling the port “finished”.
Clear VP9-in-IVF `.usm` files are demultiplexed by `UsmVideo.cpp` and decoded
with a pinned libvpx build, then streamed as GLES3 YUV textures. Unlike MP4,
this is **software decoding** (not VideoToolbox hardware); on iPad 9 PV
frame rate and battery impact must be measured on-device. Encrypted USM,
other codecs and high-bit-depth VP9 are rejected explicitly.
Video defaults to Aspect Fill; write `1` to
`Documents/config/pv_aspect_fit.txt` to choose Aspect Fit, then restart.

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
  CODE_SIGN_IDENTITY="" CODE_SIGNING_REQUIRED=NO CODE_SIGNING_ALLOWED=NO \
  CONFIGURATION_BUILD_DIR="$PWD/build-out"
mkdir -p Payload
cp -R build-out/ProjectDiva.app Payload/
zip -qr ProjectDiva-iPadOS.ipa Payload
```

`.github/workflows/build-ios.yml` configures the same build on macOS and,
**if it succeeds**, publishes `ProjectDiva-iPadOS-ipa` under its Actions run.
This checkout is not a git repository, so the workflow cannot be executed
until the project is pushed to a GitHub repository. After installation, put
user-owned mods under Files → On My iPad → ProjectDiva → mods, then tap
“Refresh mods” in the song list (or relaunch the app). A free Apple ID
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
