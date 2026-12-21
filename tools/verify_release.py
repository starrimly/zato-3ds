"""Cross-check the release files without regenerating them."""
import hashlib
import json
import struct
import wave
from array import array
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DIST = ROOT / "dist"


def check(ok, label):
    if not ok:
        raise SystemExit(f"[VERIFY FAIL] {label}")


def verify_banner_audio(banner, wav):
    # CBMD embeds a BCWAV with planar samples, unlike the interleaved input WAV.
    def u32(offset):
        check(0 <= offset <= len(banner) - 4, "banner offset")
        return struct.unpack_from("<I", banner, offset)[0]

    cwav = u32(0x84)
    check(banner[:4] == b"CBMD" and banner[cwav:cwav+4] == b"CWAV", "banner CWAV")
    info = cwav + u32(cwav + 0x18)
    data = cwav + u32(cwav + 0x24)
    check(banner[info:info+4] == b"INFO" and banner[data:data+4] == b"DATA", "CWAV blocks")
    check(u32(info + 8) == 1 and u32(info + 12) == 16000, "CWAV PCM16, no loop, 16 kHz")
    frames = u32(info + 20)
    table = info + 28
    check(u32(table) == 2 and 0 < frames <= 48000, "HOME Menu requires stereo up to 3s")
    with wave.open(str(wav), "rb") as audio:
        check(audio.getparams()[:4] == (2, 2, 16000, frames), "banner WAV format")
        pcm = array("h", audio.readframes(frames))
    for channel in range(2):
        descriptor = table + u32(table + 8 + 8 * channel)
        start = data + 8 + u32(descriptor + 4)
        samples = pcm[channel::2].tobytes()
        check(len(samples) == frames * 2 and any(samples) and
              banner[start:start+len(samples)] == samples, f"banner PCM channel {channel}")


def main():
    cia = DIST / "zato-3ds.cia"
    report = (DIST / "build_metrics.json").read_bytes()
    check(report == (ROOT / "docs/build_metrics.json").read_bytes(), "different build reports")
    data = json.loads(report)
    check(data["version"] == "4.1.2", "release version")
    probe = (DIST / "azahar-v3-audio-probe.log").read_text("utf8").splitlines()
    tracks = (ROOT / "tools/vm_headless_test/bgm_tracks.txt").read_text("utf8").splitlines()
    engine = hashlib.sha256((ROOT / "source_engine/src/audio_engine.cpp").read_bytes()).hexdigest()
    check(len(set(tracks)) == len(tracks) == 38 and len(probe) == 40 and probe[0].startswith(engine)
          and probe[1:-1] == [name + " zero_padding=0" for name in tracks]
          and probe[-1].endswith("tracks=38 halves=760 NDSP=6x4068 CSND=16272 zero_padding=0"), "BGM probe")
    thumbs = json.loads((ROOT / "baked_romfs/thumb_index.json").read_text("utf8"))["thumbs"]
    textures = json.loads((ROOT / "baked_romfs/tex_index.json").read_text("utf8"))["items"]
    check({t["tex_id"] for t in thumbs} == {t["id"] for t in textures if t["baked_size"][0] >= 380}
          and all((DIST / "romfs_win/thumb" / t["name"]).is_file() for t in thumbs), "save thumbnails")
    artifacts, script = data["artifacts"], data["script"]
    package = cia.read_bytes()
    digest = hashlib.sha256(package).hexdigest()
    size = cia.stat().st_size
    check(size and size == artifacts["cia_bytes"] and digest == artifacts["sha256"], "CIA")
    dsx = DIST / "zato-3ds.3dsx"
    check(dsx.stat().st_size == artifacts["3dsx_bytes"] > 0 and
          hashlib.sha256(dsx.read_bytes()).hexdigest() == artifacts["3dsx_sha256"], "3DSX")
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
    banner = (DIST / "banner.bnr").read_bytes()
    check(len(banner) == artifacts["banner_bytes"] <= 262144 and banner in package, "CIA banner")
    verify_banner_audio(banner, ROOT / "assets_native/banner_audio.wav")
    check(script["zbin_bytes"] == (DIST / "romfs_win/script.zbin").stat().st_size, "script size")
    zsub = (DIST / "romfs_win/intro_subs.zsub").stat().st_size
    check(0 < zsub < 4096, "opening subtitles")
    check(data["gates"]["gate1_binary_verified"] and data["gates"]["gate2_headless_vm_passed"], "gates")
    for gate, proof in [(1, ["[CIA-WIN GATE1 OK]", "prio=48", "sha256=" + digest]),
                        (2, [probe[-1], "previous page, settings and modal isolation OK", "menu touch zones and thumbnails OK", "[GATE2] rich word wrap OK", "[GATE2] nw 3 pages OK",
                             "independent opening preferences OK", "mono recovery and slider isolation OK", "400px default and all screen modes OK",
                             "inactive panel headers, bottom menus and quick load zones OK",
                             "title and in-game panel selection, preview and cancel OK",
                             "full history rewind, continued saves and chapter reset OK",
                             "library=38 stamps=3ff", "20 quick loads OK", "[GATE2 PASS] cold process", "manual + auto + completion flag OK",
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
