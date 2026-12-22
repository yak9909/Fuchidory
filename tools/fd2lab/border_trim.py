"""border_trim.py: the border, rebuilt on the user's three rules (12/16), flat ends, nothing added.

  1. where it is drawn: centred on the original contour. A pen - a segment across the contour, the size long on each
     side - moves along the contour; along an edge it stays perpendicular to it, at a corner it turns about the corner
     point from one edge's normal to the next. The half on the fill side is under the fill.
  2. how far it has got: the centre line of the border. Its length is the border's area / the size (the border has the
     size as its width), so the trim end at f shows the first f of the border's area, in the order the pen reaches it.
  3. the spill cut: Pixar 2023 3.3 (Stylizing Ribbons) - within one curve the pen is cut at the curve's medial axis
     (it reaches a point only if its foot is that point's nearest point of the curve), and it is cut where it meets any
     other curve.

Each loop on its own, start = its first vertex, outer loops clockwise (y down), holes the other way (as lab).

  border_trim.py (--poly "x,y ..." | --contours FILE) --w W --h H --size S [--trimEnd T] [--out PREFIX] [--ss 3]
                 [--frames N]
"""
import argparse, math, os, sys
import numpy as np
import skia
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lab


SIMPLE = True   # --mode simple (the user's simplification, 12/16): only rules 1 and 2, no spill cut; at a convex
                # corner the pen turns about the corner point out to the square (mitre) corner, so the corner is filled
OUTWARD = False  # --mode outward (the user's request, 12/16 night; the page shows this): SIMPLE, but along an edge the
                 # pen draws nothing opposite to the normal (the inside); nothing stops it (no walls, no owner)
BAND = False    # --mode band (the user's proposal, 12/16 night): each edge paints a band in its normal direction only
                # (outward, width R); at a convex corner the band runs on past the corner point up to the corner's
                # bisector, so the square corner (a sharp tip too) is split cleanly in two between the two edges; the
                # pen does not turn. Bands that overlap other bands are not cut, just laid over (first reached).
STOP = True     # --stop on|off (band only, an option): a band stops where it meets the fill (any contour)
WALLS = False   # --mode walls (the user's question, 12/16): no owner; every other contour edge, own or not, is a wall
PIVOT = False   # --pivot on (the user's request, 12/17; outward only): at a concave corner the pen turns about X, the
                # crossing of the two edges' outer lines (the far vertex of the region where the two bands overlap).
                # The previous edge's pen stops at F1, X's foot on it; the pen, a line through X, then turns while its
                # foot slides along the contour F1 -> corner point -> F2 (X's foot on the next edge), sweeping the
                # quadrilateral X F1 v F2; the next edge's pen goes on from F2. The overlap counts in the length.
                # The flat tip = --mode outward --pivot on (tag fd2lab-flat-tip).
ROUND = False   # --tip round (the round tip, tag fd2lab-round-tip; = --mode simple, the pen centred on the contour): the
                # trim length is the original contour's length (a convex corner counts 0 and comes out at once when the
                # end passes it); a corner, convex or concave, is round (radius = the size about the corner point); a disc of radius
                # = the size is added at both ends (the start point and the contour point at the trim length).
STRAIGHT = False  # --corner straight (the user's request 12/18, with --mode simple, the flat tip): ターニングポイント1 (tag
                  # fd2lab-turning-square-corner: the pen centred on the contour, length area / R) with the pen never
                  # turning at a corner (the corner mode 直線, spec 2026-12-16 border-trim-corners 2.1, as chosen on 12/17
                  # at 8ad528c). Concave: the bands just overlap. Convex: the previous edge's pen (both sides) goes on
                  # straight past the corner point and stops at the next edge's outer line (w.n_j <= R), only in the corner
                  # (before the next edge's start, w.t_j <= 0), then the next edge's. Sharp (th > 90 deg): the rest is
                  # filled by the next edge run straight back before the corner point from the previous edge's outer line
                  # (w.n_p <= R), its pen starting there.
                  # 12/20 (the user): rebuilt as StraightBorder - the progress line as the centre, made thick by the
                  # size (width R centred on the contour), the trim length the contour's length, not masked.


def parse(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--contours')
    a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--size', type=float, default=16); a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--out'); a.add_argument('--ss', type=int, default=3); a.add_argument('--frames', type=int, default=0)
    a.add_argument('--mode', choices=['simple', 'outward', 'band', 'pixar', 'walls'], default='simple')
    a.add_argument('--stop', choices=['on', 'off'], default='on')
    a.add_argument('--pivot', choices=['on', 'off'], default='off')
    a.add_argument('--tip', choices=['flat', 'round'], default='flat')
    a.add_argument('--corner', choices=['turn', 'straight'], default='turn')
    return a.parse_args(argv)


