"""Trimming through the parts the medial measure changes, old (medialMeasure=0) against new: frames of the stroke layer
(border white, fill grey) at given trim ends, side by side, and the coverage lost from one 1 % step to the next (should be 0).
Writes <out>/strip_<case>.png (top row old, bottom row new) and <out>/strips.json.
usage: python medial_strip.py <probe.log> <out dir> [--fd2cli path]"""
import argparse
import json
import re
import subprocess
import tempfile
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("out")
ap.add_argument("--fd2cli", default=str(ROOT / "build" / "Release" / "fd2_cli.exe"))
args = ap.parse_args()
out = Path(args.out)
out.mkdir(parents=True, exist_ok=True)
TMP = Path(tempfile.mkdtemp(prefix="mstrip_"))


def raster(fn, w, h, ss=4):
    yy, xx = np.mgrid[0:h * ss, 0:w * ss]
    return fn((xx + 0.5) / ss, (yy + 0.5) / ss).reshape(h, ss, w, ss).mean((1, 3)).astype(np.float32)


def text_input():
    for line in Path(args.log).read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.search(r"image input (\d+)x(\d+) .* file=(.*text_move__S__input__f010\.f32)$", line.strip())
        if m:
            w, h, f = int(m.group(1)), int(m.group(2)), m.group(3)
            a = np.fromfile(f, dtype=np.float32).reshape(h, w, 4)[..., 3]
            P = np.zeros((h + 40, w + 40), np.float32)
            P[20:20 + h, 20:20 + w] = a
            return P


def run(a, sets):
    h, w = a.shape
    a.tofile(TMP / "a.f32")
    cmd = [args.fd2cli, "-", str(TMP / "a.f32"), str(w), str(h), str(TMP / "o.f32"), "--layer"]
    for s in sets:
        cmd += ["--set", s]
    subprocess.run(cmd, check=True, capture_output=True)
    return np.fromfile(TMP / "o.f32", dtype=np.float32).reshape(h, w, 4)[..., 3]


def dumbbell(x, y):
    block = (x > 10) & (x < 230) & (y > 10) & (y < 130)
    hole = ((x - 70) ** 2 + (y - 70) ** 2 < 26 ** 2) | ((x - 170) ** 2 + (y - 70) ** 2 < 13 ** 2) | ((x > 70) & (x < 170) & (abs(y - 70) < 4))
    return block & ~hole


CASES = [
    # name, label, alpha, crop (x0, y0, x1, y1), extra settings, trim ends to show
    ("hole8", "「8」の上の穴（AE のテキスト、縁取り 16）", text_input(), (76, 22, 104, 50), ["size=16"], [0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9]),
    ("dumbbell", "太さの違う穴がつながった穴（縁取り 30）", raster(dumbbell, 240, 140), (36, 36, 196, 104), ["size=30"], [0.1, 0.2, 0.3, 0.4, 0.5, 0.6, 0.7, 0.8, 0.9]),
    ("ell", "L の内側の角（縁取り 30、角のまわり）", raster(lambda x, y: ((x > 40) & (x < 90) & (y > 30) & (y < 170)) | ((x > 40) & (x < 170) & (y > 120) & (y < 170)), 200, 200),
     (70, 60, 150, 140), ["size=30"], None),
]
meta = []
for name, label, a, (x0, y0, x1, y1), sets, shows in CASES:
    res = {}
    for mm in (0, 1):
        prev, lost, frames = None, 0.0, {}
        for k in range(0, 101):
            o = run(a, sets + ["trim=1", "trimEnd=%g" % (k / 100), "medialMeasure=%d" % mm])
            if prev is not None:
                lost += float(np.clip(prev - o, 0, None).sum())
            prev = o
            frames[k] = o
        res[mm] = (lost, frames)
    if shows is None:   # the frames where old and new differ most in the crop, spread out
        diff = [float(np.abs(res[0][1][k] - res[1][1][k])[y0:y1, x0:x1].sum()) for k in range(101)]
        ks = [k for k in np.argsort(diff)[::-1] if diff[k] > 0][:40]
        ks = sorted(ks)
        shows = [ks[int(i * (len(ks) - 1) / 8)] / 100 for i in range(9)] if len(ks) >= 9 else [k / 100 for k in ks]
    Z = 4 if (x1 - x0) > 100 else 8
    rows = []
    for mm in (0, 1):
        tiles = []
        for tv in shows:
            o = res[mm][1][int(round(tv * 100))][y0:y1, x0:x1]
            img = np.maximum(o, a[y0:y1, x0:x1] * 0.35)
            t = cv2.resize((img * 255).astype(np.uint8), None, fx=Z, fy=Z, interpolation=cv2.INTER_NEAREST)
            tiles.append(np.pad(t, ((0, 4), (0, 4)), constant_values=110))
        rows.append(np.hstack(tiles))
    cv2.imwrite(str(out / f"strip_{name}.png"), np.vstack(rows))
    meta.append({"name": name, "label": label, "trims": [int(round(t * 100)) for t in shows],
                 "lost_old": round(res[0][0], 4), "lost_new": round(res[1][0], 4)})
    print(name, "lost old %.4f new %.4f" % (res[0][0], res[1][0]), "frames", [int(round(t * 100)) for t in shows])
(out / "strips.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
