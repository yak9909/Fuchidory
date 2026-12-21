"""Does the background show through between the fill and the border? Fuchidory2 itself (fd2_cli render) on the effect's
comp-space inputs from tests/ae2probe (run.ps1 -Stage motion), with the underlay off and on.

Checks, at the fill's fringe pixels (0 < source alpha < 1), on the composite's alpha:
  plain   no trimming: every fringe pixel must be 1 (below 1 - 1e-4 = background shows)
  trim    trimEnd 0.37 (and a dash pass), against Fuchidory2 without the underlay: fringe pixels where trimming did not touch
          the border within 3 px must be 1; where no border is drawn within 3 px, unchanged; the cuts between, not counted
  opacity sourceOpacity 0.5: fringe pixels must be 1 - a (1 - 0.5); pixels the source covers fully unchanged (0.5)
Also: pixels with source alpha 0 are the same with and without the underlay (it only lies under the source).
usage: python seam_check.py <probe.log> [<probe.log> ...] [--fd2cli path] [--comps a,b] [--every n] [--viz dir]"""
import argparse
import re
import subprocess
import tempfile
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("logs", nargs="+")
ap.add_argument("--fd2cli", default=str(ROOT / "build" / "Release" / "fd2_cli.exe"))
ap.add_argument("--comps", default="")
ap.add_argument("--every", type=int, default=1)
ap.add_argument("--viz", default="")
ap.add_argument("--mode", default="1", help="the underlay trial to check (1 or 2)")
args = ap.parse_args()
TMP = Path(tempfile.mkdtemp(prefix="seam_"))
PAD = 24
want = set(args.comps.split(",")) if args.comps else None


def inputs(log):
    out = {}
    for line in Path(log).read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.search(r"image input (\d+)x(\d+) .* file=(.*)$", line)
        if m:
            f = m.group(3)
            mm = re.search(r"/([^/]+)__S__input__f(\d+)\.f32$", f)
            if mm and (want is None or mm.group(1) in want):
                out[(mm.group(1), int(mm.group(2)))] = (int(m.group(1)), int(m.group(2)), f)
    return out


def render(a, sets):
    h, w = a.shape
    a.astype(np.float32).tofile(TMP / "a.f32")
    cmd = [args.fd2cli, "-", str(TMP / "a.f32"), str(w), str(h), str(TMP / "o.f32"), "--set", "size=16",
           "--set", "position=outside", "--set", "composite=behind", "--set", "color=1,0.8,0,1"]
    for s in sets:
        cmd += ["--set", s]
    subprocess.run(cmd, check=True, capture_output=True)
    return np.fromfile(TMP / "o.f32", dtype=np.float32).reshape(h, w, 4)


