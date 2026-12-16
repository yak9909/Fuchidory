"""cmp_ae.py <ae frames dir> <comp> <w> <h> <polys: "x,y x,y ...|x,y ..."> [lab options]: per frame, AE's stroke area (red, not
covered by the blue fill) against lab.py's (same trim end, 121 frames 0 -> 100 %), and the full frame's pixel difference"""
import sys, subprocess, numpy as np
from PIL import Image
D, comp, W, H, poly = sys.argv[1], sys.argv[2], int(sys.argv[3]), int(sys.argv[4]), sys.argv[5]
extra = sys.argv[6:]
import os, tempfile
S = tempfile.gettempdir()
PY = sys.executable
LAB = os.path.join(os.path.dirname(os.path.abspath(__file__)), "lab.py")
def load(p):
    im = Image.open(p); w, h = im.size
    return np.fromfile(p, dtype=np.uint8, count=w*h*4, offset=im.tile[0][2]).reshape(h, w, 4).astype(np.float32) / 255
for f in list(range(0, 121, 10)) + [120]:
    a = load('%s/%s_%05d.tif' % (D, comp, f)); ae = a[..., 0] * (1 - a[..., 2])   # red not covered by the blue fill
    t = f / 120
    subprocess.run([PY, LAB] + sum([['--poly', q] for q in poly.split('|')], []) + ['--w', str(W), '--h', str(H), '--out', S + '/c', '--trimEnd', str(t)] + extra, check=True, capture_output=True)
    L = np.fromfile(S + '/c_layer.f32', dtype=np.float32).reshape(H, W, 4)[..., 3]
    src = a[..., 2]; lab = L * (1 - src)
    d = np.abs(ae - lab)
    print('frame %3d: AE %8.1f lab %8.1f  |diff| sum %7.1f  px>0.1 %5d' % (f, ae.sum(), lab.sum(), d.sum(), (d > 0.1).sum()))
