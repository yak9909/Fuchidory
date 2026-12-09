"""Judges tests/ae/run_test9.ps1: <out>/cpu_0000N.tif and gpu_0000N.tif (N = 0..8), plugin_cpu.log, plugin_gpu.log.

PASS when:
- each run rendered on its path without error: at least 9 "cpu end" lines in plugin_cpu.log and 9 "gpu end" lines in
  plugin_gpu.log (fewer = AE answered from its cache, or the GPU was not used), all with err 0;
- all 9 frames of both runs were written;
- per frame, no pixel differs between CPU and GPU by more than 1% (3/255 in 8 bpc; docs/results/phase-1.md: the GPU in
  single precision, at most 1/255 seen). Pixels that differ at all are counted and printed.
- except frame 0 (KNOWN): its differences are printed, not judged. There Fuchidory is applied twice on one layer; the
  second one gets the first one's result from AE as 8 bits on the CPU (8 bpc project) but as floats on the GPU. Its
  contours then differ near 50% alpha, and the colours along the line and the halftone dots follow (2026-12-10:
  the CPU input is the GPU input rounded to 8 bits, exactly; fd_cli on the GPU's input on the CPU gives the AE GPU
  result but for 5 halftone pixels). docs/results/phase-1.md.
"""
KNOWN = {0: "stacked effects: the 2nd one's input is 8-bit on the CPU, float on the GPU"}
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


for m in ("cpu", "gpu"):
    p = out / f"plugin_{m}.log"
    log = p.read_text(encoding="utf-8", errors="replace") if p.exists() else ""
    ends = re.findall(rf"{m} end .* total ([\d.]+) ms err (\d+) abort (\d+)", log)
    other = len(re.findall(rf"{'gpu' if m == 'cpu' else 'cpu'} end ", log))
    check(len(ends) >= 9, f"{m}: {len(ends)} renders on the {m.upper()} path (other path: {other})")
    check(all(e == "0" for _, e, _ in ends), f"{m}: renders without error")
    if ends:
        ms = [float(t) for t, _, _ in ends]
        print(f"      {m}: in-plugin time per render: min {min(ms):.1f} ms, median {sorted(ms)[len(ms) // 2]:.1f} ms, max {max(ms):.1f} ms")


def load(name):
    p = out / name
    if not p.exists():
        return None
    im = Image.open(p)
    a = np.asarray(im)
    return a.astype(np.float64) / (65535.0 if a.dtype == np.uint16 else 255.0), im.mode


for n in range(9):
    c, g = load(f"cpu_{n:05d}.tif"), load(f"gpu_{n:05d}.tif")
    if c is None or g is None:
        check(False, f"frame {n}: cpu {'ok' if c else 'missing'}, gpu {'ok' if g else 'missing'}")
        continue
    (ca, mode), (ga, _) = c, g
    if ca.shape != ga.shape:
        check(False, f"frame {n}: sizes differ {ca.shape} {ga.shape}")
        continue
    d = np.abs(ca - ga).max(axis=-1) if ca.ndim == 3 else np.abs(ca - ga)
    big = int((d > 0.01).sum())
    if n in KNOWN:
        print(f"known frame {n} ({KNOWN[n]}): max diff {d.max() * 255:.2f}/255, {int((d > 0).sum())} px differ, "
              f"{big} px by more than 1% (not judged)")
        continue
    check(big == 0, f"frame {n} ({ca.shape[1]}x{ca.shape[0]} {mode}): max diff {d.max() * 255:.2f}/255, "
                    f"{int((d > 0).sum())} px differ, {big} px by more than 1%")
print("TEST9 PASS" if ok else "TEST9 FAIL")
sys.exit(0 if ok else 1)
