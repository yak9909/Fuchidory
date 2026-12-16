"""Compare the page's approxPolyDP port (dp_js.json) with OpenCV's cv2.approxPolyDP(closed=True) on float32 contours."""
import json, os, sys
import numpy as np
import cv2

cases = json.load(open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dp_js.json')))
bad = 0
for c in cases:
    src = np.array(c['src'], np.float32).reshape(-1, 1, 2)
    ref = cv2.approxPolyDP(src, c['eps'], True).reshape(-1, 2).tolist()
    got = c['res']
    if c['err'] or got is None or len(ref) != len(got) or any(abs(a[0] - b[0]) > 0 or abs(a[1] - b[1]) > 0 for a, b in zip(ref, got)):
        bad += 1
        if bad <= 10:
            print('DIFF', c['name'], c['ri'], c['eps'], 'cv', len(ref), 'js', None if got is None else len(got), c['err'])
print('cases', len(cases), 'differ', bad, 'opencv', cv2.__version__)
