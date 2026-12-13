#!/usr/bin/env python3
"""Package dist/zato-3ds.cia on Windows using native makerom.exe with Gate 1 verification."""
import hashlib
import json
import os
import shutil
import stat
import struct
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import fetch_cia_tools  # noqa: E402

WIN_BIN = ROOT / "tools" / "win_bin"
MAKEROM = WIN_BIN / "makerom.exe"

FILE_ATTRIBUTE_REPARSE_POINT = getattr(stat, "FILE_ATTRIBUTE_REPARSE_POINT", 0x0400)


def ensure_makerom_win() -> Path:
    if MAKEROM.exists() and MAKEROM.stat().st_size > 10000:
        return MAKEROM
    fetch_cia_tools.OUT_DIR = WIN_BIN
    ok = fetch_cia_tools.download_release_asset("3DSGuy/Project_CTR", "win_x86_64", "makerom.exe")
    if not ok or not MAKEROM.exists():
        raise RuntimeError("Failed to fetch Windows makerom.exe")
    return MAKEROM


def _is_reparse_or_symlink(p: Path) -> bool:
    if not p.exists() and not p.is_symlink():
        return False
    if p.is_symlink():
        return True
    try:
        st = os.lstat(p)
        attrs = getattr(st, "st_file_attributes", 0)
        return bool(attrs & FILE_ATTRIBUTE_REPARSE_POINT)
    except OSError:
        return False


def _detach_legacy_junction(p: Path) -> None:
    """Safely remove legacy NTFS junction/symlink without touching target contents."""
    if _is_reparse_or_symlink(p):
        try:
            os.rmdir(p)
        except OSError:
            p.unlink(missing_ok=True)


def _sync_file(src: Path, dst: Path) -> None:
    if dst.exists() and not _is_reparse_or_symlink(dst):
        s_st = src.stat()
        d_st = dst.stat()
        if s_st.st_size == d_st.st_size and s_st.st_mtime_ns == d_st.st_mtime_ns:
            return
    dst.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(src, dst)


def _sync_dir(src: Path, dst: Path, predicate=None) -> int:
    """Incrementally mirror src -> dst without NTFS junctions, removing stale files."""
    _detach_legacy_junction(dst)
    dst.mkdir(parents=True, exist_ok=True)
    expected_rel: set[Path] = set()
    copied_or_kept = 0
    for root_str, _, files in os.walk(src):
        root_p = Path(root_str)
        rel_dir = root_p.relative_to(src)
        for fname in files:
            src_f = root_p / fname
            if predicate is not None and not predicate(src_f):
                continue
            rel_f = rel_dir / fname
            expected_rel.add(rel_f)
            _sync_file(src_f, dst / rel_f)
            copied_or_kept += 1

    # Remove stale files/dirs in dst that no longer exist in src
    for root_str, dirs, files in os.walk(dst, topdown=False):
        root_p = Path(root_str)
        rel_dir = root_p.relative_to(dst)
        for fname in files:
            rel_f = rel_dir / fname
            if rel_f not in expected_rel:
                (root_p / fname).unlink(missing_ok=True)
        for dname in dirs:
            dpath = root_p / dname
            try:
                if not any(dpath.iterdir()):
                    dpath.rmdir()
            except OSError:
                pass
    return copied_or_kept


def prepare_romfs_win() -> Path:
    romfs = ROOT / "dist" / "romfs_win"
    if romfs.exists():
        for sub in ("tex", "snd", "thumb", "vid"):
            _detach_legacy_junction(romfs / sub)
    romfs.mkdir(parents=True, exist_ok=True)

    baked = ROOT / "baked_romfs"
    for req_dir in ("tex", "snd"):
        d = baked / req_dir
        if not d.is_dir() or not any(d.iterdir()):
            raise RuntimeError(f"[CIA-WIN FAIL] Missing or empty baked_romfs/{req_dir}: {d}")

    _sync_file(baked / "intro_subs.zsub", romfs / "intro_subs.zsub")
    _sync_file(baked / "script.zbin", romfs / "script.zbin")
    if (baked / "tex_info.bin").exists():
        _sync_file(baked / "tex_info.bin", romfs / "tex_info.bin")
    for zstr in baked.glob("*.zstr"):
        _sync_file(zstr, romfs / zstr.name)

    font_src = baked / "font"
    if font_src.exists():
        _sync_dir(
            font_src,
            romfs / "font",
            predicate=lambda p: p.name == "font.bin" or p.suffix.lower() == ".t3x",
        )

    n_tex = _sync_dir(baked / "tex", romfs / "tex")
    n_snd = _sync_dir(baked / "snd", romfs / "snd",
                      predicate=lambda p: p.parent == baked / "snd" and p.suffix.lower() == ".wav")
    if (baked / "thumb").exists():
        _sync_dir(baked / "thumb", romfs / "thumb")
    if (baked / "vid").exists():
        _sync_dir(baked / "vid", romfs / "vid")
    print(f"[CIA-WIN STAGE] RomFS staged cleanly (tex={n_tex}, snd={n_snd}, no junctions)")
    return romfs


