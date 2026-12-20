"""Print decompiled functions from an ida_export.py export, by address (hex) or by a regex on the name line.
usage: python show.py <export_dir> <ea|/regex/> [...]   (a regex may match many: at most 20 are printed)"""
import re
import sys
from pathlib import Path

d = Path(sys.argv[1])
want_ea = {a.upper().removeprefix("0X") for a in sys.argv[2:] if not a.startswith("/")}
want_rx = [re.compile(a.strip("/")) for a in sys.argv[2:] if a.startswith("/")]
shown = 0
for f in sorted(d.glob("dec_*.c")):
    cur, buf = None, []
    for line in f.open(encoding="utf-8"):
        if line.startswith("//@ "):
            if cur:
                print("".join(buf))
                shown += 1
            ea = line.split()[1]
            cur = ea in want_ea or any(r.search(line) for r in want_rx)
            buf = [line] if cur else []
            if shown >= 20:
                sys.exit(0)
        elif cur:
            buf.append(line)
    if cur:
        print("".join(buf))
        shown += 1
