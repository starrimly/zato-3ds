#!/usr/bin/env python3
"""Static bytecode compiler (v2) for the Z.A.T.O. 3DS native port.

Input
  raw_steam_assets/_script_ir.json   structured IR extracted from the .rpyc ASTs
  raw_steam_assets/*.rpyc            (image / ATL animation definitions)
  translations/en.json, zh_cn.json    per-line aligned text
  baked_romfs/tex_index.json          texture id table produced by tex_baker.py
  baked_romfs/thumb_index.json        gallery thumbnails produced by tex_baker.py
  tools/ui_strings.py                 bilingual UI string table

Output (baked_romfs/)
  script.zbin          v2 bytecode: chapters, tags, animations, gallery, instructions
  strings_en.zstr / strings_zh.zstr
  speakers_en.zstr / speakers_zh.zstr
  ui_en.zstr / ui_zh.zstr
  tex_manifest.zstr / snd_manifest.zstr / thumb_manifest.zstr
  tex_info.bin         per-texture kind + gallery flag
  _compile_report.json
and source_engine/include/ui_strings.h (generated enum).
"""
import hashlib
import json
import re
import struct
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(Path(__file__).resolve().parent))

from rpyc_extract import read_rpyc, cname  # noqa: E402
import ui_strings  # noqa: E402

# ---------------------------------------------------------------------------
# Opcodes (must match source_engine/include/zato_types.h)
# ---------------------------------------------------------------------------
OP_NOP = 0x00
OP_LABEL = 0x01
OP_SAY = 0x02
OP_SCENE = 0x03
OP_SHOW = 0x04
OP_HIDE = 0x05
OP_PLAY_MUSIC = 0x06
OP_STOP_MUSIC = 0x07
OP_PLAY_SOUND = 0x08
OP_STOP_SOUND = 0x09
OP_WITH_TRANS = 0x0A
OP_JUMP = 0x0B
OP_DATE_SHOW = 0x0C
OP_DATE_HIDE = 0x0D
OP_SNOW_EFFECT = 0x0E
OP_PAUSE = 0x0F
OP_WINDOW = 0x10
OP_NVL_CLEAR = 0x11
OP_NVL_SHOW = 0x12
OP_NVL_HIDE = 0x13
OP_MOVIE = 0x14
OP_END_GAME = 0xFF

# SAY flags (must match the comments in zato_types.h; 0x01/0x02 are stable)
F_SAY_EXTEND = 0x01     # append to the previous line, keep its prefix
F_SAY_CENTERED = 0x02   # centered text
F_SAY_CENTER = F_SAY_CENTERED  # legacy alias
F_SAY_NO_WAIT = 0x04    # {nw}: advance immediately after the typewriter finishes
F_SAY_NEWLINE = 0x08    # extend text started with a newline: inject \n when splicing
F_SAY_NVL = 0x10        # NVL character (who == 'n' or extend after 'n')
# SCENE / SHOW flags
F_IMG_WHITE = 1      # SCENE: white background
F_IMG_TEXT = 1       # SHOW: arg1 is a string index (text layer)
F_IMG_ANIM = 2       # SCENE/SHOW: arg1 is an animation id
F_IMG_FULL = 4       # full-screen image
F_IMG_SPRITE = 8     # character sprite
# PLAY_MUSIC flags
F_MUSIC_LOOP = 1
# WITH_TRANS flags
F_TRANS_HPUNCH = 1
# PAUSE flags
F_PAUSE_HARD = 1

# Transition types (arg0 of WITH_TRANS)
T_CUT = 0
T_DISSOLVE = 1
T_FADE = 2
T_PUNCH = 3
T_SLIDE_IN_RIGHT = 4
T_SLIDE_IN_LEFT = 5
T_SLIDE_OUT_LEFT = 6
T_SLIDE_OUT_RIGHT = 7
T_PUSH_LEFT = 8
T_HOLD = 9

# Layer kinds
KIND_FULL = 0
KIND_SPRITE = 1
KIND_SMALL = 2

SPEAKER_MAP = {
    "":         ("", ""),
    "n":        ("", ""),
    "centered": ("", ""),
    "extend":   ("", ""),
    "a":        ("[ASYA]", "[阿莎雅]"),
    "i":        ("[IRA]", "[伊拉]"),
    "m":        ("[MARINA]", "[玛丽娜]"),
    "g":        ("[VADIM]", "[瓦季姆]"),
    "t":        ("[TOSYA]", "[托西娅]"),
    "l":        ("[LEV]", "[列夫]"),
    "tc":       ("[TEACHER]", "[老师]"),
    "c":        ("[CLASSMATE A]", "[同学甲]"),
    "cb":       ("[CLASSMATE B]", "[同学乙]"),
    "cc":       ("[CLASSMATE C]", "[同学丙]"),
    "cd":       ("[CLASSMATE D]", "[同学丁]"),
    "q":        ("[???]", "[？？？]"),
    "mm":       ("[MOM]", "[妈妈]"),
    "d":        ("[DAD]", "[爸爸]"),
    "lb":       ("[LIBRARIAN]", "[图书管理员]"),
    "k":        ("[KID]", "[小孩]"),
    "w":        ("[WOMAN]", "[女人]"),
    "mc":       ("[MARINA'S CLASSMATE]", "[玛丽娜的同学]"),
    "aa":       ("[ME]", "[我]"),
    "gr":       ("[GIRL]", "[女孩]"),
    "tt":       ("[GIRL]", "[女孩]"),
    "bb":       ("[BOY]", "[男孩]"),
    "up":       ("[STUDENT A]", "[学生甲]"),
    "ud":       ("[STUDENT B]", "[学生乙]"),
}

STORY_FILES = [
    "script.rpyc", "ep1.rpyc",
    "ep2d1.rpyc", "ep2d2.rpyc", "ep2d3.rpyc", "ep2d4.rpyc",
    "ep2d5.rpyc", "ep2d6.rpyc", "ep2d7.rpyc", "ep3.rpyc",
]