def verify_smdh_bytes(smdh_bytes: bytes, label: str = "SMDH") -> None:
    if len(smdh_bytes) < 0x2030 or smdh_bytes[:4] != b"SMDH":
        raise RuntimeError(f"[CIA-WIN SMDH FAIL] {label}: invalid header or truncated ({len(smdh_bytes)} bytes)")
    flags = struct.unpack_from("<I", smdh_bytes, 0x2028)[0]
    if flags & 0x1000:
        raise RuntimeError(
            f"[CIA-WIN SMDH FAIL] {label}: ApplicationSettings.Flags=0x{flags:08X} has New3DS-only bit (0x1000) set!"
        )
    print(f"[CIA-WIN SMDH OK] {label}: flags=0x{flags:08X} (new3ds_only=False)")


def _align(val: int, boundary: int) -> int:
    return (val + boundary - 1) & ~(boundary - 1)


def _locate_romfs_level3(romfs: memoryview) -> int:
    """Locate RomFS Level 3 (header size == 0x28) inside an unencrypted IVFC RomFS image."""
    if len(romfs) < 0x1000 or bytes(romfs[:4]) != b"IVFC":
        raise RuntimeError("[CIA-WIN ROMFS FAIL] Missing IVFC magic in NCCH RomFS")
    master_hash_sz = struct.unpack_from("<I", romfs, 0x08)[0]
    l1_sz = struct.unpack_from("<Q", romfs, 0x14)[0]
    l1_blk = 1 << struct.unpack_from("<I", romfs, 0x1C)[0]
    l2_sz = struct.unpack_from("<Q", romfs, 0x2C)[0]
    l2_blk = 1 << struct.unpack_from("<I", romfs, 0x34)[0]
    l3_blk = 1 << struct.unpack_from("<I", romfs, 0x4C)[0]

    def _is_l3_hdr(off: int) -> bool:
        if off + 0x28 > len(romfs):
            return False
        hdr_sz, d_hash_off, d_hash_len, d_meta_off, _, f_hash_off, f_hash_len, f_meta_off, _, data_off = (
            struct.unpack_from("<10I", romfs, off)
        )
        return (
            hdr_sz == 0x28
            and d_hash_off == 0x28
            and d_meta_off >= d_hash_off + d_hash_len
            and f_meta_off >= f_hash_off + f_hash_len
            and data_off >= f_meta_off
        )

    # Candidate 1: standard makerom layout (master hash -> L3 -> L1 -> L2 or L1 -> L2 -> L3)
    c1 = _align(0x60 + master_hash_sz, max(l3_blk, 0x1000))
    if _is_l3_hdr(c1):
        return c1
    c2 = _align(_align(_align(0x60 + master_hash_sz, max(l1_blk, 0x1000)) + l1_sz, max(l2_blk, 0x1000)) + l2_sz, max(l3_blk, 0x1000))
    if _is_l3_hdr(c2):
        return c2

    # Fallback scan at 0x1000 page boundaries
    limit = min(len(romfs) - 0x28, 0x200000)
    for off in range(0x1000, limit, 0x1000):
        if _is_l3_hdr(off):
            return off
    raise RuntimeError("[CIA-WIN ROMFS FAIL] Could not locate RomFS Level 3 header (0x28)")


