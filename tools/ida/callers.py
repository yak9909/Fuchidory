"""Who calls a function, from an ida_export.py index (calls.tsv + functions.tsv). No IDA needed.
usage: python callers.py <export_dir> <ea hex> [<ea hex> ...]   (prints caller ea, size, demangled name)"""
import sys
from pathlib import Path

d = Path(sys.argv[1])
names = {}
for line in (d / "functions.tsv").open(encoding="utf-8"):
    p = line.rstrip("\n").split("\t")
    names[p[0]] = (p[1], p[4])
rev = {}
for line in (d / "calls.tsv").open(encoding="utf-8"):
    caller, callees = line.rstrip("\n").split("\t")
    for c in callees.split():
        rev.setdefault(c, []).append(caller)
for t in sys.argv[2:]:
    t = t.upper().removeprefix("0X")
    print(f"== {t} {names.get(t, ('?', '?'))[1][:160]}")
    for c in rev.get(t, []):
        sz, n = names.get(c, ("?", "?"))
        print(f"  {c} {sz:>6} {n[:200]}")
