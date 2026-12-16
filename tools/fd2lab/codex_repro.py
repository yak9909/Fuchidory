"""codex_repro.py: the border + trim Codex (gpt-6.3-astra, xhigh) wrote with no context, in an isolated folder (12/16,
C:\\codex-isolated\\outline-20261216\\index.html), ported step by step to Python to test it on the hard shapes:
  1. exact distance from the opaque pixels (alpha >= 128): Felzenszwalb's lower envelope of parabolas, columns then rows
     (index.html distanceField, 236-270)
  2. the level line at gap + width / 2 + 0.5 by marching squares on the pixel grid (contours, 273-317; render, 465-467)
  3. each line's start: its top-left point, clockwise; trimmed by length (measure, trimRange, trace: 319-377)
  4. stroked width wide, round joins, the chosen cap (render 470-474), the source drawn over it (476)
Here with Skia for the stroke (Codex: a browser canvas).

  codex_repro.py (--poly ...) --w W --h H --width 30 --gap 0 --trimEnd T --out PREFIX [--cap round]
"""
import argparse, os, sys
import numpy as np
import skia
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import lab


def distance_field(alpha):
    h, w = alpha.shape
    far = w * w + h * h + 1
    dist = np.where(alpha >= 128, 0.0, float(far))
    def transform(f):
        n = len(f); v = np.zeros(n, np.int64); z = np.zeros(n + 1); k = 0
        v[0] = 0; z[0] = -np.inf; z[1] = np.inf
        for q in range(1, n):
            while True:
                p = v[k]; s = ((f[q] + q * q) - (f[p] + p * p)) / (2 * (q - p))
                if s > z[k]:
                    break
                k -= 1
            k += 1; v[k] = q; z[k] = s; z[k + 1] = np.inf
        out = np.empty(n); k = 0
        for q in range(n):
            while z[k + 1] < q:
                k += 1
            out[q] = (q - v[k]) ** 2 + f[v[k]]
        return out
    for x in range(w):
        dist[:, x] = transform(dist[:, x])
    for y in range(h):
        dist[y, :] = transform(dist[y, :])
    return np.sqrt(dist)


def contours(field, level):
    h, w = field.shape; f = field.ravel(); links = {}
    def join(a, b):
        links.setdefault(a, []).append(b); links.setdefault(b, []).append(a)
    for y in range(h - 1):
        for x in range(w - 1):
            i = y * w + x
            m = (1 if f[i] < level else 0) | (2 if f[i + 1] < level else 0) | (4 if f[i + w + 1] < level else 0) | (8 if f[i + w] < level else 0)
            if m in (0, 15):
                continue
            t = 2 * i; l = t + 1; r = t + 3; b = t + 2 * w
            if m in (1, 14): join(l, t)
            elif m in (2, 13): join(t, r)
            elif m in (3, 12): join(l, r)
            elif m in (4, 11): join(r, b)
            elif m in (6, 9): join(t, b)
            elif m in (7, 8): join(l, b)
            else:
                c = (f[i] + f[i + 1] + f[i + w] + f[i + w + 1]) / 4
                if (m == 5) == (c < level): join(t, r); join(b, l)
                else: join(t, l); join(r, b)
    paths = []
    while links:
        first = next(iter(links)); edge = first; prev = -1; pts = []
        while True:
            i = edge >> 1; vert = edge & 1; j = i + (w if vert else 1)
            u = (level - f[i]) / (f[j] - f[i])
            pts.append((i % w + 0.5 + (0 if vert else u), i // w + 0.5 + (u if vert else 0)))
            pair = links.pop(edge)
            nxt = pair[1] if pair[0] == prev else pair[0]
            prev, edge = edge, nxt
            if edge == first or edge not in links:
                break
        if len(pts) > 2:
            paths.append(pts)
    return paths


def measure(pts):
    """index.html measure: start at the top-left point; positive signed area runs forward, else backward"""
    n = len(pts); area = sum(pts[i][0] * pts[(i + 1) % n][1] - pts[(i + 1) % n][0] * pts[i][1] for i in range(n))
    top = min(range(n), key=lambda i: (pts[i][1], pts[i][0])); d = -1 if area < 0 else 1
    return [pts[(top + d * i) % n] for i in range(n)]


def main():
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[]); a.add_argument('--w', type=int, required=True); a.add_argument('--h', type=int, required=True)
    a.add_argument('--width', type=float, default=30); a.add_argument('--gap', type=float, default=0)
    a.add_argument('--trimEnd', type=float, default=1); a.add_argument('--cap', default='round'); a.add_argument('--out')
    args = a.parse_args()
    W, H = args.w, args.h
    loops = lab.with_holes([[tuple(map(float, q.split(','))) for q in p.split()] for p in args.poly])
    s = skia.Surface(W, H); c = s.getCanvas(); c.clear(skia.ColorTRANSPARENT)
    p = skia.Path(); [p.addPath(lab.skia_path(l)) for l in loops]
    c.drawPath(p, skia.Paint(AntiAlias=True, Color=skia.ColorBLACK))
    alpha = s.makeImageSnapshot().toarray()[..., 3].astype(np.float64)
    field = distance_field(alpha)
    lines = [measure(l) for l in contours(field, args.gap + args.width / 2 + 0.5)]
    trimmed = skia.Path()
    for l in lines:
        lab.trim_loop(lab.skia_path(l), 0.0, args.trimEnd, 0.0, trimmed)
    paint = skia.Paint(AntiAlias=True, Style=skia.Paint.kStroke_Style, StrokeWidth=args.width, Color=skia.ColorRED)
    paint.setStrokeJoin(skia.Paint.kRound_Join); paint.setStrokeCap(skia.Paint.kRound_Cap if args.cap == 'round' else skia.Paint.kButt_Cap)
    s2 = skia.Surface(W, H); c2 = s2.getCanvas(); c2.clear(skia.ColorTRANSPARENT)
    if args.trimEnd > 0:
        c2.drawPath(trimmed, paint)
    A = s2.makeImageSnapshot().toarray()[..., 3].astype(np.float32) / 255
    src = alpha.astype(np.float32) / 255
    vis = A * (1 - src)
    band = ((field > 0) & (field <= args.gap + args.width)).astype(np.float32) * (1 - src)
    print('area %.1f  border %.1f  missing(border>0.5, drawn<0.5) %d' % (vis.sum(), band.sum(), int(((band > 0.5) & (vis < 0.5)).sum())))
    if args.out:
        rgb = np.ones((H, W, 3), np.float32) * (1 - vis[..., None]) + np.array([1, 0, 0], np.float32) * vis[..., None]
        rgb = rgb * (1 - src[..., None]) + 0.1 * src[..., None]
        miss = (band > 0.5) & (vis < 0.5); rgb[miss] = [0, 0.6, 1]
        from PIL import Image
        Image.fromarray((np.clip(rgb, 0, 1) * 255 + .5).astype(np.uint8)).resize((W * 2, H * 2), Image.NEAREST).save(args.out + '.png')


if __name__ == '__main__':
    main()
