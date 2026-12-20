"""Map logged call stacks ("[hook] stack BEE.dll+1234 ...") to function names with ida_export.py indexes.
usage: python stack.py <log> <module>=<export_dir> [...]   e.g. BEE.dll=%LOCALAPPDATA%/fd2ida/BEE_export
Image base 0x180000000 is assumed (the address in functions.tsv minus it is the offset in the module)."""
import bisect
import re
import sys
from pathlib import Path

BASE = 0x180000000
log = Path(sys.argv[1])
maps = {}
for a in sys.argv[2:]:
    mod, d = a.split("=", 1)
    starts, rows = [], []
    for line in (Path(d) / "functions.tsv").open(encoding="utf-8"):
        p = line.rstrip("\n").split("\t")
        starts.append(int(p[0], 16) - BASE)
        rows.append((int(p[1]), p[4]))
    order = sorted(range(len(starts)), key=lambda i: starts[i])
    maps[mod.lower()] = ([starts[i] for i in order], [rows[i] for i in order])
seen = set()
for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
    if "[hook] stack" not in line:
        continue
    frames = re.findall(r" (\S+)\+([0-9a-f]+)", line.split("[hook] stack", 1)[1])
    key = tuple(frames)
    if key in seen:
        continue
    seen.add(key)
    print("== stack")
    for mod, off in frames:
        off = int(off, 16)
        m = maps.get(mod.lower())
        name = ""
        if m:
            i = bisect.bisect_right(m[0], off) - 1
            if i >= 0 and off < m[0][i] + max(m[1][i][0], 1) + 0x10:
                name = f"{BASE + m[0][i]:X} {m[1][i][1][:150]} +{off - m[0][i]:x}"
        print(f"  {mod}+{off:x}  {name}")
