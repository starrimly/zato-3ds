<h1 align="center">Z.A.T.O. // 3DS</h1>

<p align="center">
  <sub>
    An unofficial native C++17 engine for <i>Z.A.T.O. // I Love the World and Everything In It</i><br>
    on New Nintendo 3DS. No Ren'Py runtime and no emulator.
  </sub>
</p>

<p align="center">
  <strong>English</strong> |
  <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <img alt="Platform: New 3DS" src="https://img.shields.io/badge/Platform-New%203DS-A33A3A?style=flat-square">
  <img alt="Engine: C++17 and libctru" src="https://img.shields.io/badge/Engine-C%2B%2B17%20%26%20libctru-335C81?style=flat-square">
  <a href="LICENSE"><img alt="License: MIT (code only)" src="https://img.shields.io/badge/License-MIT%20%28Code%20Only%29-2F6B4F?style=flat-square"></a>
  <img alt="Original game: Steam freeware" src="https://img.shields.io/badge/Original%20Game-Steam%20Freeware-1B2838?style=flat-square">
</p>

<p align="center"><img src="docs/assets/promo.png" alt="Z.A.T.O. running on a New Nintendo 3DS" width="92%"></p>

## About

*Z.A.T.O. // I Love the World and Everything In It* is a free visual novel on Steam (AppID [4122860](https://store.steampowered.com/app/4122860/)). The engine runs on a New Nintendo 3DS using game data extracted from your own copy. It is written from scratch in C++17 on top of libctru, Citro2D, Citro3D, NDSP and libjpeg. Ren'Py is not used on the console.

A Python toolchain does the conversion on the PC. It compiles the game script into `.zbin` bytecode, builds aligned `.zstr` string tables, bakes textures to `.t3x` and encodes audio to IMA-ADPCM. The 3DS only reads the baked formats, so the runtime does no script parsing or asset conversion.

## Rendering and hardware

- `osSetSpeedupEnable(true)` runs at startup to unlock the New 3DS 804 MHz clock and L2 cache.
- The top screen defaults to 800×240 wide mode. Text is rendered at a 2:1 glyph scale to use the extra horizontal space.
- Raising the 3D slider switches the top screen to 400×240 per-eye rendering. The target is rebuilt at the current eye separation, and four parallax layers plus the snow particles move with it.
- Backgrounds, sprites and UI are baked as ETC1 or ETC1A4 textures (`.t3x`). A background worker on Core1 checks 5–8 dialogue lines ahead and preloads their textures.

## Audio and video

- BGM, sound effects and the video track are transcoded offline to 24 kHz IMA-ADPCM. The CPU decodes the samples and NDSP plays each stream on its own channel.
- An `aptHook` handles sleep and lid close: audio and video are suspended, then resumed when the system wakes.
- The 58-second opening is a 512×256 JPEG sequence. `libjpeg` decodes each frame in software, synchronized with the 24 kHz IMA-ADPCM track.
- No hardware video decoder is used.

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
| Hold `D-Right` | Fast-forward |
| `Start` + `Select` | Exit to the HOME Menu or Homebrew Launcher |

The English lines are produced locally from the Steam data and are not committed. The repository includes a community Simplified Chinese table with 11,951 lines in `translations/zh_cn.json`; it is applied during the build, not downloaded at runtime. Language changes take effect immediately and are saved with the game settings.

## Build from Source

This repository contains the engine and tools only. It does **not** include any of the original game's art, audio, video or English script, and it does not ship a prebuilt `.cia`. You need the free Steam release (AppID `4122860`).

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
- This repository does not distribute any copyrighted game assets or prebuilt `.cia` files.
- If a rights holder believes this project is inappropriate or infringing, please open an Issue or contact the author. The project will be changed or taken down promptly.

The [MIT license](LICENSE) covers the original engine and toolchain source in this repository only. It grants no rights to the game's assets; see the exclusion note at the end of the license.

## Credits

- Original game, art, music and script: FERRY // NOPANAMAMAN.
- Native engine, tooling and packaging: starrim.
- Simplified Chinese translation: community contributors.
- Built with devkitPro/devkitARM, libctru, Citro2D, Citro3D, NDSP and libjpeg.
