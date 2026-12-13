"""Publish the verified CIA and notices from the tagged checkout."""
import hashlib
import json
import subprocess
from pathlib import Path
import requests

ROOT = Path(__file__).resolve().parent.parent
OWNER = "starrimly"
REPO = "zato-3ds"
TAG = "v3.0.0"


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
    assets = [ROOT / "dist/zato-3ds.cia", ROOT / "dist/SHA256SUMS.txt", ROOT / "LICENSE", ROOT / "THIRD_PARTY.md"]
    if not all(metrics["gates"].values()) or metrics != json.loads((ROOT / "dist/build_metrics.json").read_text()):
        raise RuntimeError("Check both build reports")
    sha = hashlib.sha256(assets[0].read_bytes()).hexdigest()
    if sha != metrics["artifacts"]["sha256"] or sha != assets[1].read_text().split()[0]:
        raise RuntimeError("CIA checksum mismatch")
    body = (ROOT / "docs/RELEASE_v3.0.0.md").read_text(encoding="utf-8") + f"\n\nSHA256 `{sha}`"
    api = f"https://api.github.com/repos/{OWNER}/{REPO}/releases"
    with requests.Session() as session:
        session.headers.update(headers)
        resp = session.post(api, json={"tag_name": TAG, "name": f"Z.A.T.O. // 3DS {TAG}",
                                      "body": body, "draft": True}, timeout=30)
        resp.raise_for_status()
        release = resp.json()
        for asset in assets:
            with asset.open("rb") as stream:
                r = session.post(release["upload_url"].split("{")[0], params={"name": asset.name},
                                 headers={"Content-Type": "application/octet-stream"}, data=stream, timeout=600)
            r.raise_for_status()
            info = r.json()
            if (info["size"] != asset.stat().st_size or info["state"] != "uploaded" or
                    info.get("digest") != "sha256:" + hashlib.sha256(asset.read_bytes()).hexdigest()):
                raise RuntimeError(asset.name)
            print(info["name"], info["size"], info["digest"])
        resp = session.patch(release["url"], json={"draft": False}, timeout=30)
        resp.raise_for_status()
        print(resp.json()["html_url"])


if __name__ == "__main__":
    main()
