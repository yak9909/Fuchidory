"""Trim sweep of the current Fuchidory (fd_cli) against Fuchidory2 (fd2_cli) on the same alpha and settings.
  compare_fd1.py <alpha.f32> w h outdir [--steps N] [--size S] [--cap round|butt|square] [--join round|miter]
For each step the trim end moves 0 -> 100 %; prints, per engine, the step-to-step change of the drawn alpha (mean, max,
how many steps exceed 5x / 10x the median step) and writes PNGs of each engine's worst step (before and after)."""
import os, subprocess, sys
import numpy as np
from PIL import Image

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
FD1 = os.path.join(ROOT, 'build', 'Release', 'fd_cli.exe')
FD2 = os.path.join(ROOT, 'build', 'Release', 'fd2_cli.exe')


def opt(argv, name, default):
    return argv[argv.index(name) + 1] if name in argv else default


def fd1(alpha, w, h, out, t, size, cap, join, tmp):
    txt = os.path.join(tmp, 'fd1.txt')
    with open(txt, 'w') as f:
        f.write(f"width {size}\njoin {join}\nmiter 4\nfill solid\ncolor #ffffff\nblur 0\npolyOn false\nhtOn false\n"
                f"trimOn true\ntrimStart 0\ntrimEnd {100 * t:.6f}\ntrimOff 0\ncap {cap}\ncompMode behind\nborderOp 100\nsrcOp 100\n")
    r = subprocess.run([FD1, txt, alpha, str(w), str(h), out], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('fd_cli: ' + r.stderr)
    return np.fromfile(out, dtype=np.uint8).reshape(h, w, 4).astype(np.float64) / 255


def fd2(alpha, w, h, out, t, size, cap, join):
    r = subprocess.run([FD2, '-', alpha, str(w), str(h), out, '--set', f'size={size}', '--set', f'cap={cap}', '--set', f'join={join}',
                        '--set', 'trim=1', '--set', 'trimStart=0', '--set', f'trimEnd={t:.6f}'], capture_output=True, text=True)
    if r.returncode:
        raise SystemExit('fd2_cli: ' + r.stderr)
    return np.fromfile(out, dtype=np.float32).reshape(h, w, 4).astype(np.float64)


def png(a, path):
    al = a[..., 3:4]; rgb = a[..., :3] * al + 0.35 * (1 - al)
    Image.fromarray((np.clip(rgb, 0, 1) * 255 + 0.5).astype(np.uint8)).save(path)


def main():
    argv = sys.argv[1:]
    alpha, w, h, outdir = argv[0], int(argv[1]), int(argv[2]), argv[3]
    steps, size = int(opt(argv, '--steps', '200')), float(opt(argv, '--size', '16'))
    cap, join = opt(argv, '--cap', 'round'), opt(argv, '--join', 'round')
    os.makedirs(outdir, exist_ok=True)
    capfd1 = {'round': 'round', 'butt': 'butt', 'square': 'square'}[cap]
    for name in ('fd1', 'fd2'):
        tmp = os.path.join(outdir, name + '.out'); areas = []
        for i in range(steps + 1):
            t = i / steps
            a = fd1(alpha, w, h, tmp, t, size, capfd1, join, outdir) if name == 'fd1' else fd2(alpha, w, h, tmp, t, size, cap, join)
            areas.append(a[..., 3].sum())
        d = np.diff(np.array(areas)); ad = np.abs(d); med = np.median(ad)
        worst = int(ad.argmax())
        print(f"{name}: step change mean {ad.mean():.1f} median {med:.1f} max {ad.max():.1f} at step {worst}; "
              f"steps over 5x median {int((ad > 5 * med).sum())}, over 10x {int((ad > 10 * med).sum())}; decreasing steps {int((d < -1).sum())} {[(int(i), round(float(d[i]), 1)) for i in np.nonzero(d < -1)[0]][:10]}")
        for j in (worst, worst + 1):
            t = j / steps
            a = fd1(alpha, w, h, tmp, t, size, capfd1, join, outdir) if name == 'fd1' else fd2(alpha, w, h, tmp, t, size, cap, join)
            png(a, os.path.join(outdir, f'{name}_step{j:04d}.png'))
        os.remove(tmp)


if __name__ == '__main__':
    main()
