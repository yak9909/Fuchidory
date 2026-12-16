"""area_trim.py: a border drawn centred on the contour, trimmed by its own area (the user's design, 12/16).

  where it is drawn: a pen centred on the contour - a segment across it, the size long on each side, half of it in the
    fill - moves along each contour; at a corner it turns with the corner (Polar stroking: a join is a zero-length piece
    where the normal turns). What it covers outside the fill is the border.
  how long it is: the border's centre-line length = its area / its width (Steiner / Pappus: also at convex corners,
    an arc, and concave ones, where the line is cut short). So the trim position v of a point of the border is the
    border's area the pen has covered before it reaches that point, divided by the size. A frame shows the points with
    v <= trim end * the contour's whole v: by construction the shown area grows by size * dv, never shrinks, and at
    100 % it is every point the pen reaches, which is every point within the size of the contour.

Each contour on its own (Fuchidory2's "simultaneous"): its start is its top-left vertex, outer loops clockwise (y down),
holes the other way. Sub-samples ss x ss per pixel.

  area_trim.py (--poly "x,y ..." | --contours FILE) [--alpha F32] --w W --h H --size S --trimEnd T --out PREFIX [--ss 3]
  area_trim.py ... --frames N : prints per step the area shown and the area that went away, for trim end 0 -> 1
"""
import argparse, math, os, sys
import numpy as np
import skia
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lab


def parse(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--contours'); a.add_argument('--alpha')
    a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--size', type=float, default=16); a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--out'); a.add_argument('--ss', type=int, default=3); a.add_argument('--frames', type=int, default=0)
    return a.parse_args(argv)


def fill_ss(loops, W, H, ss):
    """the fill's coverage at the sub-sample centres (Skia, non-zero, drawn at ss times the size)"""
    s = skia.Surface(W * ss, H * ss); c = s.getCanvas(); c.clear(skia.ColorTRANSPARENT); c.scale(ss, ss)
    p = skia.Path(); [p.addPath(lab.skia_path(l)) for l in loops if len(l) >= 3]
    c.drawPath(p, skia.Paint(AntiAlias=False, Color=skia.ColorBLACK))
    return s.makeImageSnapshot().toarray()[..., 3].astype(np.float32) / 255.0


def seen_exact(edges, skip, fx, fy, X, Y, cand):
    """like light blocked by an obstacle: the segment from the pen's contour point f to (X, Y) crosses no contour edge
    (exact orientation tests; the edges through f - `skip`, indices - do not count, the caller has checked that the
    segment leaves f outwards). edges: (E, 4) x0 y0 x1 y1 of every contour"""
    out = np.zeros(X.shape, bool)
    k = np.where(cand.ravel())[0]
    if k.size == 0:
        return out
    fx = np.broadcast_to(fx, X.shape).ravel()[k]; fy = np.broadcast_to(fy, X.shape).ravel()[k]
    px = X.ravel()[k]; py = Y.ravel()[k]
    bx0, bx1 = min(fx.min(), px.min()), max(fx.max(), px.max()); by0, by1 = min(fy.min(), py.min()), max(fy.max(), py.max())
    near = np.where((np.maximum(edges[:, 0], edges[:, 2]) >= bx0) & (np.minimum(edges[:, 0], edges[:, 2]) <= bx1) &
                    (np.maximum(edges[:, 1], edges[:, 3]) >= by0) & (np.minimum(edges[:, 1], edges[:, 3]) <= by1))[0]
    near = [e for e in near if e not in skip]
    ok = np.ones(k.size, bool)
    def orient(ax, ay, bx, by, cx, cy):
        return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax)
    for e in near:
        cx, cy, dx, dy = edges[e]
        o1 = orient(fx, fy, px, py, cx, cy); o2 = orient(fx, fy, px, py, dx, dy)
        o3 = orient(cx, cy, dx, dy, fx, fy); o4 = orient(cx, cy, dx, dy, px, py)
        ok &= ~((o1 * o2 < 0) & (o3 * o4 < 0))
    out.ravel()[k] = ok
    return out


