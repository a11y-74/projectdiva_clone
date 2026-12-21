# Project Diva FT

[Download the latest release](https://github.com/a11y-74/projectdiva_clone/releases/latest) · [Join Discord](https://discord.gg/584Zu9uRX) · [Donate via DonationAlerts](https://www.donationalerts.com/r/quwerix)

An open-source multi-platform rhythm game engine and portable client (**Windows PC**, **Linux**, **Android**, and **iOS / iPadOS**) built on top of GPLv3 ComfyEngine / ComfyStudio gameplay mechanics with Future Tone UI support, Tap Mode, Classic Mode and full controller support.

---

## Important Legal / Assets Notice (No SEGA Files Included)

**This repository does NOT contain any copyrighted SEGA, Crypton Future Media, or Fontworks assets** (no `.farc`, `.bin`, `.ogg`, `.mp3`, `.mp4`, `.usm`, `.dsc`, `.wav`, or proprietary fonts).

To launch and play the game, you must provide the required base game assets yourself:
- **Dump / extract them from your own official copy** of *Hatsune Miku: Project DIVA Future Tone* / *Project DIVA Mega Mix+*, **or**
- **Download an external assets pack** (`ProjectDivaFT_Assets.zip` containing `dev_rom/`, `classic/`, `sfx/`, `menu_sfx/`, and menu/result audio) from an external source outside this repository.

Song charts and music are likewise user-supplied via external mod / song packs (`*_pv_db.txt` + `script/` + `sound/` + `movie/`, or standalone `.dsc` + `.ogg`).

---

## Features

- **PPD chart support** on Windows, Android and iOS. [Install PPD songs](#installing-ppd-songs) directly without converting them to DSC.

- **Authentic Future Tone Frontend & HUD**: AET-driven menus, song selector with alphabetical/category filtering, favorites, difficulty switcher (`Default` / `Extra`), alternate vocal/cover selector, animated Modifiers drawer (`No fail`, `Autoplay`), and results screen.
- **Control Schemes**:
  - **Tap Mode** (4-lane touch arcade bar with customizable opacity & icon sets: PS4, Switch, Arrows 1/2)
  - **Classic Mode** (dual-cluster gamepad touch layout with independent left/right cluster glow & diagonal combo zones)
  - **Standard Mode** (automatically enabled at startup when a controller is detected, switchable anytime in Options)
- **Controller & Trigger Mapping**: Full gamepad support on PC, Android, and iOS, including configurable `L1 / R1 / L2 / R2` trigger binds saved in settings.
- **Customization**: Note & tap icon styles, button/slide/chain SFX presets, tap pad opacity, and controller trigger binds — all persisted across restarts.

---

## How to Install & Run

### Linux x86_64

Keep the executable beside your `assets/` and `mods/` folders. The game needs SDL2 and OpenGL ES 3. Run `chmod +x ProjectDivaFT-Linux-x86_64` once, then start it with `./ProjectDivaFT-Linux-x86_64`.

Menu and result music come from the MP3 files in `assets/`. Keep `sfx/`, `menu_sfx/` and `music/` inside that folder. Song previews use OGG audio. Video playback supports unencrypted VP9 USM files.

| Action | Keyboard |
| --- | --- |
| Triangle, Square, Cross, Circle | W A S D, I J K L, or ↑ ← ↓ → |
| Slide left / right | Q / E or U / O |
| Navigate menus | WASD or arrows |
| Confirm / back | Enter or K / Esc or J |
| Pause | Space or Esc |
| Fullscreen | F11 or Alt+Enter |

SDL2 gamepads use the face buttons and D-pad for notes, either stick for slides and Start to pause. Shoulder buttons and triggers follow your in-game bindings.

### Android

The game and shader precompiler use the device's OpenGL ES 3 driver. No launcher setting is required.

For Android builds, Gradle downloads the pinned ANGLE libraries on the first online build and checks them against `AndroidPort/angle.sha256`. The cache lives in `AndroidPort/prebuilt/angle/`. An offline build needs all eight verified files.

1. Install the **Project Diva FT** APK.
2. Open launcher
3. Tap **Import or update assets ZIP** and select the archive. You can use the same button again after installation.
4. To update by copying a file, replace `Android/data/org.comfy.port/files/assets/ProjectDivaFT_Assets.zip` and reopen the launcher. A change in size or modification time triggers import. Existing files with matching names are replaced. Files absent from the ZIP are kept.
5. Put unpacked packs in `files/assets/rom/` and `files/assets/MEGA/` or use **Import mods ZIP**. The original `files/rom/` location still works.
6. Tap **Launch Project Diva FT**.

### iOS / iPadOS (Files App — No Launcher Needed)
1. Sideload the unsigned `ProjectDivaFT-iOS.ipa` (built via GitHub Actions) using AltStore, Sideloadly, or SideStore.
2. Launch **Project Diva FT** once — it automatically creates the required folders inside the iOS **Files** app under **On My iPhone/iPad → Project Diva FT**:
   - `Assets/` — copy `ProjectDivaFT_Assets.zip` here (auto-extracted on launch) or place the extracted `dev_rom/`, `classic/`, `sfx/`, `menu_sfx/`, and `*.mp3` folders/files directly inside.
   - `Mods/` — place your extracted song packs (`<PackName>/rom/pv_db.txt`, `script/`, `sound/`, `movie/`).
   - `songs/` — optional standalone `.dsc` + `.ogg` (+ `.mp4`/`.usm`) files.
3. Tap **Reload / Check Files** (or relaunch the app). If required files are missing, the app displays an on-screen notice explaining which folders need to be populated.

The game also scans `Assets/rom/` and `Assets/MEGA/` inside the app's Files folder.

### Windows PC

The executable also looks for game data in `assets/rom/` and `assets/MEGA/` beside the executable. Both folders may contain a nested `rom/` directory. Existing `mods/` paths still work.

1. Place the extracted base assets into `AndroidPort/app/src/main/assets/` (for local PC development/builds).
2. Build via PowerShell:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File "PortableDsc\build_pc.ps1"
   ```
3. Run `PortableDsc\build-pc\dsc-win.exe`.

---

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

## Credits

- **Game Development, Design & Ports:** `quwerix`
- **Gameplay Code & Core Mechanics:** `samyuu` *(based on GPLv3 open-source ComfyStudio / ComfyEngine code)*
- **Base of 3D Render:** `korenkonder` *(based on DivaGL)*
- **Links:**
  - Telegram: [@qwrxw](https://t.me/qwrxw)
  - YouTube: [@qwrxw](https://www.youtube.com/@qwrxw)
  - TikTok: [@_quwerix](https://www.tiktok.com/@_quwerix)

---

## License

This project is free and open-source software, licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for the full license text.

*Hatsune Miku* and *Project DIVA* are trademarks of Crypton Future Media, INC. and SEGA Corporation. This project is an independent, non-commercial open-source reimplementation and is not affiliated with or endorsed by SEGA or Crypton Future Media.
