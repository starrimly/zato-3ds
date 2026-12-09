<h1 align="center">Z.A.T.O. // 3DS</h1>

<p align="center">
  <sub>
    An unofficial native C++17 engine for <i>Z.A.T.O. // I Love the World and Everything In It</i><br>
    on Nintendo 3DS / 2DS (Old &amp; New 3DS Enhanced). No Ren'Py runtime and no emulator.
  </sub>
</p>

<p align="center">
  <strong>English</strong> |
  <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <img alt="Platform: All 6 3DS/2DS Models" src="https://img.shields.io/badge/Platform-Old%20%26%20New%203DS%2F2DS-A33A3A?style=flat-square">
  <img alt="Engine: C++17 and libctru" src="https://img.shields.io/badge/Engine-C%2B%2B17%20%26%20libctru-335C81?style=flat-square">
  <img alt="Version: v2.2.0" src="https://img.shields.io/badge/Release-v2.2.0-E8D47A?style=flat-square">
  <a href="LICENSE"><img alt="License: MIT (code only)" src="https://img.shields.io/badge/License-MIT%20%28Code%20Only%29-2F6B4F?style=flat-square"></a>
</p>

<p align="center"><img src="docs/assets/promo.png" alt="Z.A.T.O. running on a New Nintendo 3DS" width="92%"></p>

## About

*Z.A.T.O. // I Love the World and Everything In It* is a free visual novel on Steam (AppID [4122860](https://store.steampowered.com/app/4122860/)). The engine runs on a New Nintendo 3DS using game data extracted from your own copy. It is written from scratch in C++17 on top of libctru, Citro2D, Citro3D, NDSP and libjpeg. Ren'Py is not used on the console.

A Python toolchain does the conversion on the PC. It compiles the game script into `.zbin` bytecode, builds aligned `.zstr` string tables, bakes textures to `.t3x` and encodes audio to IMA-ADPCM. The 3DS only reads the baked formats, so the runtime does no script parsing or asset conversion.

## v2.1 Verified Metrics (`docs/build_metrics.json`)

| Metric | Value | Notes |
| --- | --- | --- |
| **Native Codebase** | **8,193 LOC** C++17 + **6,098 LOC** Python | 0 Ren'Py runtime, 18 C++ files + 19 toolchain scripts |
| **Compiled Script** | **17,514 ops** (`214,319 B`) | 10 chapters, 13 animations, 46 CG gallery entries, 0 missing assets |
| **Bilingual Localization** | **11,975 / 11,975 (100.0%)** | First-run language selector + instant `[L]` switching |
| **True Wide & 3D Art** | **209** `800×240` ETC1 BGs/CGs (528 total `.t3x`) | 1:1 physical subpixel wide mode + 4-layer adjustable 3D parallax |
| **Font Memory Budget** | **5 atlas pages (5.0 MiB RAM)** | 16,860 glyphs across all regular + full-CJK wide 12/14/16px tiers |
| **Audio Architecture** | **NDSP + CSND auto-fallback** | 84 IMA-ADPCM WAVs; plays out-of-the-box even without `dspfirm.cdc` |
| **Hardware Support** | **All 6 3DS/2DS models** | Single New-3DS-Enhanced CIA (`64MB` Compact / `124MB 804MHz` Full) |
| **Release Package** | **`151.79 MiB` CIA** / `122,928 B` 3D Banner | Gate 1 binary audit & Gate 2 17,514-op headless VM test passed |

## Rendering and hardware

- **All 6 3DS/2DS Models**: Runtime `HardwareProfile` (`APT_CheckNew3DS` + `CFGU_GetSystemModel`) enables `804 MHz` + L2 + 40-slot/20 MiB texture cache on New 3DS/XL/New 2DS XL, and `Compact` 16-slot/8 MiB cache + `libjpeg` 1/2 IDCT video decoding on Old 3DS/XL/2DS.
- **True 800×240 Wide Mode & 4-Layer 3D**: 96 full-screen backgrounds/CGs are baked at physical `800×240` ETC1 for 1:1 subpixel sharpness in 2D wide mode (and hardware 2× supersampling in 400×240 3D mode). Raising the 3D slider drives 4 adjustable parallax layers (`+3.5 / +0.6 / -1.2..+2.2 / -2.2 × depth_strength`) across gameplay, title screen, and gallery.
- **Soviet Analog Film UI**: Built from 23 Steam-original GUI assets with 9-slice scaling, luminance-keyed seals, flood-dewhite CRT cassette save slots (`Save v3` with CRC32 & enum validation), an Archive Sub-screen (default), optional Quick Grid, and a pure Bottom-Screen Reader.

## Audio and video

- **Zero-Mute Dual Backend**: Tries `ndspInit()` first; if `sdmc:/3ds/dspfirm.cdc` is absent, automatically falls back to native `csndInit()` with tiered linear heap allocation so audio works out-of-the-box on every console.
- **58s Opening Video**: Baseline JPEG sequence decoded by `libjpeg` (full `400×240` on New 3DS, `1/2 IDCT` `200×120` on Old 3DS) synchronized to the 24 kHz IMA-ADPCM audio master clock.

## Reading and controls

The lower screen is a touch panel for language, subtitle position, quick save/load, auto-play, backlog and the system menu. The main button bindings are below.

