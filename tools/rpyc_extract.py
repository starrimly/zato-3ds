#!/usr/bin/env python3
"""Safe, dependency-free Ren'Py .rpyc AST extractor for Z.A.T.O. 3DS Native Port.

Unpickles RENPY RPC2 slot-1 ASTs using stub classes, extracts:
  - translations/en.json: ordered, ID-keyed English dialogue & UI strings
  - raw_steam_assets/_script_ir.json: structured intermediate representation of all script files
  - raw_steam_assets/_ast_report.json: summary of labels, characters, audio/image refs, screens, opcodes
"""
import argparse
import io
import json
import pickle
import struct
import zlib
from collections import Counter
from pathlib import Path


class StubBase:
    _cls_name = "Stub"

    def __init__(self, *args, **kwargs):
        if args:
            self._args = args
        if kwargs:
            self.__dict__.update(kwargs)

    def __setstate__(self, state):
        if isinstance(state, dict):
            self.__dict__.update(state)
        elif isinstance(state, tuple):
            # Ren'Py AST nodes sometimes use (None, dict) or (dict, ...)
            for item in state:
                if isinstance(item, dict):
                    self.__dict__.update(item)
            self._state_tuple = state
        else:
            self._state = state


_CLASS_CACHE: dict[tuple[str, str], type] = {}


def get_stub_class(module: str, name: str) -> type:
    key = (module, name)
    cls = _CLASS_CACHE.get(key)
    if cls is None:
        cls = type(name, (StubBase,), {"_cls_name": f"{module}.{name}"})
        _CLASS_CACHE[key] = cls
    return cls


class PyExprStub(str):
    def __new__(cls, s="", filename="", linenumber=0, py=None, hashcode=None, column=None):
        return super().__new__(cls, s)


class SafeRenpyUnpickler(pickle.Unpickler):
    def find_class(self, module: str, name: str):
        if module == "builtins" and name in ("set", "frozenset", "slice", "complex", "bytes", "bytearray", "range"):
            return getattr(__import__("builtins"), name)
        if module == "collections" and name in ("OrderedDict", "defaultdict"):
            return getattr(__import__("collections"), name)
        if module == "_codecs" and name == "encode":
            import _codecs
            return _codecs.encode
        if name == "RevertableDict":
            return dict
        if name == "RevertableList":
            return list
        if name == "RevertableSet":
            return set
        if name == "PyExpr":
            return PyExprStub
        return get_stub_class(module, name)


def read_rpyc(path: Path):
    data = path.read_bytes()
    if data.startswith(b"RENPY RPC2"):
        pos = 10
        slots = {}
        while True:
            slot, start, length = struct.unpack_from("<III", data, pos)
            pos += 12
            if slot == 0:
                break
            slots[slot] = (start, length)
        if 1 not in slots:
            raise ValueError(f"No slot 1 in {path}")
        start, length = slots[1]
        raw = zlib.decompress(data[start : start + length])
    else:
        raw = zlib.decompress(data)
    return SafeRenpyUnpickler(io.BytesIO(raw), encoding="utf-8", errors="replace").load()


def cname(obj) -> str:
    return getattr(obj, "_cls_name", type(obj).__name__)


def clean_str(val):
    if isinstance(val, bytes):
        return val.decode("utf-8", errors="replace")
    return val


