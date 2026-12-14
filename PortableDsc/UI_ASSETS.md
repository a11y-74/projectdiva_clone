# MM+ UI integration

The supplied `diva_main` contains Future Tone leftovers in `rom_ps4` and
`rom_ps4_patch`, plus newer Mega Mix+/Steam UI and English language overlays.
The game's source directory is never modified.

## Import

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File PortableDsc/import_mmplus_ui.ps1 -Source "E:\SteamLibrary\steamapps\common\Hatsune Miku Project DIVA Mega Mix Plus\diva_main"
```

The importer removes **only the outer CPK-entry AES-256-CBC layer** found in
this raw extraction. Native FARC encryption/compression, SPR, AET and font
formats remain unchanged and use the project's ComfyLib loaders.
The CPK entry format is documented by MikuMikuLibrary's
`MikuMikuLibrary/Archives/CriMw/CpkArchive.cs`.

- Destination: `AndroidPort/app/src/main/assets/dev_rom`.
- Original destination files: `PortableDsc/asset-backups/`.
- Asset provenance: `dev_rom/mmplus-ui-manifest.tsv`.
- Overlays are applied oldest to newest, separately for `2d` and `2d_en`.
- Project-local packs now precede older external test packs (e.g. Videos).
- No models, movies, music, charts or full game data are copied.
- Keep imported proprietary assets local; do not redistribute them.

## Implemented

- Original PV titles via ComfyLib's `GmPvListDB` (`gm_pv_list.bin`).
- Original selected-song background, jacket and title/credit artwork via
  `spr_sel_pvNNN.farc` and the `song_bg`, `song_jk`, `song_logo` AET segments.
- One selected-song atlas at a time; missing/custom PVs clear previous artwork.
- AET-positioned list titles and sprite digits for song counters and records.
- Default Miku module 000 preview, not the random-Miku silhouette/filter icon.
- No overlapping EXTREME/EXTRA EXTREME tabs.
- Native PS4 option plates, header/footer and background where available.
  Settings rows remain port-specific, not an exact reproduction of all FT submenus.
- Steam AET fallback names for title/background and original PS4 menu footers.
- Frontend diagnostic labels hidden by default; **F3** toggles them on PC.
- Explicit texture-cache release before language/selection reloads; core HUD
  references and practice-number font texture are rebuilt on reload.

## Still not an exact reproduction

- PS4 menu/option sprites in this extraction are Japanese. The English Steam
  overlays do not include an English `spr_ps4_menu.farc`. They are not falsely
  duplicated into `2d_en`. Title screen currently uses the genuine MM+ layout.
- Menu character is still the original static 2D artwork, not a 3D scene.
- Additional font atlases are imported, but general UI text still uses Font36.
- `pv_db_switch.txt` in this extraction describes Mix Mode difficulties.
  It is **not** a source of standard rhythm-game star ratings. Unknown ratings
  remain unknown; they are not guessed from note count.
- `SongSelectorEntry` accepts ratings/records, but persistent personal records
  and complete standard-mode PV metadata are not implemented. Missing records
  show dashes, not invented scores.
- Full transition state machines, controller-glyph substitution and Tap Mode
  HUD work remain separate.

## Verification

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File PortableDsc/build_pc.ps1 -Run
```

`dsc-ui-test` also accepts `dev_rom` and a screenshot prefix:

```powershell
PortableDsc/build-pc/dsc-ui-test.exe AndroidPort/app/src/main/assets/dev_rom PortableDsc/build-pc/frontend
```

This renders four frontend screens in EN/JP, custom/empty catalogs, and compares
selected-song pixels before and after EN -> JP -> custom -> empty -> EN reload.
With only the first argument it dumps the original AET/SPR/font metadata through
ComfyLib for inspection. No Android APK is built by these PC checks.
