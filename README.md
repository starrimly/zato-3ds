<p align="center">
  <img src="docs/assets/promo.png" alt="Z.A.T.O. running on a New Nintendo 3DS" width="92%">
</p>

<h1 align="center">Z.A.T.O. // 3DS</h1>

<p align="center">
  <em>Vorkuta-5, winter 1986 — rebuilt from scratch for Nintendo 3DS &amp; 2DS.</em>
</p>

<p align="center">
  <img alt="Platform: All 6 3DS/2DS Models" src="https://img.shields.io/badge/Platform-All%206%203DS%2F2DS%20Models-A33A3A?style=flat-square">
  <img alt="Engine: Custom C++17 & libctru" src="https://img.shields.io/badge/Engine-Custom%20C%2B%2B17%20%26%20libctru-335C81?style=flat-square">
  <img alt="Languages: EN / ZH / Bilingual" src="https://img.shields.io/badge/Text-EN%20%2F%20ZH%20%2F%20Bilingual%20100%25-8C5A2B?style=flat-square">
  <a href="https://github.com/starrimly/zato-3ds/releases/tag/v4.1.2"><img alt="Release: v4.1.2" src="https://img.shields.io/badge/Release-v4.1.2-E8D47A?style=flat-square"></a>
  <a href="LICENSE"><img alt="License: MIT (Code Only)" src="https://img.shields.io/badge/License-MIT%20%28Code%20Only%29-2F6B4F?style=flat-square"></a>
</p>

<p align="center">
  <strong>English</strong> · <a href="README.zh-CN.md">简体中文</a>
</p>

<p align="center">
  <a href="https://github.com/starrimly/zato-3ds/releases/tag/v4.1.2">Download v4.1.2</a> ·
  <a href="docs/RELEASE_v4.1.2.md">v4.1.2 Notes</a> ·
  <a href="docs/ENGINE_V3.md">Engine Notes</a> ·
  <a href="https://store.steampowered.com/app/4122860/">Support Original on Steam</a> ·
  <a href="#copyright-disclaimer--takedown">Copyright &amp; Takedown</a>
</p>