CHAPTER_LABELS = ("start", "ep1", "ep2d1", "ep2d2", "ep2d3", "ep2d4", "ep2d5", "ep2d6", "ep2d7", "ep3")

SNOW_TAGS = {
    "snow1": 1, "snow2": 2,
    "snowred1": 3, "snowred2": 4,
    "snowup1": 5, "snowup2": 6, "snowup3": 7,
}

DATE_STRINGS = {
    1: ("DECEMBER 19TH", "12月19日"),
    2: ("DECEMBER 20TH", "12月20日"),
    3: ("DECEMBER 21ST", "12月21日"),
    4: ("DECEMBER 22ND", "12月22日"),
    5: ("DECEMBER 23RD", "12月23日"),
    6: ("DECEMBER 24TH", "12月24日"),
    7: ("DECEMBER 25TH", "12月25日"),
}

# Chinese translations for the on-screen `show text` overlays (keyed by English text).
OVERLAY_ZH = {
    "“Go home, Asya.”": "“回家吧，阿莎雅。”",
    "O damp black earth,\nDo not hold me so tenderly,\nDo not tear your snow-white attire,\nAnd sleep peacefully.\nI will scratch and I will beat,\nBut frost will still glimmer,\nAnd birds will still fly across the sky,\nAnd a pale dawn will still shine.":
        "潮湿的黑土啊，\n别这样轻柔地抱我，\n别扯破你雪白的衣裳。\n安睡吧。只有我\n还要抓挠，还要捶打。\n任白霜闪烁，\n任飞鸟掠过长空，\n任苍白的晨曦照下来。",
    "[JAMMED SIGNAL C]": "[信号干扰 C]",
    "[JAMMED SIGNAL C: END]": "[信号干扰 C：结束]",
    "[JAMMED SIGNAL B]": "[信号干扰 B]",
    "[JAMMED SIGNAL B: END]": "[信号干扰 B：结束]",
    "[JAMMED SIGNAL A]": "[信号干扰 A]",
    "[JAMMED SIGNAL A: END]": "[信号干扰 A：结束]",
    "Сырая чёрная земля,\nНе обнимай меня так нежно,\nНе рви наряд свой белоснежный,\nИ спи спокойно. Только я\nБуду царапаться и биться,\nА иней пусть себе искрится,\nИ пусть летят по небу птицы,\nИ светит бледная заря.":
        "潮湿的黑土啊，\n别这样轻柔地抱我，\n别扯破你雪白的衣裳。\n安睡吧。只有我\n还要抓挠，还要捶打。\n任白霜闪烁，\n任飞鸟掠过长空，\n任苍白的晨曦照下来。",
    "Чёрный день разлился кляксой\nПо паркету, по плите.\nРаззадоренная масса \nМажет руки в темноте.\n\nСпички чиркают о фосфор,\nДым ложится на ладонь.\nВыгорает запах газа\nИ в ушах трещит огонь.\n\nКак тепло, светло и мило,\nХоть на коже холодок.\nЭто добрая картина,\nХоть висит наискосок.":
        "黑日子洇成一团墨，\n漫过拼花地板，漫过砖面。\n躁动的人群\n在暗处弄脏了手。\n\n火柴擦过磷皮，\n烟落在掌心。\n煤气味烧尽了，\n耳里是火的噼啪声。\n\n多暖，多亮，多可亲，\n哪怕皮肤上一阵凉。\n真是一幅好画，\n哪怕挂得歪了。",
    "A black day splattered\nOn the parquet, on the tiles.\nThe roused mass\nSoils its hands in darkness.\n\nMatches strike at the phosphorus,\nSmoke lays in my palm.\nThe smell of gas is burning out\nAnd fire crackles in my ears.\n\nIt’s so warm, bright and sweet,\nEven as a chill runs down my skin.\nIt’s a wholesome painting,\nEven if it hangs askew.":
        "黑日子洇成一团墨，\n漫过拼花地板，漫过砖面。\n躁动的人群\n在暗处弄脏了手。\n\n火柴擦过磷皮，\n烟落在掌心。\n煤气味烧尽了，\n耳里是火的噼啪声。\n\n多暖，多亮，多可亲，\n哪怕皮肤上一阵凉。\n真是一幅好画，\n哪怕挂得歪了。",
    "STORY, ART, GAME:\nFerry (Nopanamaman)": "剧本、美术、程序：\nFerry (Nopanamaman)",
    "ROYALTY-FREE MUSIC:\nAbstraction\nKirk Osamayo\nOleg Mazur\nJulia Felix\nWELC0MEИ0": "免版税音乐：\nAbstraction\nKirk Osamayo\nOleg Mazur\nJulia Felix\nWELC0MEИ0",
    "INTRO THEME:\nOut of Love (Instrumental Version) by SCENE\n\n\nCREDITS THEME:\nGolf by Jay Varton": "片头曲：\nOut of Love (Instrumental Version) — SCENE\n\n\n片尾曲：\nGolf — Jay Varton",
    "VOICE:\nВоробушек": "配音：\nВоробушек",
    "BETA TESTING, PROOFREADING:\nAda Adorabbbit\nChives5000\nDripMC (Corrode)\nВоробушек\nSome Guy TM": "测试与校对：\nAda Adorabbbit\nChives5000\nDripMC (Corrode)\nВоробушек\nSome Guy TM",
    "SPECIAL THANKS:\nPatreon Supporters\nMom and Dad": "特别鸣谢：\nPatreon 支持者\n父母",
}

# Named textures the engine looks up directly (title art, splash, credits, snow sprites).
NAMED_TEXTURES = [
    "mm_extra1", "mm_extra2", "main_menu", "zatotitle",
    "snow1", "snow2", "redsnow1", "redsnow2", "snowpink1",
    "cglocked", "blankmini",
    "bye1", "bye2", "bye3", "bye4",
]

