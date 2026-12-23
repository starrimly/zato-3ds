#!/usr/bin/env python3
"""Deploy Z.A.T.O. 3DS builds to New 3DS via ftpd with atomic .part rename & size verification."""
import argparse
import ftplib
import os
from pathlib import Path


def ensure_remote_dir(ftp: ftplib.FTP, remote_dir: str) -> None:
    parts = [p for p in remote_dir.strip("/").split("/") if p]
    cur = ""
    for part in parts:
        cur += "/" + part
        try:
            ftp.mkd(cur)
        except ftplib.error_perm:
            pass


def upload_file(ftp: ftplib.FTP, local_path: Path, remote_path: str) -> None:
    ensure_remote_dir(ftp, str(Path(remote_path).parent).replace("\\", "/"))
    total = local_path.stat().st_size
    tmp_remote = remote_path + ".part"
    sent = 0
    last_pct = -1

    def on_chunk(buf: bytes) -> None:
        nonlocal sent, last_pct
        sent += len(buf)
        pct = int(sent * 100 / total) if total else 100
        if pct >= last_pct + 10 or sent == total:
            print(f"  [PROGRESS] {pct:3d}% ({sent / 1048576:.1f} / {total / 1048576:.1f} MiB)", flush=True)
            last_pct = pct

    with local_path.open("rb") as f:
        ftp.storbinary(f"STOR {tmp_remote}", f, blocksize=16384, callback=on_chunk)

    remote_sz = ftp.size(tmp_remote)
    if remote_sz != total:
        raise RuntimeError(f"Size mismatch after upload: local={total}, remote={remote_sz}")

    try:
        ftp.delete(remote_path)
    except ftplib.error_perm:
        pass
    ftp.rename(tmp_remote, remote_path)
    print(f"[FTP PUT OK] {local_path} -> {remote_path} ({total} bytes verified)")


def fetch_log(ftp: ftplib.FTP, remote_path: str, local_path: Path) -> None:
    local_path.parent.mkdir(parents=True, exist_ok=True)
    with local_path.open("wb") as f:
        ftp.retrbinary(f"RETR {remote_path}", f.write)
    print(f"[FTP GET] {remote_path} -> {local_path}")


def main() -> None:
    p = argparse.ArgumentParser(description="Deploy Z.A.T.O. 3DS build via ftpd.")
    p.add_argument("--host", default=os.environ.get("N3DS_HOST", ""), help="3DS ftpd LAN IP (or set N3DS_HOST)")
    p.add_argument("--port", type=int, default=5000)
    p.add_argument("--put", nargs=2, metavar=("LOCAL", "REMOTE"), action="append", default=[])
    p.add_argument("--get-log", nargs=2, metavar=("REMOTE", "LOCAL"), action="append", default=[])
    args = p.parse_args()
    if not args.host:
        p.error("Missing --host (or set the N3DS_HOST environment variable).")

    ftp = ftplib.FTP()
    ftp.connect(args.host, args.port, timeout=30)
    ftp.login()
    try:
        for local_s, remote_s in args.put:
            upload_file(ftp, Path(local_s), remote_s)
        for remote_s, local_s in args.get_log:
            fetch_log(ftp, remote_s, Path(local_s))
    finally:
        try:
            ftp.quit()
        except Exception:
            ftp.close()


if __name__ == "__main__":
    main()
