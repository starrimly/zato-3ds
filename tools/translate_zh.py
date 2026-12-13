#!/usr/bin/env python3
"""Resumable batch translation & QA pipeline for Z.A.T.O. 3DS (translations/zh_cn.json).

Features:
- --status: Show exact translation coverage overall & per chapter.
- --validate: Check JSON syntax, empty/missing keys, and broken quotes/tags.
- --export-chunks N: Export untranslated lines into N-line chunks in translations/chunks/ for manual/external translation.
- --import-chunks: Merge translated chunks from translations/chunks/ back into translations/zh_cn.json.
- --auto-translate: Resumable OpenAI-compatible API batch translator with built-in Z.A.T.O. Soviet/character glossary.
"""
import argparse
import json
import os
import re
import time
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TRANS_DIR = ROOT / "translations"
EN_PATH = TRANS_DIR / "en.json"
ZH_PATH = TRANS_DIR / "zh_cn.json"
CHUNKS_DIR = TRANS_DIR / "chunks"

GLOSSARY = {
    "Z.A.T.O.": "Z.A.T.O.（保密行政区）",
    "Vorkuta-5": "沃尔库塔-5",
    "Asya": "阿莎雅",
    "Grachevskaya": "格拉切夫斯卡娅",
    "Grachevsky": "格拉切夫斯基",
    "Garin": "加林",
    "Ira": "伊拉",
    "Marina": "玛丽娜",
    "Vadim": "瓦季姆",
    "Tosya": "托西娅",
    "Lev": "列夫",
}

SYSTEM_PROMPT = (
    "You are a literary Chinese localization translator for the indie visual novel "
    "'Z.A.T.O. // I Love the World and Everything In It' (1980s Soviet closed-city mystery). "
    "Translate each English line into natural, evocative Simplified Chinese matching the speaker's tone. "
    "Mandatory glossary: " + ", ".join(f"{k}={v}" for k, v in GLOSSARY.items()) + ". "
    "Preserve line breaks and punctuation feel. Return ONLY a valid JSON object mapping each exact line id to its Simplified Chinese translation."
)


def load_en() -> list[dict]:
    return json.loads(EN_PATH.read_text(encoding="utf-8"))


def load_zh() -> dict[str, str]:
    if ZH_PATH.exists():
        return json.loads(ZH_PATH.read_text(encoding="utf-8"))
    return {}


def save_zh(data: dict[str, str]) -> None:
    """Atomically write UTF-8 JSON so a failed run cannot truncate the file."""
    tmp = ZH_PATH.with_name(ZH_PATH.name + ".tmp")
    try:
        with tmp.open("w", encoding="utf-8", newline="\n") as f:
            json.dump(data, f, indent=2, ensure_ascii=False)
            f.write("\n")
        os.replace(tmp, ZH_PATH)
    finally:
        if tmp.exists():
            try:
                tmp.unlink()
            except OSError:
                pass


# --- Ren'Py text-tag sanitising -------------------------------------------
# Only tags actually used by the source script / engine are legal.  Anything
# else (e.g. hallucinated {g}/{/g}) is removed before it reaches the compiler.
EXPECTED_ENTRIES = 11951
LEGAL_OPEN_TAGS = {"w", "cps", "nw", "i", "b", "size", "color", "fast", "p"}
CLOSEABLE_TAGS = {"cps", "i", "b", "size", "color"}
VALUELESS_TAGS = {"i", "b", "nw", "fast"}
TAG_RE = re.compile(r"^(/)?([a-z]+)(?:=([^\s{}]+))?$")
UNCLOSED_TAG_RE = re.compile(r"/?[a-z]+(?:=[^\s{}]*)?")


def _parse_tag(inner: str):
    """Return (base_name, is_closing) for a legal tag, otherwise None."""
    if not inner or any(ch.isspace() for ch in inner):
        return None
    m = TAG_RE.fullmatch(inner)
    if not m:
        return None
    slash, name, value = m.groups()
    if slash:
        if name not in CLOSEABLE_TAGS or value is not None:
            return None
        return name, True
    if name not in LEGAL_OPEN_TAGS:
        return None
    if value is not None and name in VALUELESS_TAGS:
        return None
    return name, False


