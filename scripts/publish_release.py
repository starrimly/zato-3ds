"""Publish the verified CIA and notices from the tagged checkout."""
import hashlib
import json
import subprocess
import sys
from pathlib import Path
import requests

ROOT = Path(__file__).resolve().parent.parent
OWNER = "starrimly"
REPO = "zato-3ds"
TAG = "v4.1.0"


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
    subprocess.run([sys.executable, "tools/verify_release.py"], cwd=ROOT, check=True)
    def rev(ref):
        return subprocess.check_output(["git", "rev-parse", ref], cwd=ROOT, text=True).strip()
    if rev("HEAD") != rev(TAG + "^{commit}"):
        raise RuntimeError("Checkout and tag differ")
    token = get_github_token()
    headers = {
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github+json",
        "X-GitHub-Api-Version": "2022-11-28",
    }

    metrics = json.loads((ROOT / "docs" / "build_metrics.json").read_text(encoding="utf-8"))
    assets = [ROOT / "dist/zato-3ds.cia", ROOT / "dist/SHA256SUMS.txt", ROOT / "LICENSE", ROOT / "THIRD_PARTY.md"]
    if not all(metrics["gates"].values()) or metrics != json.loads((ROOT / "dist/build_metrics.json").read_text()):
        raise RuntimeError("Check both build reports")
    sha = hashlib.sha256(assets[0].read_bytes()).hexdigest()
    if sha != metrics["artifacts"]["sha256"] or sha != assets[1].read_text().split()[0]:
        raise RuntimeError("CIA checksum mismatch")
    body = (ROOT / "docs/RELEASE_v4.1.0.md").read_text(encoding="utf-8") + f"\n\nSHA256 `{sha}`"
    api = f"https://api.github.com/repos/{OWNER}/{REPO}/releases"
    with requests.Session() as session:
        session.headers.update(headers)
        # A failed upload leaves a private draft. Only resume our own recorded draft.
        state = ROOT / f"dist/{TAG}.draft"
        if state.exists():
            release_id = int(state.read_text("ascii"))
            resp = session.get(f"{api}/{release_id}", timeout=30)
        else:
            resp = session.post(api, json={"tag_name": TAG, "name": f"Z.A.T.O. // 3DS {TAG}",
                                           "body": body, "draft": True}, timeout=30)
        resp.raise_for_status()
        release = resp.json()
        if not release["draft"] or release["tag_name"] != TAG:
            raise RuntimeError("Unexpected release state")
        state.write_text(str(release["id"]), encoding="ascii")
        existing = {a["name"]: a for a in release.get("assets", [])}
        if existing.keys() - {a.name for a in assets}:
            raise RuntimeError("Unexpected draft files")
        for asset in assets:
            info = existing.get(asset.name)
            if info and info["state"] == "starter" and not info["size"]:
                session.delete(info["url"], timeout=30).raise_for_status()
                info = None
            if not info:
                with asset.open("rb") as stream:
                    r = session.post(release["upload_url"].split("{")[0], params={"name": asset.name},
                                     headers={"Content-Type": "application/octet-stream"}, data=stream, timeout=600)
                r.raise_for_status()
                info = r.json()
            if (info["size"] != asset.stat().st_size or info["state"] != "uploaded" or
                    info.get("digest") != "sha256:" + hashlib.sha256(asset.read_bytes()).hexdigest()):
                raise RuntimeError(asset.name)
            print(info["name"], info["size"], info["digest"])
        resp = session.patch(release["url"], json={"body": body, "draft": False}, timeout=30)
        resp.raise_for_status()
        if resp.json()["draft"]:
            raise RuntimeError("Release still private")
        state.unlink()
        print(resp.json()["html_url"])


if __name__ == "__main__":
    main()
