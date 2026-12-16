"""pixar_ribbon.py: the outside ribbon of Pixar's "Stylizing Ribbons" (2023), section 3.3 as written, with a trim.

Source: ~/research/thin-stroke-spill/sources/pixar-2023-stylizing-ribbons.txt
  3.2 (l.190-193)  each curve point's normal is the 2D angle bisector of its adjacent edges
  3.3 (l.262-265)  a ribbon: curve points extruded along their normals by the width; outside ribbon = along the normal
      (l.246)      width edges: 2D segments from each curve point to its offset point
      (l.247-256)  per connected group of curves: the medial axis from the curve sampled densely (0.1 px), Voronoi
                   diagram, Voronoi edges intersecting the curve segments removed (Amenta et al.)
      (l.257-261)  pruning: edges that lie within a Voronoi cell of the curve points 1 px apart are removed
      (l.261-263)  intersections are disregarded where the width edge and the medial-axis edge are about parallel
      (l.248-250)  each width edge is trimmed at its intersection with the medial axis
      (l.281-290)  other groups: width edges trimmed where they meet any other original curve (2D: always, no depth)
      (l.292-299)  T-junctions: not met here (closed loops have no endpoints)
  Curve points 1 px apart (Table 1, l.589-590), with the polygon's vertices kept as curve points.
Not in the paper (Pixar does not animate a trim): the trim shows the strip of quads between consecutive width edges up to
a position along the curve, the last quad cut by interpolating its two width edges. The position is measured either by
the contour's length ('contour') or by the strip's area / width ('area').
Each loop is one connected group (closed loops share no endpoints), start = its first vertex, as area_trim.

  pixar_ribbon.py (--poly "x,y ..." | --contours FILE) --w W --h H --size S [--trimEnd T] [--measure area|contour]
                  [--out PREFIX] [--ss 3] [--frames N]
"""
import argparse, math, os, sys
import numpy as np
import skia
from scipy.spatial import Voronoi, cKDTree
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lab

DENSE = 0.1         # Voronoi sampling (Table 1: 0.1 pixel)
CURVE = 1.0         # curve points (Table 1: points sampled 1 pixel apart)
PRUNE = 1.0         # pruning cells: curve points 1 px apart (l.260)
PARALLEL_DEG = 10.0  # "approximately parallel": the paper gives no number


def parse(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--contours')
    a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--size', type=float, default=16); a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--measure', default='area', choices=['area', 'contour'])
    a.add_argument('--out'); a.add_argument('--ss', type=int, default=3); a.add_argument('--frames', type=int, default=0)
    return a.parse_args(argv)


def resample(P, step):
    """points along the closed polygon P about `step` apart, every vertex kept; returns points and a vertex flag"""
    pts, isv = [], []
    n = len(P)
    for i in range(n):
        a, b = P[i], P[(i + 1) % n]; L = math.hypot(*(b - a)); k = max(1, int(math.ceil(L / step - 1e-9)))
        for j in range(k):
            pts.append(a + (b - a) * (j / k)); isv.append(j == 0)
    return np.array(pts), np.array(isv)


def seg_hit(px, py, qx, qy, ax, ay, bx, by):
    """parameter t on p->q where it crosses a->b (proper or touching), else inf; broadcasting"""
    rx, ry = qx - px, qy - py; sx, sy = bx - ax, by - ay
    den = rx * sy - ry * sx
    with np.errstate(divide='ignore', invalid='ignore'):
        t = ((ax - px) * sy - (ay - py) * sx) / den
        u = ((ax - px) * ry - (ay - py) * rx) / den
    ok = (np.abs(den) > 1e-12) & (t >= 0) & (t <= 1) & (u >= 0) & (u <= 1)
    return np.where(ok, t, np.inf), den