def own_nearest(P, fx, fy, X, Y, cand):
    """Pixar 2023 (Stylizing Ribbons, 3.3): within one connected curve the pen's segment ends at the curve's medial axis.
    The medial axis is where a point has two or more nearest curve points, so the segment from f reaches (X, Y) before
    it iff f is a nearest point of the curve to (X, Y): its distance to the curve is not less than |(X, Y) - f|"""
    out = np.zeros(X.shape, bool)
    k = np.where(cand.ravel())[0]
    if k.size == 0:
        return out
    fx = np.broadcast_to(fx, X.shape).ravel()[k]; fy = np.broadcast_to(fy, X.shape).ravel()[k]
    px = X.ravel()[k]; py = Y.ravel()[k]
    reach = np.hypot(px - fx, py - fy)
    A = P; B = np.roll(P, -1, 0); D = B - A; L2 = (D * D).sum(1)
    lo, hi = min(px.min(), fx.min()), max(px.max(), fx.max()); lo2, hi2 = min(py.min(), fy.min()), max(py.max(), fy.max())
    r = reach.max()
    near = np.where((np.maximum(A[:, 0], B[:, 0]) >= lo - r) & (np.minimum(A[:, 0], B[:, 0]) <= hi + r) &
                    (np.maximum(A[:, 1], B[:, 1]) >= lo2 - r) & (np.minimum(A[:, 1], B[:, 1]) <= hi2 + r) & (L2 > 0))[0]
    dmin = np.full(k.size, np.inf)
    for e in near:
        t = np.clip(((px - A[e, 0]) * D[e, 0] + (py - A[e, 1]) * D[e, 1]) / L2[e], 0, 1)
        dmin = np.minimum(dmin, np.hypot(px - A[e, 0] - t * D[e, 0], py - A[e, 1] - t * D[e, 1]))
    out.ravel()[k] = dmin >= reach - 1e-6 * (1 + reach)
    return out


def seen(fill, ss, fx, fy, X, Y, cand):
    """like light blocked by an obstacle (the user, 12/16): the pen at the contour point f reaches the point (X, Y) only
    if the segment between them does not pass through the fill. Marched at half a sub-sample, from 1.5 sub-samples
    past f (f itself lies on the fill's edge). Points inside the fill never count (they are not border)"""
    Hs, Ws = fill.shape
    out = np.zeros(X.shape, bool)
    k = np.where(cand.ravel())[0]
    if k.size == 0:
        return out
    fx = np.broadcast_to(fx, X.shape).ravel()[k]; fy = np.broadcast_to(fy, X.shape).ravel()[k]
    px = X.ravel()[k]; py = Y.ravel()[k]
    def inside(x, y):
        ix = np.clip((x * ss).astype(np.int64), 0, Ws - 1); iy = np.clip((y * ss).astype(np.int64), 0, Hs - 1)
        return fill[iy, ix] > 0.5
    ok = ~inside(px, py)
    dx, dy = px - fx, py - fy; ln = np.hypot(dx, dy); ux, uy = dx / np.maximum(ln, 1e-12), dy / np.maximum(ln, 1e-12)
    step = 0.5 / ss; dist = 1.5 / ss
    while True:
        live = ok & (dist < ln)
        if not live.any():
            break
        ok[live] &= ~inside(fx[live] + ux[live] * dist, fy[live] + uy[live] * dist)
        dist += step
    flat = out.ravel(); flat[k] = ok
    return out


