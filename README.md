# Z.A.T.O. for Nintendo 3DS

[简体中文](README.zh-CN.md) · [Download v3.0.0](https://github.com/starrimly/zato-3ds/releases/tag/v3.0.0) · [Play the original](https://store.steampowered.com/app/4122860/)

An unofficial C++17 port of FERRY’s *Z.A.T.O. // I Love the World and Everything In It*.
Read in English, Simplified Chinese or both. The upper screen stages the story. The lower screen
shows script progress, the current track and the date. Its five bars simulate a cassette meter.

## On the console

- Press **L** during the opening to change subtitles. The original lettering stays in the video.
- Press **A** to finish a line, turn a page or continue. Hold **Right** to skip or **Left** to rewind.
  **X** opens the log, **Y** toggles auto play and **START** opens the menu.
- In dialogue, **L** changes language. **SELECT** moves the reading panel between screens.
  Choose the original presentation or turn on the film effects in Settings.
- Each manual save page holds six slots. On a Load screen, **X** reads the chapter save.
  Back up `/3ds/zato-3ds/` on the SD card before upgrading.
- In the title gallery, press **A** to zoom an unlocked picture and use the Circle Pad to pan.

See the [release notes](docs/RELEASE_v3.0.0.md) for the classroom and café portrait fix and the two recitations.

## Build and verify

Set `$env:ZATO_GAME` to your Steam copy’s `game` folder. Use Windows PowerShell, Python 3.10 or newer,
FFmpeg and FFprobe, Docker Desktop with `devkitpro/devkitarm:latest`, and Source Han Sans CN
Medium (or set `ZATO_CJK_FONT`). Put the pycgfx converter containing `main.py` under
`build/pycgfx/` or set `PYCGFX_DIR`. Install its dependencies in `build/pycgfx_venv`
or the active Python environment. The build uses Linux bannertool and Windows makerom.

```powershell
python -m pip install pillow numpy fonttools requests
python tools/fetch_cia_tools.py
python tools/rpa_unpack.py --steam-game-dir "$env:ZATO_GAME"
python tools/rpyc_extract.py
.\scripts\build_all.ps1
```

To rerun a check after building, use the commands below from the repository root.

| Check | Command | Evidence |
| --- | --- | --- |
| Chinese table | `python tools/translate_zh.py --validate` | Missing keys, names, punctuation, mixed text and tags |
| Gate 1 | `python scripts/pack_cia_win.py` | `dist/gate1.log` with ExHeader, banner, icon and RomFS checks |
| Gate 2 | `.\scripts\verify_vm.ps1` | `dist/gate2.log` with a full VM walk and a fresh process reading saves |
| Refresh reports | `python tools/emit_metrics.py` | Both JSON files, this block and `dist/SHA256SUMS.txt` |
| Compare files | `python tools/verify_release.py` | CIA digest and size against reports, README and logs |

Gate 2 compiles the VM, text and rendering code with host substitutes for device calls.
It checks both dialogue scenes and page turns. Pixel output, stereo separation, sound and sleep
recovery require a 3DS. [Engine notes](docs/ENGINE_V3.md) describe the regressions.

## Release file

<!-- metrics -->
11,951 dialogue entries · 11,975 total strings · 528 textures · 3 A8 pages · 141,280 B banner

zato-3ds.cia · 162,309,056 B · SHA256 `626b02a703d0cf9d742335d99235b61540d6319579c764ee07195875365e7d53`
<!-- /metrics -->

Compare `Get-FileHash .\zato-3ds.cia -Algorithm SHA256` with `SHA256SUMS.txt` before installation.
The [build report](docs/build_metrics.json) separates dialogue and narration from all script strings.
The A8 font pages occupy 3 MiB at their uncompressed dimensions. This excludes the rest of the game.

**Hardware measurements.** An earlier New 3DS XL log has seven opening-scene samples.
The median was 59.6 FPS and the largest recorded texture cache was 0.06 MiB.
Run `python tools/frame_stats.py` to reproduce these figures from the [pre-v3 excerpt](docs/pre-v3-samples.csv).
The new build still needs hardware measurements. Copy a fresh `/3ds/zato-3ds/audit_log.txt`
from the SD card and run `python tools/frame_stats.py dist/audit_log.txt`.

## Credits

FERRY (Nopanamaman) created the original game. This community port is independent of the
original team and Nintendo. Thanks to the Chinese translation community and the players who
photographed the affected scenes. 感谢 Gemini Neon。

The port code is available under the [MIT license](LICENSE).
See [third-party notices](THIRD_PARTY.md) for the music, voice, typefaces and libraries.
The original script, art and recordings belong to their respective owners.
