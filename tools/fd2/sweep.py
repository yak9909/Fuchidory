"""Fuchidory2 checks with fd2_cli (tools/.venv/Scripts/python.exe tools/fd2/sweep.py <command> ...).

  png   <out.f32> w h out.png [--layer]       straight RGBA (or premultiplied with --layer) over grey -> PNG
  shape <name> out.f32                        writes a test shape's alpha (names: SHAPES) and prints w h
  trim  <alpha.f32> w h outdir [--set k=v ...] [--steps N] [--vary end|start|offset]
        moves trimEnd (start 0) / trimStart (end 1) / the offset over N steps; reports the biggest step-to-step change of
        the drawn area and writes PNGs of the worst steps. A jump is a step whose change exceeds 20x the mean change.
  shift <shape> outdir [--set k=v ...]       moves the shape 0.37 px per step, 30 steps; reports the change of the drawn
        area and of the stroke's position (the area-weighted centre minus the shape's own shift).
  grad  <alpha.f32> w h out.png [--set ...]   colour continuity: the biggest colour change between neighbouring pixels that
        are both fully covered (cuts excluded by --exclude-near-start R), against the median change.
"""
import os, subprocess, sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
CLI = os.path.join(ROOT, 'build', 'Release', 'fd2_cli.exe')


def run(alpha_path, w, h, out, sets, layer=True):
    cmd = [CLI, '-', alpha_path, str(w), str(h), out] + (['--layer'] if layer else [])
    for s in sets:
        cmd += ['--set', s]
    r = subprocess.run(cmd, capture_output=True, text=True)
    if r.returncode:
        raise SystemExit(r.stderr)
    return float(r.stdout.split()[0])


def load(path, w, h):
    return np.fromfile(path, dtype=np.float32).reshape(h, w, 4)


def to_png(a, path, premul):
    rgb, al = a[..., :3], a[..., 3:4]
    if not premul:
        rgb = rgb * al
    grey = np.full_like(rgb, 0.35)
    img = np.clip(rgb + grey * (1 - al), 0, 1)
    Image.fromarray((img * 255 + 0.5).astype(np.uint8)).save(path)


def supersample(f, w, h, n=4):
    ys, xs = np.mgrid[0:h, 0:w].astype(np.float64)
    acc = np.zeros((h, w))
    for j in range(n):
        for i in range(n):
            acc += f(xs + (i + 0.5) / n, ys + (j + 0.5) / n)
    return (acc / (n * n)).astype(np.float32)


def shape_alpha(name, dx=0.0, dy=0.0):
    w = h = 260
    cx, cy = 130 + dx, 130 + dy
    if name == 'square':
        f = lambda x, y: ((x >= 70 + dx) & (x < 190 + dx) & (y >= 70 + dy) & (y < 190 + dy)).astype(float)
    elif name == 'cshape':
        f = lambda x, y: ((np.hypot(x - cx, y - cy) <= 80) & (np.hypot(x - cx, y - cy) > 40) & ~((x > cx) & (np.abs(y - cy) < 3))).astype(float)
    elif name == 'smallhole':
        f = lambda x, y: ((np.hypot(x - cx, y - cy) <= 70) & (np.hypot(x - cx, y - cy) > 6)).astype(float)
    elif name == 'star':
        def f(x, y):
            a = np.arctan2(y - cy, x - cx); r = np.hypot(x - cx, y - cy)
            return (r <= 55 + 35 * np.cos(5 * a)).astype(float)
    elif name == 'neck':
        f = lambda x, y: (((np.hypot(x - 85 - dx, y - cy) <= 45) | (np.hypot(x - 175 - dx, y - cy) <= 45)) | ((np.abs(y - cy) < 4) & (x > 85 + dx) & (x < 175 + dx))).astype(float)
    else:
        raise SystemExit('unknown shape ' + name)
    return supersample(f, w, h), w, h


SHAPES = ['square', 'cshape', 'smallhole', 'star', 'neck']


def args_sets(argv):
    sets, rest, i = [], [], 0
    while i < len(argv):
        if argv[i] == '--set':
            sets.append(argv[i + 1]); i += 2
        else:
            rest.append(argv[i]); i += 1
    return sets, rest


def opt(rest, name, default):
    return rest[rest.index(name) + 1] if name in rest else default