def _parse_romfs_files(romfs: memoryview) -> dict[str, int]:
    """Parse RomFS Level 3 directory/file tables and return {rel_posix_path: size}."""
    l3_off = _locate_romfs_level3(romfs)
    (
        _hdr_sz,
        _d_hash_off,
        _d_hash_len,
        d_meta_off,
        d_meta_len,
        _f_hash_off,
        _f_hash_len,
        f_meta_off,
        f_meta_len,
        _data_off,
    ) = struct.unpack_from("<10I", romfs, l3_off)

    d_base = l3_off + d_meta_off
    f_base = l3_off + f_meta_off
    NONE_OFF = 0xFFFFFFFF
    files: dict[str, int] = {}

    def walk_dir(dir_off: int, prefix: str) -> None:
        while dir_off != NONE_OFF and dir_off < d_meta_len:
            _parent, sibling, first_child_dir, first_child_file, _next_hash, name_len = struct.unpack_from(
                "<6I", romfs, d_base + dir_off
            )
            name = bytes(romfs[d_base + dir_off + 24 : d_base + dir_off + 24 + name_len]).decode("utf-16le", "strict")
            cur_prefix = f"{prefix}/{name}" if (prefix and name) else (name or prefix)

            f_off = first_child_file
            while f_off != NONE_OFF and f_off < f_meta_len:
                _f_parent, f_sib, _data_o, data_sz, _f_hash, f_name_len = struct.unpack_from(
                    "<IIQQII", romfs, f_base + f_off
                )
                f_name = bytes(romfs[f_base + f_off + 32 : f_base + f_off + 32 + f_name_len]).decode("utf-16le", "strict")
                rel = f"{cur_prefix}/{f_name}" if cur_prefix else f_name
                # Match the actual bytes inside the CIA to the inputs tested by Gate 2.
                if any(p in {"", ".", ".."} or "\\" in p or ":" in p for p in rel.split("/")):
                    raise RuntimeError("Invalid RomFS path")
                start = l3_off + _data_off + _data_o
                src = ROOT / "baked_romfs" / rel
                if rel in files or not src.is_file() or romfs[start:start+data_sz] != src.read_bytes():
                    raise RuntimeError(f"[CIA-WIN ROMFS FAIL] unexpected or changed asset {rel}")
                files[rel] = data_sz
                f_off = f_sib

            if first_child_dir != NONE_OFF:
                walk_dir(first_child_dir, cur_prefix)
            dir_off = sibling

    walk_dir(0, "")
    return files


