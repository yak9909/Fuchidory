"""fd2lab: a border with trimming, built only from the reference implementations (no geometry of our own).

  outline:  the contours (polygons) as given
  'O' (AE: Offset Paths -> Trim Paths -> Stroke; adobe-first-vertex.md):
     1. offset the contours to the border's centre line with Clipper (ClipperOffset, the chosen join; the union cleans
        overlaps as AE's Offset Paths does)
     2. trim each contour of that line by its own length: Skia's PathMeasure.getSegment, the span past the start point
        continuing connected (Rive's trim_path.cpp, synchronized mode)
     3. stroke it with Skia's stroker (width = size, join, cap, anti-aliased)
  'T' (AE: Trim Paths -> Stroke under the fill; Lottie BaseStrokeContent, Skia, redraw): trim the contour itself, stroke
     it twice the border's reach wide, the source drawn over it.
The source (the fill) is drawn over the stroke in both (Fuchidory2's "behind").

  lab.py (--poly "x,y x,y ..." [--poly ...] | --contours FILE) --w W --h H --out PREFIX [options]
  --contours: one loop per line, "x0 y0 x1 y1 ..." (fd2_cli's FD2_CONTOURS dump)
  --alpha F32: the source's alpha (w x h float32) to draw over the stroke; else the polygons are filled by Skia
Writes PREFIX.png (the stroke in red under the source in dark grey, over white) and PREFIX_layer.f32 (the stroke alone,
premultiplied RGBA float32), and prints the stroke's area.
"""
import argparse
import numpy as np
import pyclipper
import skia

SC = 1000.0   # Clipper works on integers


def parse_args(argv=None):
    a = argparse.ArgumentParser()
    a.add_argument('--poly', action='append', default=[])
    a.add_argument('--contours')
    a.add_argument('--alpha')
    a.add_argument('--w', type=int, required=True)
    a.add_argument('--h', type=int, required=True)
    a.add_argument('--out', required=True)
    a.add_argument('--mode', default='O', choices=['O', 'T'])
    a.add_argument('--size', type=float, default=16)
    a.add_argument('--dist', type=float, default=0)
    a.add_argument('--pos', default='outside', choices=['outside', 'center', 'inside'])
    a.add_argument('--join', default='round', choices=['round', 'miter', 'bevel'])
    a.add_argument('--miter', type=float, default=4)
    a.add_argument('--cap', default='butt', choices=['butt', 'round', 'square'])
    a.add_argument('--trimStart', type=float, default=0)
    a.add_argument('--trimEnd', type=float, default=1)
    a.add_argument('--trimOffset', type=float, default=0, help='degrees, as AE / Lottie / Rive')
    a.add_argument('--turn', default='cw', choices=['cw', 'input'])
    a.add_argument('--start', default='bottomright',
                   help="each loop's start point: 'bottomright' (AE's Offset Paths), 'first' (Clipper's), 'topleft', or 'x,y' "
                        "(its vertex nearest that point)")
    return a.parse_args(argv)


def loops_of(args):
    L = []
    for p in args.poly:
        L.append([tuple(map(float, q.split(','))) for q in p.split()])
    if args.contours:
        for line in open(args.contours):
            v = list(map(float, line.split()))
            if len(v) >= 6:
                L.append(list(zip(v[0::2], v[1::2])))
    return L


def inside(pt, loop):
    x, y = pt; c = False; n = len(loop)
    for i in range(n):
        (x0, y0), (x1, y1) = loop[i], loop[(i + 1) % n]
        if (y0 > y) != (y1 > y) and x < x0 + (x1 - x0) * (y - y0) / (y1 - y0):
            c = not c
    return c


def regions(loops):
    """each outer loop with the holes directly inside it (loops as with_holes leaves them)"""
    depth = [sum(1 for j, m in enumerate(loops) if j != i and inside(l[0], m)) for i, l in enumerate(loops)]
    regs = []
    for i, l in enumerate(loops):
        if depth[i] % 2:
            continue
        holes = [m for j, m in enumerate(loops) if depth[j] == depth[i] + 1 and inside(m[0], l)]
        regs.append([l] + holes)
    return regs


