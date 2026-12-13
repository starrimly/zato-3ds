"""Cross-check the release files without regenerating them."""
import hashlib
import json
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"


def check(ok, label):
    if not ok:
        raise SystemExit(f"[VERIFY FAIL] {label}")


def main():
    cia = DIST / "zato-3ds.cia"
    report = (DIST / "build_metrics.json").read_bytes()
    check(report == (ROOT / "docs/build_metrics.json").read_bytes(), "different build reports")
    data = json.loads(report)
    artifacts, script = data["artifacts"], data["script"]
    digest = hashlib.sha256(cia.read_bytes()).hexdigest()
    size = cia.stat().st_size
    check(size and size == artifacts["cia_bytes"] and digest == artifacts["sha256"], "CIA")
    check((DIST / "SHA256SUMS.txt").read_text("ascii") == f"{digest}  {cia.name}\n", "SHA256SUMS")
    readme = (ROOT / "README.md").read_text("utf8")
    check(readme.count("<!-- metrics -->") == readme.count("<!-- /metrics -->") == 1, "README markers")
    block = readme.split("<!-- metrics -->")[1].split("<!-- /metrics -->")[0]
    for entry in [digest, f"{size:,} B", f"{script['dialogue_lines']:,} dialogue entries",
                  f"{script['total_strings']:,} total strings", f"{data['assets']['tex_t3x_count']:,} textures"]:
        check(entry in block, entry)
    for key, path in (("zh_source", ROOT / "translations/zh_cn.json"),
                      ("zh_table", DIST / "romfs_win/strings_zh.zstr")):
        check(hashlib.sha256(path.read_bytes()).hexdigest() == script[key + "_sha256"], key)
    check(script["translated_strings"] == script["total_strings"] == 11975 and
          script["translated_zh_lines"] == script["dialogue_lines"] == 11951 and
          script["missing_tex_count"] == script["missing_snd_count"] == 0, "script counts")
    check((DIST / "banner.bnr").stat().st_size == artifacts["banner_bytes"] <= 262144, "banner")
    check(script["zbin_bytes"] == (DIST / "romfs_win/script.zbin").stat().st_size, "script size")
    zsub = (DIST / "romfs_win/intro_subs.zsub").stat().st_size
    check(0 < zsub < 4096, "opening subtitles")
    check(data["gates"]["gate1_binary_verified"] and data["gates"]["gate2_headless_vm_passed"], "gates")
    for gate, proof in [(1, ["[CIA-WIN GATE1 OK]", "prio=48", "sha256=" + digest]),
                        (2, ["[GATE2 PASS] cold process", "manual + auto + completion flag OK",
                             "school=1 cafe=1", "poetry cards 2 + 2", "ended=1"])]:
        log = (DIST / f"gate{gate}.log").read_text("utf8")
        check(log.strip().endswith("exit_code=0") and "FAIL" not in log and
              all(p in log for p in proof), f"Gate {gate} evidence")
    raw = (DIST / "arm.log").read_bytes()
    arm = raw.decode("utf16" if raw.startswith(b"\xff\xfe") else "utf-8-sig", errors="replace")
    check("clean ..." in arm and "Ready for Windows makerom" in arm and
          all(k not in arm.lower() for k in ("warning:", "error:")), "clean devkitARM log")
    check(not (ROOT / "release" / cia.name).exists(), "stale CIA")
    print(f"[VERIFY OK] README, reports, gates, SHA256SUMS, CIA {size} bytes, zsub {zsub} bytes, {digest}")


if __name__ == "__main__":
    main()