def medial_axis(P, reach):
    """section 3.3: Voronoi of the curve sampled every 0.1 px, edges intersecting the curve segments removed, then the
    edges lying within one Voronoi cell of the 1 px curve points removed. Only edges within `reach` of the curve kept
    (no width edge can reach further). Returns (M, 4) segments"""
    D, _ = resample(P, DENSE)
    vor = Voronoi(D)
    rv = np.array([r for r in vor.ridge_vertices if -1 not in r]); rp = np.array([p for p, r in zip(vor.ridge_points, vor.ridge_vertices) if -1 not in r])
    A = vor.vertices[rv[:, 0]]; B = vor.vertices[rv[:, 1]]
    rad = np.minimum(np.hypot(*(A - D[rp[:, 0]]).T), np.hypot(*(B - D[rp[:, 0]]).T))
    keep = rad <= reach
    A, B, G = A[keep], B[keep], rp[keep]
    # remove the Voronoi edges that intersect the curve segments
    n = len(P); E = np.concatenate([P, np.roll(P, -1, 0)], 1)
    cross = np.zeros(len(A), bool)
    for e in E:
        t, _ = seg_hit(A[:, 0], A[:, 1], B[:, 0], B[:, 1], e[0], e[1], e[2], e[3])
        cross |= np.isfinite(t)
    A, B, G = A[~cross], B[~cross], G[~cross]
    # pruning: an edge "within a Voronoi cell of the curve points 1 px apart" - read as: the two dense samples it
    # separates fall in the same cell of the 1 px points (a branch made by nearby samples of one stretch of curve).
    # (Its location cannot be the test: every piece of the 0.1 px Voronoi is shorter than 1 px.)
    C, _ = resample(P, PRUNE); tree = cKDTree(C)
    ia = tree.query(D[G[:, 0]])[1]; ib = tree.query(D[G[:, 1]])[1]
    keep = ia != ib
    return np.concatenate([A[keep], B[keep]], 1)


class Ribbon:
    def __init__(self, P, R, others):
        """P: the loop (outer clockwise, holes the other way, y down, as lab), R: width, others: the other loops"""
        P = np.asarray(P, np.float64)
        self.P = P
        pts, isv = resample(P, CURVE)
        m = len(pts)
        # normals: the angle bisector of the adjacent edges (l.190-193), oriented away from the fill
        prev = pts - np.roll(pts, 1, 0); nxt = np.roll(pts, -1, 0) - pts
        prev /= np.hypot(*prev.T)[:, None]; nxt /= np.hypot(*nxt.T)[:, None]
        n1 = np.stack([prev[:, 1], -prev[:, 0]], 1); n2 = np.stack([nxt[:, 1], -nxt[:, 0]], 1)
        nb = n1 + n2; L = np.hypot(*nb.T)
        nrm = np.where(L[:, None] > 1e-9, nb / np.maximum(L, 1e-12)[:, None], n2)
        # width edges: from the curve point to point + R * normal (l.246, 262-265)
        ex, ey = pts[:, 0] + R * nrm[:, 0], pts[:, 1] + R * nrm[:, 1]
        t = np.ones(m)
        # trimmed at the medial axis of its own group (l.247-250), unless about parallel (l.261-263)
        M = medial_axis(P, R + 1.0)
        cosmax = math.cos(math.radians(PARALLEL_DEG))
        for k in range(0, len(M), 4000):
            S = M[k:k + 4000]
            tt, den = seg_hit(pts[:, 0:1], pts[:, 1:2], ex[:, None], ey[:, None], S[None, :, 0], S[None, :, 1], S[None, :, 2], S[None, :, 3])
            sl = np.hypot(S[:, 2] - S[:, 0], S[:, 3] - S[:, 1])[None, :]
            par = np.abs(den) / (R * np.maximum(sl, 1e-12)) < math.sin(math.acos(cosmax))
            tt = np.where(par, np.inf, tt)
            t = np.minimum(t, tt.min(1))
        # trimmed where it meets any other original curve (l.281-290)
        for Q in others:
            Q = np.asarray(Q, np.float64)
            for a, b in zip(Q, np.roll(Q, -1, 0)):
                tt, _ = seg_hit(pts[:, 0], pts[:, 1], ex, ey, a[0], a[1], b[0], b[1])
                t = np.minimum(t, tt)
        self.p = pts; self.e = pts + (np.stack([ex, ey], 1) - pts) * t[:, None]; self.isv = isv
        # the position of each curve point: contour length, and strip area / width
        seg = np.hypot(*(np.roll(pts, -1, 0) - pts).T)
        self.s_contour = np.concatenate([[0], np.cumsum(seg)])
        q = [self.quad(i) for i in range(m)]
        area = np.array([abs(self.tri_area(a, b, c)) + abs(self.tri_area(a, c, d)) for a, b, c, d in q])
        self.s_area = np.concatenate([[0], np.cumsum(area)]) / R

    @staticmethod
    def tri_area(a, b, c):
        return 0.5 * ((b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]))

    def quad(self, i, f=1.0):
        """the strip between width edges i and i+1 (the second interpolated at f)"""
        j = (i + 1) % len(self.p)
        p2 = self.p[i] + (self.p[j] - self.p[i]) * f; e2 = self.e[i] + (self.e[j] - self.e[i]) * f
        return self.p[i], self.e[i], e2, p2

    def path(self, frac, measure):
        s = self.s_area if measure == 'area' else self.s_contour
        target = frac * s[-1]
        path = skia.Path(); path.setFillType(skia.PathFillType.kWinding)
        for i in range(len(self.p)):
            if s[i] >= target:
                break
            f = min(1.0, (target - s[i]) / max(s[i + 1] - s[i], 1e-12))
            a, b, c, d = self.quad(i, f)
            for tri in ((a, b, c), (a, c, d)):   # triangles, all one orientation: the non-zero fill is their union
                if self.tri_area(*tri) < 0:
                    tri = (tri[0], tri[2], tri[1])
                path.moveTo(*tri[0]); path.lineTo(*tri[1]); path.lineTo(*tri[2]); path.close()
        return path