def arrival(loop, R, W, H, ss, fill=None, edges=None, base=0, want_dist=False):
    """for the sub-samples in the loop's reach: when the pen first covers each (the pen's travel: length along edges,
    R/2 * angle at corners - any increasing measure; only the order matters). Returns (y0, x0, tau) over a box"""
    P = np.array(loop, np.float64); n = len(P)
    x0 = max(0, int(math.floor((P[:, 0].min() - R - 1)))); x1 = min(W, int(math.ceil(P[:, 0].max() + R + 1)))
    y0 = max(0, int(math.floor((P[:, 1].min() - R - 1)))); y1 = min(H, int(math.ceil(P[:, 1].max() + R + 1)))
    gx = x0 + (np.arange((x1 - x0) * ss) + 0.5) / ss; gy = y0 + (np.arange((y1 - y0) * ss) + 0.5) / ss
    tau = np.full((len(gy), len(gx)), np.inf)
    dist = np.zeros((len(gy), len(gx)))   # the distance from the contour of the pen point that reaches it first
    def put(iy, ix, val, dval):
        sub = tau[np.ix_(iy, ix)]; dsub = dist[np.ix_(iy, ix)]; better = val < sub
        sub[better] = val[better]; dsub[better] = dval[better]
        tau[np.ix_(iy, ix)] = sub; dist[np.ix_(iy, ix)] = dsub
    T = np.roll(P, -1, 0) - P; L = np.hypot(T[:, 0], T[:, 1]); keep = L > 1e-12
    t = np.zeros_like(T); t[keep] = T[keep] / L[keep, None]
    nrm = np.stack([t[:, 1], -t[:, 0]], 1)           # away from the fill (outer loops clockwise, holes the other way)
    t0 = 0.0
    own = set(range(base, base + n))   # this curve's edges: other curves cut the pen where it meets them
    for i in range(n):
        if not keep[i]:
            continue
        a = P[i]
        # the edge i
        bx0, bx1 = min(a[0], a[0] + T[i, 0]) - R, max(a[0], a[0] + T[i, 0]) + R
        by0, by1 = min(a[1], a[1] + T[i, 1]) - R, max(a[1], a[1] + T[i, 1]) + R
        ix = np.where((gx >= bx0) & (gx <= bx1))[0]; iy = np.where((gy >= by0) & (gy <= by1))[0]
        if ix.size and iy.size:
            X, Y = np.meshgrid(gx[ix], gy[iy]); qx, qy = X - a[0], Y - a[1]
            s = qx * t[i, 0] + qy * t[i, 1]; d = qx * nrm[i, 0] + qy * nrm[i, 1]
            ok = (s >= 0) & (s <= L[i]) & (np.abs(d) <= R)
            if edges is not None and MODE == 'medial':   # Pixar: cut at the own curve's medial axis and at other curves
                fx_, fy_ = a[0] + s * t[i, 0], a[1] + s * t[i, 1]
                ok &= own_nearest(P, fx_, fy_, X, Y, ok)
                ok &= seen_exact(edges, own, fx_, fy_, X, Y, ok)
            elif edges is not None:   # light: leaves the contour outwards only, blocked by any other edge
                ok &= d >= 0
                ok &= seen_exact(edges, {base + i}, a[0] + s * t[i, 0], a[1] + s * t[i, 1], X, Y, ok)
            put(iy, ix, np.where(ok, t0 + s, np.inf), np.abs(d))
        t0 += L[i]
        # the corner at the end of edge i: the pen turns from this edge's normal to the next one's
        j = (i + 1) % n
        while not keep[j]:
            j = (j + 1) % n
        th = math.atan2(nrm[i, 0] * nrm[j, 1] - nrm[i, 1] * nrm[j, 0], nrm[i, 0] * nrm[j, 0] + nrm[i, 1] * nrm[j, 1])
        if abs(th) > 1e-9:
            v = P[j]
            ix = np.where(np.abs(gx - v[0]) <= R)[0]; iy = np.where(np.abs(gy - v[1]) <= R)[0]
            X, Y = np.meshgrid(gx[ix], gy[iy]); wx, wy = X - v[0], Y - v[1]; r = np.hypot(wx, wy)
            best = np.full(r.shape, np.inf)
            for sgn in (1.0, -1.0):                      # the pen's two halves
                al = np.arctan2(nrm[i, 0] * sgn * wy - nrm[i, 1] * sgn * wx, nrm[i, 0] * sgn * wx + nrm[i, 1] * sgn * wy)
                phi = al if th > 0 else -al
                if PIXAR_CORNER:   # Pixar 2023 3.2/3.3: the corner point has one width edge, along the angle bisector;
                    # the strip between it and the neighbouring width edges is straight (no pen turning round the corner)
                    a4 = abs(th) / 4
                    rho = R * math.cos(a4) / np.cos(np.where(phi < 2 * a4, phi - a4, phi - 3 * a4))
                    ok = (r <= rho) & (phi >= 0) & (phi <= abs(th))
                else:
                    ok = (r <= R) & (phi >= 0) & (phi <= abs(th))
                if edges is not None and MODE == 'medial':
                    vx_, vy_ = np.full(X.shape, v[0]), np.full(X.shape, v[1])
                    ok &= own_nearest(P, vx_, vy_, X, Y, ok)
                    ok &= seen_exact(edges, own, vx_, vy_, X, Y, ok)
                elif edges is not None:   # outwards from the corner: outside both edges' half planes (convex) or either's
                    di, dj = wx * nrm[i, 0] + wy * nrm[i, 1], wx * nrm[j, 0] + wy * nrm[j, 1]
                    ok &= ((di > 0) | (dj > 0)) if th > 0 else ((di > 0) & (dj > 0))
                    ok &= seen_exact(edges, {base + i, base + j}, np.full(X.shape, v[0]), np.full(X.shape, v[1]), X, Y, ok)
                best = np.minimum(best, np.where(ok, t0 + CORNER_LEN * 0.5 * R * phi, np.inf))
            put(iy, ix, best, r)
            t0 += CORNER_LEN * 0.5 * R * abs(th)
    if want_dist:
        return y0, x0, tau, dist
    return y0, x0, tau