CASES = {
    "plain": [],
    "trim": ["trim=1", "trimEnd=0.37"],
    "dash": ["dash=1", "dashLen=20", "gapLen=10"],
    "opacity": ["sourceOpacity=0.5"],
    "trim_round": ["trim=1", "trimEnd=0.37", "cap=round"],
    "trim_square": ["trim=1", "trimEnd=0.37", "cap=square"],
    "dash_round": ["dash=1", "dashLen=20", "gapLen=10", "cap=round"],
}
only = None
tot = {}
worst = {}
for log in args.logs:
    tag = Path(log).parent.name
    for (comp, fr), (w, h, f) in sorted(inputs(log).items()):
        if fr % args.every:
            continue
        a0 = np.fromfile(f, dtype=np.float32).reshape(h, w, 4)[..., 3]
        a = np.zeros((h + 2 * PAD, w + 2 * PAD), np.float32)
        a[PAD:PAD + h, PAD:PAD + w] = a0
        fringe = (a > 0) & (a < 1)
        out0 = cv2.dilate((a == 0).astype(np.uint8), np.ones((3, 3), np.uint8)) > 0
        for case, sets in CASES.items():
            off, on = render(a, sets), render(a, sets + ["underlay=" + args.mode])
            if case == "plain":
                plain_off = off
            A0, A1 = off[..., 3], on[..., 3]
            outside_changed = int((np.abs(on - off).max(-1)[a == 0] > 1e-6).sum())
            if case == "plain":
                bad = fringe & (A1 < 1 - 1e-4)
            elif case == "opacity":
                bad = fringe & (A1 < (1 - a * 0.5) - 1e-3)   # (the band itself may cover more)
                bad |= (a >= 1) & (np.abs(on - off).max(-1) > 1e-6)
            else:
                # the border fully present just outside: a fringe pixel next to an alpha-0 pixel the border covers fully
                # the oracle is Fuchidory2 without the underlay: where, 2 px around, the trimmed render equals the untrimmed
                # one, trimming did not touch the border and the fringe must be filled as in `plain`; where, 2 px around,
                # the trimmed render is the source alone (no border), the underlay must not appear; between them lies a
                # cut (its anti-aliasing), not counted
                # (3 px: where the line's place stretches near a concave corner, a cut meets the contour up to ~2 px from
                # where it crosses the pixels outside)
                k5 = np.ones((7, 7), np.uint8)
                same = np.abs(off - plain_off).max(-1) < 1e-6
                none = np.abs(off[..., 3] - a) < 1e-6
                near_full = cv2.erode(same.astype(np.uint8), k5, borderType=cv2.BORDER_CONSTANT, borderValue=1) > 0
                no_border = cv2.erode(none.astype(np.uint8), k5, borderType=cv2.BORDER_CONSTANT, borderValue=1) > 0
                bad1 = fringe & near_full & (A1 < 1 - 1e-4)
                bad2 = fringe & no_border & (np.abs(A1 - A0) > 1e-6)
                bad = bad1 | bad2
                kind = tot.setdefault((tag, case, "kinds"), [0, 0])
                kind[0] += int(bad1.sum()); kind[1] += int(bad2.sum())
                if args.viz:
                    for (yy, xx) in np.argwhere(bad1)[:2]:
                        nb = [(round(float(a[yy + dy, xx + dx]), 3), round(float(A0[yy + dy, xx + dx]), 3)) for dy in (-1, 0, 1) for dx in (-1, 0, 1)]
                        print(f"  {case} {comp} f{fr} ({xx - PAD},{yy - PAD}) a {a[yy, xx]:.3f} off {A0[yy, xx]:.3f} on {A1[yy, xx]:.3f}  3x3 (a, off) {nb}")
            before = int((fringe & (A0 < 1 - 1e-4)).sum()) if case != "opacity" else 0
            k = (tag, case)
            t = tot.setdefault(k, [0, 0, 0, 0, 1.0])
            t[0] += 1
            t[1] += int(bad.sum())
            t[2] += before
            t[3] += outside_changed
            if case in ("plain", "trim", "dash") and fringe.any():
                t[4] = min(t[4], float(A1[fringe & (near_full if case != "plain" else fringe)].min()) if (fringe & (near_full if case != "plain" else fringe)).any() else 1.0)
            if args.viz and bad.any() and (k not in worst or bad.sum() > worst[k][0]):
                worst[k] = (int(bad.sum()), comp, fr, a, off, on, bad)
for k, v in sorted(tot.items()):
    if len(k) == 3:
        print(f"{k[0]:12s} {k[1]:8s} fails next to a full border {v[0]}, underlay where no border is near {v[1]}")
for (tag, case), (n, bad, before, oc, mn) in sorted((k, v) for k, v in tot.items() if len(k) == 2):
    print(f"{tag:12s} {case:8s} frames {n:4d}  fails {bad:5d}  (fringe px below 1 without the underlay: {before})  "
          f"alpha-0 px changed {oc}  min fringe alpha with it {mn:.5f}")
if args.viz:
    Path(args.viz).mkdir(parents=True, exist_ok=True)
    for (tag, case), (nb, comp, fr, a, off, on, bad) in worst.items():
        y, x = np.argwhere(bad)[0]
        bg = np.array([0.1, 0.1, 0.4])
        for nm, o in (("off", off), ("on", on)):
            rgb = o[..., :3] * o[..., 3:4] + bg * (1 - o[..., 3:4])
            R, Z = 20, 24
            crop = rgb[max(y - R, 0):y + R, max(x - R, 0):x + R]
            img = cv2.resize((np.clip(crop, 0, 1) * 255).astype(np.uint8), None, fx=Z, fy=Z, interpolation=cv2.INTER_NEAREST)
            cv2.imwrite(str(Path(args.viz) / f"{tag}_{case}_{comp}_f{fr:03d}_{nm}.png"), img[..., ::-1])
