"""Fuchidory2 against After Effects' own Trim Paths + Stroke (tests/ae2ref): the same contours, butt caps (refC), every frame.
   tools/.venv/Scripts/python.exe tools/fd2/compare_ae.py <alpha.f32> w h <ref dir> <out dir>
Prints, per frame range, the pixels that differ by more than 0.25 of coverage and the size of the steps (lost / gained)."""
import glob, os, subprocess, sys
import numpy as np
from PIL import Image
ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..')); CLI = os.path.join(ROOT, 'build', 'Release', 'fd2_cli.exe')
al, w, h, ref, out = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), sys.argv[4], sys.argv[5]; os.makedirs(out, exist_ok=True)
src = np.fromfile(al, np.float32).reshape(h, w)
def fd2(sets):
    t = os.path.join(out, 't.f32'); c = [CLI, '-', al, str(w), str(h), t, '--layer']
    for s in sets: c += ['--set', s]
    subprocess.run(c, check=True, capture_output=True); return np.fromfile(t, np.float32).reshape(h, w, 4)[..., 3]
res = {'size': [], 'trim': []}; prev = None
for f in range(112):
    size, end = (2 + f, 0.35) if f <= 60 else (30, (f - 61) / 50)
    a = np.array(Image.open(glob.glob(f'{ref}/C_*{f:05d}.tif')[0])).astype(float) / 255
    m = np.clip((a[..., 0] - a[..., 2]) / .6, 0, 1); d = fd2([f'size={size}', 'trim=1', f'trimEnd={end}', 'cap=butt']) * (1 - src)
    diff = np.abs(d - m) > 0.25
    k = 'size' if f <= 60 else 'trim'
    lost, gain = (0, 0) if prev is None or f == 61 else (np.maximum(prev - d, 0).sum(), np.maximum(d - prev, 0).sum())
    res[k].append((diff.sum(), lost, gain, f)); prev = d
    if f in (6, 30, 58, 80, 96, 110): Image.fromarray((np.stack([m, d, d], -1) * 255).astype('uint8')).save(f'{out}/cmp{f:03d}.png')
for k, v in res.items():
    v = np.array(v); print(k, 'differing pixels: median %d max %d (frame %d) | lost per step: median %.0f max %.0f | gained: median %.0f max %.0f (frame %d)' % (np.median(v[:, 0]), v[:, 0].max(), v[v[:, 0].argmax(), 3], np.median(v[:, 1]), v[:, 1].max(), np.median(v[:, 2]), v[:, 2].max(), v[v[:, 2].argmax(), 3]))
