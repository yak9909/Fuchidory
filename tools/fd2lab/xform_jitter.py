"""Jitter of the traced, simplified outline under the layer's transform: A (retrace the transformed comp-space image every
frame, as Fuchidory2 does now) against B (trace the layer-space image AE gives before the transform, simplify there,
map the vertices with the transform). Inputs from tests/ae2probe (run.ps1 -Stage motion): per frame the effect's input
(comp space), the layer-space image (2D: override image, 3D: the 3D renderer's texture) and the matrices.

Both use the same tracer (Fuchidory2's, through fd2_cli FD2_CONTOURS: traced, thinned, start point and direction by its
rules) and the same simplification (OpenCV approxPolyDP, tolerance EPS screen px; B divides it by the on-screen scale).
Measured in layer coordinates (where the shape stands still), lengths reported in screen px:
  verts      vertices after simplification (per frame; their change from frame to frame)
  move       symmetric Hausdorff distance between this frame's simplified outline and the previous frame's
  start      how far the path's start point moved since the previous frame
  tip        how far the point at TRIM of the length (from the start) moved since the previous frame
  gap        B only: max distance from B's (unsimplified) outline, mapped to the comp, to A's (= the edge AE drew)

usage: python xform_jitter.py <probe.log> <img dir> [--eps 2] [--trim 0.37] [--comps a,b] [--fd2cli path] [--dump out.json]
"""
import argparse
import json
import math
import os
import re
import subprocess
import tempfile
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("img")
ap.add_argument("--eps", type=float, default=2.0)
ap.add_argument("--trim", type=float, default=0.37)
ap.add_argument("--comps", default="")
ap.add_argument("--fd2cli", default=str(ROOT / "build" / "Release" / "fd2_cli.exe"))
ap.add_argument("--dump", default="")
ap.add_argument("--seam", type=float, default=0, help="border size: also draw a border from each outline (inner edge tucked "
                "0.5 px inside, as Fuchidory2's Dn') and count pixels where AE's fill + the border do not cover (background shows)")
ap.add_argument("--viz", default="", help="dir: write zoomed pictures of the worst seam frame per comp")
args = ap.parse_args()
W, H = 640, 480

