"""normal_strip.py: the user's question (12/16) - the border built along the normals, as stated:
  - each contour point's tangent (points 1 px apart, the vertices kept; at a vertex the tangent is the mean of the two
    edges' directions, so the normal is the angle bisector),
  - its outward and inward normals,
  - along each normal, look for a crossing with another contour,
  - only where there is one, the extension that way is cut there (else it is the size long),
  - adjacent points' normal segments joined by polygons (a quad between consecutive segments, on each side).
Kept from the rules: drawn centred on the contour (both sides, the size each), trimmed by the border's centre line
(area / size: a point of the border is ordered by where along the contour the strip first covers it, and trim end f shows
the first f of the border's area). OWN = True: the own contour's other edges count as walls too (not in the question).

  normal_strip.py (--poly "x,y ..." | --contours FILE) --w W --h H --size S [--trimEnd T] [--out PREFIX] [--ss 3]
"""
import math, os, sys
import numpy as np
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lab
import border_trim as bt

OWN = False


def resample(P, step=1.0):
    pts, edge = [], []
    n = len(P)
    for i in range(n):
        a, b = P[i], P[(i + 1) % n]; L = math.hypot(*(b - a)); k = max(1, int(math.ceil(L / step - 1e-9)))
        for j in range(k):
            pts.append(a + (b - a) * (j / k)); edge.append((i, j == 0))
    return np.array(pts), edge


def first_cross(px, py, qx, qy, segs):
    """smallest t in (0, 1] where p -> q crosses one of segs (k, 4); 1 if none"""
    t = 1.0
    rx, ry = qx - px, qy - py
    for ax, ay, bx, by in segs:
        sx, sy = bx - ax, by - ay; den = rx * sy - ry * sx
        if abs(den) < 1e-12:
            continue
        tt = ((ax - px) * sy - (ay - py) * sx) / den; u = ((ax - px) * ry - (ay - py) * rx) / den
        if 1e-9 < tt <= 1 and 0 <= u <= 1:
            t = min(t, tt)
    return t


class Strip:
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); n = len(P)
        pts, edge = resample(P); m = len(pts)
        prev = pts - np.roll(pts, 1, 0); nxt = np.roll(pts, -1, 0) - pts
        prev /= np.hypot(*prev.T)[:, None]; nxt /= np.hypot(*nxt.T)[:, None]
        tan = prev + nxt; tl = np.hypot(*tan.T); tan = np.where(tl[:, None] > 1e-9, tan / np.maximum(tl, 1e-12)[:, None], nxt)
        nout = np.stack([tan[:, 1], -tan[:, 0]], 1)          # away from the fill (lab's orientation)
        oth = [(a[0], a[1], b[0], b[1]) for Q in others for a, b in zip(Q, np.roll(np.asarray(Q), -1, 0))]
        own = [(P[i][0], P[i][1], P[(i + 1) % n][0], P[(i + 1) % n][1]) for i in range(n)]
        ends = {}
        for side, sg in (('out', 1.0), ('in', -1.0)):
            E = np.zeros_like(pts)
            for k in range(m):
                p = pts[k]; q = p + sg * R * nout[k]
                segs = list(oth)
                if OWN:
                    e, isv = edge[k]; skip = {e, (e - 1) % n} if isv else {e}
                    segs += [own[j] for j in range(n) if j not in skip]
                t = first_cross(p[0], p[1], q[0], q[1], segs) if segs else 1.0
                E[k] = p + (q - p) * t
            ends[side] = E
        self.pts, self.ends = pts, ends
        seg = np.hypot(*(np.roll(pts, -1, 0) - pts).T); self.s = np.concatenate([[0], np.cumsum(seg)])
        # each visible sub-sample: where along the contour the strip first covers it
        x0 = max(0, int(math.floor(P[:, 0].min() - R - 1))); x1 = min(W, int(math.ceil(P[:, 0].max() + R + 1)))
        y0 = max(0, int(math.floor(P[:, 1].min() - R - 1))); y1 = min(H, int(math.ceil(P[:, 1].max() + R + 1)))
        gy, gx = np.mgrid[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        vis = ~fill[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        X = ((gx + 0.5) / ss)[vis]; Y = ((gy + 0.5) / ss)[vis]; self.idx = (gy[vis], gx[vis])
        tau = np.full(X.shape, np.inf)
        for E in ends.values():
            for k in range(m):
                j = (k + 1) % m
                quad = np.array([pts[k], E[k], E[j], pts[j]])
                lo = quad.min(0); hi = quad.max(0)
                c = np.where((X >= lo[0]) & (X <= hi[0]) & (Y >= lo[1]) & (Y <= hi[1]))[0]
                if not c.size:
                    continue
                f = self.where_in(pts[k], E[k], E[j], pts[j], X[c], Y[c])
                ok = np.isfinite(f)
                tau[c[ok]] = np.minimum(tau[c[ok]], self.s[k] + f[ok] * (self.s[k + 1] - self.s[k]))
        reach = np.isfinite(tau)
        self.order = np.where(reach)[0][np.argsort(tau[reach], kind='stable')]

    @staticmethod
    def where_in(p0, e0, e1, p1, X, Y):
        """f in [0, 1] of the segment p(f) -> e(f) (p, e interpolated) through (X, Y), inf if none"""
        A = e0 - p0; B = (e1 - p1) - A; G = p1 - p0
        Cx, Cy = X - p0[0], Y - p0[1]
        cr = lambda ax, ay, bx, by: ax * by - ay * bx
        a2 = -cr(B[0], B[1], G[0], G[1]); a1 = cr(B[0], B[1], Cx, Cy) - cr(A[0], A[1], G[0], G[1]); a0 = cr(A[0], A[1], Cx, Cy)
        best = np.full(X.shape, np.inf)
        with np.errstate(divide='ignore', invalid='ignore'):
            if abs(a2) < 1e-12:
                roots = [np.where(np.abs(a1) > 1e-12, -a0 / a1, np.inf)]
            else:
                disc = a1 * a1 - 4 * a2 * a0; sq = np.sqrt(np.where(disc >= 0, disc, np.nan))
                roots = [(-a1 - sq) / (2 * a2), (-a1 + sq) / (2 * a2)]
            for f in roots:
                f = np.where(np.isfinite(f), f, np.inf)
                okf = (f >= -1e-9) & (f <= 1 + 1e-9)
                fc = np.clip(f, 0, 1)
                Dx = A[0] + fc * B[0]; Dy = A[1] + fc * B[1]; Qx = Cx - fc * G[0]; Qy = Cy - fc * G[1]
                dd = Dx * Dx + Dy * Dy
                u = np.where(dd > 1e-12, (Qx * Dx + Qy * Dy) / dd, np.where(Qx * Qx + Qy * Qy < 1e-12, 0, np.inf))
                ok = okf & (u >= -1e-9) & (u <= 1 + 1e-9)
                best = np.where(ok & (fc < best), fc, best)
        return best

    def shown(self, frac):
        return self.order[:int(round(frac * len(self.order)))]


def strips(loops, R, W, H, ss, fill):
    loops = [np.asarray(l, np.float64) for l in loops if len(l) >= 3]
    return [Strip(l, R, [o for j, o in enumerate(loops) if j != i], W, H, ss, fill) for i, l in enumerate(loops)]