def verify_cia_exheader(cia_path: Path) -> None:
    """Gate 1 byte-level verification of the packed CIA:
    - Exact CIA header -> NCCH offset (no blind signature scan)
    - ExHeader: MainThreadPriority==48, Old3DS 64MB, New3DS 124MB + 804MHz/L2, csnd:SND + dsp::DSP, kcaps
    - ExeFS: banner 1..262144 bytes, icon SMDH without New3DS-only lock (0x1000)
    - RomFS: real Level 3 file table contains script.zbin, font/font.bin, 81 non-empty snd/*.wav, >=500 tex/*.t3x
    """
    data = cia_path.read_bytes()
    if len(data) < 0x2040:
        raise RuntimeError(f"[CIA-WIN GATE1 FAIL] CIA too small ({len(data)} bytes)")

    hdr_sz, _cia_type, _cia_ver, cert_sz, tik_sz, tmd_sz, _meta_sz, content_sz = struct.unpack_from(
        "<IHHIIIIQ", data, 0
    )
    ncch_off = _align(hdr_sz, 64) + _align(cert_sz, 64) + _align(tik_sz, 64) + _align(tmd_sz, 64)
    if ncch_off + 0xA00 > len(data):
        raise RuntimeError(f"[CIA-WIN GATE1 FAIL] Calculated NCCH offset 0x{ncch_off:X} out of bounds")
    ncch = memoryview(data)[ncch_off : ncch_off + content_sz] if content_sz else memoryview(data)[ncch_off:]
    if bytes(ncch[0x100:0x104]) != b"NCCH":
        raise RuntimeError(f"[CIA-WIN GATE1 FAIL] NCCH magic mismatch at exact CIA offset 0x{ncch_off:X}")

    exh = ncch[0x200:0xA00]
    aci = exh[0x200:0x400]

    prio = aci[0x0F]
    if not (0 <= prio <= 63) or prio != 48:
        raise RuntimeError(f"[CIA-WIN EXHEADER FAIL] MainThreadPriority={prio} (require 48)")

    n3ds_cpu_l2 = aci[0x0C]
    if (n3ds_cpu_l2 & 0x03) != 0x03:
        raise RuntimeError(f"[CIA-WIN EXHEADER FAIL] New3DS CPU/L2 flags=0x{n3ds_cpu_l2:02X} (require 804MHz+L2)")

    n3ds_mode_ext = aci[0x0D] & 0x0F
    if n3ds_mode_ext != 1:
        raise RuntimeError(f"[CIA-WIN EXHEADER FAIL] New3DS SystemModeExt={n3ds_mode_ext} (require 1=124MB)")

    old3ds_mode = (aci[0x0E] >> 4) & 0x0F
    if old3ds_mode != 0:
        raise RuntimeError(f"[CIA-WIN EXHEADER FAIL] Old3DS SystemMode={old3ds_mode} (require 0=64MB)")

    services = {
        bytes(aci[0x50 + i * 8 : 0x58 + i * 8]).rstrip(b"\x00").decode("ascii", "ignore")
        for i in range(32)
    }
    services.discard("")
    for req_svc in ("csnd:SND", "dsp::DSP"):
        if req_svc not in services:
            raise RuntimeError(f"[CIA-WIN EXHEADER FAIL] Missing required service '{req_svc}' in {sorted(services)}")

    kcaps = [struct.unpack_from("<I", aci, 0x170 + 4 * i)[0] for i in range(28)]
    required = {0xFF81FF50, 0xFF81FF58, 0xFF81FF70, 0xFF81FF78, 0xFF91F000, 0xFF91F600}
    missing = required - set(kcaps)
    if missing:
        raise RuntimeError(
            "[CIA-WIN EXHEADER FAIL] missing kernel caps: " + ", ".join(hex(k) for k in sorted(missing))
        )
    print(
        f"[CIA-WIN EXHEADER OK] ncch=0x{ncch_off:X} prio={prio} mode=64MB/124MB 804MHz+L2 "
        f"services={sorted(s for s in services if s in ('csnd:SND', 'dsp::DSP'))}"
    )

    # ExeFS: banner + icon (SMDH)
    exefs_off_m, exefs_sz_m = struct.unpack_from("<II", ncch, 0x1A0)
    exefs = ncch[exefs_off_m * 0x200 : (exefs_off_m + exefs_sz_m) * 0x200]
    bnr_sz = 0
    icon_bytes = b""
    for i in range(10):
        nm, off, sz = struct.unpack_from("<8sII", exefs, i * 16)
        name = nm.rstrip(b"\x00")
        if name == b"banner":
            bnr_sz = sz
        elif name == b"icon":
            icon_bytes = bytes(exefs[0x200 + off : 0x200 + off + sz])
    if bnr_sz == 0 or bnr_sz > 262144:
        raise RuntimeError(f"[CIA-WIN BANNER FAIL] ExeFS banner size={bnr_sz} (require 1..262144 bytes)")
    print(f"[CIA-WIN BANNER OK] ExeFS banner={bnr_sz} bytes (<= 256 KiB)")
    if not icon_bytes:
        raise RuntimeError("[CIA-WIN SMDH FAIL] ExeFS icon entry missing")
    verify_smdh_bytes(icon_bytes, "CIA ExeFS icon")

    # RomFS Level 3 verification
    romfs_off_m, romfs_sz_m = struct.unpack_from("<II", ncch, 0x1B0)
    if romfs_off_m == 0 or romfs_sz_m == 0:
        raise RuntimeError("[CIA-WIN ROMFS FAIL] NCCH has no RomFS partition")
    romfs = ncch[romfs_off_m * 0x200 : (romfs_off_m + romfs_sz_m) * 0x200]
    romfs_files = _parse_romfs_files(romfs)

    for req_file in ("script.zbin", "font/font.bin", "intro_subs.zsub", "vid/intro.zvid", "snd/intro_vid.wav",
                     "snd/voice_poem1clean_mp3.wav", "snd/voice_poem2clean_mp3.wav", "strings_en.zstr", "strings_zh.zstr", "tex_info.bin"):
        if romfs_files.get(req_file, 0) <= 0:
            raise RuntimeError(f"[CIA-WIN ROMFS FAIL] Missing or empty '{req_file}' inside CIA RomFS")

    snd_wavs = {k: v for k, v in romfs_files.items() if k.startswith("snd/") and k.endswith(".wav")}
    zero_snd = [k for k, v in snd_wavs.items() if v <= 0]
    if not 0 < romfs_files["intro_subs.zsub"] < 4096:
        raise RuntimeError("Invalid opening subtitle size")
    if len(snd_wavs) < 82 or zero_snd:
        raise RuntimeError(
            f"[CIA-WIN ROMFS FAIL] snd/*.wav count={len(snd_wavs)} (require >=82), zero_sized={zero_snd}"
        )

    tex_files = {k: v for k, v in romfs_files.items() if k.startswith("tex/") and k.endswith(".t3x")}
    zero_tex = [k for k, v in tex_files.items() if v <= 0]
    if len(tex_files) < 500 or zero_tex:
        raise RuntimeError(
            f"[CIA-WIN ROMFS FAIL] tex/*.t3x count={len(tex_files)} (require >=500), zero_sized={len(zero_tex)}"
        )

    # Gate 1 v2.2 additions: font atlas pages <= 6 (full CJK in wide 12/14px) and 100.00% ZH coverage
    font_bin = ROOT / "baked_romfs" / "font" / "font.bin"
    if font_bin.exists():
        fb = font_bin.read_bytes()
        if len(fb) >= 20 and fb[:4] == b"ZFNT":
            f_pages = struct.unpack_from("<I", fb, 8)[0]
            if f_pages > 6:
                raise RuntimeError(f"[CIA-WIN FONT FAIL] font.bin page_count={f_pages} (require <=6)")
            print(f"[CIA-WIN FONT OK] font.bin page_count={f_pages} (<= 6 MiB)")

    rep_path = ROOT / "baked_romfs" / "_compile_report.json"
    if rep_path.exists():
        import json
        rep = json.loads(rep_path.read_text(encoding="utf-8"))
        dl = rep.get("dialogue_lines", 0)
        zl = rep.get("translated_zh_lines", 0)
        if dl == 0 or zl != dl:
            raise RuntimeError(f"[CIA-WIN TRANS FAIL] translation coverage {zl}/{dl} != 100.00%")
        print(f"[CIA-WIN TRANS OK] translation={zl}/{dl} (100.00%)")

    print(
        f"[CIA-WIN GATE1 OK] RomFS verified: total_files={len(romfs_files)}, "
        f"snd_wavs={len(snd_wavs)}, tex_t3x={len(tex_files)}, "
        f"script.zbin={romfs_files['script.zbin']}B, font.bin={romfs_files['font/font.bin']}B"
    )