def fill_ss(loops, W, H, ss):
    s = skia.Surface(W * ss, H * ss); c = s.getCanvas(); c.clear(skia.ColorTRANSPARENT); c.scale(ss, ss)
    p = skia.Path(); [p.addPath(lab.skia_path(l)) for l in loops if len(l) >= 3]
    c.drawPath(p, skia.Paint(AntiAlias=False, Color=skia.ColorBLACK))
    return s.makeImageSnapshot().toarray()[..., 3] > 127


def dist_to_loop(P, X, Y):
    """distance from each (X, Y) to the closed polygon P"""
    d = np.full(X.shape, np.inf)
    for a, b in zip(P, np.roll(P, -1, 0)):
        v = b - a; l2 = float(v @ v)
        if l2 <= 0:
            continue
        t = np.clip(((X - a[0]) * v[0] + (Y - a[1]) * v[1]) / l2, 0, 1)
        d = np.minimum(d, np.hypot(X - a[0] - t * v[0], Y - a[1] - t * v[1]))
    return d


def crosses(edges, fx, fy, X, Y):
    """the segment (fx, fy) -> (X, Y) properly crosses one of `edges` (E, 4)"""
    hit = np.zeros(X.shape, bool)
    for cx, cy, dx, dy in edges:
        o1 = (X - fx) * (cy - fy) - (Y - fy) * (cx - fx); o2 = (X - fx) * (dy - fy) - (Y - fy) * (dx - fx)
        o3 = (dx - cx) * (fy - cy) - (dy - cy) * (fx - cx); o4 = (dx - cx) * (Y - cy) - (dy - cy) * (X - cx)
        hit |= (o1 * o2 < 0) & (o3 * o4 < 0)
    return hit