OCCLUDE = True   # the pen's reach is limited (False: the first version, the buried half shows through)
PIXAR_CORNER = True  # corners as Pixar 2023: one width edge on the bisector, straight between (False: round, the pen turns)
CORNER_LEN = 1.0  # a corner's share of the pen's travel (0: the contour's own length, corners take no length)
MODE = 'medial'  # 'medial': Pixar 2023's ribbon trimming (own medial axis, other curves); 'light': blocked by any edge


class Contour:
    """one contour: the order of its sub-samples and their running area (in pixels), outside the fill"""
    def __init__(self, loop, R, W, H, ss, fill, edges=None, base=0):
        self.y0, self.x0, tau, dist = arrival(loop, R, W, H, ss, None, edges if OCCLUDE else None, base, True)
        hh, ww = tau.shape
        vis = 1.0 - fill[self.y0 * ss:self.y0 * ss + hh, self.x0 * ss:self.x0 * ss + ww]
        idx = np.where(np.isfinite(tau).ravel() & (vis.ravel() > 0))[0]
        order = idx[np.argsort(tau.ravel()[idx], kind='stable')]
        wgt = vis.ravel()[order] / (ss * ss)
        self.cum = np.concatenate([[0.0], np.cumsum(wgt)])   # area before each, in order
        self.order, self.wgt, self.shape = order, wgt, (hh, ww)
        self.total = self.cum[-1]
        self.R = R
        # per visible sub-sample (in `order`): v, its place on the border's centre line (area before it / size, as
        # the centre line's length = the border's area / its width), and d, its distance from the contour
        self.v = (self.cum[:-1] + 0.5 * wgt) / R
        self.d = dist.ravel()[order]
        self.vtot = self.total / R
        self.table = None
        self.tau = tau.ravel()[order]; self.P = np.array(loop, np.float64); self.edges = edges; self.base = base
        self.ss = ss

    def shown(self, frac):
        """coverage of each sub-sample (box) when the trim end is frac of this contour: the first frac * area, in order"""
        target = frac * self.total
        f = np.clip((target - self.cum[:-1]) / np.maximum(self.wgt, 1e-12), 0, 1)
        out = np.zeros(self.shape[0] * self.shape[1], np.float32); out[self.order] = f * (self.wgt * 0 + 1)
        return out.reshape(self.shape)


ROUND_STEPS = 600