def main() -> None:
    subprocess.run([sys.executable, str(ROOT / "tools/translate_zh.py"), "--validate"], check=True)
    baked = ROOT / "baked_romfs"
    report = json.loads((baked / "_compile_report.json").read_text(encoding="utf-8"))
    for key, path in (("zh_source", ROOT / "translations/zh_cn.json"), ("zh_table", baked / "strings_zh.zstr")):
        if hashlib.sha256(path.read_bytes()).hexdigest() != report.get(key + "_sha256"):
            raise RuntimeError(f"Stale {key}. Rerun script_compiler.py and font_baker.py before packaging.")
    makerom = ensure_makerom_win()
    dist = ROOT / "dist"
    icon_smdh = dist / "icon.smdh"
    if not icon_smdh.exists():
        raise RuntimeError(f"[CIA-WIN FAIL] Missing {icon_smdh}; run Docker build first.")
    verify_smdh_bytes(icon_smdh.read_bytes(), "dist/icon.smdh")

    romfs = prepare_romfs_win()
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
        "-icon", str(icon_smdh),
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
    # Isolate the complete audit (including child process errors) in one log.
    if "--audit-child" in sys.argv:
        main()
    else:
        log = ROOT / "dist/gate1.log"
        log.parent.mkdir(exist_ok=True)
        with log.open("wb") as out:
            rc = subprocess.call([sys.executable, "-X", "utf8", __file__, "--audit-child"],
                                 stdout=out, stderr=subprocess.STDOUT)
            if not rc:
                digest = hashlib.sha256((log.parent / "zato-3ds.cia").read_bytes()).hexdigest()
                out.write(f"sha256={digest}\n".encode())
            out.write(f"exit_code={rc}\n".encode())
        print(log.read_text(encoding="utf-8", errors="replace"))
        sys.exit(rc)
