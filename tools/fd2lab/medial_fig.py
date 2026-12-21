"""Figures for the fd2lab page: where trimming would be measured inside parts the border fills, now and with the medial
axis (Pixar 2023, Stylizing Ribbons 3.3: width edges from each curve point, trimmed at the medial axis).

For each contour point p (normal n towards the border's side) the largest disc on that side touching p has radius
rho = min over other contour points q with (q - p).n > 0 of |q - p|^2 / (2 (q - p).n); its centre p + rho n lies on
the medial axis. Drawn: the fill (grey), the border's far edge (thin), the medial axis points (blue), the line trimming
is measured on now - the contour offset by Dc = W/2, only where it survives (rho >= Dc) (orange) - and with the
proposal - offset by min(W, rho) / 2 (green). Border outside, size W.
usage: python medial_fig.py <out dir> [--size 30]"""
import argparse
import json
import math
from pathlib import Path

import cv2
import numpy as np

ap = argparse.ArgumentParser()
ap.add_argument("out")
ap.add_argument("--size", type=float, default=30)
args = ap.parse_args()
out = Path(args.out)
out.mkdir(parents=True, exist_ok=True)
W = args.size


def circle(cx, cy, r, n=180, cw=False):
    a = np.linspace(0, 2 * math.pi, n, endpoint=False)
    if cw:
        a = -a
    return np.c_[cx + r * np.cos(a), cy + r * np.sin(a)]


def resample(poly, step=1.0):
    pts = []
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        k = max(1, int(math.ceil(np.linalg.norm(b - a) / step)))
        pts += [a + (b - a) * j / k for j in range(k)]
    return np.array(pts)


def union_mask(shape_fn, w, h, ss=4):
    yy, xx = np.mgrid[0:h * ss, 0:w * ss]
    m = shape_fn((xx + 0.5) / ss, (yy + 0.5) / ss)
    return m.reshape(h, ss, w, ss).mean((1, 3))


# shapes: (name, label, fill function, the contours to analyse as polylines, canvas)
def dumbbell():
    # a block with a dumbbell hole: two round holes of different sizes joined by a narrow channel
    def f(x, y):
        block = (x > 20) & (x < 300) & (y > 20) & (y < 180)
        hole = ((x - 95) ** 2 + (y - 100) ** 2 < 42 ** 2) | ((x - 225) ** 2 + (y - 100) ** 2 < 24 ** 2) | ((x > 95) & (x < 225) & (abs(y - 100) < 6))
        return block & ~hole
    return f


def contour_of(mask):
    m = (mask > 0.5).astype(np.uint8)
    cs, hier = cv2.findContours(m, cv2.RETR_CCOMP, cv2.CHAIN_APPROX_NONE)
    loops = []
    for i, c in enumerate(cs):
        c = c.reshape(-1, 2).astype(float) + 0.5
        if len(c) < 8:
            continue
        # smooth the pixel staircase a little so normals are meaningful
        k = 9
        cc = np.vstack([c[-k:], c, c[:k]])
        sm = np.array([cc[j:j + 2 * k + 1].mean(0) for j in range(len(c))])
        loops.append((sm, hier[0][i][3] >= 0))   # (points, is a hole)
    return loops


SHAPES = {
    "round": ("丸い穴", lambda x, y: ((x - 160) ** 2 + (y - 100) ** 2 < 75 ** 2) & ((x - 160) ** 2 + (y - 100) ** 2 >= 22 ** 2), (320, 200)),
    "dumbbell": ("太さの違う穴がつながった穴", dumbbell(), (320, 200)),
    "drop": ("しずく形の穴（先細り）", lambda x, y: ((x > 20) & (x < 300) & (y > 20) & (y < 180)) & ~((((x - 110) ** 2 + (y - 100) ** 2) < 40 ** 2) | ((x >= 110) & (x < 270) & (abs(y - 100) < 40 * (270 - x) / 160))), (320, 200)),
    "notch": ("外側の細い U の切れ込み", lambda x, y: ((x > 40) & (x < 280) & (y > 40) & (y < 170)) & ~((abs(x - 160) < 8) & (y < 130)), (320, 200)),
    "ell": ("L の角", lambda x, y: ((x > 60) & (x < 140) & (y > 30) & (y < 170)) | ((x > 60) & (x < 270) & (y > 100) & (y < 170)), (320, 200)),
    "bowl": ("おわん（緩い凹み）", lambda x, y: ((x > 40) & (x < 280) & (y > 60) & (y < 170)) & ~(((x - 160) ** 2 + (y + 120) ** 2) < 200 ** 2), (320, 200)),
}

meta = []
Z = 2
for key, (label, fn, (w, h)) in SHAPES.items():
    mask = union_mask(fn, w, h)
    loops = contour_of(mask)
    allpts = np.vstack([l for l, _ in loops])
    img = np.full((h * Z, w * Z, 3), 255, np.uint8)
    img[(cv2.resize(mask, (w * Z, h * Z)) > 0.5)] = (200, 200, 200)
    changed = 0
    total = 0
    for pts, is_hole in loops:
        n = len(pts)
        # outward normal = away from the fill: test a point a hair along each candidate normal
        t = np.roll(pts, -1, 0) - np.roll(pts, 1, 0)
        t /= np.linalg.norm(t, axis=1, keepdims=True) + 1e-12
        nrm = np.c_[t[:, 1], -t[:, 0]]
        probe = pts + nrm * 1.5
        pi = np.clip(probe.astype(int), 0, [w - 1, h - 1])
        flip = mask[pi[:, 1], pi[:, 0]] > 0.5
        nrm[flip] *= -1
        rho = np.full(n, np.inf)
        for i in range(n):
            d = allpts - pts[i]
            dn = d @ nrm[i]
            dd = (d ** 2).sum(1)
            ok = (dn > 1e-6) & (dd > 64.0)   # (not the point itself and its neighbours: their normals carry the tracing's noise)
            if ok.any():
                rho[i] = (dd[ok] / (2 * dn[ok])).min()
        dc = W / 2
        new_c = np.minimum(W, rho) / 2
        far = pts + nrm * W
        for i in range(n):
            j = (i + 1) % n
            cv2.line(img, tuple((far[i] * Z).astype(int)), tuple((far[j] * Z).astype(int)), (170, 170, 170), 1, cv2.LINE_AA)
        for i in range(n):
            if np.isfinite(rho[i]) and rho[i] < 400:
                m = pts[i] + nrm[i] * rho[i]
                cv2.circle(img, tuple((m * Z).astype(int)), 1, (200, 90, 20), -1, cv2.LINE_AA)
        for i in range(n):
            j = (i + 1) % n
            if rho[i] >= dc and rho[j] >= dc:   # now: the constant offset, where it survives
                a, b = pts[i] + nrm[i] * dc, pts[j] + nrm[j] * dc
                cv2.line(img, tuple((a * Z).astype(int)), tuple((b * Z).astype(int)), (0, 150, 255), 3, cv2.LINE_AA)
            a, b = pts[i] + nrm[i] * new_c[i], pts[j] + nrm[j] * new_c[j]
            cv2.line(img, tuple((a * Z).astype(int)), tuple((b * Z).astype(int)), (40, 160, 40), 1, cv2.LINE_AA)
        total += n
        changed += int((rho < W).sum())
    cv2.imwrite(str(out / f"{key}.png"), img)
    meta.append({"name": key, "label": label, "w": w * Z, "h": h * Z, "changed": round(changed / max(total, 1), 3)})
    print(key, "contour points changed:", changed, "of", total)
(out / "figs.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
