#!/usr/bin/env python3
"""Initialize Git repo, create private GitHub repo via existing git credential, and push."""
import json
import subprocess
import sys
from pathlib import Path
import requests

REPO_NAME = "zato-3ds"
REPO_DESC = "Z.A.T.O. Native 3DS Port (C++17 + Citro2D/NDSP, 800x240/3D, Bilingual EN/ZH)"


def get_github_token() -> tuple[str, str]:
    p = subprocess.run(
        ["git", "credential", "fill"],
        input="protocol=https\nhost=github.com\n\n",
        text=True,
        capture_output=True,
        check=True,
    )
    user = ""
    pwd = ""
    for line in p.stdout.splitlines():
        if line.startswith("username="):
            user = line.split("=", 1)[1].strip()
        elif line.startswith("password="):
            pwd = line.split("=", 1)[1].strip()
    if not pwd:
        raise RuntimeError("No GitHub token found in git credential helper.")
    return user, pwd


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    user, token = get_github_token()
    headers = {
        "Authorization": f"Bearer {token}",
        "Accept": "application/vnd.github+json",
        "X-GitHub-Api-Version": "2022-11-28",
    }

    # Verify authenticated user
    r_me = requests.get("https://api.github.com/user", headers=headers, timeout=15)
    r_me.raise_for_status()
    login = r_me.json()["login"]
    print(f"[GitHub] Authenticated as: {login}")

    # Check if repo already exists
    r_chk = requests.get(f"https://api.github.com/repos/{login}/{REPO_NAME}", headers=headers, timeout=15)
    if r_chk.status_code == 200:
        repo_url = r_chk.json()["clone_url"]
        is_priv = r_chk.json()["private"]
        print(f"[GitHub] Repo already exists: {repo_url} (private={is_priv})")
    else:
        r_create = requests.post(
            "https://api.github.com/user/repos",
            headers=headers,
            json={"name": REPO_NAME, "description": REPO_DESC, "private": True, "auto_init": False},
            timeout=15,
        )
        r_create.raise_for_status()
        repo_url = r_create.json()["clone_url"]
        print(f"[GitHub] Created PRIVATE repo: {repo_url}")

    # Init git & push
    def run_git(*args):
        res = subprocess.run(["git", *args], cwd=root, text=True, capture_output=True)
        if res.returncode != 0:
            print(f"[GIT ERR] git {' '.join(args)}:\n{res.stderr}", file=sys.stderr)
            raise SystemExit(res.returncode)
        if res.stdout.strip():
            print(res.stdout.strip())

    if not (root / ".git").exists():
        run_git("init", "-b", "main")
    run_git("add", "-A")
    status = subprocess.run(["git", "status", "--porcelain"], cwd=root, text=True, capture_output=True).stdout.strip()
    if status:
        run_git("commit", "-m", "chore: initialize Z.A.T.O. 3DS Native Port project, audit report, taskbook & RPA/RPYC toolchain")

    remotes = subprocess.run(["git", "remote"], cwd=root, text=True, capture_output=True).stdout.split()
    if "origin" in remotes:
        run_git("remote", "set-url", "origin", repo_url)
    else:
        run_git("remote", "add", "origin", repo_url)

    run_git("push", "-u", "origin", "main")
    print(f"[DONE] Pushed to private GitHub repo: https://github.com/{login}/{REPO_NAME}")


if __name__ == "__main__":
    main()