def scan_text(text: str):
    """Remove unknown/malformed tags and isolated closing tags.

    Returns (cleaned, unknown_tags, unbalanced_braces, orphan_closers).
    Unmatched opening tags are deliberately preserved: the source script uses
    tags that legitimately close in a later dialogue entry.
    """
    out = []
    unknown = []
    orphan = []
    unbalanced = 0
    open_counts = Counter()
    i = 0
    n = len(text)
    while i < n:
        ch = text[i]
        if ch == "{":
            if i + 1 < n and text[i + 1] == "{":
                out.append("{{")
                i += 2
                continue
            close = text.find("}", i + 1)
            nested = text.find("{", i + 1)
            if close < 0 or (nested >= 0 and nested < close):
                unbalanced += 1
                i += 1
                m = UNCLOSED_TAG_RE.match(text, i)
                if m:
                    i = m.end()
                continue
            raw = text[i:close + 1]
            parsed = _parse_tag(text[i + 1:close])
            if parsed is None:
                unknown.append(raw)
                i = close + 1
                continue
            name, is_closing = parsed
            if is_closing:
                if open_counts[name] > 0:
                    open_counts[name] -= 1
                    out.append(raw)
                else:
                    orphan.append(raw)
                i = close + 1
                continue
            if name in CLOSEABLE_TAGS:
                open_counts[name] += 1
            out.append(raw)
            i = close + 1
            continue
        if ch == "}":
            if i + 1 < n and text[i + 1] == "}":
                out.append("}}")
                i += 2
                continue
            unbalanced += 1
            i += 1
            continue
        out.append(ch)
        i += 1
    return "".join(out), unknown, unbalanced, orphan


def sync_nw(zh_text: str, en_text: str) -> str:
    """Make the Chinese {nw} presence match the English source line."""
    en_has_nw = "{nw}" in en_text
    zh_has_nw = "{nw}" in zh_text
    if en_has_nw and not zh_has_nw:
        return zh_text + "{nw}"
    if not en_has_nw and zh_has_nw:
        return zh_text.replace("{nw}", "")
    return zh_text


def cmd_status() -> None:
    en = load_en()
    zh = load_zh()
    total = len(en)
    done = sum(1 for item in en if zh.get(item["id"], "").strip())
    by_file_tot = Counter(item["file"] for item in en)
    by_file_done = Counter(item["file"] for item in en if zh.get(item["id"], "").strip())
    print(f"[ZH STATUS] {done}/{total} ({done * 100.0 / max(1, total):.2f}%) translated")
    for fn, tot in by_file_tot.items():
        d = by_file_done.get(fn, 0)
        print(f"  {fn:14s}: {d:5d}/{tot:5d} ({d * 100.0 / tot:5.1f}%)")


def cmd_fix_tags() -> None:
    """Programmatically clean every zh_cn.json value against its English source."""
    en = load_en()
    zh = load_zh()
    en_by_id = {item["id"]: item for item in en}
    missing = sorted(set(en_by_id) - set(zh))
    if missing:
        print(f"[ZH FIX] ERROR: {len(missing)} English ids are missing from zh_cn.json; refusing to invent translations.")
        for key in missing[:20]:
            print(f"  MISSING {key}")
        raise SystemExit(1)

    cleaned_zh = {}
    changed = 0
    unknown_count = 0
    unbalanced_count = 0
    orphan_count = 0
    nw_added = 0
    nw_removed = 0
    for key, value in zh.items():
        if not isinstance(value, str):
            cleaned_zh[key] = value
            continue
        item = en_by_id.get(key)
        if item is None:
            # Keep unknown extra keys rather than silently dropping a translation.
            cleaned_zh[key] = value
            continue
        cleaned, unknown, unbalanced, orphan = scan_text(value)
        had_nw_after_scan = "{nw}" in cleaned
        cleaned = sync_nw(cleaned, item["en"])
        if "{nw}" in cleaned and not had_nw_after_scan:
            nw_added += 1
        if "{nw}" not in cleaned and had_nw_after_scan:
            nw_removed += 1
        unknown_count += len(unknown)
        unbalanced_count += unbalanced
        orphan_count += len(orphan)
        if cleaned != value:
            changed += 1
        cleaned_zh[key] = cleaned

    save_zh(cleaned_zh)
    extra = len(set(zh) - set(en_by_id))
    print(
        f"[ZH FIX] entries={len(cleaned_zh)}/{len(en)} changed={changed} "
        f"unknown_tags_removed={unknown_count} "
        f"unbalanced_braces_removed={unbalanced_count} "
        f"orphan_closers_removed={orphan_count} "
        f"nw_added={nw_added} nw_removed={nw_removed} extra_keys={extra}"
    )


# Check complete source names too, so an unknown transliteration cannot slip
# through a list of known spelling errors. Do not expand interrupted names.
NAME_RE = re.compile(r"\b(?:" + "|".join(re.escape(n) for n in GLOSSARY if n != "Z.A.T.O.") + r")\b", re.I)
NAME_ZH = {name.lower(): zh for name, zh in GLOSSARY.items()}