def walk_stmts(stmts, file_name: str, out_ops: list, en_lines: list, stats: dict, counter: list):
    if not isinstance(stmts, (list, tuple)):
        return
    for node in stmts:
        cls = cname(node)
        stats["node_types"][cls] += 1
        d = getattr(node, "__dict__", {})
        lineno = d.get("linenumber", 0)

        if cls == "renpy.ast.Label":
            name = clean_str(d.get("name", ""))
            stats["labels"].append({"file": file_name, "line": lineno, "name": name})
            out_ops.append({"op": "label", "name": name, "file": file_name, "line": lineno})
            walk_stmts(d.get("block", []), file_name, out_ops, en_lines, stats, counter)

        elif cls == "renpy.ast.Say":
            who = clean_str(d.get("who"))
            what = clean_str(d.get("what", ""))
            attrs = [clean_str(x) for x in (d.get("attributes") or ()) if x]
            temp_attrs = [clean_str(x) for x in (d.get("temporary_attributes") or ()) if x]
            all_attrs = attrs or temp_attrs
            counter[0] += 1
            line_id = f"{Path(file_name).stem}_{counter[0]:05d}"
            if who:
                stats["speakers"][who] += 1
            en_lines.append({
                "id": line_id,
                "file": file_name,
                "line": lineno,
                "who": who or "",
                "en": what,
            })
            say_op = {
                "op": "say",
                "id": line_id,
                "who": who or "",
                "file": file_name,
                "line": lineno,
            }
            if all_attrs:
                say_op["attrs"] = all_attrs
            out_ops.append(say_op)

        elif cls in ("renpy.ast.Scene", "renpy.ast.Show", "renpy.ast.Hide"):
            imspec = d.get("imspec")
            img_name = []
            at_list = []
            layer = d.get("layer", "master")
            if isinstance(imspec, (list, tuple)) and len(imspec) >= 1:
                if isinstance(imspec[0], (list, tuple)):
                    img_name = [clean_str(x) for x in imspec[0]]
                if len(imspec) >= 4 and isinstance(imspec[3], (list, tuple)):
                    at_list = [clean_str(x) for x in imspec[3]]
                if len(imspec) >= 5 and imspec[4]:
                    layer = clean_str(imspec[4])
            tag = " ".join(img_name)
            if tag:
                stats["images_referenced"].add(tag)
            out_ops.append({
                "op": cls.split(".")[-1].lower(),
                "image": tag,
                "at": at_list,
                "layer": layer,
                "file": file_name,
                "line": lineno,
            })

        elif cls == "renpy.ast.With":
            expr = clean_str(d.get("expr"))
            paired = clean_str(d.get("paired"))
            if expr and expr != "None":
                stats["transitions"][expr] += 1
                out_ops.append({"op": "with", "expr": expr, "file": file_name, "line": lineno})

        elif cls == "renpy.ast.Jump":
            target = clean_str(d.get("target", ""))
            out_ops.append({"op": "jump", "target": target, "expr": bool(d.get("expression", False)), "file": file_name, "line": lineno})

        elif cls == "renpy.ast.Call":
            label = clean_str(d.get("label", ""))
            out_ops.append({"op": "call", "label": label, "file": file_name, "line": lineno})

        elif cls == "renpy.ast.Return":
            out_ops.append({"op": "return", "file": file_name, "line": lineno})

        elif cls == "renpy.ast.UserStatement":
            line_txt = clean_str(d.get("line", ""))
            stats["user_statements"].append({"file": file_name, "line": lineno, "text": line_txt})
            out_ops.append({"op": "user", "text": line_txt, "file": file_name, "line": lineno})

        elif cls in ("renpy.ast.Python", "renpy.ast.EarlyPython"):
            code_obj = d.get("code")
            src = clean_str(getattr(code_obj, "source", "")) if code_obj else ""
            if not src and code_obj is not None:
                st = getattr(code_obj, "_state_tuple", None)
                if isinstance(st, (list, tuple)) and len(st) > 1 and isinstance(st[1], str):
                    src = st[1]
            out_ops.append({"op": "python", "source": src[:500], "file": file_name, "line": lineno})

        elif cls == "renpy.ast.Init":
            walk_stmts(d.get("block", []), file_name, out_ops, en_lines, stats, counter)

        elif cls == "renpy.ast.If":
            entries = d.get("entries", [])
            for cond, block in entries:
                walk_stmts(block, file_name, out_ops, en_lines, stats, counter)

        elif cls == "renpy.ast.Menu":
            items = d.get("items", [])
            stats["menus"].append({"file": file_name, "line": lineno, "count": len(items)})
            for item in items:
                if isinstance(item, (list, tuple)) and len(item) >= 3 and item[2]:
                    walk_stmts(item[2], file_name, out_ops, en_lines, stats, counter)

        elif cls == "renpy.ast.While":
            walk_stmts(d.get("block", []), file_name, out_ops, en_lines, stats, counter)

        elif cls == "renpy.ast.Define":
            varname = clean_str(d.get("varname", ""))
            code_obj = d.get("code")
            src = clean_str(getattr(code_obj, "source", "")) if code_obj else ""
            stats["defines"][varname] = src[:200]

        elif cls == "renpy.ast.Screen":
            scr = d.get("screen")
            sname = clean_str(getattr(scr, "name", "")) if scr else ""
            if sname:
                stats["screens"].append({"file": file_name, "line": lineno, "name": sname})

        elif cls == "renpy.ast.Image":
            imgname = d.get("imgname", ())
            tag = " ".join(clean_str(x) for x in imgname) if isinstance(imgname, (list, tuple)) else clean_str(str(imgname))
            code_obj = d.get("code")
            src = clean_str(getattr(code_obj, "source", "")) if code_obj else ""
            stats["image_defs"][tag] = src[:200]


