#!/usr/bin/env python3
"""Package dist/zato-3ds.cia on Windows using native makerom.exe."""
import shutil
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import fetch_cia_tools  # noqa: E402

WIN_BIN = ROOT / "tools" / "win_bin"
MAKEROM = WIN_BIN / "makerom.exe"


def ensure_makerom_win() -> Path:
    if MAKEROM.exists() and MAKEROM.stat().st_size > 10000:
        return MAKEROM
    fetch_cia_tools.OUT_DIR = WIN_BIN
    ok = fetch_cia_tools.download_release_asset("3DSGuy/Project_CTR", "win_x86_64", "makerom.exe")
    if not ok or not MAKEROM.exists():
        raise RuntimeError("Failed to fetch Windows makerom.exe")
    return MAKEROM


def prepare_romfs_win() -> Path:
    romfs = ROOT / "dist" / "romfs_win"
    if romfs.exists():
        for sub in ("tex", "snd", "thumb", "vid"):
            p = romfs / sub
            if p.exists():
                subprocess.run(["cmd", "/c", "rmdir", str(p)], check=False)
        shutil.rmtree(romfs, ignore_errors=True)
    romfs.mkdir(parents=True, exist_ok=True)

    baked = ROOT / "baked_romfs"
    for req_dir in ("tex", "snd"):
        d = baked / req_dir
        if not d.is_dir() or not any(d.iterdir()):
            raise RuntimeError(f"[CIA-WIN FAIL] Missing or empty baked_romfs/{req_dir}: {d}")
    shutil.copy2(baked / "script.zbin", romfs / "script.zbin")
    if (baked / "tex_info.bin").exists():
        shutil.copy2(baked / "tex_info.bin", romfs / "tex_info.bin")
    for zstr in baked.glob("*.zstr"):
        shutil.copy2(zstr, romfs / zstr.name)

    font_src = baked / "font"
    if font_src.exists():
        font_dst = romfs / "font"
        font_dst.mkdir(parents=True, exist_ok=True)
        if (font_src / "font.bin").exists():
            shutil.copy2(font_src / "font.bin", font_dst / "font.bin")
        for t3x in font_src.glob("*.t3x"):
            shutil.copy2(t3x, font_dst / t3x.name)

    subprocess.run(["cmd", "/c", "mklink", "/J", str(romfs / "tex"), str(baked / "tex")], check=True)
    subprocess.run(["cmd", "/c", "mklink", "/J", str(romfs / "snd"), str(baked / "snd")], check=True)
    if (baked / "thumb").exists():
        subprocess.run(["cmd", "/c", "mklink", "/J", str(romfs / "thumb"), str(baked / "thumb")], check=True)
    if (baked / "vid").exists():
        subprocess.run(["cmd", "/c", "mklink", "/J", str(romfs / "vid"), str(baked / "vid")], check=True)
    return romfs


def verify_cia_exheader(cia_path: Path) -> None:
    """Byte-level assertion of the ExHeader inside the packed CIA.

    Parses CIA -> NCCH -> ExHeader and asserts:
      - NCCH magic at ncch[0x100:0x104]
      - MainThreadPriority (aci[0xF]) is legal (0..63) and equals 48
      - kernel capability descriptors (aci[0x170:0x1E0], 28 uint32) contain
        the IORegisterMapping / MemoryMapping descriptors.
    """
    data = cia_path.read_bytes()
    magic_pos = data.find(b"NCCH")
    if magic_pos < 0x100:
        raise RuntimeError("[CIA-WIN EXHEADER FAIL] NCCH magic not found in CIA")
    ncch = data[magic_pos - 0x100:]
    if ncch[0x100:0x104] != b"NCCH":
        raise RuntimeError("[CIA-WIN EXHEADER FAIL] NCCH magic mismatch at offset 0x100")
    exh = ncch[0x200:0xA00]
    aci = exh[0x200:0x400]
    prio = aci[0xF]
    if not (0 <= prio <= 63) or prio != 48:
        raise RuntimeError(
            f"[CIA-WIN EXHEADER FAIL] MainThreadPriority={prio} (require 0..63 and ==48)"
        )
    kcaps = [
        struct.unpack_from("<I", aci, 0x170 + 4 * i)[0]
        for i in range(28)
    ]
    required = {0xFF81FF50, 0xFF81FF58, 0xFF81FF70, 0xFF81FF78, 0xFF91F000, 0xFF91F600}
    missing = required - set(kcaps)
    if missing:
        raise RuntimeError(
            "[CIA-WIN EXHEADER FAIL] missing kernel caps: "
            + ", ".join(hex(k) for k in sorted(missing))
        )
    print(f"[CIA-WIN EXHEADER OK] prio={prio} kcaps={sorted(hex(k) for k in required)}")
    exefs_off_m, exefs_sz_m = struct.unpack_from("<II", ncch, 0x1A0)
    exefs = ncch[exefs_off_m * 0x200 : (exefs_off_m + exefs_sz_m) * 0x200]
    bnr_sz = 0
    for i in range(10):
        nm, _, sz = struct.unpack_from("<8sII", exefs, i * 16)
        if nm.rstrip(b"\x00") == b"banner":
            bnr_sz = sz
            break
    if bnr_sz == 0 or bnr_sz > 262144:
        raise RuntimeError(f"[CIA-WIN BANNER FAIL] ExeFS banner size={bnr_sz} (require 1..262144 bytes)")
    print(f"[CIA-WIN BANNER OK] ExeFS banner={bnr_sz} bytes (<= 256 KiB)")


def main() -> None:
    makerom = ensure_makerom_win()
    romfs = prepare_romfs_win()
    dist = ROOT / "dist"
    out_cia = dist / "zato-3ds.cia"

    rsf_base = (ROOT / "assets_native" / "zato.rsf").read_text(encoding="utf-8")
    rsf_win = dist / "zato_win.rsf"
    rsf_win.write_text(
        rsf_base + f"\nRomFs:\n  RootPath: \"{romfs.as_posix()}\"\n",
        encoding="utf-8",
    )

    cmd = [
        str(makerom),
        "-f", "cia",
        "-o", str(out_cia),
        "-DAPP_ENCRYPTED=false",
        "-rsf", str(rsf_win),
        "-target", "t",
        "-exefslogo",
        "-elf", str(dist / "zato-3ds.elf"),
        "-icon", str(dist / "icon.smdh"),
        "-banner", str(dist / "banner.bnr"),
    ]
    print("[CIA-WIN] Running makerom.exe ...")
    res = subprocess.run(cmd, cwd=ROOT, text=True, capture_output=True)
    if res.stdout:
        print(res.stdout)
    if res.stderr:
        print(res.stderr)
    if res.returncode != 0:
        raise SystemExit(res.returncode)

    verify_cia_exheader(out_cia)

    mb = out_cia.stat().st_size / (1024 * 1024)
    print(f"[CIA-WIN DONE] {out_cia} ({mb:.2f} MB)")


if __name__ == "__main__":
    main()