def language_errors(key, value, source=""):
    plain = re.sub(r"\{[^}]*\}", "", value)
    if (any(NAME_ZH[m.group().lower()] not in plain for m in NAME_RE.finditer(source)) or
            re.search("阿西娅|阿莎(?!雅)|阿夏|格拉[乔契]夫|格拉切夫斯卡雅|加琳|瓦迪姆|艾拉|玛琳娜|马丽娜|托莎|沃库塔", plain)):
        yield "names"
    if re.search("派出所|玛丽arna", plain):
        yield "typo"
    if re.search("[A-Za-z]", plain.replace("维生素D", "").replace("X光", "")):
        yield "latin"
    if key in {"ep3_11913", "ep3_11914", "ep3_11915"} and re.fullmatch(r"[. -]+", plain):
        plain = ""  # Morse signal
    if re.search(r"""[.!?:;"'%,()\[\]*-]""", plain.replace("沃尔库塔-5", "")):
        yield "punctuation"
    stack = []
    for tag in re.findall(r"\{([^}]+)\}", value):
        name = tag.lstrip("/").split("=")[0]
        if name not in {"size", "i", "b", "color"}:
            continue
        if tag.startswith("/"):
            if not stack or stack.pop() != name:
                yield "rich_text"
                return
        else:
            if not re.fullmatch(r"i|b|size=[+-]?\d+|color=#[a-fA-F0-9]{3}(?:[a-fA-F0-9]{3})?", tag):
                yield "rich_text"
            stack.append(name)
    if stack:
        yield "rich_text"


def cmd_validate() -> None:
    en = load_en()
    zh = load_zh()
    en_by_id = {item["id"]: item for item in en}
    en_ids = set(en_by_id)
    zh_ids = set(zh)
    missing = sorted(en_ids - zh_ids)
    extra = sorted(zh_ids - en_ids)
    empty = sorted(
        key for key in (en_ids & zh_ids)
        if not isinstance(zh.get(key), str) or not zh[key].strip()
    )

    unknown_all = []
    unbalanced_all = []
    orphan_all = []
    malformed = []
    nw_mismatch = []
    for key in sorted(en_ids & zh_ids):
        value = zh.get(key)
        if not isinstance(value, str):
            continue
        cleaned, unknown, unbalanced, orphan = scan_text(value)
        if unknown:
            unknown_all.append((key, value, unknown))
        if unbalanced:
            unbalanced_all.append((key, value, unbalanced))
        if orphan:
            orphan_all.append((key, value, orphan))
        if cleaned != value and not (unknown or unbalanced or orphan):
            malformed.append((key, value))
        if ("{nw}" in value) != ("{nw}" in en_by_id[key]["en"]):
            nw_mismatch.append((key, value))

    errors = [(k, reason) for k, v in zh.items() if isinstance(v, str)
              for reason in language_errors(k, v, en_by_id.get(k, {}).get("en", ""))]
    for k, reason in errors[:30]:
        print(k, reason, zh[k])
    print("[ZH CHECK]", {name: sum(r == name for _, r in errors)
                         for name in ("typo", "latin", "names", "punctuation", "rich_text")})
    en_count_bad = len(en) != EXPECTED_ENTRIES
    zh_count_bad = len(zh) != EXPECTED_ENTRIES
    failed = any([
        errors, en_count_bad, zh_count_bad, missing, extra, empty,
        unknown_all, unbalanced_all, orphan_all, malformed, nw_mismatch,
    ])
    print(
        f"[ZH VALIDATE] entries={len(zh)}/{EXPECTED_ENTRIES} "
        f"missing={len(missing)} extra={len(extra)} empty={len(empty)} "
        f"unknown_tags={len(unknown_all)} unbalanced_braces={len(unbalanced_all)} "
        f"orphan_closers={len(orphan_all)} malformed={len(malformed)} "
        f"nw_mismatch={len(nw_mismatch)}"
    )
    if en_count_bad:
        print(f"  ERROR: en.json has {len(en)} entries, expected {EXPECTED_ENTRIES}")
    if zh_count_bad:
        print(f"  ERROR: zh_cn.json has {len(zh)} entries, expected {EXPECTED_ENTRIES}")
    for key in missing:
        print(f"  MISSING {key}")
    for key in extra:
        print(f"  EXTRA {key}: {zh.get(key)!r}")
    for key in empty:
        print(f"  EMPTY {key}: {zh.get(key)!r}")
    for key, value, tags in unknown_all:
        print(f"  UNKNOWN_TAG {key}: {tags} :: {value}")
    for key, value, count in unbalanced_all:
        print(f"  UNBALANCED_BRACES {key}: {count} :: {value}")
    for key, value, tags in orphan_all:
        print(f"  ORPHAN_CLOSER {key}: {tags} :: {value}")
    for key, value in malformed:
        print(f"  MALFORMED {key}: {value}")
    for key, value in nw_mismatch:
        print(f"  NW_MISMATCH {key}: {value}")
    if failed:
        raise SystemExit(1)


