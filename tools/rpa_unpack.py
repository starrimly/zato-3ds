#!/usr/bin/env python3
"""Unpack Steam Z.A.T.O. RPA-3.0 archives into raw_steam_assets/."""
import argparse
import json
import os
import pickle
import zlib
from pathlib import Path

DEFAULT_STEAM_GAME_DIR = Path(os.environ["ZATO_GAME"]) if os.environ.get("ZATO_GAME") else None


def unpack_rpa(rpa_path: Path, out_dir: Path, manifest: dict) -> int:
    count = 0
    with rpa_path.open("rb") as f:
        header = f.readline().decode("ascii", errors="strict").strip()
        parts = header.split()
        if parts[0] != "RPA-3.0":
            raise ValueError(f"Unsupported archive format in {rpa_path}: {header}")
        offset = int(parts[1], 16)
        key = int(parts[2], 16)
        f.seek(offset)
        index = pickle.loads(zlib.decompress(f.read()))

        for rel_name, entries in sorted(index.items()):
            dest = out_dir / rel_name
            dest.parent.mkdir(parents=True, exist_ok=True)
            data = bytearray()
            for entry in entries:
                if len(entry) == 2:
                    off, length = entry
                    prefix = b""
                else:
                    off, length, prefix = entry
                    if isinstance(prefix, str):
                        prefix = prefix.encode("latin1")
                f.seek(off ^ key)
                data.extend(prefix)
                data.extend(f.read(length ^ key))
            dest.write_bytes(data)
            manifest[rel_name] = {
                "source": rpa_path.name,
                "bytes": len(data),
            }
            count += 1
    return count


def main() -> None:
    parser = argparse.ArgumentParser(description="Unpack Z.A.T.O. Steam RPA archives.")
    parser.add_argument("--steam-game-dir", type=Path, default=DEFAULT_STEAM_GAME_DIR)
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parent.parent / "raw_steam_assets")
    args = parser.parse_args()

    if args.steam_game_dir is None or not args.steam_game_dir.is_dir():
        raise SystemExit(
            "Steam game dir not found. Pass --steam-game-dir <path/to/game> or set the ZATO_GAME environment variable."
        )

    args.out.mkdir(parents=True, exist_ok=True)
    manifest: dict = {}
    total = 0
    for rpa in sorted(args.steam_game_dir.glob("*.rpa")):
        n = unpack_rpa(rpa, args.out, manifest)
        print(f"[RPA] {rpa.name}: unpacked {n} files")
        total += n

    manifest_path = args.out / "_manifest.json"
    manifest_path.write_text(json.dumps(manifest, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[DONE] Total {total} files unpacked -> {args.out}")


if __name__ == "__main__":
    main()