class Border:
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); n = len(P); self.R = R
        reach = R
        if SIMPLE:   # the square corner reaches R / cos(th / 2) from the corner point
            Tt = np.roll(P, -1, 0) - P; Lt = np.hypot(*Tt.T); m = Lt > 1e-12
            nn = np.stack([Tt[m, 1], -Tt[m, 0]], 1) / Lt[m, None]; nj = np.roll(nn, -1, 0)
            th = np.arctan2(nn[:, 0] * nj[:, 1] - nn[:, 1] * nj[:, 0], (nn * nj).sum(1))
            if (th > 1e-9).any():
                reach = max(R, R / math.cos(th[th > 1e-9].max() / 2))
        x0 = max(0, int(math.floor(P[:, 0].min() - reach - 1))); x1 = min(W, int(math.ceil(P[:, 0].max() + reach + 1)))
        y0 = max(0, int(math.floor(P[:, 1].min() - reach - 1))); y1 = min(H, int(math.ceil(P[:, 1].max() + reach + 1)))
        self.box = (x0, y0, x1, y1)
        gy, gx = np.mgrid[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        out = ~fill[y0 * ss:y1 * ss, x0 * ss:x1 * ss]           # only what shows: outside the fill
        X = (gx + 0.5) / ss; Y = (gy + 0.5) / ss
        X, Y = X[out], Y[out]; self.idx = (gy[out], gx[out])
        dself = dist_to_loop(P, X, Y)
        oth = np.array([[a[0], a[1], b[0], b[1]] for Q in others for a, b in zip(Q, np.roll(np.asarray(Q), -1, 0))]).reshape(-1, 4)
        own = np.array([[a[0], a[1], b[0], b[1]] for a, b in zip(P, np.roll(P, -1, 0))])
        tau = np.full(X.shape, np.inf)
        T = np.roll(P, -1, 0) - P; L = np.hypot(*T.T); t = T / np.maximum(L, 1e-12)[:, None]
        nrm = np.stack([t[:, 1], -t[:, 0]], 1)                  # away from the fill
        valid = [i for i in range(n) if L[i] > 1e-12]
        nxt = {valid[k]: valid[(k + 1) % len(valid)] for k in range(len(valid))}
        cut_end = {i: 0.0 for i in valid}; cut_start = {i: 0.0 for i in valid}; Xc = {}
        if PIVOT:
            for i in valid:
                j = nxt[i]
                th = math.atan2(nrm[i, 0] * nrm[j, 1] - nrm[i, 1] * nrm[j, 0], nrm[i] @ nrm[j])
                if th < -1e-9:   # concave: X = v + R (n_i + n_j) / (1 + n_i.n_j), the outer lines' crossing
                    v = P[j]; w = R * (nrm[i] + nrm[j]) / (1 + nrm[i] @ nrm[j])
                    Xc[i] = v + w
                    cut_end[i] = -(w @ t[i])                    # F1 is this far before v on edge i
                    cut_start[j] = w @ t[j]                     # F2 is this far after v on edge j
        t0 = 0.0
        for i in range(n):
            if L[i] <= 1e-12:
                continue
            a = P[i]
            s = (X - a[0]) * t[i, 0] + (Y - a[1]) * t[i, 1]; d = (X - a[0]) * nrm[i, 0] + (Y - a[1]) * nrm[i, 1]
            ok = (s >= cut_start[i]) & (s <= L[i] - cut_end[i]) & (np.abs(d) <= R)
            if SIMPLE:
                if OUTWARD:
                    ok &= d >= 0                                # nothing opposite to the normal
            elif not WALLS:
                ok &= np.abs(d) <= dself + 1e-9                 # Pixar: cut at the own medial axis
            else:
                ok &= d >= 0   # the fill-side half is under the fill; at a sharp vertex it would graze out past it
            k = np.where(ok)[0]
            if k.size and not SIMPLE:
                fx = a[0] + s[k] * t[i, 0]; fy = a[1] + s[k] * t[i, 1]
                if WALLS:   # every contour edge but the pen's own is a wall
                    k = k[~crosses(np.delete(own, i, 0), fx, fy, X[k], Y[k])] if n > 1 else k
                    fx = a[0] + s[k] * t[i, 0]; fy = a[1] + s[k] * t[i, 1]
                if len(oth):
                    k = k[~crosses(oth, fx, fy, X[k], Y[k])]     # Pixar: cut where it meets another curve
            tau[k] = np.minimum(tau[k], t0 + s[k])
            t0 += L[i]
            j = (i + 1) % n
            while L[j] <= 1e-12:
                j = (j + 1) % n
            th = math.atan2(nrm[i, 0] * nrm[j, 1] - nrm[i, 1] * nrm[j, 0], nrm[i, 0] * nrm[j, 0] + nrm[i, 1] * nrm[j, 1])
            if i in Xc:   # concave, PIVOT: the quadrilateral X F1 v F2, ordered by the foot of the line X -> point
                v = P[j]; xc = Xc[i]
                si = (X - P[i][0]) * t[i, 0] + (Y - P[i][1]) * t[i, 1]; di = (X - P[i][0]) * nrm[i, 0] + (Y - P[i][1]) * nrm[i, 1]
                sj = (X - v[0]) * t[j, 0] + (Y - v[1]) * t[j, 1]; dj = (X - v[0]) * nrm[j, 0] + (Y - v[1]) * nrm[j, 1]
                ok = (di >= 0) & (dj >= 0) & (si >= L[i] - cut_end[i]) & (sj <= cut_start[j])
                k = np.where(ok)[0]
                with np.errstate(divide='ignore', invalid='ignore'):
                    li = R / (R - di[k]); fx = xc[0] + li * (X[k] - xc[0]); fy = xc[1] + li * (Y[k] - xc[1])
                    fsi = (fx - P[i][0]) * t[i, 0] + (fy - P[i][1]) * t[i, 1]     # foot on edge i's line
                    lj = R / (R - dj[k]); gx_ = xc[0] + lj * (X[k] - xc[0]); gy_ = xc[1] + lj * (Y[k] - xc[1])
                    fsj = (gx_ - v[0]) * t[j, 0] + (gy_ - v[1]) * t[j, 1]         # foot on edge j's line
                on_i = np.isfinite(fsi) & (fsi <= L[i])
                tk = np.where(on_i, t0 - L[i] + fsi, t0 + np.where(np.isfinite(fsj), fsj, cut_start[j]))
                tau[k] = np.minimum(tau[k], tk)
            if th > 1e-9 and SIMPLE:   # convex: the pen turns about the corner point and reaches the square corner
                v = P[j]; wx, wy = X - v[0], Y - v[1]           # (the mitre: the contour moved out by R, edges extended)
                phi = np.arctan2(nrm[i, 0] * wy - nrm[i, 1] * wx, nrm[i, 0] * wx + nrm[i, 1] * wy)
                ok = (phi >= 0) & (phi <= th) & (wx * nrm[i, 0] + wy * nrm[i, 1] <= R) & (wx * nrm[j, 0] + wy * nrm[j, 1] <= R)
                k = np.where(ok)[0]
                if ROUND:   # contour length: the corner has none, it comes out at once; round like the end discs
                    k = k[np.hypot(wx[k], wy[k]) <= R]
                    tau[k] = np.minimum(tau[k], t0)
                else:
                    tau[k] = np.minimum(tau[k], t0 + 0.5 * R * phi[k])   # order only; the length is area / R
                    t0 += 0.5 * R * th
            elif th > 1e-9:                                     # convex: the pen turns about the corner point
                v = P[j]; wx, wy = X - v[0], Y - v[1]; r = np.hypot(wx, wy)
                phi = np.arctan2(nrm[i, 0] * wy - nrm[i, 1] * wx, nrm[i, 0] * wx + nrm[i, 1] * wy)
                ok = (r <= R) & (phi >= 0) & (phi <= th)
                if not WALLS:
                    ok &= r <= dself + 1e-9
                k = np.where(ok)[0]
                if k.size and WALLS:
                    k = k[~crosses(np.delete(own, [i, j], 0), np.full(k.size, v[0]), np.full(k.size, v[1]), X[k], Y[k])]
                if k.size and len(oth):
                    k = k[~crosses(oth, np.full(k.size, v[0]), np.full(k.size, v[1]), X[k], Y[k])]
                tau[k] = np.minimum(tau[k], t0 + 0.5 * R * phi[k])   # order only; the corner's share of the travel
                t0 += 0.5 * R * th
            if ROUND and th < -1e-9:   # round tip, concave: the same disc about the corner point (the pen's fill-side
                v = P[j]                # half turns here; on a thin line it shows on the far side), length 0
                k = np.where(np.hypot(X - v[0], Y - v[1]) <= R)[0]
                tau[k] = np.minimum(tau[k], t0)
        reach = np.isfinite(tau)
        # PIVOT: the border's length, how far the pen goes (edges + the convex corners' centre-line arcs R / 2 x the turn;
        # the last time, as a concave start corner's quadrilateral comes after the last edge)
        self.total = float(tau[reach].max()) if reach.any() else 0.0
        self.order = np.where(reach)[0][np.argsort(tau[reach], kind='stable')]
        self.cell = 1.0 / (ss * ss)                             # area of a sub-sample, px^2
        self.length = len(self.order) * self.cell / R           # the border's centre-line length
        self.tau, self.X, self.Y = tau, X, Y
        keep = L > 1e-12
        self.cum = np.concatenate([[0.0], np.cumsum(L[keep])]); self.seg = [(P[i], t[i]) for i in range(n) if keep[i]]
        self.perim = float(self.cum[-1])

    def tip(self, frac):
        """the contour point at length frac * perimeter (from the first vertex, along the contour)"""
        Lf = frac * self.perim
        k = min(int(np.searchsorted(self.cum, Lf, side='right')) - 1, len(self.seg) - 1)
        a, tt = self.seg[k]
        return a + (Lf - self.cum[k]) * tt

    def shown(self, frac):
        """the sub-samples shown at trim end `frac`: the first frac of the border's area, i.e. of its centre line;
        ROUND: those the pen reached by contour length frac * perimeter, plus a disc of radius R at both ends;
        PIVOT (the flat tip, 12/17): those the pen reached by the border's length frac * its own length (inner contours
        the same as outer)"""
        if PIVOT:
            return np.where(self.tau <= frac * self.total + 1e-9)[0]
        if ROUND:
            if frac <= 0:
                return np.zeros(0, np.int64)
            c = self.tip(frac); c0 = self.tip(0.0)
            k = (self.tau <= frac * self.perim + 1e-9) | (np.hypot(self.X - c[0], self.Y - c[1]) <= self.R) \
                | (np.hypot(self.X - c0[0], self.Y - c0[1]) <= self.R)
            return np.where(k)[0]
        return self.order[:int(round(frac * len(self.order)))]


def blocked(edges, fx, fy, X, Y, eps=1e-7):
    """the segment (fx, fy) -> (X, Y) meets one of `edges` (E, 4) anywhere but at its start (fx, fy): touching a vertex
    or running along an edge counts (closed test), so a pen through a vertex or along a side cannot slip through"""
    hit = np.zeros(np.broadcast(X, fx).shape, bool)
    rx = X - fx; ry = Y - fy; rl = np.maximum(np.hypot(rx, ry), 1e-300)
    for cx, cy, dx, dy in edges:
        ex, ey = dx - cx, dy - cy; el = math.hypot(ex, ey)
        if el <= 1e-12:
            continue
        qx = cx - fx; qy = cy - fy
        den = rx * ey - ry * ex
        par = np.abs(den) <= 1e-12 * rl * el
        with np.errstate(divide='ignore', invalid='ignore'):
            u = (qx * ey - qy * ex) / den; v = (qx * ry - qy * rx) / den
        hit |= ~par & (u * rl > eps) & (u <= 1 + 1e-12) & (v >= -1e-12) & (v <= 1 + 1e-12)
        col = par & (np.abs(qx * ry - qy * rx) <= 1e-9 * rl)          # parallel and on the same line
        if col.any():
            with np.errstate(divide='ignore', invalid='ignore', under='ignore'):
                tc = (qx * rx + qy * ry) / rl**2; td = ((dx - fx) * rx + (dy - fy) * ry) / rl**2
            hit |= col & (np.maximum(np.minimum(tc, td), eps / rl) <= np.minimum(np.maximum(tc, td), 1))
    return hit


class BandBorder:
    """--mode band: per edge, the band in the normal direction (0 <= d <= R) over the edge; at a convex end it runs on
    past the corner point while the point is on this edge's side of the corner's bisector (w.n_i >= w.n_j: the half
    of the square corner bounded by this edge's offset line), at a concave end it stops at the corner point (the bands
    overlap there and are laid over, not cut). Order: along the edge, from the start of its band to its end; the length
    is the area / R as before. STOP: the pen (foot on the edge's line -> point, along the normal) stops at any contour."""
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); n = len(P); self.R = R
        T = np.roll(P, -1, 0) - P; L = np.hypot(*T.T); t = T / np.maximum(L, 1e-12)[:, None]
        nrm = np.stack([t[:, 1], -t[:, 0]], 1)                  # away from the fill
        valid = [i for i in range(n) if L[i] > 1e-12]
        nxt = {valid[k]: valid[(k + 1) % len(valid)] for k in range(len(valid))}
        prv = {valid[k]: valid[k - 1] for k in range(len(valid))}
        turn = lambda i, j: math.atan2(nrm[i, 0] * nrm[j, 1] - nrm[i, 1] * nrm[j, 0], nrm[i] @ nrm[j])
        ext_end, ext_start, tip = {}, {}, R
        for i in valid:
            j, p = nxt[i], prv[i]
            th = turn(i, j)   # convex end: the square corner's tip w = R (n_i + n_j) / (1 + n_i.n_j); its reach along t_i
            ext_end[i] = max(0.0, R * (nrm[i] + nrm[j]) @ t[i] / (1 + nrm[i] @ nrm[j])) if th > 1e-9 else 0.0
            th0 = turn(p, i)
            ext_start[i] = max(0.0, -R * (nrm[p] + nrm[i]) @ t[i] / (1 + nrm[p] @ nrm[i])) if th0 > 1e-9 else 0.0
            if th > 1e-9:
                tip = max(tip, R / math.cos(th / 2))
        x0 = max(0, int(math.floor(P[:, 0].min() - tip - 1))); x1 = min(W, int(math.ceil(P[:, 0].max() + tip + 1)))
        y0 = max(0, int(math.floor(P[:, 1].min() - tip - 1))); y1 = min(H, int(math.ceil(P[:, 1].max() + tip + 1)))
        self.box = (x0, y0, x1, y1)
        gy, gx = np.mgrid[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        out = ~fill[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        X = (gx + 0.5) / ss; Y = (gy + 0.5) / ss
        X, Y = X[out], Y[out]; self.idx = (gy[out], gx[out])
        own = np.array([[a[0], a[1], b[0], b[1]] for a, b in zip(P, np.roll(P, -1, 0))])
        oth = np.array([[a[0], a[1], b[0], b[1]] for Q in others for a, b in zip(Q, np.roll(np.asarray(Q), -1, 0))]).reshape(-1, 4)
        tau = np.full(X.shape, np.inf); base = 0.0
        for i in valid:
            a = P[i]; e = P[(i + 1) % n]; j, p = nxt[i], prv[i]
            s = (X - a[0]) * t[i, 0] + (Y - a[1]) * t[i, 1]; d = (X - a[0]) * nrm[i, 0] + (Y - a[1]) * nrm[i, 1]
            ok = (d >= 0) & (d <= R) & (s >= -ext_start[i]) & (s <= L[i] + ext_end[i])
            if ext_end[i] > 0:   # past the end: this edge's half of the square corner
                wx, wy = X - e[0], Y - e[1]
                ok &= (s <= L[i]) | (wx * nrm[i, 0] + wy * nrm[i, 1] >= wx * nrm[j, 0] + wy * nrm[j, 1])
            if ext_start[i] > 0:   # before the start: this edge's half of the corner at its start
                wx, wy = X - a[0], Y - a[1]
                ok &= (s >= 0) | (wx * nrm[i, 0] + wy * nrm[i, 1] >= wx * nrm[p, 0] + wy * nrm[p, 1])
            k = np.where(ok)[0]
            if STOP and k.size:
                wl_ = np.concatenate([np.delete(own, i, 0), oth]) if len(oth) else np.delete(own, i, 0)
                k = k[~blocked(wl_, a[0] + s[k] * t[i, 0], a[1] + s[k] * t[i, 1], X[k], Y[k])]
            tau[k] = np.minimum(tau[k], base + ext_start[i] + s[k])
            base += ext_start[i] + L[i] + ext_end[i]
        r = np.isfinite(tau)
        self.order = np.where(r)[0][np.argsort(tau[r], kind='stable')]
        self.cell = 1.0 / (ss * ss); self.length = len(self.order) * self.cell / R

    def shown(self, frac):
        return self.order[:int(round(frac * len(self.order)))]


class StraightBorder:
    """--mode simple --corner straight (ターニングポイント1（角で回さない）, the user 12/20): the 100% border is fixed
    first - a plain stroke of width R centred on the contour (h = R / 2 each side) with mitre joins - and is the mask;
    the trim shows it in the order a pen (width R, across the edge) sweeps it. Along an edge the pen runs on straight
    past the corner point until the corner's mitre tip is filled, then the next edge's pen starts back at the tip and
    goes on inward (what is filled stays). So each edge is lengthened at both ends by the reach of the mitre along it
    (the kite's farthest vertex, A = s.h n_i, M = s.h (n_i + n_j) / (1 + n_i.n_j), B = s.h n_j, s = the turn's sign:
    the tip is on the outer side at a convex corner, on the fill side at a concave one), and the trim length is the
    lengthened path; trim f shows the mask's pixels the pen has reached by f x that length. Not masked by the original
    (drawn under it)."""
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); n = len(P); self.R = R; h = 0.5 * R
        T = np.roll(P, -1, 0) - P; L = np.hypot(*T.T); t = T / np.maximum(L, 1e-12)[:, None]
        nrm = np.stack([t[:, 1], -t[:, 0]], 1)                  # away from the fill
        valid = [i for i in range(n) if L[i] > 1e-12]
        nxt = {valid[k]: valid[(k + 1) % len(valid)] for k in range(len(valid))}
        prv = {valid[k]: valid[k - 1] for k in range(len(valid))}
        turn = lambda i, j: math.atan2(nrm[i, 0] * nrm[j, 1] - nrm[i, 1] * nrm[j, 0], nrm[i] @ nrm[j])
        kite = {}                                               # the mitre's vertices (from the corner point) per corner i -> j
        tip = h * math.sqrt(2)
        for i in valid:
            j = nxt[i]; th = turn(i, j)
            if abs(th) > 1e-9:
                sg = 1.0 if th > 0 else -1.0
                kite[i] = (sg, [sg * h * nrm[i], sg * h * (nrm[i] + nrm[j]) / (1 + nrm[i] @ nrm[j]), sg * h * nrm[j]])
                tip = max(tip, h / math.cos(abs(th) / 2))
        ext_end = {i: max([0.0] + [float(w @ t[i]) for w in kite[i][1]]) if i in kite else 0.0 for i in valid}
        ext_start = {i: max([0.0] + [float(-(w @ t[i])) for w in kite[prv[i]][1]]) if prv[i] in kite else 0.0 for i in valid}
        x0 = max(0, int(math.floor(P[:, 0].min() - tip - 1))); x1 = min(W, int(math.ceil(P[:, 0].max() + tip + 1)))
        y0 = max(0, int(math.floor(P[:, 1].min() - tip - 1))); y1 = min(H, int(math.ceil(P[:, 1].max() + tip + 1)))
        self.box = (x0, y0, x1, y1)
        gy, gx = np.mgrid[y0 * ss:y1 * ss, x0 * ss:x1 * ss]
        X = (gx + 0.5) / ss; Y = (gy + 0.5) / ss
        X, Y = X.ravel(), Y.ravel(); self.idx = (gy.ravel(), gx.ravel())   # not masked by the original: inside too
        S, D = {}, {}
        final = np.zeros(X.shape, bool)                         # the 100% border: the edges' rectangles and the mitres
        for i in valid:
            a = P[i]; S[i] = (X - a[0]) * t[i, 0] + (Y - a[1]) * t[i, 1]; D[i] = (X - a[0]) * nrm[i, 0] + (Y - a[1]) * nrm[i, 1]
            final |= (np.abs(D[i]) <= h) & (S[i] >= 0) & (S[i] <= L[i])
            if i in kite:
                j = nxt[i]; sg = kite[i][0]; e = P[(i + 1) % n]; wx, wy = X - e[0], Y - e[1]
                final |= (wx * t[i, 0] + wy * t[i, 1] >= 0) & (wx * t[j, 0] + wy * t[j, 1] <= 0) \
                    & (sg * (wx * nrm[i, 0] + wy * nrm[i, 1]) <= h) & (sg * (wx * nrm[j, 0] + wy * nrm[j, 1]) <= h)
        # 12/20 (the user): no stall at a corner, by calculation, not by comparing pixels. The pen (the segment |u| <= h
        # across the edge) at s is wholly inside what the pen of edge i swept - the rectangle |d_i| <= h,
        # -ext_start_i <= s_i <= L_i + ext_end_i - when both its ends are (the rectangle is convex), and the s where an
        # end is inside is a line's interval in it. Before the corner point the next edge's pen only crosses the mitre
        # and edge i's band, both inside that rectangle, so it is cut whole; past it, up to where an end leaves. The last
        # edge's end the same way against the first edge's (drawn first). Each edge runs from beg to end.
        def inside(o, dirv, i):     # the s interval where o + s dirv is inside edge i's swept rectangle
            lo, hi = -np.inf, np.inf
            for c0, c1, a_, b_ in (((o - P[i]) @ nrm[i], dirv @ nrm[i], -h, h),
                                   ((o - P[i]) @ t[i], dirv @ t[i], -ext_start[i], L[i] + ext_end[i])):
                if abs(c1) < 1e-12:
                    if not (a_ - 1e-9 <= c0 <= b_ + 1e-9):
                        return 1.0, -1.0
                    continue
                s1, s2 = (a_ - c0) / c1, (b_ - c0) / c1
                lo, hi = max(lo, min(s1, s2)), min(hi, max(s1, s2))
            return lo, hi
        beg = {i: -ext_start[i] for i in valid}; end = {i: L[i] + ext_end[i] for i in valid}
        for j in valid[1:]:         # the start of each edge after the first, against the edge before it
            i = prv[j]; v = P[j]
            iv = [inside(v + u * nrm[j], t[j], i) for u in (-h, h)]
            lo, hi = max(iv[0][0], iv[1][0]), min(iv[0][1], iv[1][1])
            if lo <= 1e-9 and hi >= 0:
                beg[j] = min(hi, L[j])
            else:
                beg[j] = 0.0
        if len(valid) > 1:          # the last edge's end, against the first edge
            i, j = valid[0], valid[-1]; v = P[j]
            iv = [inside(v + u * nrm[j], t[j], i) for u in (-h, h)]
            lo, hi = max(iv[0][0], iv[1][0]), min(iv[0][1], iv[1][1])
            end[j] = max(lo, beg[j]) if lo <= L[j] + 1e-9 and hi >= L[j] - 1e-9 else L[j]
        tau = np.full(X.shape, np.inf); base = 0.0
        for i in valid:                                         # the pen along the lengthened edge, in the mask
            k = np.where(final & (np.abs(D[i]) <= h) & (S[i] >= beg[i]) & (S[i] <= end[i]))[0]
            tau[k] = np.minimum(tau[k], base - beg[i] + S[i][k])
            base += end[i] - beg[i]
        self.tau, self.total = tau, base

    def shown(self, frac):
        if frac <= 0:
            return np.zeros(0, np.int64)
        return np.where(self.tau <= frac * self.total + 1e-9)[0]


class StraightRoundBorder:
    """--mode simple --tip round --corner straight (ターニングポイント1（角で回さない・先端が丸い）, the user 12/23): the
    mask is StraightBorder's (the 100% border, mitre joins); the pen is a disc of radius h = R / 2, its centre going along
    each edge from the corner point and straight on past the next one until the corner's mitre is filled. With s along and
    d across the edge, the disc reaches (s, d) when its centre is at s - sqrt(h^2 - d^2): over the mitre's kite this is
    largest at the tip (s = h tan(|th| / 2), |d| = h), so that is the length added at a corner. The next edge starts at
    the corner point: the disc there is filled already, and any further one leaves the previous edge's band, so nothing
    stalls. The start is the disc about the first point; its mitre is filled by the last edge. Past a corner point the
    disc shows only in that corner's mitre and its two edges' rectangles."""
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); self.R = R; h = 0.5 * R
        P = P[np.hypot(*(np.roll(P, -1, 0) - P).T) > 1e-12]; n = len(P)
        T = np.roll(P, -1, 0) - P; L = np.hypot(*T.T); t = T / L[:, None]; nrm = np.stack([t[:, 1], -t[:, 0]], 1)
        nj = np.roll(nrm, -1, 0); th = np.arctan2(nrm[:, 0] * nj[:, 1] - nrm[:, 1] * nj[:, 0], (nrm * nj).sum(1))
        ext = h * np.tan(np.abs(th) / 2); tip = max(h * math.sqrt(2), float((h / np.cos(np.abs(th) / 2)).max()))
        x0 = max(0, int(math.floor(P[:, 0].min() - tip - 1))); x1 = min(W, int(math.ceil(P[:, 0].max() + tip + 1)))
        y0 = max(0, int(math.floor(P[:, 1].min() - tip - 1))); y1 = min(H, int(math.ceil(P[:, 1].max() + tip + 1)))
        gy, gx = np.mgrid[y0 * ss:y1 * ss, x0 * ss:x1 * ss]; X = ((gx + 0.5) / ss).ravel(); Y = ((gy + 0.5) / ss).ravel()
        self.idx = (gy.ravel(), gx.ravel()); S, D, rect, kite = [], [], [], []
        for i in range(n):
            wx, wy = X - P[i, 0], Y - P[i, 1]; S.append(wx * t[i, 0] + wy * t[i, 1]); D.append(wx * nrm[i, 0] + wy * nrm[i, 1])
            rect.append((np.abs(D[i]) <= h) & (S[i] >= 0) & (S[i] <= L[i]))
        for i in range(n):
            j = (i + 1) % n; sg = 1.0 if th[i] > 0 else -1.0
            kite.append((S[i] >= L[i]) & (S[j] <= 0) & (sg * D[i] <= h) & (sg * D[j] <= h) if abs(th[i]) > 1e-9 else np.zeros(X.shape, bool))
        final = np.any(rect, 0) | np.any(kite, 0); tau = np.full(X.shape, np.inf); base = 0.0
        for i in range(n):
            j = (i + 1) % n; q = np.sqrt(np.maximum(h * h - D[i] ** 2, 0)); a = S[i] - q
            ok = final & (np.abs(D[i]) <= h) & (S[i] + q >= 0) & (a <= L[i] + ext[i]) & ((a <= L[i]) | kite[i] | rect[i] | rect[j])
            tau = np.where(ok, np.minimum(tau, base + np.maximum(a, 0)), tau); base += L[i] + ext[i]
        self.tau, self.total, self.final = tau, base, final

    shown = StraightBorder.shown