RE_PLAY = re.compile(r'^play\s+(music|sound)\s+"([^"]+)"(?:\s+.*)?$', re.IGNORECASE)
RE_FADE_IN = re.compile(r'fadein\s+([0-9.]+)', re.IGNORECASE)
RE_FADE = re.compile(r'fadeout\s+([0-9.]+)', re.IGNORECASE)
RE_PAUSE = re.compile(r'^pause(?:\s*\(?\s*([0-9.]+)\s*\)?)?$', re.IGNORECASE)
RE_PY_PAUSE = re.compile(r'renpy\.pause\s*\(?\s*([0-9.]+)', re.IGNORECASE)
RE_PY_MOVIE = re.compile(r"renpy\.movie_cutscene\(\s*['\"]([^'\"]+)['\"]", re.IGNORECASE)
RE_DATE = re.compile(r'date(\d+)', re.IGNORECASE)
RE_WAIT_TAG = re.compile(r'w\s*=\s*([0-9]*\.?[0-9]+)', re.IGNORECASE)
RE_CPS_TAG = re.compile(r'cps\s*=\s*([0-9]+)', re.IGNORECASE)
RE_NW_TAG = re.compile(r'\{\s*nw\s*\}', re.IGNORECASE)
RE_EXTEND_NEWLINE = re.compile(r'[ \t]*\n')
# Only these three tags survive compilation; the VM's typewriter understands
# exactly this format. Everything else from Ren'Py is presentation markup.
RE_RUNTIME_TAG = re.compile(r'\{(?:w=[0-9]+\.[0-9]+|cps=[0-9]+|/cps|/?[bi]|size=[+-]?\d+|color=#[a-fA-F0-9]{3,6}|/size|/color)\}')

# Placeholders protect Ren'Py escaped literals while tags are stripped.
_ESC_LBRACE = "\x01"
_ESC_LBRACKET = "\x02"
_ESC_PERCENT = "\x03"


def _normalize_tag_body(body: str) -> str:
    """Return a canonical runtime tag, or '' when the tag must be dropped."""
    body = body.strip()
    if re.fullmatch(r"/?[bi]|size=[+-]?\d+|color=#[a-fA-F0-9]{3,6}|/size|/color", body):
        return "{" + body + "}"
    m = RE_WAIT_TAG.fullmatch(body)
    if m:
        try:
            val = float(m.group(1))
        except ValueError:
            return ""
        if val < 0:
            return ""
        text = f"{val:.6f}".rstrip("0")
        if text.endswith("."):
            text += "0"
        return f"{{w={text}}}"
    m = RE_CPS_TAG.fullmatch(body)
    if m:
        return f"{{cps={int(m.group(1))}}}"
    if body.lower() == "/cps":
        return "{/cps}"
    return ""


def _core_normalize(s: str) -> str:
    """Unescape Ren'Py literals and keep only typewriter control tags."""
    s = s.replace("{{", _ESC_LBRACE)
    s = s.replace("[[", _ESC_LBRACKET)
    s = s.replace("%%", _ESC_PERCENT)
    out = []
    i = 0
    n = len(s)
    while i < n:
        ch = s[i]
        if ch == "{":
            end = s.find("}", i + 1)
            # Ignore malformed / nested tags, but never leak the brace itself.
            if end != -1 and "{" not in s[i + 1:end]:
                out.append(_normalize_tag_body(s[i + 1:end]))
                i = end + 1
                continue
            i += 1
            continue
        if ch == "}":
            i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out).replace(_ESC_LBRACE, "{").replace(_ESC_LBRACKET, "[").replace(_ESC_PERCENT, "%")


def normalize_renpy_text(s: str, is_extend: bool = False) -> str:
    """Clean one dialogue line for the baked .zstr table.

    Keeps timing and style tags. Drops {nw}, {fast} and malformed tags. For `extend`, drops the leading
    separator space (or the first newline, which the VM re-inserts via
    F_SAY_NEWLINE) while preserving newlines inside the text.
    """
    if not s:
        return ""
    text = _core_normalize(s)
    if is_extend:
        m = RE_EXTEND_NEWLINE.match(text)
        if m:
            text = text[m.end():]
            text = re.sub(r'^[ \t]+', '', text)
        else:
            text = text.lstrip(" \t")
        return text
    return text.strip(" \t")


def extend_starts_with_newline(s: str) -> bool:
    """True when an `extend` source begins with optional blanks + ``\\n``."""
    if not s:
        return False
    return RE_EXTEND_NEWLINE.match(_core_normalize(s)) is not None


def has_no_wait_tag(*texts: str) -> bool:
    """F_SAY_NO_WAIT is driven by the raw source, before {nw} is stripped."""
    return any(RE_NW_TAG.search(t or "") is not None for t in texts)


# ---- lightweight deterministic asset obfuscation ----------------------------
# Format: "ZOBF" | u32 little-endian raw length | raw bytes XOR keystream.
# Keystream: xorshift64* seeded with 0x9E3779B97F4A7C15 ^ len(raw) so that
# different files never share a prefix keystream. Constants MUST stay in sync
# with source_engine/include/util.h (readMaybeObfuscatedFile).
OBF_SEED = 0x9E3779B97F4A7C15
OBF_MUL = 0x2545F4914F6CDD1D
MASK64 = 0xFFFFFFFFFFFFFFFF


def obfuscate_bytes(raw: bytes) -> bytes:
    out = bytearray(b"ZOBF")
    out.extend(struct.pack("<I", len(raw)))
    s = (OBF_SEED ^ len(raw)) & MASK64
    for b in raw:
        s ^= s >> 12
        s &= MASK64
        s ^= (s << 25) & MASK64
        s &= MASK64
        s ^= s >> 27
        s &= MASK64
        k = (s * OBF_MUL) & MASK64
        out.append(b ^ (k & 0xFF))
    return bytes(out)


def write_zstr(path: Path, strings, obfuscate: bool = False) -> None:
    out = bytearray(b"ZSTR")
    out.extend(struct.pack("<I", len(strings)))
    for s in strings:
        b = s.encode("utf-8")
        out.extend(struct.pack("<I", len(b)))
        out.extend(b)
    path.write_bytes(obfuscate_bytes(bytes(out)) if obfuscate else bytes(out))


