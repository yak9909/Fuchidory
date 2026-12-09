"""Judges tests/ae/smoke.jsx (run: pwsh tests/ae/run_jsx.ps1 -Jsx tests/ae/smoke.jsx -Name smoke -Check tests/ae/check_smoke.py).

PASS when:
- plugin.log shows Fuchidory rendered on the CPU and on the GPU, without errors (no render = AE's cache answered);
- cpu.png differs from plain.png (the effect off) around the solid: a stroke was drawn;
- gpu.png equals cpu.png within 2/255 per channel (the GPU in single precision, docs/results/phase-1.md).
"""
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

out = Path(sys.argv[1])
ok = True


def check(cond, what):
    global ok
    print(("ok    " if cond else "WRONG ") + what)
    ok = ok and cond


log = (out / "plugin.log").read_text(encoding="utf-8", errors="replace") if (out / "plugin.log").exists() else ""
cpu_end = re.findall(r"cpu end .* err (\d+) abort (\d+)", log)
gpu_end = re.findall(r"gpu end .* err (\d+) abort (\d+)", log)
check(len(cpu_end) > 0, f"CPU renders in plugin.log: {len(cpu_end)}")
check(len(gpu_end) > 0, f"GPU renders in plugin.log: {len(gpu_end)}")
check(all(e == "0" for e, _ in cpu_end + gpu_end), "renders without error")


def load(name):
    p = out / f"{name}.png"
    return np.asarray(Image.open(p).convert("RGBA")).astype(np.int16) if p.exists() else None


plain, cpu, gpu = load("plain"), load("cpu"), load("gpu")
check(plain is not None and cpu is not None and gpu is not None, "plain.png, cpu.png, gpu.png written")
if plain is not None and cpu is not None:
    changed = int((np.abs(cpu - plain).max(axis=2) > 8).sum())
    # a 16 px stroke outside a 120 x 80 solid covers about (120 + 80) * 2 * 16 = 6400 px
    check(changed > 3000, f"stroke drawn: {changed} px differ from the effect off")
if cpu is not None and gpu is not None:
    d = np.abs(cpu - gpu)
    check(int(d.max()) <= 2, f"GPU vs CPU: max {int(d.max())}, {int((d.max(axis=2) > 0).sum())} px differ")
print("SMOKE PASS" if ok else "SMOKE FAIL")
sys.exit(0 if ok else 1)
