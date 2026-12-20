"""Compare the rendered TIFF frames of two ae2probe stages (did a probe stage change what AE itself renders?).
usage: python cmp_frames.py <frames dir A> <frames dir B>   (same file names; prints per file the max difference)"""
import sys
from pathlib import Path

import numpy as np
from PIL import Image


def load(p):
    im = Image.open(p)
    a = np.asarray(im)
    # AE's TIFF: 4 channels with ExtraSamples 0; PIL may give RGB only: read the raw strip if so
    if a.ndim == 3 and a.shape[2] == 3 and im.tile:
        im = Image.frombytes("RGBA", im.size, open(p, "rb").read()[im.tile[0][2]:im.tile[0][2] + im.size[0] * im.size[1] * 4])
        a = np.asarray(im)
    return a.astype(np.int32)


da, db = Path(sys.argv[1]), Path(sys.argv[2])
bad = 0
for fa in sorted(da.glob("*.tif")):
    fb = db / fa.name
    if not fb.exists():
        print(f"{fa.name}: missing in B")
        bad += 1
        continue
    a, b = load(fa), load(fb)
    if a.shape != b.shape:
        print(f"{fa.name}: shape {a.shape} vs {b.shape}")
        bad += 1
        continue
    d = np.abs(a - b)
    n = int((d.max(axis=-1) > 0).sum()) if d.ndim == 3 else int((d > 0).sum())
    if n:
        bad += 1
        print(f"{fa.name}: {n} px differ, max {int(d.max())}")
print(f"{bad} of {len(list(da.glob('*.tif')))} files differ")
