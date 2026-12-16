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


def arrival(loop, R, W, H, ss):
    """for the sub-samples in the loop's reach: when the pen first covers each (the pen's travel: length along edges,
    R/2 * angle at corners - any increasing measure; only the order matters). Returns (y0, x0, tau) over a box"""
    P = np.array(loop, np.float64); n = len(P)
    x0 = max(0, int(math.floor((P[:, 0].min() - R - 1)))); x1 = min(W, int(math.ceil(P[:, 0].max() + R + 1)))
    y0 = max(0, int(math.floor((P[:, 1].min() - R - 1)))); y1 = min(H, int(math.ceil(P[:, 1].max() + R + 1)))
    gx = x0 + (np.arange((x1 - x0) * ss) + 0.5) / ss; gy = y0 + (np.arange((y1 - y0) * ss) + 0.5) / ss
    tau = np.full((len(gy), len(gx)), np.inf)
    T = np.roll(P, -1, 0) - P; L = np.hypot(T[:, 0], T[:, 1]); keep = L > 1e-12
    t = np.zeros_like(T); t[keep] = T[keep] / L[keep, None]
    nrm = np.stack([t[:, 1], -t[:, 0]], 1)           # away from the fill (outer loops clockwise, holes the other way)
    t0 = 0.0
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
            sub = tau[np.ix_(iy, ix)]; np.minimum(sub, np.where(ok, t0 + s, np.inf), out=sub); tau[np.ix_(iy, ix)] = sub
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
                ok = (r <= R) & (phi >= 0) & (phi <= abs(th))
                best = np.minimum(best, np.where(ok, t0 + 0.5 * R * phi, np.inf))
            sub = tau[np.ix_(iy, ix)]; np.minimum(sub, best, out=sub); tau[np.ix_(iy, ix)] = sub
            t0 += 0.5 * R * abs(th)
    return y0, x0, tau


class Contour:
    """one contour: the order of its sub-samples and their running area (in pixels), outside the fill"""
    def __init__(self, loop, R, W, H, ss, fill):
        self.y0, self.x0, tau = arrival(loop, R, W, H, ss)
        hh, ww = tau.shape
        vis = 1.0 - fill[self.y0 * ss:self.y0 * ss + hh, self.x0 * ss:self.x0 * ss + ww]
        idx = np.where(np.isfinite(tau).ravel() & (vis.ravel() > 0))[0]
        order = idx[np.argsort(tau.ravel()[idx], kind='stable')]
        wgt = vis.ravel()[order] / (ss * ss)
        self.cum = np.concatenate([[0.0], np.cumsum(wgt)])   # area before each, in order
        self.order, self.wgt, self.shape = order, wgt, (hh, ww)
        self.total = self.cum[-1]

    def shown(self, frac):
        """coverage of each sub-sample (box) when the trim end is frac of this contour: the first frac * area, in order"""
        target = frac * self.total
        f = np.clip((target - self.cum[:-1]) / np.maximum(self.wgt, 1e-12), 0, 1)
        out = np.zeros(self.shape[0] * self.shape[1], np.float32); out[self.order] = f * (self.wgt * 0 + 1)
        return out.reshape(self.shape)


def render(contours, W, H, ss, frac):
    A = np.zeros((H * ss, W * ss), np.float32)
    for c in contours:
        s = c.shown(frac); hh, ww = s.shape
        sub = A[c.y0 * ss:c.y0 * ss + hh, c.x0 * ss:c.x0 * ss + ww]; np.maximum(sub, s, out=sub)
    return A


def main():
    args = parse()
    loops = lab.with_holes(lab.loops_of(args))
    W, H, ss, R = args.w, args.h, args.ss, args.size
    fill = fill_ss(loops, W, H, ss)
    contours = [Contour(l, R, W, H, ss, fill) for l in loops if len(l) >= 3]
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