| Input | Action |
| --- | --- |
| `L` | Cycle language: EN → EN+ZH → ZH |
| Hold `R` | Show the Chinese line while held |
| `Select` | Toggle subtitle position: top-screen subtitles or lower-screen text with a clean top image |
| `A` | Advance; completes the current text reveal first |
| `B` | Hide the interface |
| `X` | Backlog |
| `Y` | Auto-play |
| `ZL` / `ZR` | Quick save / quick load |
| `Start` | System menu (save slots, chapter jump, gallery, settings) |
| `D-Left / D-Right` (or Circle Pad) | Step rollback / advance (skips transitions & pauses); hold for fast-rewind / fast-forward |
| `Start` + `Select` | Exit to the HOME Menu or Homebrew Launcher |

The English lines are produced locally from the Steam data and are not committed. The repository includes a community Simplified Chinese table with 11,951 lines in `translations/zh_cn.json`; it is applied during the build, not downloaded at runtime. Language changes take effect immediately and are saved with the game settings.

## Build from Source

This repository contains the engine and tools only. It does **not** include any of the original game's art, audio, video or English script (prebuilt `.cia` packages are published on the GitHub Releases page). To build from source, you need the free Steam release (AppID `4122860`).

### Requirements

- Windows 10/11 with PowerShell. `pack_cia_win.py` uses the native Windows `makerom.exe`.
- Python 3 with Pillow, NumPy and requests. `ffmpeg` must be on `PATH` for audio and video baking.
- Docker Desktop with the `devkitpro/devkitarm:latest` image.
- A copy of the game obtained through Steam.

### Steps

1. Install the game with Steam and locate its `game` directory.
2. Unpack the `.rpa` archives and extract the script IR into the ignored `raw_steam_assets/` directory:

   ```powershell
   python .\tools\rpa_unpack.py --steam-game-dir "D:\Steam\steamapps\common\Z.A.T.O.  I Love the World and Everything In It\game"
   python .\tools\rpyc_extract.py
   ```

3. Bake the assets, compile the engine and package the build:

   ```powershell
   .\scripts\build_all.ps1
   ```

`build_all.ps1` bakes textures, script, banner and audio, runs the devkitARM container, then calls `scripts/pack_cia_win.py`. The results are written to `dist/` as `zato-3ds.cia` and `zato-3ds.3dsx`.

The container step can also be run on its own. Adjust the Docker path if it differs on your machine:

```powershell
& "C:\Program Files\Docker\Docker\resources\bin\docker.exe" run --rm -v "${PWD}:/work" devkitpro/devkitarm:latest bash -lc "sed -i 's/\r$//' /work/scripts/docker_build_3ds.sh && bash /work/scripts/docker_build_3ds.sh"
python .\scripts\pack_cia_win.py
```

CIA packing has to run on Windows because `makerom.exe` is a Windows binary. `pack_cia_win.py` fetches it if `tools/win_bin/makerom.exe` is missing and checks the finished ExHeader.

For installation, copy the `.3dsx` to `/3ds/zato-3ds/` on the SD card and start it from the Homebrew Launcher, or install the `.cia` with FBI.

## Repository layout

```text
source_engine/   C++17 engine, Makefile and generated UI string header
tools/           offline bakers for RPA/RPYC, textures, script, audio, video and banner
scripts/         build_all.ps1, container build, CIA packaging and ftpd deployment
translations/    community zh_cn.json; en.json is generated locally and ignored
assets_native/   banner/icon sources and zato.rsf; generated files are ignored
docs/            architecture notes, audit reports and the promo image
```

Build output under `dist/`, the local `release/` directory, `translations/en.json` and generated `assets_native/` files are ignored by Git. `assets_native/zato.rsf` stays tracked.

## Notes

- New 3DS / New 3DS XL is the primary target. The 800×240 wide mode and stereo parallax rely on the 3D parallax barrier.
- On 2DS / New 2DS XL (no parallax barrier), the engine falls back to 400×240 and disables wide and 3D output.
- Menus, the gallery and the save screen are rebuilt for the two 3DS screens; the Ren'Py UI is not reproduced pixel for pixel.
- The port has no network features.

## Copyright & Disclaimer

- All artwork, music, script and intellectual property in *Z.A.T.O. // I Love the World and Everything In It* belong to the original author, **FERRY // NOPANAMAMAN**.
- This project is a third-party, unofficial technical port by **starrim**. It is intended for Nintendo 3DS homebrew development study and technical exchange only. Commercial use is strictly prohibited.
- This repository's source tree does not distribute any copyrighted game assets; prebuilt `.cia` packages are published under GitHub Releases.
- If a rights holder believes this project is inappropriate or infringing, please open an Issue or contact the author. The project will be changed or taken down promptly.

The [MIT license](LICENSE) covers the original engine and toolchain source in this repository only. It grants no rights to the game's assets; see the exclusion note at the end of the license.

## Credits

- Original game, art, music and script: FERRY // NOPANAMAMAN.
- Native engine, tooling and packaging: starrim.
- Simplified Chinese translation: community contributors.
- Built with devkitPro/devkitARM, libctru, Citro2D, Citro3D, NDSP and libjpeg.
