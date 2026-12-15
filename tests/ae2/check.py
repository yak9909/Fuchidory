"""Judges tests/ae2 (Fuchidory2 in After Effects): check.py <out dir> <frames dir>.
- every frame was written (8 bpc: all; 16 / 32 bpc: frames 0-2), aerender and the plugin logged no error;
- trimming moves smoothly: over frames 0-47 (trim end 0 -> 100 %) the drawn area grows, over 48-71 (start 0 -> 100 %) it
  shrinks, and no step changes it by more than 20 x the mean step; over 72-95 (offset turns) no step jumps either;
- 16 / 32 bpc frames 0-2 match the 8 bpc ones within 8 / 255.
Prints PASS / FAIL lines and "FD2 PASS" / "FD2 FAIL"; exit code 1 on failure."""
import re, sys
from pathlib import Path
import numpy as np
from PIL import Image

out, frames = Path(sys.argv[1]), Path(sys.argv[2])
failed = False


def check(cond, what):
    global failed
    print(("ok    " if cond else "FAIL  ") + what)
    failed |= not cond


def load(p):
    if not p.exists():
        return None
    im = Image.open(p)
    if im.mode == "RGB" and im.tag_v2.get(277, 0) == 4:   # AE's TIFF: the 4th sample unspecified; PIL drops it
        w, h = im.size
        a = np.fromfile(p, dtype=np.uint8, count=w * h * 4, offset=im.tile[0][2]).reshape(h, w, 4)
    else:
        a = np.asarray(im.convert("RGBA"))
    return a.astype(np.float64) / 255.0


nf = int(re.search(r"frames (\d+)", (out / "jsx.log").read_text(encoding="utf-8")).group(1))
for b in (8, 16, 32):
    t = (out / f"aerender_{b}.log").read_bytes().decode("cp932", "replace")
    check(not re.search(r"aerender ERROR|Unable to receive|エラー", t), f"{b} bpc: aerender without errors")
    pl = out / f"plugin_{b}.log"
    lines = pl.read_text(encoding="utf-8", errors="replace").splitlines() if pl.exists() else []
    renders = [l for l in lines if " render " in l]
    errs = [l for l in lines if " err " in l]
    ms = [float(m.group(1)) for l in renders for m in [re.search(r" ([\d.]+) ms", l)] if m]
    check(renders and not errs, f"{b} bpc: plugin rendered {len(renders)} times, errors {len(errs)}" + (f": {errs[:2]}" if errs else ""))
    if ms:
        print(f"      {b} bpc: time per render min {min(ms):.0f} ms, median {sorted(ms)[len(ms) // 2]:.0f} ms, max {max(ms):.0f} ms")

F = {}
for i in range(nf):
    F[i] = load(frames / f"f8_{i:05d}.tif")
missing = [i for i in range(nf) if F[i] is None]
check(not missing, f"8 bpc: {nf - len(missing)} / {nf} frames" + (f" (missing {missing[:10]})" if missing else ""))
if not missing:
    area = np.array([F[i][:600, :, 3].sum() for i in range(nf)])   # the text only (rows above 600): layer 2, the star, keeps growing
    def run(a, b, grow, what):
        d = np.diff(area[a:b + 1]); mean = np.abs(d).mean()
        mono = (d >= -1).all() if grow else (d <= 1).all()
        worst = np.abs(d).max(); at = a + int(np.abs(d).argmax())
        check(mono and worst <= 20 * mean, f"{what}: area {area[a]:.0f} -> {area[b]:.0f}, step mean {mean:.1f} max {worst:.1f} (frame {at}) {'monotonic' if mono else 'NOT monotonic'}")
    run(0, 47, True, "frames 0-47 trim end 0 -> 100 %")
    run(48, 71, False, "frames 48-71 trim start 0 -> 100 %")
    # (individually, the 40 % window holds more or fewer path ends as it turns: the caps make the area go up and down)
    seg = area[72:96]; d = np.abs(np.diff(seg))
    check(d.max() <= 20 * d.mean(), f"frames 72-95 offset turns: area {seg.min():.0f} .. {seg.max():.0f}, step mean {d.mean():.0f} max {d.max():.0f}")
    bad = [i for i in range(nf) if not np.isfinite(F[i]).all()]
    check(not bad, "no NaN in any frame")
for b in (16, 32):
    diffs = []
    for i in range(3):
        g = load(frames / f"f{b}_{i:05d}.tif")
        if g is None:
            diffs.append(None); continue
        diffs.append(float(np.abs(g - F[i]).max()) if F.get(i) is not None else None)
    ok = all(d is not None and d <= 8 / 255 + 1e-9 for d in diffs)   # the text is drawn at that depth: its edge alpha differs a little, so the cuts move
    check(ok, f"{b} bpc frames 0-2 against 8 bpc: max diff " + ", ".join("missing" if d is None else f"{d * 255:.1f}/255" for d in diffs))
print("FD2 FAIL" if failed else "FD2 PASS")
sys.exit(1 if failed else 0)
