"""Reads build/test/ae2probe_<stage>/probe.log and the images FD2Probe wrote; prints, per comp and frame (render calls):
the input image size and origin, the alpha area / centroid / principal-axis angle, the layer-to-world matrix, the camera.
Usage: python analyze.py <probe.log> [what=input]"""
import math
import re
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np

log = Path(sys.argv[1])
what = sys.argv[2] if len(sys.argv) > 2 else "input"
blocks = []  # one per (thread, call): dict of facts
cur = {}
for line in log.read_text(encoding="utf-8", errors="replace").splitlines():
    m = re.match(r"t(\d+) \[(\w) (\w+)\] (.*)", line)
    if not m:
        continue
    th, tag, where, rest = m.groups()
    key = (th, tag)
    if rest.startswith("in_data"):
        cur[key] = {"tag": tag, "where": where, "in_data": rest}
        blocks.append(cur[key])
        continue
    b = cur.get(key)
    if b is None:
        continue
    if rest.startswith("comp "):
        mm = re.match(r"comp '([^']*)' (\d+)x(\d+) fps=\S+ frame=(-?\d+)", rest)
        b["comp"], b["frame"] = mm.group(1), int(mm.group(4))
    elif rest.startswith("LayerToWorld"):
        b["M"] = [float(v) for v in re.search(r"M=\[([^\]]*)\]", rest).group(1).split()]
    elif rest.startswith("CameraLayerToWorld"):
        b["C"] = [float(v) for v in re.search(r"M=\[([^\]]*)\]", rest).group(1).split()]
    elif rest.startswith("GetEffectCameraMatrix"):
        mm = re.search(r"dist=(\S+) plane=(\d+)x(\d+) M=\[([^\]]*)\]", rest)
        b["E"] = (float(mm.group(1)), int(mm.group(2)), int(mm.group(3)), [float(v) for v in mm.group(4).split()])
    elif rest.startswith("layer flags"):
        b["flags"] = rest
    elif rest.startswith("image " + what + " "):
        mm = re.match(r"image \S+ (\d+)x(\d+) bits=(\d+) .*?(origin=\(\S+\))?.* file=(.*)$", rest)
        b["img"] = (int(mm.group(1)), int(mm.group(2)), mm.group(5), re.search(r"(origin=\([^)]*\)|region=\([^)]*\))", rest).group(1))
    elif rest.startswith("checkout err") or rest.startswith("request="):
        b["checkout"] = rest


def stats(path, w, h):
    a = np.fromfile(path, dtype=np.float32).reshape(h, w, 4)[..., 3].astype(np.float64)
    s = a.sum()
    if s <= 0:
        return "empty"
    ys, xs = np.mgrid[0:h, 0:w]
    cx, cy = (a * xs).sum() / s, (a * ys).sum() / s
    mxx = (a * (xs - cx) ** 2).sum() / s
    myy = (a * (ys - cy) ** 2).sum() / s
    mxy = (a * (xs - cx) * (ys - cy)).sum() / s
    ang = 0.5 * math.degrees(math.atan2(2 * mxy, mxx - myy))
    nz = np.argwhere(a > 0.5)
    (y0, x0), (y1, x1) = nz.min(0), nz.max(0)
    return f"area={s:8.0f} c=({cx:6.1f},{cy:6.1f}) axis={ang:6.1f} bbox=({x0},{y0})-({x1},{y1})"


rows = defaultdict(list)
for b in blocks:
    if b["where"] != "render" or "img" not in b:
        continue
    rows[b.get("comp", "?")].append(b)
for comp in sorted(rows):
    print(f"== {comp}")
    for b in sorted(rows[comp], key=lambda b: b.get("frame", -1)):
        w, h, path, org = b["img"]
        M = b.get("M")
        mtxt = "M=?" if not M else "M2d=[%.3f %.3f | %.3f %.3f | t %.1f %.1f %.1f]" % (M[0], M[1], M[4], M[5], M[12], M[13], M[14])
        cam = " cam" if "C" in b else ""
        print(f"  f{b.get('frame', -1)} {w}x{h} {org} {stats(path, w, h)} {mtxt}{cam}")