def ribbons(loops, R):
    loops = [np.asarray(l, np.float64) for l in loops if len(l) >= 3]
    return [Ribbon(l, R, [o for j, o in enumerate(loops) if j != i]) for i, l in enumerate(loops)]


def render(rbs, W, H, ss, frac, measure):
    s = skia.Surface(W * ss, H * ss); c = s.getCanvas(); c.clear(skia.ColorTRANSPARENT); c.scale(ss, ss)
    p = skia.Path(); p.setFillType(skia.PathFillType.kWinding)
    for r in rbs:
        p.addPath(r.path(frac, measure))
    c.drawPath(p, skia.Paint(AntiAlias=False, Color=skia.ColorBLACK))
    return s.makeImageSnapshot().toarray()[..., 3].astype(np.float32) / 255.0


def fill_ss(loops, W, H, ss):
    s = skia.Surface(W * ss, H * ss); c = s.getCanvas(); c.clear(skia.ColorTRANSPARENT); c.scale(ss, ss)
    p = skia.Path(); [p.addPath(lab.skia_path(l)) for l in loops if len(l) >= 3]
    c.drawPath(p, skia.Paint(AntiAlias=False, Color=skia.ColorBLACK))
    return s.makeImageSnapshot().toarray()[..., 3].astype(np.float32) / 255.0


def main():
    args = parse()
    loops = lab.with_holes(lab.loops_of(args))
    W, H, ss, R = args.w, args.h, args.ss, args.size
    fill = fill_ss(loops, W, H, ss); vis = 1 - fill
    rbs = ribbons(loops, R)
    px = lambda A: (A * vis).reshape(H, ss, W, ss).mean(axis=(1, 3))
    if args.frames:
        prev = None
        for k in range(args.frames + 1):
            a = px(render(rbs, W, H, ss, k / args.frames, args.measure))
            if prev is not None:
                d = a - prev
                print('%.4f area %9.1f step %8.1f lost %.3f' % (k / args.frames, a.sum(), d.sum(), -d[d < 0].sum()))
            prev = a
        return
    a = px(render(rbs, W, H, ss, args.trimEnd, args.measure))
    if args.out:
        from PIL import Image
        src = fill.reshape(H, ss, W, ss).mean(axis=(1, 3))
        rgb = np.ones((H, W, 3), np.float32) * (1 - a[..., None]) + np.array([1, 0, 0], np.float32) * a[..., None]
        rgb = rgb * (1 - src[..., None]) + 0.1 * src[..., None]
        Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(args.out + '.png')
    print('area %.1f' % a.sum())


if __name__ == '__main__':
    main()