# ---- the log -------------------------------------------------------------------------------------------------------
blocks, cur = [], {}
for line in Path(args.log).read_text(encoding="utf-8", errors="replace").splitlines():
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
        b["C"] = [float(v) for v in re.search(r"M=\[([^\]]*)\]", rest).group(1).split()]
    elif rest.startswith("GetEffectCameraMatrix"):
        b["dist"] = float(re.search(r"dist=(\S+)", rest).group(1))
    elif rest.startswith("override: auto scale"):
        b["s"] = float(rest.split()[-1])
    elif rest.startswith("override: after"):
        b.setdefault("s", None)
    elif rest.startswith("image input "):
        mm = re.match(r"image input (\d+)x(\d+) .*origin=\((-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["inp"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(5))
    elif rest.startswith("image override "):
        mm = re.match(r"image override (\d+)x(\d+) .*region=\((-?\d+),(-?\d+),(-?\d+),(-?\d+)\).* file=(.*)$", rest)
        b["ov"] = (int(mm.group(1)), int(mm.group(2)), int(mm.group(3)), int(mm.group(4)), mm.group(7))
    elif rest.startswith("image tex"):
        mm = re.match(r"image tex\d+ (\d+)x(\d+) .*M3=\[([^\]]*)\].* file=(.*)$", rest)
        m3 = [float(v) for v in mm.group(3).replace("|", " ").split()]
        b["tex"] = (int(mm.group(1)), int(mm.group(2)), m3, mm.group(4))
ovs_fixed = None
mm = re.search(r"\.?motion(_s1|_max|_auto)", args.img)
if mm and mm.group(1) == "_s1":
    ovs_fixed = 1.0
elif mm and mm.group(1) == "_max":
    ovs_fixed = 1.5


def alpha(path, w, h):
    return np.fromfile(path, dtype=np.float32).reshape(h, w, 4)[..., 3].copy()


# ---- tracing with Fuchidory2 (fd2_cli) -------------------------------------------------------------------------------
PAD = 4
TMP = Path(tempfile.mkdtemp(prefix="xfj_"))


def trace(a):
    """loops (list of Nx2 arrays) in the buffer's pixel coordinates (pixel x spans [x, x+1]), Fuchidory2's start/direction"""
    h, w = a.shape
    p = np.zeros((h + 2 * PAD, w + 2 * PAD), np.float32)
    p[PAD:PAD + h, PAD:PAD + w] = a
    fa, fo, fc = TMP / "a.f32", TMP / "o.f32", TMP / "c.txt"
    p.tofile(fa)
    env = dict(os.environ, FD2_DUMP="1", FD2_CONTOURS=str(fc))
    subprocess.run([args.fd2cli, "-", str(fa), str(w + 2 * PAD), str(h + 2 * PAD), str(fo), "--set", "size=1"],
                   env=env, check=True, capture_output=True)
    loops = []
    for line in fc.read_text().splitlines():
        v = np.array([float(x) for x in line.split()]).reshape(-1, 2) - PAD
        if len(v) >= 3:
            loops.append(v)
    return loops


def check_convention():
    a = np.zeros((30, 30), np.float32)
    a[10:20, 10:20] = 1
    l = trace(a)[0]
    lo, hi = l.min(0), l.max(0)
    assert np.allclose(lo, 10, atol=0.05) and np.allclose(hi, 20, atol=0.05), (lo, hi)


check_convention()


# ---- transforms -----------------------------------------------------------------------------------------------------
def layer_to_comp_fn(b):
    M = np.array(b["M"]).reshape(4, 4)
    if "C" not in b:
        A2, t = np.array([[M[0, 0], M[0, 1]], [M[1, 0], M[1, 1]]]), M[3, :2]
        Hm = np.array([[A2[0, 0], A2[0, 1], 0], [A2[1, 0], A2[1, 1], 0], [t[0], t[1], 1]])   # row vectors
    else:
        V = np.linalg.inv(np.array(b["C"]).reshape(4, 4))
        P = M @ V   # layer (x, y, 0, 1) -> camera
        d = b["dist"]
        # screen = (d x/z + W/2, d y/z + H/2): rows of x, y, 1 in layer -> (X, Y, Z) homogeneous
        rows = np.array([P[0, :3], P[1, :3], P[3, :3]])   # contributions of x, y, 1 to camera (cx, cy, cz)
        Hm = np.zeros((3, 3))
        Hm[:, 0] = d * rows[:, 0] + W / 2 * rows[:, 2]
        Hm[:, 1] = d * rows[:, 1] + H / 2 * rows[:, 2]
        Hm[:, 2] = rows[:, 2]
    return Hm


def apply_h(Hm, pts):
    q = np.c_[pts, np.ones(len(pts))] @ Hm
    return q[:, :2] / q[:, 2:3]


def screen_scale(Hm, at):
    e = 1e-3
    p0 = apply_h(Hm, at[None])[0]
    px = apply_h(Hm, (at + [e, 0])[None])[0] - p0
    py = apply_h(Hm, (at + [0, e])[None])[0] - p0
    return math.sqrt(abs(px[0] * py[1] - px[1] * py[0])) / e


# ---- geometry helpers -----------------------------------------------------------------------------------------------
def simplify(loop, eps):
    c = cv2.approxPolyDP(loop.astype(np.float32).reshape(-1, 1, 2), eps, True).reshape(-1, 2).astype(np.float64)
    return c if len(c) >= 3 else loop


def seg_dist(pts, poly):
    """distance from each point to the closed polyline"""
    a = poly
    b = np.roll(poly, -1, axis=0)
    ab = b - a
    L2 = np.maximum((ab ** 2).sum(1), 1e-12)
    best = np.full(len(pts), np.inf)
    for i in range(0, len(pts), 2048):
        p = pts[i:i + 2048, None, :]
        t = np.clip(((p - a[None]) * ab[None]).sum(2) / L2[None], 0, 1)
        d = np.sqrt((((a[None] + t[..., None] * ab[None]) - p) ** 2).sum(2)).min(1)
        best[i:i + 2048] = d
    return best


def nearest_on(pts, poly):
    """nearest point of the closed polyline to each point"""
    a, b = poly, np.roll(poly, -1, axis=0)
    ab = b - a
    L2 = np.maximum((ab ** 2).sum(1), 1e-12)
    out = np.zeros_like(pts)
    for i in range(0, len(pts), 2048):
        p = pts[i:i + 2048, None, :]
        t = np.clip(((p - a[None]) * ab[None]).sum(2) / L2[None], 0, 1)
        q = a[None] + t[..., None] * ab[None]
        k = (((q - p) ** 2).sum(2)).argmin(1)
        out[i:i + 2048] = q[np.arange(len(k)), k]
    return out


def densify(poly, step=0.5):
    out = []
    for i in range(len(poly)):
        a, b = poly[i], poly[(i + 1) % len(poly)]
        n = max(1, int(math.ceil(np.linalg.norm(b - a) / step)))
        out.append(a + (b - a) * (np.arange(n)[:, None] / n))
    return np.vstack(out)


def hausdorff(p, q):
    return max(seg_dist(densify(p), q).max(), seg_dist(densify(q), p).max())


def point_at(poly, f):
    seg = np.roll(poly, -1, axis=0) - poly
    l = np.sqrt((seg ** 2).sum(1))
    s = f * l.sum()
    c = np.cumsum(l)
    i = int(np.searchsorted(c, s))
    i = min(i, len(poly) - 1)
    s0 = c[i] - l[i]
    return poly[i] + seg[i] * ((s - s0) / max(l[i], 1e-12))


def centroid(poly):
    return poly.mean(0)


def match(loops, refs):
    out = []
    for r in refs:
        c = centroid(r)
        out.append(min(loops, key=lambda l: np.linalg.norm(centroid(l) - c) + 5 * abs(len(l) - len(r)) / max(len(r), 1)) if loops else None)
    return out


SS = 8   # supersampling for the border


def border_cover(loops_comp, x0, y0, w, h, size):
    """coverage (h x w) of a border drawn from closed outlines (comp px): signed distance (outside +) in [-0.5, size]"""
    mask = np.zeros((h * SS, w * SS), np.uint8)
    polys = [np.round((l - [x0, y0]) * SS - 0.5).astype(np.int32).reshape(-1, 1, 2) for l in loops_comp]
    cv2.fillPoly(mask, polys, 1)   # even-odd: holes come out as holes
    din = cv2.distanceTransform(mask, cv2.DIST_L2, 5) / SS
    dout = cv2.distanceTransform(1 - mask, cv2.DIST_L2, 5) / SS
    sd = np.where(mask > 0, -din, dout)
    b = ((sd >= -0.5) & (sd <= size)).astype(np.float32)
    return b.reshape(h, SS, w, SS).mean((1, 3))


def seam_stats(ain, ox, oy, loops_comp, size):
    ih, iw = ain.shape
    m = int(size + 4)
    x0, y0 = ox - m, oy - m
    w, h = iw + 2 * m, ih + 2 * m
    a = np.zeros((h, w), np.float32)
    a[m:m + ih, m:m + iw] = ain
    bc = border_cover(loops_comp, x0, y0, w, h, size)
    tot = a + (1 - a) * bc
    edge = (cv2.dilate((a > 0.02).astype(np.uint8), np.ones((5, 5), np.uint8)) > 0) & (cv2.erode((a > 0.98).astype(np.uint8), np.ones((5, 5), np.uint8)) == 0)
    holes = edge & (tot < 0.95)
    return float(tot[edge].min()) if edge.any() else 1.0, int(holes.sum()), (a, bc, tot, x0, y0, edge)


# ---- per comp -------------------------------------------------------------------------------------------------------
want = set(args.comps.split(",")) if args.comps else None
by_comp = {}
for b in blocks:
    if "comp" in b and "inp" in b and ("ov" in b or "tex" in b) and "M" in b and (want is None or b["comp"] in want):
        by_comp.setdefault(b["comp"], {})[b["frame"]] = b
report = {}
for comp in sorted(by_comp):
    frames = [by_comp[comp][f] for f in sorted(by_comp[comp])]
    rows = []
    prev = {"A": None, "B": None}
    refs = None
    worst_pics = None
    for b in frames:
        Hm = layer_to_comp_fn(b)
        Hinv = np.linalg.inv(Hm)
        iw, ih, ox, oy, ipath = b["inp"]
        A_comp = [l + [ox, oy] for l in trace(alpha(ipath, iw, ih))]
        if "tex" in b:
            tw, th, m3, tpath = b["tex"]
            M3 = np.array(m3).reshape(3, 3)
            B_layer = [apply_h(M3, l) for l in trace(alpha(tpath, tw, th))]
        else:
            vw, vh, rl, rt, vpath = b["ov"]
            s = b.get("s") or ovs_fixed or 1.0
            B_layer = [(l + [rl, rt]) / s for l in trace(alpha(vpath, vw, vh))]
        if refs is None:
            refs = [apply_h(Hinv, l) for l in A_comp]
        cen = np.vstack(refs).mean(0)
        sc = screen_scale(Hm, cen)
        # A: simplify in the comp (screen px), then back to the layer
        A_simp = [apply_h(Hinv, simplify(l, args.eps)) for l in A_comp]
        # B: simplify in the layer with eps / on-screen scale
        B_simp = [simplify(l, args.eps / sc) for l in B_layer]
        A_m, B_m = match(A_simp, refs), match(B_simp, refs)
        row = {"frame": b["frame"], "scale": sc}
        for k, cur_l in (("A", A_m), ("B", B_m)):
            row[k + "_verts"] = int(sum(len(l) for l in cur_l if l is not None))
            if prev[k] is not None:
                mv = max(hausdorff(c, p) for c, p in zip(cur_l, prev[k]) if c is not None and p is not None)
                st = max(np.linalg.norm(c[0] - p[0]) for c, p in zip(cur_l, prev[k]) if c is not None and p is not None)
                tp = max(np.linalg.norm(point_at(c, args.trim) - point_at(p, args.trim)) for c, p in zip(cur_l, prev[k]) if c is not None and p is not None)
                row[k + "_move"], row[k + "_start"], row[k + "_tip"] = mv * sc, st * sc, tp * sc
            prev[k] = cur_l
        # gap: B's raw outline in the comp against A's raw outline (the edge AE drew this frame)
        Bc = [apply_h(Hm, l) for l in B_layer]
        Ac = A_comp
        gaps, outs = [], []
        ain = alpha(ipath, iw, ih)
        for l in Bc:
            near = min(Ac, key=lambda a: np.linalg.norm(a.mean(0) - l.mean(0)))
            pts = densify(l)
            d = seg_dist(pts, near)
            gaps.append(d.max())
            # outside AE's fill (its alpha < 0.5 there): the border would leave the background showing between them
            u = pts - [ox, oy] - 0.5
            x0 = np.clip(np.floor(u[:, 0]).astype(int), 0, iw - 2)
            y0 = np.clip(np.floor(u[:, 1]).astype(int), 0, ih - 2)
            fx = np.clip(u[:, 0] - x0, 0, 1)
            fy = np.clip(u[:, 1] - y0, 0, 1)
            av = (ain[y0, x0] * (1 - fx) * (1 - fy) + ain[y0, x0 + 1] * fx * (1 - fy) + ain[y0 + 1, x0] * (1 - fx) * fy + ain[y0 + 1, x0 + 1] * fx * fy)
            outs.append(float(d[av < 0.5].max()) if (av < 0.5).any() else 0.0)
        # mean displacement from B's outline to A's (comp px): a constant vector over frames = an offset in the mapping
        sh = []
        for l in Bc:
            near = min(Ac, key=lambda a: np.linalg.norm(a.mean(0) - l.mean(0)))
            pts = densify(l)
            sh.append(nearest_on(pts, near) - pts)
        sh = np.vstack(sh)
        row["shift_x"], row["shift_y"] = float(sh[:, 0].mean()), float(sh[:, 1].mean())
        row["gap"] = float(max(gaps)) if gaps else float("nan")
        row["gap_out"] = float(max(outs)) if outs else float("nan")
        if args.seam > 0:
            pics = {}
            for k, lc in (("A", Ac), ("B", Bc)):
                mn, nh, pics[k] = seam_stats(ain, ox, oy, lc, args.seam)
                row[k + "_seam_min"], row[k + "_seam_px"] = mn, nh
            # B against A on the same canvas: where B lets more background through than A (the fill's own anti-aliased
            # fringe is partly uncovered in both, by design: the border is tucked only 0.5 px under the fill)
            # only next to the fill's edge (the border's own outer edge also differs a little, but that is not a seam)
            dB = np.where(pics["A"][5], pics["B"][2] - pics["A"][2], 0.0)
            row["B_worse_px"] = int((dB < -0.1).sum())
            row["B_worse_max"] = float(-dB.min())
            key = (row["B_worse_max"], row["B_worse_px"])
            if args.viz and (worst_pics is None or key > worst_pics[0]):
                worst_pics = (key, b["frame"], pics, Ac, Bc, b, Hinv)
        rows.append(row)
    report[comp] = rows

    def stat(key):
        v = [r[key] for r in rows if key in r]
        return (np.mean(v), np.max(v)) if v else (float("nan"), float("nan"))

    def vchanges(k):
        v = [r[k + "_verts"] for r in rows]
        return sum(1 for i in range(1, len(v)) if v[i] != v[i - 1]), min(v), max(v)

    print(f"== {comp}  frames {len(rows)}  on-screen scale {rows[0]['scale']:.3f}..{rows[-1]['scale']:.3f}")
    for k in ("A", "B"):
        ch, vmin, vmax = vchanges(k)
        m, s_, t = stat(k + "_move"), stat(k + "_start"), stat(k + "_tip")
        print(f"  {k}: verts {vmin}..{vmax} (changed {ch} times)  move mean {m[0]:.3f} max {m[1]:.3f}  "
              f"start mean {s_[0]:.3f} max {s_[1]:.3f}  tip mean {t[0]:.3f} max {t[1]:.3f}  (screen px)")
    if args.seam > 0:
        for k in ("A", "B"):
            mn = min(r[k + "_seam_min"] for r in rows)
            px = [r[k + "_seam_px"] for r in rows]
            print(f"  {k} fill + border < 0.95 near the edge: {max(px)} px at most, min cover {mn:.3f}")
        wp, wm = [r["B_worse_px"] for r in rows], [r["B_worse_max"] for r in rows]
        print(f"  B lets more background through than A (by > 0.1): {sum(1 for p in wp if p)} frames, {max(wp)} px at most, by {max(wm):.3f} at most")
    if worst_pics is not None:
        os.makedirs(args.viz, exist_ok=True)
        _, fr, pics, Ac_w, Bc_w, b_w, Hinv_w = worst_pics
        for k in ("A", "B"):
            a, bc, tot, x0, y0, _ = pics[k]
            Z = 6
            rgb = np.ones(a.shape + (3,), np.float32) * np.array([0.25, 0.25, 0.25])   # background
            rgb = rgb * (1 - bc[..., None]) + np.array([1.0, 1.0, 1.0]) * bc[..., None]   # border white
            rgb = rgb * (1 - a[..., None]) + np.array([0.9, 0.3, 0.5]) * a[..., None]    # fill
            img = cv2.resize((rgb * 255).astype(np.uint8), None, fx=Z, fy=Z, interpolation=cv2.INTER_NEAREST)
            for l, col in ((Ac_w, (255, 160, 0)), (Bc_w, (0, 220, 255))):
                for loop in l:
                    pts = np.round((loop - [x0, y0]) * Z).astype(np.int32).reshape(-1, 1, 2)
                    cv2.polylines(img, [pts], True, col, 1)
            cv2.imwrite(os.path.join(args.viz, f"{comp}_f{fr:03d}_{k}.png"), img[..., ::-1])
        # close-up around the pixel where B lets the most background through compared with A (24 px each way, x24)
        dB = np.where(pics["A"][5], pics["B"][2] - pics["A"][2], 0.0)
        cy, cx = np.unravel_index(int(np.argmin(dB)), dB.shape)
        x0w, y0w = pics["A"][3], pics["A"][4]
        print(f"  worst frame {fr}: at comp ({x0w + cx}, {y0w + cy}): fill {pics['A'][0][cy, cx]:.3f}  "
              f"A total {pics['A'][2][cy, cx]:.3f}  B total {pics['B'][2][cy, cx]:.3f}")
        # the same comp pixel in the layer-space image: its footprint (8x8 points) mapped back, bilinear, averaged;
        # and how far inside each traced outline that pixel's centre lies (signed, comp px, + = outside the outline)
        g = (np.arange(8) + 0.5) / 8
        pts = np.stack(np.meshgrid(x0w + cx + g, y0w + cy + g), -1).reshape(-1, 2)
        lay = apply_h(Hinv_w, pts)
        if "tex" in b_w:
            tw_, th_, m3_, tp_ = b_w["tex"]
            img_l, uv = alpha(tp_, tw_, th_), apply_h(np.linalg.inv(np.array(m3_).reshape(3, 3)), lay)
        else:
            vw_, vh_, rl_, rt_, vp_ = b_w["ov"]
            s_ = b_w.get("s") or ovs_fixed or 1.0
            img_l, uv = alpha(vp_, vw_, vh_), lay * s_ - [rl_, rt_]
        u = uv - 0.5
        xi = np.clip(np.floor(u[:, 0]).astype(int), 0, img_l.shape[1] - 2)
        yi = np.clip(np.floor(u[:, 1]).astype(int), 0, img_l.shape[0] - 2)
        fx, fy = np.clip(u[:, 0] - xi, 0, 1), np.clip(u[:, 1] - yi, 0, 1)
        lv = (img_l[yi, xi] * (1 - fx) * (1 - fy) + img_l[yi, xi + 1] * fx * (1 - fy) + img_l[yi + 1, xi] * (1 - fx) * fy
              + img_l[yi + 1, xi + 1] * fx * fy)
        cen = np.array([[x0w + cx + 0.5, y0w + cy + 0.5]])
        def sdist(loops):
            l = min(loops, key=lambda q: seg_dist(cen, q)[0])
            inside = cv2.pointPolygonTest(l.astype(np.float32).reshape(-1, 1, 2), tuple(map(float, cen[0])), False) > 0
            return -seg_dist(cen, l)[0] if inside else seg_dist(cen, l)[0]
        print(f"    layer image over that pixel: {lv.mean():.3f}   pixel centre to the outline: A {sdist(Ac_w):+.3f}  B {sdist(Bc_w):+.3f}")
        R, Z = 24, 24
        ya, yb, xa, xb = max(cy - R, 0), cy + R, max(cx - R, 0), cx + R
        for k in ("A", "B"):
            a, bc, tot, _, _, _ = pics[k]
            a, bc = a[ya:yb, xa:xb], bc[ya:yb, xa:xb]
            rgb = np.ones(a.shape + (3,), np.float32) * np.array([0.0, 0.0, 0.0])   # background black
            rgb = rgb * (1 - bc[..., None]) + np.array([1.0, 1.0, 1.0]) * bc[..., None]
            rgb = rgb * (1 - a[..., None]) + np.array([0.9, 0.3, 0.5]) * a[..., None]
            img = cv2.resize((rgb * 255).astype(np.uint8), None, fx=Z, fy=Z, interpolation=cv2.INTER_NEAREST)
            for l, col in ((Ac_w, (255, 160, 0)), (Bc_w, (0, 220, 255))):
                for loop in l:
                    pts = np.round((loop - [x0w + xa, y0w + ya]) * Z).astype(np.int32).reshape(-1, 1, 2)
                    cv2.polylines(img, [pts], True, col, 1)
            cv2.rectangle(img, ((cx - xa) * Z, (cy - ya) * Z), ((cx - xa + 1) * Z, (cy - ya + 1) * Z), (0, 255, 0), 1)
            cv2.imwrite(os.path.join(args.viz, f"{comp}_f{fr:03d}_{k}_zoom.png"), img[..., ::-1])
    sx, sy = np.array([r["shift_x"] for r in rows]), np.array([r["shift_y"] for r in rows])
    print(f"  mean shift B -> A (comp px): x {sx.mean():+.3f} (frames {sx.min():+.3f}..{sx.max():+.3f})  "
          f"y {sy.mean():+.3f} ({sy.min():+.3f}..{sy.max():+.3f})")
    g, go = stat("gap"), stat("gap_out")
    worst = max(rows, key=lambda r: r.get("gap_out", 0))
    print(f"  B gap to AE's edge: mean {g[0]:.3f} max {g[1]:.3f} px; outside AE's fill: max {go[1]:.3f} px (frame {worst['frame']})")
if args.dump:
    Path(args.dump).write_text(json.dumps(report, indent=1))
