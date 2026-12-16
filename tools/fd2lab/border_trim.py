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
WALLS = False   # --mode walls (the user's question, 12/16): no owner; every other contour edge, own or not, is a wall
ROUND = False   # --tip round (the user's round-tip mode, 12/17; simple only): the trim length is the original contour's
                # length (a convex corner's turn counts 0, so the corner comes out all at once when the end passes it);
                # the trim end is the contour point at that length; a disc of radius = the size centred on it and one on the start point are
                # added; a convex corner is round too (radius = the size about the corner point). Nothing else. (The flat tip is the behaviour at tag fd2lab-flat-tip.)


def parse(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--contours')
    a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--size', type=float, default=16); a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--out'); a.add_argument('--ss', type=int, default=3); a.add_argument('--frames', type=int, default=0)
    a.add_argument('--mode', choices=['simple', 'pixar', 'walls'], default='simple')
    a.add_argument('--tip', choices=['flat', 'round'], default='flat')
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
        t0 = 0.0
        for i in range(n):
            if L[i] <= 1e-12:
                continue
            a = P[i]
            s = (X - a[0]) * t[i, 0] + (Y - a[1]) * t[i, 1]; d = (X - a[0]) * nrm[i, 0] + (Y - a[1]) * nrm[i, 1]
            ok = (s >= 0) & (s <= L[i]) & (np.abs(d) <= R)
            if SIMPLE:
                pass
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
            if th > 1e-9 and SIMPLE:   # convex: the pen turns about the corner point and reaches the square corner
                v = P[j]; wx, wy = X - v[0], Y - v[1]           # (the mitre: the contour moved out by R, edges extended)
                phi = np.arctan2(nrm[i, 0] * wy - nrm[i, 1] * wx, nrm[i, 0] * wx + nrm[i, 1] * wy)
                ok = (phi >= 0) & (phi <= th) & (wx * nrm[i, 0] + wy * nrm[i, 1] <= R) & (wx * nrm[j, 0] + wy * nrm[j, 1] <= R)
                k = np.where(ok)[0]
                if ROUND:   # contour length: the corner has none, it comes out at once; round like the tip's disc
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
        reach = np.isfinite(tau)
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
        ROUND: those the pen reached by contour length frac * perimeter, plus the disc of radius R at the trim end"""
        if ROUND:
            if frac <= 0:
                return np.zeros(0, np.int64)
            c = self.tip(frac); c0 = self.tip(0.0)   # the disc at both ends: the trim end and the start
            k = (self.tau <= frac * self.perim + 1e-9) | (np.hypot(self.X - c[0], self.Y - c[1]) <= self.R) \
                | (np.hypot(self.X - c0[0], self.Y - c0[1]) <= self.R)
            return np.where(k)[0]
        return self.order[:int(round(frac * len(self.order)))]


def borders(loops, R, W, H, ss, fill):
    loops = [np.asarray(l, np.float64) for l in loops if len(l) >= 3]
    return [Border(l, R, [o for j, o in enumerate(loops) if j != i], W, H, ss, fill) for i, l in enumerate(loops)]


def render(bs, W, H, ss, frac):
    A = np.zeros((H * ss, W * ss), np.float32)
    for b in bs:
        k = b.shown(frac); A[b.idx[0][k], b.idx[1][k]] = 1
    return A


def main():
    global SIMPLE, WALLS, ROUND
    args = parse()
    SIMPLE, WALLS = args.mode == 'simple', args.mode == 'walls'
    ROUND = SIMPLE and args.tip == 'round'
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
