"""Compare host layout captures and verify --experience source map. No device claims."""
import ast
import csv
from collections import Counter, defaultdict
from pathlib import Path

DIST = Path(__file__).resolve().parents[1] / "dist"


def rows(name):
    with (DIST / name).open(encoding="utf-8-sig", newline="") as stream:
        yield from csv.DictReader(stream)


def audit():
    counts = defaultdict(Counter)
    types = {"dissolve": 1, "fade": 2, "vpunch": 3, "hpunch": 3, "easeinright": 4,
             "easeinleft": 5, "easeoutleft": 6, "easeoutright": 7, "ease": 8, "pause": 9}
    for row in rows("performance.csv"):
        c = counts[row["chapter"]]
        c["centered"] += row["who"] == "centered"
        c["overlay"] += row["op"] == "show" and row["cue"].startswith("text ")
        if row["op"] != "with":
            continue
        c["with"] += 1
        expr = "".join(row["cue"].lower().split())
        name, _, seconds = expr.partition("(")
        ms = int(float(seconds.rstrip(")")) * 1000) if seconds else {2: 800, 3: 250}.get(types[name], 500)
        if not row["pc"] and row["chapter"] == "script.rpyc" and name == "pause":
            c["splash"] += 1
            continue
        expected = [(10, int(name == "hpunch"), types[name], ms, 0)]
        if ast.literal_eval(row["instructions"]) != expected:
            raise ValueError(row)
    totals = sum(counts.values(), Counter())
    if len(counts) != 10 or totals != Counter({"with": 1397, "centered": 26, "overlay": 17, "splash": 2}):
        raise ValueError(totals)
    print(totals)


def capture(name):
    table = defaultdict(dict)
    for row in rows(name):
        key = tuple(int(row[k]) for k in ("dock", "px", "language"))
        table[key][int(row["pc"])] = tuple(int(row[k]) for k in ("pages", "last_lines", "overflow", "orphan"))
    return table


def summarize(table, common):
    m = [table[i] for i in common]
    return (sum(p > 1 for p, *_ in m), sum(p - 1 for p, *_ in m),
            sum(p > 1 and last == 1 for p, last, *_ in m), sum(r[2] for r in m), sum(r[3] for r in m))


if __name__ == "__main__":
    audit()
    old, new = capture("layout-before.csv"), capture("layout.csv")
    if old.keys() != new.keys() or len(new) != 12:
        raise ValueError("Incomplete matrix")
    with (DIST / "layout-diff.csv").open("w", encoding="utf-8-sig", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["屏幕", "字号", "语言", "共同PC", "仅基线", "仅候选"] +
                        [stage + metric for stage in ("原", "新") for metric in
                         ("多页句", "额外页", "末页单行", "超宽行", "末行单字")])
        for key in sorted(new):
            dock, px, lang = key
            a, b = old[key], new[key]
            common = a.keys() & b.keys()
            if not common or any(r[2] or r[3] for r in b.values()):
                raise ValueError(key)
            writer.writerow(["下屏" if dock else "上屏", px, ("英文", "双语", "中文")[lang],
                             len(common), len(a)-len(common), len(b)-len(common),
                             *summarize(a, common), *summarize(b, common)])
