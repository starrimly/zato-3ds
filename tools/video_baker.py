#!/usr/bin/env python3
"""Video baker for Z.A.T.O. 3DS Native Port.

Bakes the Steam intro (raw_steam_assets/images/intro.webm) into:
1. baked_romfs/vid/intro.zvid — ZVID container: 400x240 @ 30fps Baseline JPEG
   frames (yuvj420p, q:v 5) with a 24-byte header + 8-byte-per-frame index.
2. baked_romfs/snd/intro_vid.wav — 24000Hz stereo 4-bit IMA-ADPCM WAV using the
   exact same ffmpeg parameters as tools/audio_baker.py.
"""
import argparse
import json
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

WIDTH, HEIGHT, FPS = 400, 240, 30
HEADER_FMT = "<4sHHHHHHII"  # magic, version, w, h, fps, bpp_dummy, reserved, frame_count, duration_ms


def run_checked(cmd: list) -> None:
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise SystemExit(f"[VIDEO ERR] command failed: {' '.join(cmd)}\n{res.stderr.strip()}")


def probe_duration_ms(src: Path) -> int:
    cmd = [
        "ffprobe", "-v", "error", "-show_entries", "format=duration",
        "-of", "json", str(src),
    ]
    res = subprocess.run(cmd, capture_output=True, text=True)
    if res.returncode != 0:
        raise SystemExit(f"[VIDEO ERR] ffprobe failed: {res.stderr.strip()}")
    try:
        dur = float(json.loads(res.stdout)["format"]["duration"])
    except Exception as e:
        raise SystemExit(f"[VIDEO ERR] cannot parse duration: {e}")
    return int(round(dur * 1000))


def extract_jpeg_frames(src: Path, frames_dir: Path) -> list:
    frames_dir.mkdir(parents=True, exist_ok=True)
    vf = (
        f"scale={WIDTH}:{HEIGHT}:force_original_aspect_ratio=decrease,"
        f"unsharp=3:3:0.5:3:3:0.0,"
        f"pad={WIDTH}:{HEIGHT}:(ow-iw)/2:(oh-ih)/2:black"
    )
    cmd = [
        "ffmpeg", "-y", "-v", "error",
        "-i", str(src),
        "-vf", vf,
        "-r", str(FPS),
        "-pix_fmt", "yuvj420p",
        "-q:v", "5",
        str(frames_dir / "frame_%06d.jpg"),
    ]
    run_checked(cmd)
    frames = sorted(frames_dir.glob("frame_*.jpg"))
    if not frames:
        raise SystemExit(f"[VIDEO ERR] no frames extracted from {src}")
    return frames


def pack_zvid(frames: list, duration_ms: int, out_zvid: Path) -> dict:
    out_zvid.parent.mkdir(parents=True, exist_ok=True)
    frame_count = len(frames)
    header = struct.pack(
        HEADER_FMT, b"ZVID", 1, WIDTH, HEIGHT, FPS, 1, 0,
        frame_count, duration_ms,
    )
    sizes = [f.stat().st_size for f in frames]
    payload_start = len(header) + frame_count * 8
    offsets = []
    off = payload_start
    for sz in sizes:
        offsets.append(off)
        off += sz

    with open(out_zvid, "wb") as w:
        w.write(header)
        for off, sz in zip(offsets, sizes):
            w.write(struct.pack("<II", off, sz))
        for f in frames:
            w.write(f.read_bytes())

    return {
        "zvid": out_zvid.name,
        "frames": frame_count,
        "duration_ms": duration_ms,
        "bytes": out_zvid.stat().st_size,
        "resolution": f"{WIDTH}x{HEIGHT}@{FPS}fps",
    }


def transcode_ima_adpcm(src: Path, dst: Path, sample_rate: int = 24000) -> dict:
    """Same parameters as tools/audio_baker.py: 24kHz stereo adpcm_ima_wav."""
    dst.parent.mkdir(parents=True, exist_ok=True)
    cmd = [
        "ffmpeg", "-y", "-v", "error",
        "-i", str(src),
        "-ar", str(sample_rate),
        "-ac", "2",
        "-c:a", "adpcm_ima_wav",
        "-block_size", "1024",
        str(dst),
    ]
    run_checked(cmd)
    if not dst.exists() or dst.stat().st_size <= 64:
        raise SystemExit(f"[VIDEO ERR] empty output wav: {dst}")
    return {"wav": dst.name, "codec": "adpcm_ima_wav", "sr": sample_rate, "bytes": dst.stat().st_size}


def main() -> None:
    p = argparse.ArgumentParser(description="Bake Z.A.T.O. intro video + audio for 3DS.")
    root = Path(__file__).resolve().parent.parent
    p.add_argument("--src", type=Path, default=root / "raw_steam_assets" / "images" / "intro.webm")
    p.add_argument("--out-zvid", type=Path, default=root / "baked_romfs" / "vid" / "intro.zvid")
    p.add_argument("--out-wav", type=Path, default=root / "baked_romfs" / "snd" / "intro_vid.wav")
    p.add_argument("--force", action="store_true", help="overwrite existing outputs")
    args = p.parse_args()

    if not args.src.is_file():
        raise SystemExit(f"[VIDEO ERR] intro source not found: {args.src}")
    if args.out_zvid.exists() and not args.force:
        print(f"[VIDEO SKIP] {args.out_zvid} exists (use --force)")
        return

    duration_ms = probe_duration_ms(args.src)
    report = {"src": str(args.src)}
    with tempfile.TemporaryDirectory(prefix="zato_vid_") as td:
        frames = extract_jpeg_frames(args.src, Path(td) / "frames")
        # fall back to frame-derived duration if the container reports none
        if duration_ms <= 0:
            duration_ms = len(frames) * 1000 // FPS
        report["video"] = pack_zvid(frames, duration_ms, args.out_zvid)
    report["audio"] = transcode_ima_adpcm(args.src, args.out_wav)

    print(
        f"[VIDEO DONE] {args.out_zvid.name}: {report['video']['frames']} frames, "
        f"{duration_ms} ms, {report['video']['bytes']} bytes | "
        f"{args.out_wav.name}: {report['audio']['bytes']} bytes"
    )


if __name__ == "__main__":
    main()