> [!IMPORTANT]
> **Unofficial, non-commercial fan port.** This repository contains **engine source code, build tooling, and community localization only** — no original game packages, artwork, audio, video, fonts, or raw scripts are hosted in the Git tree. All original IP belongs to **FERRY (Nopanamaman)** and the respective creators. **Rights holders:** if any material requires credit correction or removal, please see [Copyright, Disclaimer &amp; Takedown](#copyright-disclaimer--takedown) for immediate priority removal.

---

An unofficial native Nintendo 3DS and 2DS port of FERRY’s Soviet closed-city mystery visual novel, ***Z.A.T.O. // I Love the World and Everything In It*** (*Я люблю этот мир и всё, что в нём есть*).

Instead of wrapping Ren'Py, this project compiles the entire 10-chapter game into a custom bytecode VM and renders it through a from-scratch **C++17 + `libctru` / `Citro2D`** engine tuned for dual-screen handheld reading. The upper screen frames winter 1986 in optional stereoscopic 3D or crisp 800 × 240 wide mode; the touch screen becomes a live **Soviet shortwave radio & archive console** tracking the current broadcast, story date, and chapter progress.

## New in v4.1.2

**If you heard beeps on the HOME Menu in v4.1.1, install [v4.1.2](#release-file).** The banner now keeps both channels of [LowVH’s edit of “Light”](https://github.com/starrimly/zato-3ds/issues/2). We confirmed playback on a New Nintendo 3DS XL. Existing saves and reading journals carry over.

### Panel and reading controls

**Switch panels.** Open **Settings → Bottom Panel** from the title or the in-game menu. Tap the current name or press **A** to cycle through Radio, Quick Grid and Soviet Archive. The arrows and D-pad also apply and save the change immediately. All three panels keep their bottom menu buttons. The panel name and its touch target have been removed from the top of the reading screen.

**Preview a panel.** Press **X** or tap **X View**, then use Left/Right to browse. Press **A** to apply or **B** to cancel. Applying a panel exits Focus mode and moves dialogue to the top screen. Press **SELECT** to return to reading on the lower screen.

**Return to the right line.** The backlog and rollback history now share the last 128 entries. Loading a save or jumping chapters clears the previous scene’s history and pauses auto play. Quick Load is disabled until a quick save exists.

**Opening controls follow the subtitles.** Press L or tap Language to cycle languages. English uses English controls, while bilingual and Chinese use Chinese controls. X toggles subtitles. Changing language while subtitles are off keeps them off. The opening remembers your selection without changing story text.

## Reading features

The default shortwave radio follows the music with a five-segment level meter. Its three buttons switch languages, open the backlog and bring up the menu.

| Feature | How to use it |
| --- | --- |
| Focus mode | Press **Down** in the story to hide persistent controls. Press again to restore them. Dialogue and translated poems remain visible. |
| Reading archive | Press **X** at the title for reading time, unique lines, last chapter and ten chapter stamps. |
| Music room | After completing the story, press **Y** at the title. Browse 38 tracks with Left/Right, press **A** to pause, **Y** to toggle repeat and **B** to return. |
| Cropped top screen | Hold **SELECT** alone at the title menu to restore 400 × 240 2D. This is the default for new profiles. |

Existing saves carry over. The separate reading journal at `/3ds/zato-3ds/reading.bin` keeps your progress from v4.0.

## Why a Native Port? (Highlights)

- **Zero-Wrapper Native C++17 Engine** — Instead of wrapping Ren'Py or Python on a 268–804 MHz handheld, the full 10-chapter game compiles into a compact **`.zbin v2` bytecode VM** (`214 KB`, `17,514` ops) rendered directly with `libctru` / `Citro2D`. Boot is instant, memory stays tight on Old 3DS (`64 MB` RAM), and frame pacing hits **59.8 FPS median** on New 3DS XL.
- **Dual-Screen Reading & 3 Switchable Bottom Panels** — Keep classic ADV dialogue on top, or press **SELECT** to dock text onto the touch screen and give artwork the entire upper display. Switch freely between the **Shortwave Radio** (live 4600–4650 kHz dial + five-segment audio meter), **Quick Grid**, and **Soviet Archive**, plus **Focus mode** (**Down**) and **Cinema** vs **Clean Original** presentation.
- **Instant EN / ZH / Bilingual Switching** — 100% coverage across all **11,951 dialogue entries** (11,975 script strings), validated against English character names and rich-text tags. Press **L** at any line to cycle English, Simplified Chinese, or stacked EN+ZH; hold **R** to peek at the other language without breaking reading flow.
- **Faithful Staging, 30 fps Opening Video & Russian Poetry** — Full 30 fps upright opening video with independent toggleable subtitles (**X** on/off, **L** language) and hardware A/V clock sync; both original Russian poetry recordings preserved with timed verse cards on the lower screen in Chinese and bilingual modes; stacked-expression compositing fixed so overlapping portraits never wash out.
- **All 6 Hardware Models & Smart VRAM Budgeting** — Automatically adapts to Old 3DS/2DS (`400 × 240`, Compact memory tier), New 2DS XL (`800 × 240` wide mode), and stereoscopic 3D models with live 3D slider depth. **260 pre-baked `.t3x` thumbnails** keep Save/Load and Gallery browsing lightweight on Old 3DS VRAM, alongside an in-game **Reading Archive** and **38-track Music Room**.
- **Zero-Silence Dual-Backend Audio** — Threaded 6-buffer (`6 × 4,068` frames) NDSP streaming with automatic block-aligned CSND fallback so audio works out of the box even without `dspfirm.cdc`. All 38 looping BGM tracks pass the host zero-padding decoder probe.
- **Dual Automated Verification Gates** — Every build passes **Gate 1** (byte-for-byte CIA RomFS & ExHeader audit across 887 files) and **Gate 2** (host C++ headless VM walking all 17,514 instructions, cold-process save/load round-trips, rich-text word wrap, `{nw}` pagination, and BGM loop probes).

## By the Numbers

| Area | Verified Scope (`v4.1.2` Build) |
| --- | --- |
| **Custom Codebase** | **16,643 lines** — 22 C++17 engine files (9,688 LOC) + 24 Python compiler/baker/gate tools (6,955 LOC) |
| **Compiled Script VM** | **17,514 bytecode ops** (`.zbin v2`, 214 KB) · 10 chapters · 13 animations · 46 gallery entries · 0 missing assets |
| **Localization & Typography** | **11,951 dialogue / 11,975 total strings** (100% ZH) · **11,004 glyphs** (CJK/Latin/Cyrillic) in **3 × A8 atlases (3.0 MiB RAM)** |
| **Baked Media** | **528** ETC1 `.t3x` textures (**209** native `800 × 240` wide) · **260** save/gallery thumbnails · **82** WAVs (**38** gapless BGM loops) · 3D HOME banner (`237,120 B`) |
| **Hardware Benchmark** | **59.8 FPS median** (59.5–59.9 FPS across 10 prologue/Ch.1 samples on New 3DS XL, `v3.0.0`); opening played **1,741 frames** with 0 late frames logged |

## Controls (`v4.1.2`)

| Screen | Controls |
| --- | --- |
| **Opening** | **X** toggles subtitles (remembers last mode) · **L** cycles English, bilingual and Chinese · **A** / **B** or touch **Skip** skips opening |
| **Dialogue** | **A** reveals line or advances · **Left** / **B** turns back to previous page & pauses auto play · **B** on page 1 hides UI · **Y** auto play · **X** backlog |
| **Navigation** | Hold **Right** to fast-forward · Hold **Left** to rewind · **L** switches language · Hold **R** to peek other language · **SELECT** docks text top/bottom |
| **System Menu** | **START** opens menu · **L** / **R** switches tabs · Tap arrows or press **SELECT** to flip pages in Save, Load, Chapters, and Settings |
| **Save / Load** | **12 manual slots** across 2 pages · **X** in Load opens the dedicated chapter auto-save (`save_auto.dat`) · **ZL** / **ZR** quick save/load (New 3DS/2DS) |
| **Gallery** | **A** cycles `1× / 1.5× / 2×` zoom · **Circle Pad** pans zoomed artwork |

> Back up `/3ds/zato-3ds/` on your SD card before upgrading. Manual saves keep their existing format; chapter auto-saves are isolated in `save_auto.dat`.

## Architecture

```
Steam Ren'Py Assets (.rpa / .rpyc / audio / video)
   │
   ├─► tools/rpa_unpack.py + rpyc_extract.py       Extract script AST & original media
   ├─► tools/script_compiler.py + translate_zh.py  Compile .zbin v2 bytecode + validated EN/ZH tables
   ├─► tools/tex_baker.py + font_baker.py          Bake ETC1 .t3x (400px / 800px), 260 thumbnails, 3× A8 font atlases
   └─► tools/audio_baker.py + video_baker          Encode block-aligned IMA-ADPCM WAVs & 30 fps upright intro video
          │
          ▼
   source_engine/ (Native C++17 · libctru · Citro2D · NDSP/CSND)
   ├─ ScriptVM       17,514-op bytecode interpreter, rollback stack, CRC-checked saves
   ├─ Renderer       Adaptive 2D / 800px Wide / Stereoscopic 3D, rich-text word wrap, dual-screen radio UI
   ├─ AudioEngine    Threaded 6-buffer NDSP & block-aligned CSND streaming with shared device lock
   └─ VideoPlayer    Hardware-timed 30 fps playback with independent subtitle track
```

## Build and verify

Set `$env:ZATO_GAME` to your Steam copy’s `game` folder. Requirements: Windows PowerShell, Python 3.10+, FFmpeg & FFprobe, Docker Desktop with `devkitpro/devkitarm:latest`, and Source Han Sans CN Medium (or set `ZATO_CJK_FONT`). Place the `pycgfx` converter (`main.py`) under `build/pycgfx/` (or set `PYCGFX_DIR`) with its dependencies installed in `build/pycgfx_venv` or your active Python environment. Packaging uses Linux `bannertool` and Windows `makerom`.

```powershell
python -m pip install pillow numpy fonttools requests
python tools/fetch_cia_tools.py
python tools/rpa_unpack.py --steam-game-dir "$env:ZATO_GAME"
python tools/rpyc_extract.py
.\scripts\build_all.ps1
```

The first build downloads [LowVH’s WAV](https://github.com/user-attachments/files/36615877/sound.zaro.wav) and checks its SHA-256. For offline builds, save the same file as `assets_native/lowvh-light.wav` beforehand.

To rerun individual verification gates from the repository root:

| Check | Command | What It Verifies |
| --- | --- | --- |
| **Chinese table** | `python tools/translate_zh.py --validate` | Missing keys, character names, punctuation, mixed text, and rich-text tag balance |
| **Gate 1 (Binary)** | `python scripts/pack_cia_win.py` | `dist/gate1.log`: ExHeader (`prio=48`), banner, icon, and byte-for-byte RomFS match (887 files) |
| **Gate 2 (VM & Audio)** | `.\scripts\verify_vm.ps1` | `dist/gate2.log`: Full 17,514-op walk, cold-process save/load, word wrap, `{nw}` paging, and 38-track BGM zero-padding probe |
| **Refresh metrics** | `python tools/emit_metrics.py` | Rebuilds both `build_metrics.json` files, the metrics block below, and `dist/SHA256SUMS.txt` |
| **Release audit** | `python tools/verify_release.py` | Cross-checks CIA size & SHA256 against reports, README, and Gate 1/2 logs |

Gate 2 runs compiled VM, text, audio-decoder, and layout code on the host with device stubs. Pixel output, stereoscopic depth, speaker playback, and sleep recovery still require verification on real 3DS hardware. See [Engine notes](docs/ENGINE_V3.md) for regression details.

## Release file

[Download v4.1.2 CIA](https://github.com/starrimly/zato-3ds/releases/download/v4.1.2/zato-3ds.cia) · [SHA256SUMS.txt](https://github.com/starrimly/zato-3ds/releases/download/v4.1.2/SHA256SUMS.txt)

<!-- metrics -->
11,951 dialogue entries · 11,975 total strings · 528 textures · 3 A8 pages · 237,120 B banner

zato-3ds.cia · 162,698,176 B · SHA256 `c16a7b1d8f9ce65bf87c0d1f1fa6e507a2868387a30b6185d14501acfe25ab93`
<!-- /metrics -->

Verify with `Get-FileHash .\zato-3ds.cia -Algorithm SHA256` against `SHA256SUMS.txt` before installing. See [build_metrics.json](docs/build_metrics.json) for the full machine-generated breakdown. For hardware frame profiling, copy `/3ds/zato-3ds/audit_log.txt` from your SD card and run `python tools/frame_stats.py dist/audit_log.txt`.

## Copyright, Disclaimer & Takedown

- **Non-Commercial Fan Project**: This project is an independent, non-commercial community preservation and porting effort created out of appreciation for the original work. It is not affiliated with, endorsed by, or sponsored by **FERRY (Nopanamaman)**, Valve/Steam, or Nintendo.
- **Support the Original Creator**: Please support the official release of *Z.A.T.O. // I Love the World and Everything In It* on [Steam](https://store.steampowered.com/app/4122860/). Building from source requires your own copy of the original game files.
- **Strict Asset Separation**: This Git repository distributes **only** original C++17 engine code, Python build/verification tooling, and community Simplified Chinese text tables (`translations/zh_cn.json`). No original `.rpa` archives, `.rpyc` scripts, English game text, CG/sprites, audio, video, or third-party font files are included in the source tree.
- **No Commercial Use or Asset Extraction**: Commercial use, paid redistribution, or extracting original artwork/audio/video from any release package for unrelated use is strictly prohibited.
- **Rights Holder Removal Notice (Takedown / 侵删)**: All original story, characters, artwork, music, voice recordings, and video belong solely to their respective copyright holders. If you are a copyright owner or authorized agent and believe any content, screenshot, translation, or release artifact infringes your rights or needs attribution updated, please open an issue on [GitHub Issues](https://github.com/starrimly/zato-3ds/issues) or contact the maintainer via [GitHub Profile](https://github.com/starrimly) specifying the affected file/version and work title. **Upon verification, the affected content will be removed or corrected immediately with top priority.** Please do not post private personal identity documents in public issues.

## Credits & License

- [LowVH](https://github.com/LowVH) edited “Light” for the HOME Menu banner.
- **Original Game**: Created by **FERRY (Nopanamaman)**. This community port is independent of the original creator and Nintendo.
- **Community**: Thanks to the Chinese translation community, the players who captured real-hardware test photos, and Gemini Neon.
- **License**: Port engine and build tooling are released under the [MIT License](LICENSE) (**code only**). Original script, artwork, music, and voice recordings belong to their respective copyright holders. See [THIRD_PARTY.md](THIRD_PARTY.md) for full music, voice, typeface, library, and rights-holder notices.
