#!/usr/bin/env python3
"""Download Linux x86_64 makerom & bannertool binaries into tools/linux_bin/ for Docker CIA packaging."""
import io
import zipfile
from pathlib import Path
import requests

OUT_DIR = Path(__file__).resolve().parent / "linux_bin"


def download_release_asset(repo: str, keyword: str, target_bin: str) -> bool:
    dst = OUT_DIR / target_bin
    if dst.exists() and dst.stat().st_size > 10000:
        print(f"[CIA-TOOLS] {target_bin} already present ({dst.stat().st_size} bytes)")
        return True

    r = requests.get(f"https://api.github.com/repos/{repo}/releases", timeout=20)
    if r.status_code != 200:
        print(f"[CIA-TOOLS] {repo} -> HTTP {r.status_code}")
        return False
    releases = r.json()
    assets = releases[0].get("assets", []) if releases else []
    url = None
    for a in assets:
        name = a["name"].lower()
        if keyword in name and (name.endswith(".zip") or name.endswith(".tar.gz") or "." not in name):
            url = a["browser_download_url"]
            break
    if not url and assets:
        for a in assets:
            if a["name"].lower().endswith(".zip"):
                url = a["browser_download_url"]
                break
    if not url:
        print(f"[CIA-TOOLS] No matching asset for {repo} ({keyword})")
        return False

    print(f"[CIA-TOOLS] Downloading {url} ...")
    resp = requests.get(url, timeout=60)
    resp.raise_for_status()
    OUT_DIR.mkdir(parents=True, exist_ok=True)

    if url.endswith(".zip"):
        with zipfile.ZipFile(io.BytesIO(resp.content)) as zf:
            for info in zf.infolist():
                bn = Path(info.filename).name
                low = info.filename.lower()
                if bn == target_bin and ("x86_64" in low or "amd64" in low or "ubuntu" in low):
                    dst.write_bytes(zf.read(info))
                    print(f"[CIA-TOOLS] Extracted {info.filename} -> {dst}")
                    return True
            for info in zf.infolist():
                bn = Path(info.filename).name
                low = info.filename.lower()
                if bn == target_bin and "linux" in low and "i686" not in low:
                    dst.write_bytes(zf.read(info))
                    print(f"[CIA-TOOLS] Extracted {info.filename} -> {dst}")
                    return True
            for info in zf.infolist():
                if Path(info.filename).name == target_bin:
                    dst.write_bytes(zf.read(info))
                    print(f"[CIA-TOOLS] Extracted {info.filename} -> {dst}")
                    return True
    else:
        dst.write_bytes(resp.content)
        print(f"[CIA-TOOLS] Saved -> {dst}")
        return True
    return False


def main() -> None:
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    ok1 = download_release_asset("3DSGuy/Project_CTR", "ubuntu_x86_64", "makerom")
    ok2 = False
    for repo in ("Epicpkmn11/bannertool", "carstene1ns/3ds-bannertool", "LiquidFenrir/bannertool"):
        if download_release_asset(repo, "bannertool", "bannertool"):
            ok2 = True
            break
    print(f"[CIA-TOOLS] makerom={ok1}, bannertool={ok2}")


if __name__ == "__main__":
    main()
