"""Does the layer-space image (override stage) mapped by LayerToWorld land on the effect's comp-space input?
For each render: input pixel centre q (comp) -> p = (q - t) . inverse(M2) (row vectors, layer px), sample the override
image's alpha there (bilinear; its pixel (0,0) is at the region's left/top), compare with the input's alpha.
usage: python check_map.py <probe.log> <comp> [<comp> ...]"""
import re
import sys
from pathlib import Path

import numpy as np

log = Path(sys.argv[1]).read_text(encoding="utf-8", errors="replace").splitlines()
want = set(sys.argv[2:])
cur = {}
blocks = []
for line in log:
    m = re.match(r"t(\d+) \[S render\] (.*)", line)
    if not m:
        continue
    th, rest = m.groups()
    if rest.startswith("in_data"):
        cur[th] = {}
        blocks.append(cur[th])
        continue
    b = cur.get(th)
    if b is None:
        continue
    if rest.startswith("comp "):
        mm = re.match(r"comp '([^']*)' .* frame=(-?\d+)", rest)
        b["comp"], b["frame"] = mm.group(1), int(mm.group(2))
    elif rest.startswith("LayerToWorld"):
        b["M"] = [float(v) for v in re.search(r"M=\[([^\]]*)\]", rest).group(1).split()]
    elif rest.startswith("image input "):
        mm = re.match(r"image input (\d+)x(\d+) .*origin=\((-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["inp"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(5))
    elif rest.startswith("image override "):
        mm = re.match(r"image override (\d+)x(\d+) .*region=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["ov"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(7))


def alpha(path, w, h):
    return np.fromfile(path, dtype=np.float32).reshape(h, w, 4)[..., 3].astype(np.float64)


def bilinear(a, x, y):
    h, w = a.shape
    x0 = np.floor(x).astype(int)
    y0 = np.floor(y).astype(int)
    fx, fy = x - x0, y - y0
    out = np.zeros_like(x)
    for dy in (0, 1):
        for dx in (0, 1):
            xi, yi = x0 + dx, y0 + dy
            ok = (xi >= 0) & (xi < w) & (yi >= 0) & (yi < h)
            wgt = (fx if dx else 1 - fx) * (fy if dy else 1 - fy)
            out[ok] += wgt[ok] * a[yi[ok], xi[ok]]
    return out


for b in sorted((b for b in blocks if b.get("comp") in want and "ov" in b and "inp" in b), key=lambda b: (b["comp"], b["frame"])):
    M = b["M"]
    A = np.array([[M[0], M[1]], [M[4], M[5]]])
    t = np.array([M[12], M[13]])
    iw, ih, ox, oy, ip = b["inp"]
    vw, vh, rl, rt, vp = b["ov"]
    ai, av = alpha(ip, iw, ih), alpha(vp, vw, vh)
    ys, xs = np.mgrid[0:ih, 0:iw]
    q = np.stack([xs + ox + 0.5, ys + oy + 0.5], -1).reshape(-1, 2)
    p = (q - t) @ np.linalg.inv(A)
    s = bilinear(av, p[:, 0] - rl - 0.5, p[:, 1] - rt - 0.5).reshape(ih, iw)
    d = np.abs(s - ai)
    print(f"{b['comp']} f{b['frame']}: input area {ai.sum():.0f} mapped {s.sum():.0f}  mean|d| {d.mean():.4f}  max|d| {d.max():.3f}  "
          f"px with |d|>0.5: {(d > 0.5).sum()}")
