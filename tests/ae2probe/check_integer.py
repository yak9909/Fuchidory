"""Where the layer's transform is a pure whole-pixel move (no rotation/scale, integer offset), the effect's comp-space
input and the layer-space image (override stage, scale 1) should be the same pixels shifted, if AE rasterizes both the
same way. Compare them pixel by pixel (no resampling). Other frames: list the transform so the whole-pixel ones show.
usage: python check_integer.py <probe.log> [<comp> ...]"""
import re
import sys
from pathlib import Path

import numpy as np

log = Path(sys.argv[1]).read_text(encoding="utf-8", errors="replace").splitlines()
want = set(sys.argv[2:])
cur, blocks = {}, []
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
    elif rest.startswith("CameraLayerToWorld"):
        b["cam"] = True   # 3D: LayerToWorld is not the comp mapping; skipped
    elif rest.startswith("image input "):
        mm = re.match(r"image input (\d+)x(\d+) .*origin=\((-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["inp"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(5))
    elif rest.startswith("image override "):
        mm = re.match(r"image override (\d+)x(\d+) .*region=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["ov"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(7))


def rgba(path, w, h):
    return np.fromfile(path, dtype=np.float32).reshape(h, w, 4).astype(np.float64)


seen = set()
for b in sorted((b for b in blocks if "ov" in b and "inp" in b and "M" in b and "cam" not in b and (not want or b.get("comp") in want)),
                key=lambda b: (b["comp"], b["frame"])):
    key = (b["comp"], b["frame"])
    if key in seen:
        continue
    seen.add(key)
    M = b["M"]
    A = np.array([[M[0], M[1]], [M[4], M[5]]])
    t = np.array([M[12], M[13]])
    whole = np.allclose(A, np.eye(2), atol=1e-9) and np.allclose(t, np.round(t), atol=1e-4)
    if not whole:
        continue
    iw, ih, ox, oy, ip = b["inp"]
    vw, vh, rl, rt, vp = b["ov"]
    ci, cv = rgba(ip, iw, ih), rgba(vp, vw, vh)
    # layer pixel (x, y) [region-relative x - rl] lands on comp pixel x + t; input pixel (i, j) is comp (i + ox, j + oy)
    tx, ty = int(round(t[0])), int(round(t[1]))
    big = np.zeros((ih, iw, 4))
    dx, dy = rl + tx - ox, rt + ty - oy   # where the override's (0,0) falls in the input buffer
    xa, ya = max(dx, 0), max(dy, 0)
    xb, yb = min(dx + vw, iw), min(dy + vh, ih)
    big[ya:yb, xa:xb] = cv[ya - dy:yb - dy, xa - dx:xb - dx]
    lost = cv[..., 3].sum() - big[..., 3].sum()
    d = np.abs(big[..., 3] - ci[..., 3])
    j, i = np.unravel_index(int(np.argmax(d)), d.shape)
    edge = (ci[..., 3] > 0.001) & (ci[..., 3] < 0.999)
    print(f"{b['comp']} f{b['frame']}: t=({t[0]:g},{t[1]:g})  alpha: input area {ci[..., 3].sum():.1f} layer {cv[..., 3].sum():.1f} "
          f"(cut off {lost:.1f})  max|d| {d.max():.4f} at comp ({i + ox},{j + oy}) input {ci[j, i, 3]:.3f} layer {big[j, i, 3]:.3f}  "
          f"edge px {edge.sum()} with |d|>0.01: {(d[edge] > 0.01).sum()}")
    # colour: is the input premultiplied (colour scales with alpha at the edge) and is the layer image the same?
    if edge.any():
        e = edge & (ci[..., 3] > 0.05)
        ri, rv = ci[..., 0][e] / ci[..., 3][e], big[..., 0][e] / np.maximum(big[..., 3][e], 1e-9)
        full = ci[..., 3] > 0.999
        print(f"    red: fully covered {ci[..., 0][full].mean():.4f}; at the edge red/alpha input {ri.min():.3f}..{ri.max():.3f} "
              f"layer {rv.min():.3f}..{rv.max():.3f}  (constant = premultiplied; red_full / alpha = straight)")
