"""Summarize game-mode samples in an SD audit log or the pre-v3 excerpt."""
import re
import statistics
import sys
from pathlib import Path

path = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[1] / "docs/pre-v3-samples.csv"
text = path.read_text(encoding="utf8", errors="replace")
if path.suffix == ".csv":
    rows = re.findall(r"^([\d.]+),([\d.]+)$", text, re.M)
else:
    rows = re.findall(r"mode=2 .*?fps=([\d.]+) .*?tex_mb=([\d.]+)", text)
if not rows:
    raise SystemExit("No game-mode audit samples")
fps, mib = zip(*((float(f), float(t)) for f, t in rows))
print(f"{path.name} n={len(rows)} FPS min/median/max={min(fps)}/{statistics.median(fps)}/{max(fps)} "
      f"sampled texture cache max={max(mib):.2f} MiB")
