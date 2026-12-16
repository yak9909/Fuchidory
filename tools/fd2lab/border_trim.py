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
                # corner the pen turns about the corner point as CORNER says (docs/superpowers/specs/
                # 2026-12-16-fuchidory2-border-trim-corners.md)
CORNER = 'round'  # --corner, SIMPLE only: 'turn' = the pen turns about the corner point out to the square (mitre)
                  # corner; 'round' = it turns with its length kept at R (a round corner, a sector of radius R)
LAYERED = False  # --mode layered (the user's rule, 12/16): each independent shape (an outer loop and its holes) is
                 # bordered as if the other shapes were not there, and the borders are laid over each other; within
                 # a shape the pen runs outward from the contour only and stops where it meets the shape's own
                 # contour (it never passes through its own fill). Corners as SIMPLE (CORNER).
WALLS = False   # --mode walls (the user's question, 12/16): no owner; every other contour edge, own or not, is a wall


def parse(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--contours')
    a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--size', type=float, default=16); a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--out'); a.add_argument('--ss', type=int, default=3); a.add_argument('--frames', type=int, default=0)
    a.add_argument('--mode', choices=['simple', 'layered', 'pixar', 'walls'], default='simple')
    a.add_argument('--corner', choices=['turn', 'round'], default='round')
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


def blocked(edges, fx, fy, X, Y, eps=1e-7):
    """the segment (fx, fy) -> (X, Y) meets one of `edges` (E, 4) anywhere but at its start (fx, fy): touching a vertex
    or running along an edge counts (closed test), so a pen through a vertex or along a side cannot slip through"""
    hit = np.zeros(X.shape, bool)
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


def inside_pt(pt, Q):
    """even-odd: the point is inside the closed polygon Q"""
    c = False; Q = np.asarray(Q)
    for a, b in zip(Q, np.roll(Q, -1, 0)):
        if (a[1] > pt[1]) != (b[1] > pt[1]) and pt[0] < a[0] + (b[0] - a[0]) * (pt[1] - a[1]) / (b[1] - a[1]):
            c = not c
    return c


def shapes_of(loops):
    """independent shapes: each outer loop (even depth) with the holes directly inside it -> lists of loop indices"""
    cont = [[j for j in range(len(loops)) if j != i and inside_pt(loops[i][0], loops[j])] for i in range(len(loops))]
    depth = [len(c) for c in cont]
    owner = list(range(len(loops)))
    for i in range(len(loops)):
        if depth[i] % 2:   # a hole: its shape is the innermost loop containing it
            owner[i] = max(cont[i], key=lambda j: depth[j])
    return [[i for i in range(len(loops)) if owner[i] == o] for o in range(len(loops)) if owner[o] == o]


class Border:
    def __init__(self, P, R, others, W, H, ss, fill):
        P = np.asarray(P, np.float64); n = len(P); self.R = R
        reach = R
        if SIMPLE and CORNER == 'turn':   # the square corner reaches R / cos(th / 2) from the corner point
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
            if LAYERED:   # outward only, stopped by the shape's own contour (own edges but this one, its holes)
                ok &= d >= 0
                k = np.where(ok)[0]
                if k.size:
                    wl_ = np.concatenate([np.delete(own, i, 0), oth]) if len(oth) else np.delete(own, i, 0)
                    k = k[~blocked(wl_, a[0] + s[k] * t[i, 0], a[1] + s[k] * t[i, 1], X[k], Y[k])]
                ok = np.zeros(X.shape, bool); ok[k] = True
            elif SIMPLE:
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
                ok = (phi >= 0) & (phi <= th)
                if CORNER == 'round':                           # the pen keeps its length: a sector of radius R
                    ok &= np.hypot(wx, wy) <= R
                else:
                    ok &= (wx * nrm[i, 0] + wy * nrm[i, 1] <= R) & (wx * nrm[j, 0] + wy * nrm[j, 1] <= R)
                k = np.where(ok)[0]
                if LAYERED and k.size:   # stopped by the shape's own contour but the two edges at the corner
                    wl_ = np.delete(own, [i, j], 0)
                    if len(oth):
                        wl_ = np.concatenate([wl_, oth])
                    if len(wl_):
                        k = k[~blocked(wl_, v[0], v[1], X[k], Y[k])]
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

    def shown(self, frac):
        """the sub-samples shown at trim end `frac`: the first frac of the border's area, i.e. of its centre line"""
        return self.order[:int(round(frac * len(self.order)))]


def borders(loops, R, W, H, ss, fill):
    loops = [np.asarray(l, np.float64) for l in loops if len(l) >= 3]
    if LAYERED:   # each shape on its own: the other shapes are not there (neither walls nor fill), borders laid over
        out = []
        for sh in shapes_of(loops):
            sfill = fill_ss([loops[i] for i in sh], W, H, ss)
            out += [Border(loops[i], R, [loops[j] for j in sh if j != i], W, H, ss, sfill) for i in sh]
        return out
    return [Border(l, R, [o for j, o in enumerate(loops) if j != i], W, H, ss, fill) for i, l in enumerate(loops)]


def render(bs, W, H, ss, frac):
    A = np.zeros((H * ss, W * ss), np.float32)
    for b in bs:
        k = b.shown(frac); A[b.idx[0][k], b.idx[1][k]] = 1
    return A


def main():
    global SIMPLE, WALLS, CORNER, LAYERED
    args = parse()
    SIMPLE, WALLS, CORNER = args.mode in ('simple', 'layered'), args.mode == 'walls', args.corner
    LAYERED = args.mode == 'layered'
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