def main() -> None:
    root = Path(__file__).resolve().parent.parent
    raw_dir = root / "raw_steam_assets"
    trans_dir = root / "translations"
    trans_dir.mkdir(parents=True, exist_ok=True)

    rpyc_files = sorted(raw_dir.glob("*.rpyc"))
    if not rpyc_files:
        raise SystemExit(f"No .rpyc files found in {raw_dir}. Run rpa_unpack.py first.")

    # Order story files canonically first
    order = [
        "script.rpyc", "ep1.rpyc",
        "ep2d1.rpyc", "ep2d2.rpyc", "ep2d3.rpyc", "ep2d4.rpyc", "ep2d5.rpyc", "ep2d6.rpyc", "ep2d7.rpyc",
        "ep3.rpyc", "album.rpyc", "jumpepisode.rpyc", "snowblossom.rpyc", "screens.rpyc", "gui.rpyc", "options.rpyc"
    ]
    rpyc_files.sort(key=lambda p: (order.index(p.name) if p.name in order else 999, p.name))

    all_ops: dict[str, list] = {}
    en_lines: list[dict] = []
    counter = [0]
    stats = {
        "node_types": Counter(),
        "labels": [],
        "speakers": Counter(),
        "images_referenced": set(),
        "transitions": Counter(),
        "user_statements": [],
        "menus": [],
        "defines": {},
        "screens": [],
        "image_defs": {},
    }

    for rpyc in rpyc_files:
        data, stmts = read_rpyc(rpyc)
        ops = []
        walk_stmts(stmts, rpyc.name, ops, en_lines, stats, counter)
        all_ops[rpyc.name] = ops
        print(f"[RPYC] {rpyc.name:18s} -> {len(ops):5d} ops")

    # Write translations/en.json
    en_path = trans_dir / "en.json"
    en_path.write_text(json.dumps(en_lines, indent=2, ensure_ascii=False), encoding="utf-8")

    # Write translations/zh_cn.template.json (empty slots ready for translation)
    zh_tpl = {item["id"]: "" for item in en_lines}
    (trans_dir / "zh_cn.template.json").write_text(json.dumps(zh_tpl, indent=2, ensure_ascii=False), encoding="utf-8")

    # Write IR & report
    (raw_dir / "_script_ir.json").write_text(json.dumps(all_ops, ensure_ascii=False), encoding="utf-8")
    report = {
        "total_rpyc_files": len(rpyc_files),
        "total_dialogue_lines": len(en_lines),
        "node_types": dict(stats["node_types"].most_common()),
        "labels": stats["labels"],
        "speakers": dict(stats["speakers"].most_common()),
        "unique_images_referenced": len(stats["images_referenced"]),
        "transitions": dict(stats["transitions"].most_common()),
        "menus": stats["menus"],
        "user_statement_count": len(stats["user_statements"]),
        "user_statement_samples": stats["user_statements"][:40],
        "screens": stats["screens"],
        "defines_count": len(stats["defines"]),
        "defines_sample": dict(list(stats["defines"].items())[:40]),
        "image_defs_count": len(stats["image_defs"]),
    }
    (raw_dir / "_ast_report.json").write_text(json.dumps(report, indent=2, ensure_ascii=False), encoding="utf-8")

    print(f"\n[SUMMARY] {len(en_lines)} dialogue lines extracted -> {en_path}")
    print(f"[SUMMARY] {len(stats['labels'])} labels, {len(stats['speakers'])} speakers, {len(stats['menus'])} menus, {len(stats['screens'])} screens, {len(stats['user_statements'])} user_statements")


if __name__ == "__main__":
    main()
