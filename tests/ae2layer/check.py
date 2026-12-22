"""tests/ae2layer: check.py <out dir> <plugin log>. Per case: which picture was used, whether it stayed the same over the
frames, and how far the mapped contour lies from the fill AE drew (|alpha - 0.5| at the contour's points: about 0 when it
fits). FD2L_VERBOSE=1: every render."""
import os, re, sys
from collections import defaultdict
from pathlib import Path

out = Path(sys.argv[1]); cases = [l.split() for l in (out / "cases.txt").read_text().splitlines() if l.strip()]
runs, cur = defaultdict(list), {}
for l in (out / sys.argv[2]).read_text(encoding="utf-8", errors="replace").splitlines():
    th = l.split()[1]
    if m := re.search(r"smart render \[(\S+) (\S+)\] eff (\S+) lay (\S+)", l):
        cur[th] = {"t": round(float(m.group(2)) * 24), "eff": m.group(3), "lay": m.group(4)}; runs[m.group(1)].append(cur[th]); continue
    r = cur.get(th, {})
    if m := re.search(r"layer picture sum (\S+) (\d+x\d+) px (\S+) at (\S+) (\S+) .* ([\d.]+) ms", l): r["pic"] = m.groups()[:5]; r["get"] = float(m.group(6))
    if m := re.search(r"given picture: (.*)", l): r["given"] = m.group(1)
    if m := re.search(r"fit loops (\d+) pts (\d+) in (\d+) mean (\S+) max (\S+)", l): r["fit"] = (float(m.group(4)), float(m.group(5)))
    if " err " in l: print("ERROR LINE", l)
    if m := re.search(r" render \d.* ([\d.]+) ms", l): r["ms"] = float(m.group(1))
for name, n in cases:
    R = sorted(runs[name], key=lambda r: r["t"]); own = [r for r in R if "pic" in r]; fit = [r["fit"] for r in own if "fit" in r]
    why = {r["given"] for r in R if "given" in r}
    print(f"{name:15s} own picture {len(own):2d}/{len(R):2d}  different {len({r['pic'] for r in own})}  px {sorted({r['pic'][2] for r in own})}  fit mean {max((f[0] for f in fit), default=0):.3f} max {max((f[1] for f in fit), default=0):.3f}"
          f"  ms get {max((r['get'] for r in own), default=0):.0f} draw {max((r.get('ms', 0) for r in R), default=0):.0f}  {'; '.join(sorted(why))}")
    if os.environ.get("FD2L_VERBOSE"):
        for r in R: print("   ", r)