# ---------------------------------------------------------------------------
# .rpyc image / ATL animation extraction
# ---------------------------------------------------------------------------
def _walk_images(nodes, out):
    if not isinstance(nodes, (list, tuple)):
        return
    for n in nodes:
        c = cname(n)
        d = getattr(n, "__dict__", {})
        if c == "renpy.ast.Image":
            out.append(n)
        for k in ("block", "entries"):
            if k in d:
                _walk_images(d[k], out)


def _frames_from_atl(atl):
    frames = []
    loop = False
    stmts = getattr(atl, "statements", None)
    if stmts is None:
        stmts = getattr(atl, "__dict__", {}).get("statements", [])
    pending = None
    for s in stmts:
        c = cname(s)
        d = getattr(s, "__dict__", {})
        if c == "renpy.atl.RawMultipurpose":
            exprs = d.get("expressions") or []
            if exprs:
                e = exprs[0]
                pending = str(e) if isinstance(e, str) else str(getattr(e, "expr", e))
            if d.get("warper") == "pause" and d.get("duration") is not None:
                try:
                    dur = float(str(d.get("duration")))
                except Exception:
                    dur = 0.5
                if pending is not None:
                    frames.append((pending, dur))
                    pending = None
        elif c == "renpy.atl.RawRepeat":
            loop = True
        elif c == "renpy.atl.RawBlock":
            sub_frames, sub_loop = _frames_from_atl(s)
            frames.extend(sub_frames)
            loop = loop or sub_loop
    return frames, loop


def _expr_image_name(expr: str) -> str:
    """Turn `('"bye1"', None)` / `"gui/x.png"` into a bare image name."""
    s = expr.strip()
    if s.startswith("(") and s.endswith(")"):
        s = s[1:-1]
    parts = [p.strip() for p in s.split(",")]
    s = parts[0] if parts else s
    s = s.strip().strip("'\"")
    return s


def extract_image_defs(raw_dir: Path):
    """Returns (aliases: name -> first referenced image name, anims: name -> (frames, loop))."""
    aliases = {}
    anims = {}
    img_re = re.compile(r'["\']([^"\']+\.(?:png|jpg|jpeg|webp))["\']', re.IGNORECASE)

    def collect_strings(obj, depth=0, out=None):
        if out is None:
            out = []
        if depth > 10 or obj is None:
            return out
        if isinstance(obj, str):
            out.append(obj)
        elif isinstance(obj, (list, tuple, set)):
            for x in obj:
                collect_strings(x, depth + 1, out)
        elif isinstance(obj, dict):
            for v in obj.values():
                collect_strings(v, depth + 1, out)
        elif hasattr(obj, "__dict__"):
            collect_strings(obj.__dict__, depth + 1, out)
        return out

    for rpyc in sorted(raw_dir.glob("*.rpyc")):
        try:
            _, stmts = read_rpyc(rpyc)
        except Exception:
            continue
        found = []
        _walk_images(stmts, found)
        for node in found:
            d = node.__dict__
            imgname = d.get("imgname", ())
            tag = " ".join(str(x) for x in imgname).strip().lower()
            if not tag or tag in SNOW_TAGS:
                continue
            atl = d.get("atl")
            if atl is not None:
                frames, loop = _frames_from_atl(atl)
                names = [(_expr_image_name(e), dur) for e, dur in frames]
                names = [(n, dur) for n, dur in names if n]
                if names:
                    anims[tag] = (names, loop)
                    continue
            strs = collect_strings(d)
            for s in strs:
                m = img_re.search(s)
                if m:
                    aliases[tag] = Path(m.group(1)).stem.lower()
                    break
    return aliases, anims


