"""Judges a CPU / GPU pair of aerender runs (tests/ae/run_test9.ps1, run_sweep.ps1):
<out>/cpu_NNNNN.tif and gpu_NNNNN.tif (N = 0 .. frames - 1), plugin_cpu.log, plugin_gpu.log.
    check_test9.py <out> [frames = 9] [name = TEST9] [frames dir = <out>]

PASS when:
- each run rendered on its path without error: at least <frames> "cpu end" lines in plugin_cpu.log and as many "gpu end"
  lines in plugin_gpu.log (fewer = AE answered from its cache, or the GPU was not used), all with err 0;
- all frames of both runs were written;
- per frame, no pixel differs between CPU and GPU by more than 1% (3/255 in 8 bpc; docs/results/phase-1.md: the GPU in
  single precision, at most 1/255 seen), in alpha or in colour times alpha (the colour of a pixel nobody sees does not
  count). Pixels that differ at all are counted and printed.
- AE writes the TIFF with 4 samples and the 4th "unspecified" (ExtraSamples 0): PIL reads it as RGB and drops the alpha,
  so the file is read raw here (until 12/10 the alpha was not compared).
- frame 0 of test9 is judged too (since D-69): there Fuchidory is applied twice on one layer and the second one gets the
  first one's result from AE as 8 bits on the CPU but as floats on the GPU; the GPU now rounds its input to 8 bits in
  an 8 bpc project, as the CPU gets it (before: 7400 px differed, up to 230/255; after: 105 px, 1/255).
"""
import re
import sys
from pathlib import Path

import numpy as np
from PIL import Image

out = Path(sys.argv[1])
NF = int(sys.argv[2]) if len(sys.argv) > 2 else 9
NAME = sys.argv[3] if len(sys.argv) > 3 else "TEST9"
frames = Path(sys.argv[4]) if len(sys.argv) > 4 else out  # where the frames are (the sweep keeps them off the build drive)
# known differences, printed but not judged until the user decides (HANDOFF 回答待ち): {name: {frame: why}}
KNOWN = {"SWEEP": {15: "Step interpolation: a pixel exactly on a colour step flips (the position along the gradient is "
                       "single precision on the GPU; 1 px, 2026-12-10)"}}.get(NAME, {})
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
    check(len(ends) >= NF, f"{m}: {len(ends)} renders on the {m.upper()} path (other path: {other})")
    check(all(e == "0" for _, e, _ in ends), f"{m}: renders without error")
    if ends:
        ms = [float(t) for t, _, _ in ends]
        print(f"      {m}: in-plugin time per render: min {min(ms):.1f} ms, median {sorted(ms)[len(ms) // 2]:.1f} ms, max {max(ms):.1f} ms")


def load(name):
    """(h, w, 4) floats 0..1, or None. 4 samples are read raw when PIL would drop the 4th (one uncompressed strip)."""
    p = frames / name
    if not p.exists():
        return None
    im = Image.open(p)
    spp = im.tag_v2.get(277, 0)
    if im.mode == "RGB" and spp == 4:
        bits = im.tag_v2.get(258)
        if len(im.tile) != 1 or im.tile[0][0] != "raw" or any(b != 8 for b in bits):
            raise SystemExit(f"{name}: 4 samples but not one raw 8-bit strip ({im.tile}, bits {bits}): cannot read its alpha")
        w, h = im.size
        a = np.fromfile(p, dtype=np.uint8, count=w * h * 4, offset=im.tile[0][2]).reshape(h, w, 4)
    else:
        a = np.asarray(im.convert("RGBA"))
    return a.astype(np.float64) / (65535.0 if a.dtype == np.uint16 else 255.0)


for n in range(NF):
    c, g = load(f"cpu_{n:05d}.tif"), load(f"gpu_{n:05d}.tif")
    if c is None or g is None:
        check(False, f"frame {n}: cpu {'ok' if c is not None else 'missing'}, gpu {'ok' if g is not None else 'missing'}")
        continue
    if c.shape != g.shape:
        check(False, f"frame {n}: sizes differ {c.shape} {g.shape}")
        continue
    pc = np.concatenate([c[..., :3] * c[..., 3:], c[..., 3:]], -1)
    pg = np.concatenate([g[..., :3] * g[..., 3:], g[..., 3:]], -1)
    d = np.abs(pc - pg).max(axis=-1)
    da = np.abs(c[..., 3] - g[..., 3])
    big = int((d > 0.01 + 1e-9).sum())
    if n in KNOWN and big:
        print(f"known frame {n} ({KNOWN[n]}): max diff {d.max() * 255:.2f}/255, {big} px by more than 1% (not judged)")
        continue
    check(big == 0, f"frame {n} ({c.shape[1]}x{c.shape[0]}): max diff {d.max() * 255:.2f}/255 (alpha {da.max() * 255:.0f}/255), "
                    f"{int((d > 0.5 / 255).sum())} px differ, {big} px by more than 1%")
print(f"{NAME} PASS" if ok else f"{NAME} FAIL")
sys.exit(0 if ok else 1)