def cmd_export_chunks(chunk_size: int) -> None:
    en = load_en()
    zh = load_zh()
    todo = [item for item in en if not zh.get(item["id"], "").strip()]
    CHUNKS_DIR.mkdir(parents=True, exist_ok=True)
    for i in range(0, len(todo), chunk_size):
        chunk = todo[i : i + chunk_size]
        p = CHUNKS_DIR / f"chunk_{i // chunk_size + 1:03d}.json"
        payload = [{"id": x["id"], "who": x["who"], "en": x["en"], "zh": ""} for x in chunk]
        p.write_text(json.dumps(payload, indent=2, ensure_ascii=False), encoding="utf-8")
    print(f"[EXPORT] Exported {len(todo)} untranslated lines into {(len(todo) + chunk_size - 1) // chunk_size} chunks in {CHUNKS_DIR}")


def cmd_import_chunks() -> None:
    zh = load_zh()
    added = 0
    if not CHUNKS_DIR.is_dir():
        print("[IMPORT] No chunks directory found.")
        return
    for p in sorted(CHUNKS_DIR.glob("*.json")):
        data = json.loads(p.read_text(encoding="utf-8"))
        if isinstance(data, list):
            for row in data:
                if row.get("zh", "").strip():
                    zh[row["id"]] = row["zh"].strip()
                    added += 1
        elif isinstance(data, dict):
            for k, v in data.items():
                if isinstance(v, str) and v.strip():
                    zh[k] = v.strip()
                    added += 1
    save_zh(zh)
    print(f"[IMPORT] Merged {added} translated entries into {ZH_PATH}")


def cmd_auto_translate(api_base: str, api_key: str, model: str, batch_size: int, limit: int) -> None:
    import requests

    if not api_key:
        raise SystemExit("Missing API key. Set OPENAI_API_KEY env var or pass --api-key.")
    en = load_en()
    zh = load_zh()
    todo = [item for item in en if not zh.get(item["id"], "").strip()]
    if limit > 0:
        todo = todo[:limit]
    print(f"[AUTO-TL] {len(todo)} lines queued (batch={batch_size}, model={model})")

    url = api_base.rstrip("/") + "/chat/completions"
    headers = {"Authorization": f"Bearer {api_key}", "Content-Type": "application/json"}

    done_now = 0
    for i in range(0, len(todo), batch_size):
        batch = todo[i : i + batch_size]
        user_payload = {x["id"]: (f"[{x['who']}] {x['en']}" if x["who"] else x["en"]) for x in batch}
        body = {
            "model": model,
            "temperature": 0.3,
            "response_format": {"type": "json_object"},
            "messages": [
                {"role": "system", "content": SYSTEM_PROMPT},
                {"role": "user", "content": json.dumps(user_payload, ensure_ascii=False)},
            ],
        }
        for attempt in range(3):
            try:
                r = requests.post(url, headers=headers, json=body, timeout=90)
                r.raise_for_status()
                content = r.json()["choices"][0]["message"]["content"]
                parsed = json.loads(content)
                for x in batch:
                    val = parsed.get(x["id"], "")
                    if isinstance(val, str) and val.strip():
                        zh[x["id"]] = val.strip()
                        done_now += 1
                save_zh(zh)
                print(f"  batch {i // batch_size + 1}: +{len(batch)} saved (total new={done_now})")
                break
            except Exception as e:
                print(f"  [WARN] attempt {attempt + 1} failed: {e}")
                time.sleep(2 ** (attempt + 1))


def main() -> None:
    p = argparse.ArgumentParser(description="Z.A.T.O. 3DS Chinese translation pipeline.")
    p.add_argument("--status", action="store_true")
    p.add_argument("--fix-tags", action="store_true")
    p.add_argument("--validate", action="store_true")
    p.add_argument("--export-chunks", type=int, default=0, metavar="N")
    p.add_argument("--import-chunks", action="store_true")
    p.add_argument("--auto-translate", action="store_true")
    p.add_argument("--api-base", default=os.environ.get("OPENAI_BASE_URL", "https://api.openai.com/v1"))
    p.add_argument("--api-key", default=os.environ.get("OPENAI_API_KEY", ""))
    p.add_argument("--model", default=os.environ.get("ZATO_TL_MODEL", "gpt-4o-mini"))
    p.add_argument("--batch-size", type=int, default=40)
    p.add_argument("--limit", type=int, default=0)
    args = p.parse_args()

    if args.status:
        cmd_status()
    if args.fix_tags:
        cmd_fix_tags()
    if args.validate:
        cmd_validate()
    if args.export_chunks > 0:
        cmd_export_chunks(args.export_chunks)
    if args.import_chunks:
        cmd_import_chunks()
    if args.auto_translate:
        cmd_auto_translate(args.api_base, args.api_key, args.model, args.batch_size, args.limit)
    if not any([args.status, args.fix_tags, args.validate, args.export_chunks, args.import_chunks, args.auto_translate]):
        cmd_status()


if __name__ == "__main__":
    main()