def capsule(v, d, a, b, R, L):
    """the visible part of a closed contour's border for the trim window [a, b] (in v, centre-line lengths) with round
    caps inside the window (Material's CircularDrawingDelegate: the caps lie within the arc; shorter than two caps, a
    shrunk round block). The pen is a circle of radius R centred on the contour, half in the fill (the user's drawing
    position): a cap is that circle, centred at d = 0 (on the contour), radius h = R. Lengths stay those of the border's
    centre line (v). A window longer than the loop wraps round (it ends whole at L + 2h, where the two caps have met and
    filled the waist between them)"""
    h = R; c = 0.0; span = b - a
    inside = np.zeros(v.shape, bool)
    turns = range(-1, int(math.ceil((b + h) / max(L, 1e-9))) + 2)   # (a loop shorter than the caps wraps many times)
    if span <= 0:
        return inside
    if span < 2 * h:   # one dot, growing with the window, at its middle
        rad = 0.5 * span; mid = a + rad
        for k in turns:
            inside |= (v + k * L - mid) ** 2 + (d - c) ** 2 <= rad * rad
        return inside
    lo, hi = a + h, b - h
    for k in turns:
        u = v + k * L
        inside |= (u >= lo) & (u <= hi)
        inside |= (u - lo) ** 2 + (d - c) ** 2 <= h * h
        inside |= (u - hi) ** 2 + (d - c) ** 2 <= h * h
    return inside


def round_shown(c, frac):
    """round caps, the trim end frac read through the shown area: the window [0, V] is chosen so that its visible area is
    frac of the whole (a table of V -> area, V from 0 to L + 2h), so the shown area grows evenly, also while the first dot
    grows and while the two caps close the waist at the end"""
    L = c.vtot; h = c.R; vmax = L + 2 * h   # (the caps: the pen circle, radius R, see capsule)
    if c.table is None:
        Vs = np.linspace(0, vmax, ROUND_STEPS + 1)
        As = np.array([(c.wgt * capsule(c.v, c.d, 0.0, V, c.R, L)).sum() for V in Vs])
        As = np.maximum.accumulate(As)
        c.table = (Vs, As)
    Vs, As = c.table
    target = frac * As[-1]
    V = float(np.interp(target, As, Vs)) if frac < 1 else vmax
    m = capsule(c.v, c.d, 0.0, V, c.R, L)
    out = np.zeros(c.shape[0] * c.shape[1], np.float32); out[c.order[m]] = 1
    return out.reshape(c.shape)


def contour_point(P, s):
    """the point at arc length s along the closed polygon P (wrapping), and its edge"""
    B = np.roll(P, -1, 0); l = np.hypot(*(B - P).T); cum = np.concatenate([[0], np.cumsum(l)]); L = cum[-1]
    s = s % L if L > 0 else 0.0
    e = min(int(np.searchsorted(cum, s, 'right')) - 1, len(P) - 1)
    t = (s - cum[e]) / l[e] if l[e] > 0 else 0.0
    return P[e] + t * (B[e] - P[e]), e, L


def disc_shown(c, frac, W, H):
    """the user's round-cap mode (12/16): the trimmed body as for butt ends, measured by the contour's own length
    (CORNER_LEN = 0), plus the pen circle (radius R) centred on the contour at the trim end - and at the start - like a
    real pen's tip; the circle's reach blocked by the fill like light (no spill through thin parts). While the window is
    shorter than 2R the circles shrink to fit it (no full circle at once at 0 %)"""
    L = contour_point(c.P, 0.0)[2]
    s1 = frac * L
    shown = c.tau <= s1
    r = min(c.R, 0.5 * s1) if frac < 1 else c.R
    out = np.zeros(c.shape[0] * c.shape[1], np.float32)
    if frac <= 0:
        return out.reshape(c.shape)
    hh, ww = c.shape; ss = c.ss
    iy, ix = np.divmod(c.order, ww)
    px = c.x0 + (ix + 0.5) / ss; py = c.y0 + (iy + 0.5) / ss
    n = len(c.P)
    for sc in (s1, 0.0):
        q, e, _ = contour_point(c.P, sc)
        near = np.where((px - q[0]) ** 2 + (py - q[1]) ** 2 <= r * r)[0]
        if near.size:
            X = px[near][None, :]; Y = py[near][None, :]
            skip = {c.base + e, c.base + (e - 1) % n, c.base + (e + 1) % n}
            ok = seen_exact(c.edges, skip, np.full(X.shape, q[0]), np.full(X.shape, q[1]), X, Y, np.ones(X.shape, bool))[0]
            shown[near[ok]] = True
    out[c.order[shown]] = 1
    return out.reshape(c.shape)


