# Project Diva FT • December 19, 2026

**PPD charts now work directly on Windows, Android and iOS.** You can play them without converting them to DSC. This release also improves 3D rendering, adds support for 120 FPS, expands Android GPU compatibility and brings Diva Mod Archive (DMA) song downloads to Android and iOS.

[Join our Discord](https://discord.gg/584Zu9uRX) · [Support the project on DonationAlerts](https://www.donationalerts.com/r/quwerix)

## What's new

### 3D rendering

The engine renders 3D scenes during gameplay. This update improves character shaders, lighting, fog, shadows, bloom and color processing. It also fixes character placement in duets and physics for long skirts. On Windows, you can choose the rendering resolution in **Settings**.

### 120 FPS

Windows now runs without a frame rate cap. Android requests the highest available display refresh rate, and iOS supports up to 120 FPS. To see 120 distinct frames per second, you need a display that supports at least 120 Hz and a device that can sustain that frame rate.

### Android GPU compatibility

The Android APK now bundles ANGLE for all four supported CPU architectures. The game tries ANGLE over Vulkan first and falls back to system OpenGL ES 3 if it cannot open an ANGLE window. Devices with 16 KB memory pages use system GLES.

Tap **ANGLE** in the launcher to test the driver and choose **Use ANGLE** or **System GLES**. The selection applies when you start the game. Use **3D Shaders** to precompile shaders for your selected driver. If you already installed the earlier APK from this release, download the updated APK manually because the release tag has stayed the same.

### Song downloads through the DMA API

On Android and iOS, open **DMA Song Packs**, search for a pack and select it to download. The game extracts ZIP archives into your mods folder automatically. On Android, you can also track the download queue.

## Installing PPD songs

1. Extract the song archive. Keep each song in its own folder. Put at least one binary PPD chart and the matching audio file together. Use `easy.ppd`, `normal.ppd`, `hard.ppd` or `extreme.ppd` for the difficulties you have.
2. Copy the entire song folder into the location below. Create `PPD` if necessary.

| Platform | Example song folder |
| --- | --- |
| Windows | `mods/PPD/My Song/` next to `dsc-win.exe` |
| Android | `Android/data/org.comfy.port/files/rom/mods/PPD/My Song/` by default. If you changed the song root, use `mods/PPD/My Song/` inside it. |
| iOS / iPadOS | Files → On My iPhone or iPad → Project Diva FT → `Mods/PPD/My Song/` |

For example, a song with two difficulties can look like this.

```text
My Song/
├── normal.ppd
├── extreme.ppd
├── song.ogg
├── movie.mp4
└── data.ini
```

Use OGG audio for the widest compatibility. The scanner also recognizes MP3 and WAV. The video and `data.ini` are optional. Set `title` and `authorname` in `data.ini` to supply metadata. Without a title, the game uses the folder name. PPD songs do not require `pv_db.txt`.

On Windows, if you already use an explicit list of mod folders, add a line containing `PPD` to `mods/mounts.txt`, or `mods/PPD` to `mods.txt` next to the executable. Keep the other entries. Restart the game and look for the song in the selector.

## Release files

| Platform | File | Installation |
| --- | --- | --- |
| Windows | `dsc-win.exe` | Place the executable in the game folder alongside your assets. |
| Android | `ProjectDivaFT-Android.apk` | Install the APK. It includes arm64-v8a, armeabi-v7a, x86 and x86_64 builds. |
| iOS / iPadOS | `ProjectDivaFT-iOS.ipa` | Sign the IPA for your device before installing it. |

You need the base game assets to play. See the [README](https://github.com/a11y-74/projectdiva_clone/blob/main/README.md) for setup instructions.

### SHA-256 checksums

```text
02dcb7c466659b25f0af62173793f737d01783356f47078a9000911d1a80ef2e  dsc-win.exe
dc70f5d05c08be7a993141f2bad36b31b7cf5cfb0821422b72c07adfcec92446  ProjectDivaFT-Android.apk
b02e0e226a4331ff3fb56af002954940ca27185de5acdc377a62adf86cbf8b3a  ProjectDivaFT-iOS.ipa
```