def with_holes(loops):
    """outer loops clockwise (y down), holes - inside an odd number of others - the other way (the nesting OpenCV's
    findContours hierarchy gives; Clipper and Skia's non-zero fill then see holes as holes)"""
    out = []
    for i, l in enumerate(loops):
        depth = sum(1 for j, m in enumerate(loops) if j != i and inside(l[0], m))
        want_cw = depth % 2 == 0
        out.append(l if (area2(l) > 0) == want_cw else l[::-1])
    return out


def centre_offset(args):
    """the border's centre line, signed (+ away from the fill), and the stroke's width"""
    S, D = args.size, args.dist
    return {'outside': D + S / 2, 'center': D, 'inside': -(D + S / 2)}[args.pos], S


def clipper_offset(loops, delta, join, miter):
    jt = {'round': pyclipper.JT_ROUND, 'miter': pyclipper.JT_MITER, 'bevel': pyclipper.JT_SQUARE}[join]
    # (Clipper 1 has no bevel; JT_SQUARE is its nearest. Miter: Clipper squares past the limit, as Clipper2)
    co = pyclipper.PyclipperOffset(miter, 0.02 * SC)
    co.AddPaths([[(round(x * SC), round(y * SC)) for x, y in l] for l in loops], jt, pyclipper.ET_CLOSEDPOLYGON)
    out = co.Execute(delta * SC)
    return [[(x / SC, y / SC) for x, y in l] for l in out]


def area2(loop):
    return sum(loop[i][0] * loop[(i + 1) % len(loop)][1] - loop[(i + 1) % len(loop)][0] * loop[i][1] for i in range(len(loop)))


def start_at(loop, how):
    if how == 'first':
        return loop
    if how == 'topleft':
        k = min(range(len(loop)), key=lambda i: (loop[i][1], loop[i][0]))
    elif how == 'bottomright':   # AE's Offset Paths output (tests/ae2ref corner2, slot, pair): the bottom edge's right end
        k = max(range(len(loop)), key=lambda i: (round(loop[i][1], 3), loop[i][0]))
    else:
        px, py = map(float, how.split(','))
        k = min(range(len(loop)), key=lambda i: (loop[i][0] - px) ** 2 + (loop[i][1] - py) ** 2)
    return loop[k:] + loop[:k]


def turn(lines, loops, how):
    """the offset line's direction. 'cw': its outer loops clockwise on screen (y down), as AE's Offset Paths gives them
    whatever way the input runs (seen: tests/ae2ref corner2 and slot); 'input': as the input's (largest) loop runs.
    Holes run the other way (Clipper keeps outer and hole loops opposite)"""
    if not lines:
        return lines
    big_out = max(lines, key=lambda l: abs(area2(l)))
    want = area2(max(loops, key=lambda l: abs(area2(l)))) > 0 if how == 'input' else True   # (area2 > 0: clockwise, y down)
    return [l[::-1] for l in lines] if (area2(big_out) > 0) != want else lines


def skia_path(loop):
    p = skia.Path()
    p.moveTo(*loop[0])
    for q in loop[1:]:
        p.lineTo(*q)
    p.close()
    return p


def trim_loop(path, s, e, off, dst):
    """Rive trim_path.cpp, TrimPathMode::synchronized, for one contour (start / end in 0..1, offset in turns).
    (skia-python's getSegment replaces its dst instead of appending as C++ Skia does: each piece goes to its own path
    and is added; a piece that goes on past the start point of a closed contour is added connected - kExtend, as
    getSegment(..., startWithMoveTo = false))"""
    m = skia.PathMeasure(path, False)
    L = m.getLength()
    if L <= 0:
        return
    roff = ((off % 1.0) + 1.0) % 1.0
    a, b = L * (s + roff), L * (e + roff)
    if b < a:
        a, b = b, a
    if a >= L:
        a -= L
        b -= L
    piece = skia.Path()
    m.getSegment(a, b, piece, True)
    while b > L:
        a = 0
        b -= L
        more = skia.Path()
        m.getSegment(a, b, more, True)
        piece.addPath(more, skia.Path.kExtend_AddPathMode if m.isClosed() else skia.Path.kAppend_AddPathMode)
    if s == 0.0 and e == 1.0 and m.isClosed():
        piece.close()
    dst.addPath(piece)