def tip_shown(c, frac):
    """the user's round tip (12/16, as stated): Pixar's butt-end trimming as it is, its length measured on the contour
    (CORNER_LEN = 0), plus a circle of radius R centred on the contour at the trim end - the whole circle, without
    looking at the surroundings (12/16: it was limited to the pixels this contour reaches)"""
    L = contour_point(c.P, 0.0)[2]
    s1 = frac * L
    out = np.zeros(c.shape[0] * c.shape[1], np.float32)
    out[c.order[c.tau <= s1]] = 1
    out = out.reshape(c.shape)
    if frac > 0:
        hh, ww = c.shape; ss = c.ss
        py, px = np.mgrid[0:hh, 0:ww]; px = c.x0 + (px + 0.5) / ss; py = c.y0 + (py + 0.5) / ss
        q = contour_point(c.P, s1)[0]
        out[(px - q[0]) ** 2 + (py - q[1]) ** 2 <= c.R * c.R] = 1
    return out


def all_edges(loops):
    E, base = [], []
    for l in loops:
        base.append(len(E))
        for i in range(len(l)):
            a, b = l[i], l[(i + 1) % len(l)]; E.append((a[0], a[1], b[0], b[1]))
    return np.array(E, np.float64), base


def make_contours(loops, R, W, H, ss, fill):
    loops = [l for l in loops if len(l) >= 3]
    E, base = all_edges(loops)
    return [Contour(l, R, W, H, ss, fill, E, b) for l, b in zip(loops, base)]


def render(contours, W, H, ss, frac, cap='butt'):
    A = np.zeros((H * ss, W * ss), np.float32)
    for c in contours:
        s = (c.shown(frac) if cap == 'butt' else disc_shown(c, frac, W, H) if cap == 'disc' else tip_shown(c, frac)
             if cap == 'tip' else round_shown(c, frac)); hh, ww = s.shape
        sub = A[c.y0 * ss:c.y0 * ss + hh, c.x0 * ss:c.x0 * ss + ww]; np.maximum(sub, s, out=sub)
    return A


def main():
    args = parse()
    loops = lab.with_holes(lab.loops_of(args))
    W, H, ss, R = args.w, args.h, args.ss, args.size
    fill = fill_ss(loops, W, H, ss)
    contours = make_contours(loops, R, W, H, ss, fill)
    vis = 1.0 - fill
    def px(A):   # sub-samples -> pixel coverage of the border (outside the fill)
        return (A * vis).reshape(H, ss, W, ss).mean(axis=(1, 3))
    if args.frames:
        prev = None
        for k in range(args.frames + 1):
            a = px(render(contours, W, H, ss, k / args.frames))
            if prev is not None:
                d = a - prev
                print('%.4f area %9.1f step %8.1f lost %.3f' % (k / args.frames, a.sum(), d.sum(), -d[d < 0].sum()))
            prev = a
        return
    a = px(render(contours, W, H, ss, args.trimEnd))
    if args.out:
        src = np.fromfile(args.alpha, np.float32).reshape(H, W) if args.alpha else fill.reshape(H, ss, W, ss).mean(axis=(1, 3))
        lay = np.zeros((H, W, 4), np.float32); lay[..., 0] = a; lay[..., 3] = a; lay.tofile(args.out + '_layer.f32')
        rgb = np.ones((H, W, 3), np.float32) * (1 - a[..., None]) + np.array([1, 0, 0], np.float32) * a[..., None]
        rgb = rgb * (1 - src[..., None]) + 0.1 * src[..., None]
        from PIL import Image
        Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(args.out + '.png')
    print('area %.1f' % a.sum())


if __name__ == '__main__':
    main()
