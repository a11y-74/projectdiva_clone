# Project Diva FT

An open-source multi-platform rhythm game engine and portable client (**Windows PC**, **Android**, and **iOS / iPadOS**) built on top of GPLv3 ComfyEngine / ComfyStudio gameplay mechanics with Future Tone UI support, Tap Mode, Classic Mode, Click Between Frames (CBF) input timing, and full controller support.

---

## Important Legal / Assets Notice (No SEGA Files Included)

**This repository does NOT contain any copyrighted SEGA, Crypton Future Media, or Fontworks assets** (no `.farc`, `.bin`, `.ogg`, `.mp3`, `.mp4`, `.usm`, `.dsc`, `.wav`, or proprietary fonts).

To launch and play the game, you must provide the required base game assets yourself:
- **Dump / extract them from your own official copy** of *Hatsune Miku: Project DIVA Future Tone* / *Project DIVA Mega Mix+*, **or**
- **Download an external assets pack** (`ProjectDivaFT_Assets.zip` containing `dev_rom/`, `classic/`, `sfx/`, `menu_sfx/`, and menu/result audio) from an external source outside this repository.

Song charts and music are likewise user-supplied via external mod / song packs (`*_pv_db.txt` + `script/` + `sound/` + `movie/`, or standalone `.dsc` + `.ogg`).

---

## Features

- **Authentic Future Tone Frontend & HUD**: AET-driven menus, song selector with alphabetical/category filtering, favorites, difficulty switcher (`Default` / `Extra`), alternate vocal/cover selector, animated Modifiers drawer (`No fail`, `Autoplay`), and results screen.
- **Control Schemes**:
  - **Tap Mode** (4-lane touch arcade bar with customizable opacity & icon sets: PS4, Switch, Arrows 1/2)
  - **Classic Mode** (dual-cluster gamepad touch layout with independent left/right cluster glow & diagonal combo zones)
  - **Standard Mode** (automatically enabled at startup when a controller is detected, switchable anytime in Options)
- **Controller & Trigger Mapping**: Full gamepad support on PC, Android, and iOS, including configurable `L1 / R1 / L2 / R2` trigger binds saved in settings.
- **Click Between Frames (CBF)** sub-frame input timestamping and strict audio-master PV synchronization (MP4 and VP9 `.usm`).
- **Customization**: Note & tap icon styles, button/slide/chain SFX presets, tap pad opacity, and controller trigger binds — all persisted across restarts.

---

## How to Install & Run

### Android (Material You Launcher)
1. Install the **Project Diva FT** APK.
2. Open the app — the built-in **Material You launcher** will greet you.
3. Under **Game assets (Required)**, tap **Import assets ZIP** and choose `ProjectDivaFT_Assets.zip` (or tap **Select assets folder** to point to your extracted folder).
4. Under **Mods & song packs**, tap **Select mods folder** (or **Import mods ZIP**) to add your song packs.
5. Tap **Launch Project Diva FT**.

### iOS / iPadOS (Files App — No Launcher Needed)
1. Sideload the unsigned `ProjectDivaFT-iOS.ipa` (built via GitHub Actions) using AltStore, Sideloadly, or SideStore.
2. Launch **Project Diva FT** once — it automatically creates the required folders inside the iOS **Files** app under **On My iPhone/iPad → Project Diva FT**:
   - `Assets/` — copy `ProjectDivaFT_Assets.zip` here (auto-extracted on launch) or place the extracted `dev_rom/`, `classic/`, `sfx/`, `menu_sfx/`, and `*.mp3` folders/files directly inside.
   - `Mods/` — place your extracted song packs (`<PackName>/rom/pv_db.txt`, `script/`, `sound/`, `movie/`).
   - `songs/` — optional standalone `.dsc` + `.ogg` (+ `.mp4`/`.usm`) files.
3. Tap **Reload / Check Files** (or relaunch the app). If required files are missing, the app displays an on-screen notice explaining which folders need to be populated.

### Windows PC
1. Place the extracted base assets into `AndroidPort/app/src/main/assets/` (for local PC development/builds).
2. Build via PowerShell:
   ```powershell
   powershell -NoProfile -ExecutionPolicy Bypass -File "PortableDsc\build_pc.ps1"
   ```
3. Run `PortableDsc\build-pc\dsc-win.exe`.

---

## Credits

- **Game Development, Design & Ports:** `quwerix`
- **Gameplay Code & Core Mechanics:** `samyuu` *(based on GPLv3 open-source ComfyStudio / ComfyEngine code)*
- **Links:**
  - Telegram: [@qwrxw](https://t.me/qwrxw)
  - YouTube: [@qwrxw](https://www.youtube.com/@qwrxw)
  - TikTok: [@_quwerix](https://www.tiktok.com/@_quwerix)

---

## License

This project is free and open-source software, licensed under the **GNU General Public License v3.0 (GPLv3)**. See [LICENSE](LICENSE) for the full license text.

*Hatsune Miku* and *Project DIVA* are trademarks of Crypton Future Media, INC. and SEGA Corporation. This project is an independent, non-commercial open-source reimplementation and is not affiliated with or endorsed by SEGA or Crypton Future Media.