# ---------------------------------------------------------------------------
def main() -> None:
    raw_dir = ROOT / "raw_steam_assets"
    trans_dir = ROOT / "translations"
    out_dir = ROOT / "baked_romfs"
    out_dir.mkdir(parents=True, exist_ok=True)

    ir = json.loads((raw_dir / "_script_ir.json").read_text(encoding="utf-8"))
    en_list = json.loads((trans_dir / "en.json").read_text(encoding="utf-8"))
    en_by_id = {item["id"]: item["en"] for item in en_list}
    zh_path = trans_dir / "zh_cn.json"
    zh_bytes = zh_path.read_bytes() if zh_path.exists() else b"{}"
    zh_by_id = json.loads(zh_bytes)

    track = json.loads((ROOT / "assets_native/intro_subs.json").read_text(encoding="utf-8"))
    binary = bytearray(b"ZSUB")
    end = 0
    for start, stop, en, zh in track["cues"]:
        if not end <= start < stop:
            raise ValueError("Subtitle overlap")
        end = stop
        binary += struct.pack("<II", *(round(n * 1000 / track["fps"]) for n in (start, stop)))
        for line in (en, zh):
            data = line.encode()
            binary += struct.pack("B", len(data)) + data
    if len(binary) >= 4096:
        raise ValueError("OP track exceeds budget")
    (out_dir / "intro_subs.zsub").write_bytes(binary)
    tex_index = json.loads((out_dir / "tex_index.json").read_text(encoding="utf-8"))
    tex_items = tex_index["items"]
    tex_by_tag = dict(tex_index["by_tag"])

    aliases, anim_defs = extract_image_defs(raw_dir)
    for alias, target in aliases.items():
        if alias not in tex_by_tag and target in tex_by_tag:
            tex_by_tag[alias] = tex_by_tag[target]

    # Original images.rpa only ships the "is" idle-animation frames is1..is9;
    # the ATL block in the .rpyc still references a 10th frame "is10" that was
    # never shipped (original script typo). Pin it to the last real frame so
    # the animation loop stays seamless and missing_tex_count == 0.
    MANUAL_TEX_ALIASES = {"is10": "is9"}
    for alias, target in MANUAL_TEX_ALIASES.items():
        if target in tex_by_tag:
            tex_by_tag[alias] = tex_by_tag[target]

    def tex_kind(tex_id: int) -> int:
        if tex_id == 0xFFFFFFFF or tex_id >= len(tex_items):
            return KIND_SMALL
        w, h = tex_items[tex_id]["baked_size"]
        if w >= 380:
            return KIND_FULL
        if h >= 200:
            return KIND_SPRITE
        return KIND_SMALL

    def resolve_tex(tag: str) -> int:
        t = tag.strip().strip('"').strip("'").lower()
        if t in tex_by_tag:
            return tex_by_tag[t]
        if "/" in t or t.endswith((".png", ".jpg", ".webp")):
            stem = Path(t).stem.lower()
            if stem in tex_by_tag:
                return tex_by_tag[stem]
        parts = t.split()
        if parts and parts[-1] in tex_by_tag:
            return tex_by_tag[parts[-1]]
        joined = "_".join(parts)
        if joined in tex_by_tag:
            return tex_by_tag[joined]
        for suffix in ("1", "_1", "0", "_0", "a"):
            if (t + suffix) in tex_by_tag:
                return tex_by_tag[t + suffix]
        for k, v in tex_by_tag.items():
            if k.startswith(t) and len(t) >= 3:
                return v
        return 0xFFFFFFFF

    # ---- animations -------------------------------------------------------
    anims = []            # list of dict(first, count, loop)
    anim_frames = []      # list of (tex_id, dur_ms)
    anim_by_name = {}
    missing_tex = set()
    for name, (frames, loop) in sorted(anim_defs.items()):
        fr = []
        for fname, dur in frames:
            tid = resolve_tex(fname)
            if tid == 0xFFFFFFFF:
                missing_tex.add(fname)
                continue
            fr.append((tid, max(16, int(round(dur * 1000)))))
        if not fr:
            continue
        anim_by_name[name] = len(anims)
        anims.append({"first": len(anim_frames), "count": len(fr), "loop": bool(loop)})
        anim_frames.extend(fr)

    # ---- tags -------------------------------------------------------------
    tags = []
    tag_ids = {}

    def tag_id(name: str) -> int:
        if name not in tag_ids:
            tag_ids[name] = len(tags)
            tags.append(name)
        return tag_ids[name]

    def norm_tag(image: str) -> str:
        t = image.strip().strip('"').strip("'").lower()
        if "/" in t or t.endswith((".png", ".jpg", ".webp")):
            t = Path(t).stem.lower()
        return t

    # ---- strings ----------------------------------------------------------
    speaker_keys = list(SPEAKER_MAP.keys())
    speaker_idx_map = {k: i for i, k in enumerate(speaker_keys)}
    speakers_en = [SPEAKER_MAP[k][0] for k in speaker_keys]
    speakers_zh = [SPEAKER_MAP[k][1] for k in speaker_keys]

    strings_en = []
    strings_zh = []

    def add_string(en: str, zh: str = None) -> int:
        idx = len(strings_en)
        strings_en.append(en)
        strings_zh.append(en if zh is None else zh)
        return idx

    # date strings occupy fixed indices 0..6 so DATE_SHOW can address them directly
    dialogue_zh = translated_count = 0
    date_idx = {}
    for did in range(1, 8):
        en, zh = DATE_STRINGS[did]
        date_idx[did] = add_string(en, zh)
        if zh:
            translated_count += 1

    # ---- audio manifest (needed while compiling play/stop statements) ----
    audio_files = sorted([f for f in (raw_dir / "audio").rglob("*") if f.is_file()])
    snd_by_rel = {}
    snd_manifest = []
    for idx, af in enumerate(audio_files):
        sub_rel = af.relative_to(raw_dir / "audio").as_posix()
        rel = f"audio/{sub_rel}".lower()
        snd_by_rel[rel] = idx
        wav_name = sub_rel.replace("/", "_").replace(".", "_") + ".wav"
        snd_manifest.append(f"romfs:/snd/{wav_name}")

    # ---- instructions -----------------------------------------------------
    instructions = []     # list of (op, flags, a0, a1, a2)
    label_pc = {}
    pending_jumps = []
    extend_count = 0
    no_wait_count = 0
    newline_count = 0
    missing_snd = set()
    last_speaker_idx = 0
    last_was_nvl = False
    last_side_tex = 0xFFFF
    side_portrait_count = 0
    in_splash = False

    def resolve_side_portrait(who_str: str, attrs: list) -> int:
        if who_str == "a":
            if attrs:
                cand = "side as " + " ".join(a.lower().strip() for a in attrs)
                if cand in tex_by_tag:
                    return tex_by_tag[cand]
                for a in attrs:
                    cand1 = "side as " + a.lower().strip()
                    if cand1 in tex_by_tag:
                        return tex_by_tag[cand1]
            return 0xFFFF
        return 0xFFFF

    # The Steam release ships a single video, images/intro.webm, baked as
    # movie id 0 by tools/video_baker.py. The splashscreen play is skipped
    # below. Any story movie would get a fresh id (>=1) and is reported as
    # missing until video_baker.py bakes it, so it can never collide with
    # the intro.
    movie_ids = {"intro": 0}
    missing_movies = set()
    next_movie_id = [1]

    def movie_id(path: str) -> int:
        stem = Path(path.strip().replace("\\", "/")).stem.lower()
        if stem == "intro":
            return 0
        if stem not in movie_ids:
            movie_ids[stem] = next_movie_id[0]
            next_movie_id[0] += 1
            missing_movies.add(stem)
        return movie_ids[stem]

    def emit(op, flags=0, a0=0, a1=0, a2=0):
        instructions.append((op, flags, a0, a1, a2))
        return len(instructions) - 1

    source_map = []
    for fname in STORY_FILES:
        ops = ir.get(fname, [])
        for op in ops:
            kind = op["op"]
            source_map.append((fname, op, len(instructions)))

            if kind == "label":
                name = op["name"]
                if name == "splashscreen":
                    in_splash = True
                    continue
                in_splash = False
                label_pc[name] = len(instructions)
                emit(OP_LABEL, 0, 0, 0, 0)

            elif in_splash:
                continue

            elif kind == "say":
                lid = op["id"]
                who = op.get("who", "")
                attrs = op.get("attrs") or []
                is_extend = who == "extend"
                if is_extend:
                    spk_idx = last_speaker_idx
                    flags = F_SAY_EXTEND | (F_SAY_NVL if last_was_nvl else 0)
                    extend_count += 1
                    if attrs:
                        side_tex = resolve_side_portrait("a", attrs)
                        if side_tex != 0xFFFF:
                            last_side_tex = side_tex
                    else:
                        side_tex = last_side_tex
                else:
                    spk_idx = speaker_idx_map.get(who, 0)
                    last_speaker_idx = spk_idx
                    last_was_nvl = (who == "n")
                    flags = (F_SAY_CENTERED if who == "centered" else 0) | (F_SAY_NVL if last_was_nvl else 0)
                    side_tex = resolve_side_portrait(who, attrs)
                    last_side_tex = side_tex
                if side_tex != 0xFFFF:
                    side_portrait_count += 1

                en_raw = en_by_id.get(lid, "")
                zh_raw = zh_by_id.get(lid, "") or ""

                if has_no_wait_tag(en_raw, zh_raw):
                    flags |= F_SAY_NO_WAIT
                    no_wait_count += 1
                if is_extend and (extend_starts_with_newline(en_raw) or
                                  extend_starts_with_newline(zh_raw)):
                    flags |= F_SAY_NEWLINE
                    newline_count += 1

                en_txt = normalize_renpy_text(en_raw, is_extend=is_extend)
                if zh_raw:
                    dialogue_zh += 1
                    translated_count += 1
                    zh_txt = normalize_renpy_text(zh_raw, is_extend=is_extend)
                    if not zh_txt:
                        zh_txt = en_txt
                else:
                    zh_txt = en_txt
                str_idx = add_string(en_txt, zh_txt)
                emit(OP_SAY, flags, spk_idx, str_idx, side_tex)

            elif kind == "scene":
                tag = op.get("image", "").lower().strip()
                if tag in ("black", "white", ""):
                    emit(OP_SCENE, F_IMG_WHITE if tag == "white" else 0, 0, 0xFFFFFFFF, 0xFFFFFFFF)
                    continue
                nt = norm_tag(op.get("image", ""))
                if nt in anim_by_name:
                    emit(OP_SCENE, F_IMG_ANIM | F_IMG_FULL, 0, anim_by_name[nt], tag_id(nt))
                    continue
                tid = resolve_tex(op.get("image", ""))
                if tid == 0xFFFFFFFF:
                    missing_tex.add(op.get("image", ""))
                    emit(OP_SCENE, 0, 0, 0xFFFFFFFF, 0xFFFFFFFF)
                    continue
                flags = F_IMG_FULL if tex_kind(tid) == KIND_FULL else F_IMG_SPRITE
                emit(OP_SCENE, flags, 0, tid, tag_id(nt))

            elif kind == "show":
                raw_tag = op.get("image", "").strip()
                tag = raw_tag.lower()
                if tag in SNOW_TAGS:
                    emit(OP_SNOW_EFFECT, 0, SNOW_TAGS[tag], 1, 0)
                    continue
                if tag.startswith("text "):
                    body = raw_tag[5:].strip()
                    if len(body) >= 2 and body[0] == '"' and body[-1] == '"':
                        body = body[1:-1]
                    shown = normalize_renpy_text(body.replace("\\n", "\n"))
                    zh_overlay = OVERLAY_ZH.get(re.sub(r"\{[^}]*\}", "", shown), "")
                    if zh_overlay:
                        translated_count += 1
                    else:
                        print(f"[WARN] untranslated show text: {shown!r}")
                        zh_overlay = shown
                    str_idx = add_string(shown, zh_overlay)
                    emit(OP_SHOW, F_IMG_TEXT, 0, str_idx, tag_id("text"))
                    continue
                nt = norm_tag(raw_tag)
                at_list = [a.lower() for a in op.get("at", [])]
                shake = 16 if "shaking" in at_list else 0
                pos = 0
                if "left" in at_list:
                    pos = 1
                elif "right" in at_list:
                    pos = 2
                if nt in anim_by_name:
                    emit(OP_SHOW, F_IMG_ANIM | F_IMG_FULL | shake, pos, anim_by_name[nt], tag_id(nt))
                    continue
                tid = resolve_tex(raw_tag)
                if tid == 0xFFFFFFFF:
                    missing_tex.add(raw_tag)
                    continue
                k = tex_kind(tid)
                flags = F_IMG_FULL if k == KIND_FULL else (F_IMG_SPRITE if k == KIND_SPRITE else 0)
                emit(OP_SHOW, flags | shake, pos, tid, tag_id(nt))

            elif kind == "hide":
                tag = op.get("image", "").lower().strip()
                if tag == "nvl":
                    emit(OP_NVL_HIDE)
                elif tag in SNOW_TAGS:
                    emit(OP_SNOW_EFFECT, 0, SNOW_TAGS[tag], 0, 0)
                else:
                    nt = norm_tag(op.get("image", ""))
                    emit(OP_HIDE, 0, 0, 0, tag_id(nt))

            elif kind == "with":
                expr = "".join(op.get("expr", "").lower().split())
                num = re.search(r'([0-9.]+)', expr)
                if "dissolve" in expr:
                    ms = int(float(num.group(1)) * 1000) if num else 500
                    emit(OP_WITH_TRANS, 0, T_DISSOLVE, ms, 0)
                elif "pause" in expr:
                    ms = int(float(num.group(1)) * 1000) if num else 500
                    emit(OP_WITH_TRANS, 0, T_HOLD, ms, 0)
                elif "fade" in expr:
                    emit(OP_WITH_TRANS, 0, T_FADE, 800, 0)
                elif "vpunch" in expr or "hpunch" in expr:
                    emit(OP_WITH_TRANS, F_TRANS_HPUNCH if "hpunch" in expr else 0, T_PUNCH, 250, 0)
                elif "easeinright" in expr:
                    emit(OP_WITH_TRANS, 0, T_SLIDE_IN_RIGHT, 500, 0)
                elif "easeinleft" in expr:
                    emit(OP_WITH_TRANS, 0, T_SLIDE_IN_LEFT, 500, 0)
                elif "easeoutleft" in expr:
                    emit(OP_WITH_TRANS, 0, T_SLIDE_OUT_LEFT, 500, 0)
                elif "easeoutright" in expr:
                    emit(OP_WITH_TRANS, 0, T_SLIDE_OUT_RIGHT, 500, 0)
                elif "ease" in expr:
                    emit(OP_WITH_TRANS, 0, T_PUSH_LEFT, 500, 0)
                else:
                    emit(OP_WITH_TRANS, 0, T_DISSOLVE, 500, 0)

            elif kind == "jump":
                pending_jumps.append((len(instructions), op.get("target", "")))
                emit(OP_JUMP, 0, 0, 0, 0)

            elif kind == "return":
                # IR audit: the shipped story exposes 11 labels total (the
                # splashscreen plus one top-level entry per chapter) and
                # zero renpy.ast.Call nodes (_ast_report.json node_types),
                # so there is no sub-label/call return that would prematurely
                # end the game here. A top-level Ren'Py `return` is terminal.
                emit(OP_END_GAME, 0, 0, 0, 0)

            elif kind == "user":
                txt = op.get("text", "").strip()
                low = txt.lower()
                m_play = RE_PLAY.match(txt)
                if m_play:
                    chan, apath = m_play.group(1).lower(), m_play.group(2).lower()
                    aid = snd_by_rel.get(apath, 0xFFFFFFFF)
                    if aid == 0xFFFFFFFF:
                        missing_snd.add(apath)
                    m_f = RE_FADE_IN.search(txt)
                    fade_ms = int(float(m_f.group(1)) * 1000) if m_f else 0
                    if chan == "music":
                        emit(OP_PLAY_MUSIC, F_MUSIC_LOOP, 0, aid, fade_ms)
                    else:
                        emit(OP_PLAY_SOUND, 0, 0, aid, 0)
                elif low.startswith("stop music"):
                    m_f = RE_FADE.search(txt)
                    emit(OP_STOP_MUSIC, 0, 0, int(float(m_f.group(1)) * 1000) if m_f else 0, 0)
                elif low.startswith("stop sound"):
                    m_f = RE_FADE.search(txt)
                    emit(OP_STOP_SOUND, 0, 0, int(float(m_f.group(1)) * 1000) if m_f else 0, 0)
                elif low.startswith("window hide"):
                    emit(OP_WINDOW, 0, 0, 0, 0)
                elif low.startswith("window show"):
                    emit(OP_WINDOW, 0, 1, 0, 0)
                elif low.startswith("nvl clear"):
                    emit(OP_NVL_CLEAR)
                elif low.startswith("nvl show"):
                    emit(OP_NVL_SHOW)
                elif low.startswith("nvl hide"):
                    emit(OP_NVL_HIDE)
                elif low.startswith("show screen date"):
                    m_d = RE_DATE.search(low)
                    did = int(m_d.group(1)) if m_d else 1
                    emit(OP_DATE_SHOW, 0, 0, date_idx.get(did, date_idx[1]), 0)
                elif low.startswith("hide screen date"):
                    emit(OP_DATE_HIDE)
                else:
                    m_p = RE_PAUSE.match(txt)
                    if m_p:
                        sec = float(m_p.group(1)) if m_p.group(1) else 0.5
                        emit(OP_PAUSE, 0, 0, int(sec * 1000), 0)

            elif kind == "python":
                src = op.get("source", "") or ""
                if not src:
                    continue
                m_p = RE_PY_PAUSE.search(src)
                if m_p:
                    emit(OP_PAUSE, F_PAUSE_HARD, 0, int(float(m_p.group(1)) * 1000), 0)
                    continue
                m_movie = RE_PY_MOVIE.search(src)
                if m_movie:
                    emit(OP_MOVIE, 0, 0, movie_id(m_movie.group(1)), 0)

    if "--experience" in sys.argv:
        import csv
        audit = ROOT / "dist" / "performance.csv"
        audit.parent.mkdir(exist_ok=True)
        with audit.open("w", encoding="utf-8-sig", newline="") as output:
            writer = csv.writer(output)
            writer.writerow(["chapter","line","op","who","cue","pc","instructions","normal","skip","save","video"])
            stops = [row[2] for row in source_map[1:]] + [len(instructions)]
            for (fname, node, start), stop in zip(source_map, stops):
                cue = next((node[k] for k in ("expr","image","text","source","id","name") if k in node), "")
                writer.writerow([fname, node.get("line"), node["op"], node.get("who"), str(cue)[:120],
                                 start if stop > start else "", instructions[start:stop], "未测","未测","",""])

    emit(OP_END_GAME, 0, 0, 0, 0)

    def count_illegal_tag_strings(strings) -> int:
        """Count baked strings that still contain any non-runtime {tag}."""
        bad = 0
        for s in strings:
            if "{" in RE_RUNTIME_TAG.sub("", s) or "}" in RE_RUNTIME_TAG.sub("", s):
                bad += 1
        return bad

    illegal_tags = count_illegal_tag_strings(strings_en) + count_illegal_tag_strings(strings_zh)
    if illegal_tags:
        raise SystemExit(f"[SCRIPT] FATAL: {illegal_tags} baked strings still leak Ren'Py tags/braces")

    for pc_idx, target in pending_jumps:
        tpc = label_pc.get(target, pc_idx + 1)
        op_, flags, a0, _a1, a2 = instructions[pc_idx]
        instructions[pc_idx] = (op_, flags, a0, tpc, a2)

    chapters = [(name, label_pc[name]) for name in CHAPTER_LABELS if name in label_pc]

    # ---- gallery ----------------------------------------------------------
    gallery = []
    thumb_index_path = out_dir / "thumb_index.json"
    thumb_by_tex = {}
    thumb_manifest = []
    if thumb_index_path.exists():
        tinfo = json.loads(thumb_index_path.read_text(encoding="utf-8"))
        # Index by scene texture ID so save slots and gallery use one cache.
        thumb_manifest = [""] * len(tex_items)
        for t in tinfo["thumbs"]:
            tid = t["tex_id"]
            thumb_manifest[tid] = f"romfs:/thumb/{t['name']}"
            thumb_by_tex[tid] = tid
    else:
        tinfo = {"thumbs": []}
    tex_info = bytearray()
    for item in tex_items:
        rel = item["rel_path"]
        is_gallery = rel.startswith("images/cgs/") and tex_kind(item["id"]) == KIND_FULL
        if is_gallery:
            gallery.append((item["id"], thumb_by_tex.get(item["id"], 0xFFFFFFFF)))
        actor = {"asya": "a", "marina": "m", "ira": "i", "tosya": "t",
                 "garin": "g", "lev": "l"}.get(rel.split("/")[2]) if rel.startswith("images/sprites/") else None
        tex_info += struct.pack("<BBH", tex_kind(item["id"]), int(is_gallery), ord(actor) if actor else 0)
    (out_dir / "tex_info.bin").write_bytes(b"ZTEX" + struct.pack("<I", len(tex_items)) + bytes(tex_info))

    # ---- named textures ---------------------------------------------------
    named = []
    for name in NAMED_TEXTURES:
        tid = resolve_tex(name)
        if tid != 0xFFFFFFFF:
            named.append((name, tid))

    # ---- write zbin -------------------------------------------------------
    zbin = bytearray(b"ZBIN")
    zbin += struct.pack("<IIIIIIII", 2, len(chapters), len(instructions), len(tags),
                        len(anims), len(anim_frames), len(gallery), len(named))
    for cname_s, cpc in chapters:
        nb = cname_s.encode("utf-8")
        zbin += struct.pack("<IH", cpc, len(nb))
        zbin += nb
    for t in tags:
        nb = t.encode("utf-8")
        zbin += struct.pack("<H", len(nb))
        zbin += nb
    for name, tid in named:
        nb = name.encode("utf-8")
        zbin += struct.pack("<H", len(nb))
        zbin += nb
        zbin += struct.pack("<I", tid)
    for a in anims:
        zbin += struct.pack("<IHBB", a["first"], a["count"], 1 if a["loop"] else 0, 0)
    for tid, dur in anim_frames:
        zbin += struct.pack("<IHH", tid, dur, 0)
    for tid, thumb in gallery:
        zbin += struct.pack("<II", tid, thumb)
    for op_, flags, a0, a1, a2 in instructions:
        zbin += struct.pack("<BBHII", op_, flags, a0, a1, a2)
    (out_dir / "script.zbin").write_bytes(obfuscate_bytes(bytes(zbin)))

    # ---- write string tables ---------------------------------------------
    # Player-facing assets are obfuscated; tex/snd/thumb manifests stay plain.
    write_zstr(out_dir / "strings_en.zstr", strings_en, obfuscate=True)
    write_zstr(out_dir / "strings_zh.zstr", strings_zh, obfuscate=True)
    write_zstr(out_dir / "speakers_en.zstr", speakers_en, obfuscate=True)
    write_zstr(out_dir / "speakers_zh.zstr", speakers_zh, obfuscate=True)
    write_zstr(out_dir / "ui_en.zstr", [en for _k, en, _zh in ui_strings.UI_STRINGS], obfuscate=True)
    write_zstr(out_dir / "ui_zh.zstr", [zh for _k, _en, zh in ui_strings.UI_STRINGS], obfuscate=True)
    write_zstr(out_dir / "tex_manifest.zstr", [f"romfs:/tex/{item['t3x_name']}" for item in tex_items])
    write_zstr(out_dir / "snd_manifest.zstr", snd_manifest)
    write_zstr(out_dir / "thumb_manifest.zstr", thumb_manifest)

    ui_strings.generate_header(ROOT / "source_engine" / "include" / "ui_strings.h")

    report = {
        "zh_source_sha256": hashlib.sha256(zh_bytes).hexdigest(),
        "zh_table_sha256": hashlib.sha256((out_dir / "strings_zh.zstr").read_bytes()).hexdigest(),
        "zbin_version": 2,
        "instructions": len(instructions),
        "zbin_bytes": len(zbin),
        "dialogue_lines": sum(ins[0] == OP_SAY for ins in instructions),
        "translated_zh_lines": dialogue_zh,
        "total_strings": len(strings_en),
        "translated_strings": translated_count,
        "say_extend_count": extend_count,
        "say_no_wait_count": no_wait_count,
        "say_newline_count": newline_count,
        "illegal_tag_strings": illegal_tags,
        "movies": movie_ids,
        "missing_movie_count": len(missing_movies),
        "missing_movie_sample": sorted(missing_movies),
        "chapters": chapters,
        "tags": len(tags),
        "animations": len(anims),
        "animation_frames": len(anim_frames),
        "gallery_entries": len(gallery),
        "named_textures": named,
        "textures_indexed": len(tex_items),
        "sounds_indexed": len(snd_manifest),
        "missing_tex_count": len(missing_tex),
        "missing_tex_sample": sorted(missing_tex)[:40],
        "missing_snd_count": len(missing_snd),
        "missing_snd_sample": sorted(missing_snd)[:20],
    }
    (out_dir / "_compile_report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[SCRIPT v2] {len(instructions)} ops ({len(zbin)} bytes), {len(strings_en)} strings, "
          f"{len(chapters)} chapters, {len(tags)} tags, {len(anims)} anims, {len(gallery)} gallery")
    print(f"[ASSETS] missing_tex={len(missing_tex)} missing_snd={len(missing_snd)} zh_lines={translated_count}")
    print(f"[SAY] extend={extend_count} no_wait={no_wait_count} newline={newline_count} "
          f"illegal_tag_strings={illegal_tags} missing_movies={len(missing_movies)}")
    if missing_tex:
        print("  missing tex:", sorted(missing_tex)[:20])


if __name__ == "__main__":
    main()