def cmd_trim(argv):
    sets, rest = args_sets(argv)
    alpha, w, h, outdir = rest[0], int(rest[1]), int(rest[2]), rest[3]
    steps = int(opt(rest, '--steps', '1000')); vary = opt(rest, '--vary', 'end')
    os.makedirs(outdir, exist_ok=True)
    tmp = os.path.join(outdir, 'tmp.f32'); areas = []
    for i in range(steps + 1):
        t = i / steps
        if vary == 'end':
            s = ['trim=1', 'trimStart=0', 'trimEnd=%.6f' % t]
        elif vary == 'start':
            s = ['trim=1', 'trimStart=%.6f' % t, 'trimEnd=1']
        else:
            s = ['trim=1', 'trimStart=0', 'trimEnd=0.5', 'trimOffsetDeg=%.6f' % (360 * t)]
        run(alpha, w, h, tmp, s + sets)
        areas.append(float(load(tmp, w, h)[..., 3].sum()))
    a = np.array(areas); d = np.abs(np.diff(a)); mean = d.mean() if d.size else 0
    worst = np.argsort(d)[::-1][:3]
    jumps = [int(i) for i in np.nonzero(d > 20 * max(mean, 1e-9))[0]]
    print('area: first %.1f last %.1f; step change mean %.2f max %.2f at step %d; jumps (>20x mean): %s' % (a[0], a[-1], mean, d.max(), int(np.argmax(d)), jumps[:20]))
    for i in worst:
        t = i / steps
        s = ['trim=1'] + (['trimStart=0', 'trimEnd=%.6f' % t] if vary == 'end' else ['trimStart=%.6f' % t, 'trimEnd=1'] if vary == 'start' else ['trimStart=0', 'trimEnd=0.5', 'trimOffsetDeg=%.6f' % (360 * t)])
        run(alpha, w, h, tmp, s + sets); to_png(load(tmp, w, h), os.path.join(outdir, 'step%04d.png' % i), True)
    os.remove(tmp)
    return jumps


def cmd_shift(argv):
    sets, rest = args_sets(argv)
    name, outdir = rest[0], rest[1]; os.makedirs(outdir, exist_ok=True)
    tmp = os.path.join(outdir, 'tmp.f32'); al = os.path.join(outdir, 'alpha.f32'); res = []
    for i in range(30):
        a, w, h = shape_alpha(name, 0.37 * i, 0.21 * i); a.tofile(al)
        run(al, w, h, tmp, sets); A = load(tmp, w, h)[..., 3]
        ys, xs = np.mgrid[0:h, 0:w]; m = A.sum()
        res.append((m, (A * xs).sum() / m - 0.37 * i, (A * ys).sum() / m - 0.21 * i))
    r = np.array(res)
    print('area min %.1f max %.1f (%.3f%%); centre x %.3f..%.3f, y %.3f..%.3f' % (r[:, 0].min(), r[:, 0].max(), 100 * (r[:, 0].max() - r[:, 0].min()) / r[:, 0].mean(), r[:, 1].min(), r[:, 1].max(), r[:, 2].min(), r[:, 2].max()))
    os.remove(tmp); os.remove(al)


def cmd_grad(argv):
    sets, rest = args_sets(argv)
    alpha, w, h, out = rest[0], int(rest[1]), int(rest[2]), rest[3]
    tmp = out + '.f32'; run(alpha, w, h, tmp, sets + ['fill=along'], layer=True); A = load(tmp, w, h)
    full = A[..., 3] > 0.999; rgb = A[..., :3] / np.maximum(A[..., 3:4], 1e-9)
    dx = np.abs(rgb[:, 1:] - rgb[:, :-1]).max(-1) * (full[:, 1:] & full[:, :-1])
    dy = np.abs(rgb[1:] - rgb[:-1]).max(-1) * (full[1:] & full[:-1])
    both = np.concatenate([dx[dx > 0], dy[dy > 0]])
    med = np.median(both) if both.size else 0
    print('neighbour colour change: median %.4f, p99 %.4f, max %.4f (%.1fx median)' % (med, np.percentile(both, 99) if both.size else 0, both.max() if both.size else 0, (both.max() / med) if med else 0))
    to_png(A, out, True); os.remove(tmp)


def main():
    c, argv = sys.argv[1], sys.argv[2:]
    if c == 'png':
        w, h = int(argv[1]), int(argv[2]); to_png(load(argv[0], w, h), argv[3], '--layer' in argv)
    elif c == 'shape':
        a, w, h = shape_alpha(argv[0]); a.tofile(argv[1]); print(w, h)
    elif c == 'trim':
        cmd_trim(argv)
    elif c == 'shift':
        cmd_shift(argv)
    elif c == 'grad':
        cmd_grad(argv)
    else:
        raise SystemExit(__doc__)


if __name__ == '__main__':
    main()