def borders(loops, R, W, H, ss, fill):
    loops = [np.asarray(l, np.float64) for l in loops if len(l) >= 3]
    if STRAIGHT and ROUND:
        return [StraightRoundBorder(l, R, None, W, H, ss, fill) for l in loops]
    if STRAIGHT:
        return [StraightBorder(l, R, None, W, H, ss, fill) for l in loops]
    if BAND:
        return [BandBorder(l, R, [o for j, o in enumerate(loops) if j != i], W, H, ss, fill) for i, l in enumerate(loops)]
    return [Border(l, R, [o for j, o in enumerate(loops) if j != i], W, H, ss, fill) for i, l in enumerate(loops)]


def render(bs, W, H, ss, frac):
    A = np.zeros((H * ss, W * ss), np.float32)
    for b in bs:
        k = b.shown(frac); A[b.idx[0][k], b.idx[1][k]] = 1
    return A


def main():
    global SIMPLE, WALLS, BAND, STOP, OUTWARD, PIVOT, ROUND, STRAIGHT
    args = parse()
    SIMPLE, WALLS, BAND, STOP = args.mode in ('simple', 'outward'), args.mode == 'walls', args.mode == 'band', args.stop == 'on'
    OUTWARD = args.mode == 'outward'
    PIVOT = OUTWARD and args.pivot == 'on'
    ROUND = args.mode == 'simple' and args.tip == 'round'
    STRAIGHT = args.mode == 'simple' and args.corner == 'straight'
    loops = lab.with_holes(lab.loops_of(args))
    W, H, ss, R = args.w, args.h, args.ss, args.size
    fill = fill_ss(loops, W, H, ss)
    bs = borders(loops, R, W, H, ss, fill)
    px = lambda A: A.reshape(H, ss, W, ss).mean(axis=(1, 3))
    if args.frames:
        prev = None
        for k in range(args.frames + 1):
            a = px(render(bs, W, H, ss, k / args.frames))
            if prev is not None:
                d = a - prev
                print('%.4f area %9.1f step %8.1f lost %.3f' % (k / args.frames, a.sum(), d.sum(), -d[d < 0].sum()))
            prev = a
        return
    a = px(render(bs, W, H, ss, args.trimEnd))
    if args.out:
        from PIL import Image
        src = fill.reshape(H, ss, W, ss).mean(axis=(1, 3))
        rgb = np.ones((H, W, 3), np.float32) * (1 - a[..., None]) + np.array([1, 0, 0], np.float32) * a[..., None]
        rgb = rgb * (1 - src[..., None]) + 0.1 * src[..., None]
        Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(args.out + '.png')
    print('area %.1f' % a.sum())


if __name__ == '__main__':
    main()