def render(args, loops):
    W, H = args.w, args.h
    dc, S = centre_offset(args)
    if args.mode == 'O':
        # AE's Offset Paths moves each path on its own (tests/ae2ref/pair.jsx: two paths of one group 12 px apart, offset
        # 15: the lines cross in the gap, not merged). Its holes it moves outwards too (ring.jsx: no line in the hole);
        # here an outer loop and its holes are offset as one region, so holes shrink, away from the fill (W3C outer)
        lines = []
        for reg in regions(loops):
            lines += turn(clipper_offset(reg, dc, args.join, args.miter), reg, args.turn)
        width = S
    else:
        lines, width = loops, 2 * max(abs(args.dist), abs(args.dist + (S if args.pos == 'outside' else S / 2 if args.pos == 'center' else -S)))
    trimmed = skia.Path()
    s0, s1 = min(args.trimStart, args.trimEnd), max(args.trimStart, args.trimEnd)
    for l in lines:
        if len(l) < 2:
            continue
        trim_loop(skia_path(start_at(l, args.start)), s0, s1, args.trimOffset / 360.0, trimmed)
    paint = skia.Paint(AntiAlias=True, Style=skia.Paint.kStroke_Style, StrokeWidth=width, Color=skia.ColorRED)
    paint.setStrokeJoin({'round': skia.Paint.kRound_Join, 'miter': skia.Paint.kMiter_Join, 'bevel': skia.Paint.kBevel_Join}[args.join])
    paint.setStrokeCap({'butt': skia.Paint.kButt_Cap, 'round': skia.Paint.kRound_Cap, 'square': skia.Paint.kSquare_Cap}[args.cap])
    paint.setStrokeMiter(args.miter)
    surf = skia.Surface(W, H)   # N32 premultiplied
    c = surf.getCanvas()
    c.clear(skia.ColorTRANSPARENT)
    if s1 > s0:
        c.drawPath(trimmed, paint)
    layer = surf.makeImageSnapshot().toarray().astype(np.float32) / 255.0   # BGRA or RGBA by platform: alpha is [3]
    A = layer[..., 3]
    # the source over the stroke (Fuchidory2 "behind"); inside: only within the source
    if args.alpha:
        src = np.fromfile(args.alpha, dtype=np.float32).reshape(H, W)
    else:
        s2 = skia.Surface(W, H); c2 = s2.getCanvas(); c2.clear(skia.ColorTRANSPARENT)
        fp = skia.Path(); [fp.addPath(skia_path(l)) for l in loops if len(l) >= 3]
        c2.drawPath(fp, skia.Paint(AntiAlias=True, Color=skia.ColorBLACK))
        src = s2.makeImageSnapshot().toarray().astype(np.float32)[..., 3] / 255.0
    if args.pos == 'inside':
        A = A * src
    lay = np.zeros((H, W, 4), np.float32); lay[..., 0] = A; lay[..., 3] = A   # red, premultiplied
    lay.tofile(args.out + '_layer.f32')
    rgb = np.ones((H, W, 3), np.float32)
    rgb = rgb * (1 - A[..., None]) + np.array([1, 0, 0], np.float32) * A[..., None]
    if args.pos != 'inside':
        rgb = rgb * (1 - src[..., None]) + 0.1 * src[..., None]
    from PIL import Image
    Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(args.out + '.png')
    return A


if __name__ == '__main__':
    args = parse_args()
    A = render(args, with_holes(loops_of(args)))
    print('area %.1f' % A.sum())
