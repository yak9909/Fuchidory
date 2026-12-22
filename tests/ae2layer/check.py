"""tests/ae2layer: check.py <out dir> <plugin log>. Per case (the log's renders in the render order, MFR off): which picture
was used, whether it stayed the same over the frames, and how far the mapped contour lies from the fill AE drew
(|alpha - 0.5| at the contour's points: about 0 when it fits)."""
import re, sys
from pathlib import Path

out = Path(sys.argv[1]); cases = [l.split() for l in (out / "cases.txt").read_text().splitlines() if l.strip()]
runs, cur = [], {}
for l in (out / sys.argv[2]).read_text(encoding="utf-8", errors="replace").splitlines():
    if m := re.search(r"layer picture sum (\S+) (\d+x\d+) px (\S+) at (\S+) (\S+)", l): cur["pic"] = m.groups()
    if m := re.search(r"given picture: (.*)", l): cur["given"] = m.group(1)
    if m := re.search(r"fit loops (\d+) pts (\d+) in (\d+) mean (\S+) max (\S+)", l): cur["fit"] = (float(m.group(4)), float(m.group(5)))
    if " err " in l: print("ERROR LINE", l)
    if m := re.search(r" render .* ([\d.]+) ms", l): cur["ms"] = float(m.group(1)); runs.append(cur); cur = {}
print(f"{len(runs)} renders, {sum(int(n) for _, n in cases)} frames")
i = 0
for name, n in cases:
    k = int(n) * (2 if name == "shape_twice" else 1); R = runs[i:i + k]; i += k
    pics = {r["pic"] for r in R if "pic" in r}; fit = [r["fit"] for r in R if "fit" in r]; why = {r["given"] for r in R if "given" in r and "pic" not in r}
    print(f"{name:15s} own picture {sum('pic' in r for r in R):2d}/{len(R)}  different {len(pics)}  px {sorted({p[2] for p in pics})}  fit mean {max((f[0] for f in fit), default=0):.3f} max {max((f[1] for f in fit), default=0):.3f}  {'; '.join(sorted(why))}")
