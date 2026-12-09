#!/usr/bin/env python3
"""Create/update GitHub Release v2.2.0 and upload latest dist/zato-3ds.cia + release/zato-3ds-promo.png."""
import json
import subprocess
from pathlib import Path
import requests

ROOT = Path(__file__).resolve().parent.parent
OWNER = "starrimly"
REPO = "zato-3ds"
TAG = "v2.2.0"


def get_github_token() -> str:
    p = subprocess.run(
        ["git", "credential", "fill"],
        input="protocol=https\nhost=github.com\n\n",
        text=True,
        capture_output=True,
        check=True,
    )
    for line in p.stdout.splitlines():
        if line.startswith("password="):
            return line.split("=", 1)[1].strip()
    raise RuntimeError("No GitHub token found in git credential helper.")


def main() -> None:
    token = get_github_token()
    headers = {
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github+json",
        "X-GitHub-Api-Version": "2022-11-28",
    }

    metrics = json.loads((ROOT / "docs" / "build_metrics.json").read_text(encoding="utf-8"))
    m_code = metrics["codebase"]
    m_scr = metrics["script"]
    m_ast = metrics["assets"]
    m_art = metrics["artifacts"]

    body = f"""# Z.A.T.O. // 3DS v2.2.0

Native C++17 engine for *Z.A.T.O. // I Love the World and Everything In It* on **all 6 Nintendo 3DS / 2DS models** (New 3DS Enhanced single CIA).

### What's New in v2.2.0
- **Intro Video Upright & Smooth 30fps (Fixes #1)**: Fixed upside-down PICA200 display transfer (`GX_TRANSFER_FLIP_VERT(0)`), re-baked `intro.zvid` at native 30fps to eliminate 24fps→60Hz pulldown judder, moved NDSP audio refill (4×4096-frame ring) off the main thread onto the decode worker, switched to hardware sample-pos master clock (`ndspChnGetWaveBufSeq` / `ndspChnGetSamplePos`) fixing post-EOS early cutoff, expanded lookahead to 6 slots with DMA slot pinning, and prioritized New 3DS Core 2.
- **Top-Screen Long Text CJK Fix**: Baked full CJK charset into the wide-mode 12px tier (5 atlas pages, 16,860 glyphs) and added multi-level runtime glyph fallback (`glyphFor` + wide→1x fallback without replacing missing wide glyphs with `?`).
- **Zero-Stutter Threaded BGM & 3D Object Budget**: Moved BGM IMA-ADPCM streaming refill onto a dedicated background thread (eliminating periodic `p99 ≈ 33ms` frame drops) and raised `C2D_Init` object limit from 4096 to 8192 for stereoscopic 3D + snow + bilingual NVL scenes.

### Core Highlights
- **All 6 Consoles Supported**: Single CIA runs on Old 3DS, Old 3DS XL, Old 2DS (`Compact` 64MB tier + `libjpeg` 1/2 IDCT video) and New 3DS, New 3DS XL, New 2DS XL (`804 MHz` + L2 + `Full` cache).
- **Zero-Mute Dual Audio**: NDSP primary + native **CSND automatic fallback** (plays out-of-the-box without `sdmc:/3ds/dspfirm.cdc`).
- **True 800×240 Wide & 4-Layer Adjustable 3D**: {m_ast['wide_800x240_tex_count']} full-screen backgrounds/CGs baked at physical `800×240` ETC1; 4 adjustable 3D parallax layers across gameplay, title screen, and CG gallery.
- **Soviet Analog Film UI**: 23 Steam-original GUI assets with 9-slice rendering, luminance-keyed seals, CRT cassette save slots, first-run language selector, Archive Sub-screen (default), Quick Grid, Pure Reader, and hidden Engine Diagnostics.
- **100% Bilingual Localization**: {m_scr['translated_zh_lines']:,} / {m_scr['dialogue_lines']:,} lines ({m_scr['translation_coverage_pct']}%) with instant `[L]` switching.
- **Memory & Reliability**: Font atlas covers full CJK across all wide tiers (**{m_ast['font_pages']} pages, ≤ 6.0 MiB RAM**); Save v3 with CRC32 & strict enum clamping; Gate 1 binary audit & Gate 2 17,514-op headless VM dry-run passed.

### Build Metrics (`{metrics['git_sha']}`)
- **CIA**: `zato-3ds.cia` ({m_art['cia_mib']} MiB / {m_art['cia_bytes']:,} B)
- **3D Banner**: {m_art['banner_bytes']:,} B (≤ 256 KiB HOME limit)
- **Codebase**: {m_code['cpp_lines']:,} LOC C++17 + {m_code['python_lines']:,} LOC Python
"""

    api_base = f"https://api.github.com/repos/{OWNER}/{REPO}"
    r = requests.get(f"{api_base}/releases/tags/{TAG}", headers=headers, timeout=20)
    if r.status_code == 200:
        rel_id = r.json()["id"]
        r = requests.patch(
            f"{api_base}/releases/{rel_id}",
            headers=headers,
            json={"tag_name": TAG, "name": f"Z.A.T.O. // 3DS {TAG}", "body": body, "draft": False, "prerelease": False},
            timeout=20,
        )
        r.raise_for_status()
        rel = r.json()
        print(f"[RELEASE] Updated existing release id={rel['id']}")
    else:
        r = requests.post(
            f"{api_base}/releases",
            headers=headers,
            json={"tag_name": TAG, "name": f"Z.A.T.O. // 3DS {TAG}", "body": body, "draft": False, "prerelease": False},
            timeout=20,
        )
        r.raise_for_status()
        rel = r.json()
        print(f"[RELEASE] Created new release id={rel['id']}")

    upload_url = rel["upload_url"].split("{")[0]
    existing = {a["name"]: a["id"] for a in rel.get("assets", [])}

    assets = [
        (ROOT / "dist" / "zato-3ds.cia", "zato-3ds.cia", "application/octet-stream"),
        (ROOT / "release" / "zato-3ds-promo.png", "zato-3ds-promo.png", "image/png"),
    ]
    for path, name, ctype in assets:
        if not path.exists():
            raise RuntimeError(f"Missing release asset: {path}")
        if name in existing:
            requests.delete(f"{api_base}/releases/assets/{existing[name]}", headers=headers, timeout=20).raise_for_status()
        print(f"[UPLOAD] Uploading {name} ({path.stat().st_size:,} bytes) via curl...")
        res = subprocess.run(
            [
                "curl.exe", "-fSL", "--http1.1", "--retry", "3", "--retry-delay", "3",
                "-X", "POST",
                "-H", f"Authorization: Bearer {token}",
                "-H", "Accept: application/vnd.github+json",
                "-H", f"Content-Type: {ctype}",
                "--data-binary", f"@{path}",
                f"{upload_url}?name={name}",
            ],
            capture_output=True,
            text=True,
        )
        if res.returncode != 0:
            raise RuntimeError(f"curl upload failed ({res.returncode}): {res.stderr}")
        info = json.loads(res.stdout)
        print(f"[UPLOAD OK] {info['name']} -> {info['browser_download_url']} ({info['size']:,} B)")

    print(f"[DONE] Release URL: {rel['html_url']}")


if __name__ == "__main__":
    main()
