#!/usr/bin/env python3
"""Emit machine-verified build_metrics.json from real source, baked assets, and build artifacts."""
import json
import struct
import hashlib
import re
from datetime import datetime, timezone
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def count_lines(paths: list[Path], exts: set[str]) -> tuple[int, int]:
    files = 0
    lines = 0
    for base in paths:
        if not base.exists():
            continue
        for f in base.rglob("*"):
            if f.is_file() and f.suffix.lower() in exts and "vm_headless_test" not in str(f) and f.name != "build_promo_kit.py" and "build" not in f.parts:
                files += 1
                lines += len(f.read_text(encoding="utf-8", errors="ignore").splitlines())
    return files, lines


def dir_size_bytes(d: Path, suffix: str = "") -> tuple[int, int]:
    if not d.exists():
        return 0, 0
    cnt = 0
    total = 0
    for f in d.rglob("*"):
        if f.is_file() and (not suffix or f.suffix.lower() == suffix):
            cnt += 1
            total += f.stat().st_size
    return cnt, total


def main() -> None:
    cpp_files, cpp_lines = count_lines([ROOT / "source_engine"], {".h", ".hpp", ".c", ".cpp"})
    py_files, py_lines = count_lines([ROOT / "tools", ROOT / "scripts"], {".py"})

    rep = json.loads((ROOT / "baked_romfs" / "_compile_report.json").read_text(encoding="utf-8"))
    tex_idx = json.loads((ROOT / "baked_romfs" / "tex_index.json").read_text(encoding="utf-8"))
    wide_tex_count = sum(1 for item in tex_idx.get("items", []) if item.get("wide_tex"))

    font_bin = ROOT / "baked_romfs" / "font" / "font.bin"
    fb = font_bin.read_bytes()
    font_pages, font_sizes, font_glyphs = struct.unpack_from("<III", fb, 8)
    _, font_t3x_bytes = dir_size_bytes(ROOT / "baked_romfs" / "font", ".t3x")
    tex_count, tex_bytes = dir_size_bytes(ROOT / "baked_romfs" / "tex", ".t3x")
    snd_count, snd_bytes = dir_size_bytes(ROOT / "dist" / "romfs_win" / "snd", ".wav")
    thumb_count, thumb_bytes = dir_size_bytes(ROOT / "baked_romfs" / "thumb", ".t3x")
    vid_count, vid_bytes = dir_size_bytes(ROOT / "baked_romfs" / "vid")

    dist = ROOT / "dist"
    cia_bytes = (dist / "zato-3ds.cia").stat().st_size if (dist / "zato-3ds.cia").exists() else 0
    dsx_bytes = (dist / "zato-3ds.3dsx").stat().st_size if (dist / "zato-3ds.3dsx").exists() else 0
    elf_bytes = (dist / "zato-3ds.elf").stat().st_size if (dist / "zato-3ds.elf").exists() else 0
    bnr_bytes = (dist / "banner.bnr").stat().st_size if (dist / "banner.bnr").exists() else 0

    cia = dist / "zato-3ds.cia"
    digest = hashlib.sha256(cia.read_bytes()).hexdigest() if cia_bytes else ""

    def passed(name, *markers):
        path = dist / name
        if not path.exists():
            return False
        log = path.read_text(encoding="utf-8", errors="replace")
        return (log.strip().endswith("exit_code=0") and "FAIL" not in log
                and all(m in log for m in markers))

    metrics = {
        "schema_version": 1,
        "version": "4.1.2",
        "generated_at_utc": datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
        "codebase": {
            "cpp_files": cpp_files,
            "cpp_lines": cpp_lines,
            "python_files": py_files,
            "python_lines": py_lines,
            "total_lines": cpp_lines + py_lines,
        },
        "script": {
            "zh_source_sha256": rep["zh_source_sha256"],
            "zh_table_sha256": rep["zh_table_sha256"],
            "zbin_version": rep.get("zbin_version"),
            "instructions": rep.get("instructions"),
            "zbin_bytes": (ROOT / "baked_romfs" / "script.zbin").stat().st_size,
            "zbin_payload_bytes": rep.get("zbin_bytes"),
            "total_strings": rep["total_strings"],
            "translated_strings": rep["translated_strings"],
            "dialogue_lines": rep.get("dialogue_lines"),
            "translated_zh_lines": rep.get("translated_zh_lines"),
            "translation_coverage_pct": round(100.0 * rep.get("translated_zh_lines", 0) / max(1, rep.get("dialogue_lines", 1)), 2),
            "chapters": len(rep.get("chapters", [])),
            "animations": rep.get("animations"),
            "gallery_entries": rep.get("gallery_entries"),
            "missing_tex_count": rep.get("missing_tex_count"),
            "missing_snd_count": rep.get("missing_snd_count"),
        },
        "assets": {
            "tex_t3x_count": tex_count,
            "wide_800x240_tex_count": wide_tex_count,
            "tex_t3x_bytes": tex_bytes,
            "snd_wav_count": snd_count,
            "snd_wav_bytes": snd_bytes,
            "thumb_t3x_count": thumb_count,
            "thumb_t3x_bytes": thumb_bytes,
            "vid_bytes": vid_bytes,
            "font_pages": font_pages,
            "font_sizes": font_sizes,
            "font_glyphs": font_glyphs,
            "font_atlas_ram_mib": round(font_pages * 1.0, 2),
            "font_t3x_bytes": font_t3x_bytes,
            "font_bin_bytes": len(fb),
        },
        "artifacts": {
            "sha256": digest,
            "cia_bytes": cia_bytes,
            "cia_mib": round(cia_bytes / (1024 * 1024), 2),
            "3dsx_bytes": dsx_bytes,
            "3dsx_sha256": hashlib.sha256((dist / "zato-3ds.3dsx").read_bytes()).hexdigest() if dsx_bytes else "",
            "3dsx_mib": round(dsx_bytes / (1024 * 1024), 2),
            "elf_bytes": elf_bytes,
            "banner_bytes": bnr_bytes,
            "banner_within_256k": 0 < bnr_bytes <= 262144,
        },
        "gates": {
            "gate1_binary_verified": passed("gate1.log", "[CIA-WIN GATE1 OK]", "[CIA-WIN EXHEADER OK]", "sha256=" + digest),
            "gate2_headless_vm_passed": passed("gate2.log", "[GATE2 PASS] cold process", "ended=1", "CRC, migration",
                                               "tracks=38 halves=760 NDSP=6x4068 CSND=16272 zero_padding=0",
                                               "rich word wrap OK", "nw 3 pages OK"),
        },
    }

    out_txt = json.dumps(metrics, indent=2, ensure_ascii=False)
    (dist / "build_metrics.json").write_text(out_txt, encoding="utf-8")
    (ROOT / "docs" / "build_metrics.json").write_text(out_txt, encoding="utf-8")
    if not all(metrics["gates"].values()) or not digest:
        raise SystemExit(f"Gate failure: {metrics['gates']}")
    (dist / "SHA256SUMS.txt").write_text(f"{digest}  {cia.name}\n", encoding="ascii")
    block = (f"<!-- metrics -->\n{rep['dialogue_lines']:,} dialogue entries · {rep['total_strings']:,} total strings · "
             f"{tex_count:,} textures · {font_pages} A8 pages · {bnr_bytes:,} B banner\n\n"
             f"zato-3ds.cia · {cia_bytes:,} B · SHA256 `{digest}`\n<!-- /metrics -->")
    readme = ROOT / "README.md"
    updated, n = re.subn(r"<!-- metrics -->.*?<!-- /metrics -->", block, readme.read_text(encoding="utf-8"), flags=re.S)
    if n != 1:
        raise SystemExit("Missing or duplicated README metrics block")
    readme.write_text(updated, encoding="utf-8")
    print(f"[METRICS] Wrote dist/build_metrics.json & docs/build_metrics.json "
          f"(CIA={metrics['artifacts']['cia_mib']} MiB, font_pages={font_pages}, "
          f"wide_tex={wide_tex_count}, zh={metrics['script']['translation_coverage_pct']}%)")


if __name__ == "__main__":
    main()
