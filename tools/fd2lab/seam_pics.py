"""Pictures for the fd2lab page's seam section: Fuchidory2 (fd2_cli) without the underlay, with the first trial
(underlay=1) and the second (underlay=2), on AE's text input and on a trimmed disc with caps. For each case and mode:
<case>_<mode>.png (fill white, border yellow over dark blue: blue shows where the background comes through) and
<case>_<mode>_leak.png (grey picture, fringe pixels the background shows through in red, 20x amplified).
Also cases.json (name, label, size, counts per mode).
usage: python seam_pics.py <probe.log> <out dir> [--fd2cli path]"""
import argparse
import json
import re
import subprocess
import tempfile
from pathlib import Path

import cv2
import numpy as np

ROOT = Path(__file__).resolve().parents[2]
ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("out")
ap.add_argument("--fd2cli", default=str(ROOT / "build" / "Release" / "fd2_cli.exe"))
args = ap.parse_args()
out = Path(args.out)
out.mkdir(parents=True, exist_ok=True)
TMP = Path(tempfile.mkdtemp(prefix="seampics_"))


def text_input(comp, fr):
    for line in Path(args.log).read_text(encoding="utf-8", errors="replace").splitlines():
        m = re.search(r"image input (\d+)x(\d+) .* file=(.*" + comp + r"__S__input__f%03d\.f32)$" % fr, line.strip())
        if m:
            w, h, f = int(m.group(1)), int(m.group(2)), m.group(3)
            a = np.fromfile(f, dtype=np.float32).reshape(h, w, 4)[..., 3]
            P = np.zeros((h + 40, w + 40), np.float32)
            P[20:20 + h, 20:20 + w] = a
            return P
    raise SystemExit("no input " + comp)


def disc():
    N = 150
    yy, xx = np.mgrid[0:N, 0:N]
    sub = (np.arange(4) + 0.5) / 4
    a = np.zeros((N, N), np.float32)
    for sy in sub:
        for sx in sub:
            a += ((xx + sx - 75.3) ** 2 + (yy + sy - 74.7) ** 2) <= 45 ** 2
    return a / 16


def render(a, sets):
    h, w = a.shape
    a.astype(np.float32).tofile(TMP / "a.f32")
    cmd = [args.fd2cli, "-", str(TMP / "a.f32"), str(w), str(h), str(TMP / "o.f32"), "--set", "size=16", "--set", "color=1,0.8,0,1"]
    for s in sets:
        cmd += ["--set", s]
    subprocess.run(cmd, check=True, capture_output=True)
    return np.fromfile(TMP / "o.f32", dtype=np.float32).reshape(h, w, 4)


text = text_input("text_move", 10)
D = disc()
CASES = [
    ("text", "AE のテキスト（トリミングなし）", text, []),
    ("text_trim", "AE のテキスト（トリミング 0〜37%）", text, ["trim=1", "trimEnd=0.37"]),
    ("text_dash", "AE のテキスト（破線 20/10）", text, ["dash=1", "dashLen=20", "gapLen=10"]),
    ("disc_square", "円のトリミング（四角い線端）", D, ["trim=1", "trimStart=0.1", "trimEnd=0.35", "cap=square"]),
    ("disc_round", "円のトリミング（丸い線端）", D, ["trim=1", "trimStart=0.1", "trimEnd=0.35", "cap=round"]),
]
BG = np.array([0.1, 0.1, 0.4])
meta = []
for name, label, a, sets in CASES:
    fringe = (a > 0) & (a < 1)
    counts = {}
    for mode in (0, 1, 2):
        o = render(a, sets + ["underlay=%d" % mode])
        A = o[..., 3]
        rgb = o[..., :3] * A[..., None] + BG * (1 - A[..., None])
        cv2.imwrite(str(out / f"{name}_{mode}.png"), (np.clip(rgb, 0, 1) * 255).round().astype(np.uint8)[..., ::-1])
        # the background shows through a fringe pixel by 1 - A (only where the border is next to it: some border coverage
        # in the 3x3 around, so the fill's edges away from any border are not marked)
        near = cv2.dilate(((a == 0) & (A > 1e-3)).astype(np.uint8), np.ones((3, 3), np.uint8)) > 0
        leak = np.where(fringe & near, 1 - A, 0)
        grey = rgb.mean(-1, keepdims=True) * 0.55 + 0.2
        k = np.clip(leak * 20, 0, 1)[..., None]
        lk = grey * (1 - k) + np.array([0.95, 0.1, 0.1]) * k
        cv2.imwrite(str(out / f"{name}_{mode}_leak.png"), (np.clip(lk, 0, 1) * 255).round().astype(np.uint8)[..., ::-1])
        counts[str(mode)] = {"px": int((leak > 1e-3).sum()), "max": round(float(leak.max()), 3)}
    meta.append({"name": name, "label": label, "w": int(a.shape[1]), "h": int(a.shape[0]), "counts": counts})
    print(name, counts)
(out / "cases.json").write_text(json.dumps(meta, ensure_ascii=False, indent=1), encoding="utf-8")
