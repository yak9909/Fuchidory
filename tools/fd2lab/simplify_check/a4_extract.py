"""Cut the A-4 polygonize code out of tools/preview/fuchidory_preview.html, verbatim, as one JS block for the page.
Prints the block (LF line ends). Functions taken in source order, each from its first line to the line before the next
top-level item, so nothing is retyped."""
import re, sys
SRC = r'A:/MyProjects/After Effects/Plugin Project/Fuchidory/tools/preview/fuchidory_preview.html'
lines = open(SRC, encoding='utf-8').read().replace('\r\n', '\n').split('\n')

def take(first, last):   # 1-based inclusive line numbers
    return '\n'.join(lines[first - 1:last])

# line ranges read in the source (12/17): helpers 142-143, polyline helpers 255-331, corners 333-360, A-4 406-562
parts = [
    take(142, 143),        # clamp, hyp
    take(255, 331),        # area .. windingAt (polyline helpers)
    take(333, 360),        # A-3: turnAngles, arcTable, windowVisit, findCorners, pointAt
    take(406, 562),        # A-4: h3i, vnoise3, polyVertices, containPolygon, polygonize
]
for p, (a, b) in zip(parts, [(142, 143), (255, 331), (333, 360), (406, 562)]):
    assert p.strip(), (a, b)
block = '\n'.join(parts)
for name in ['clamp', 'hyp', 'smoothClosed', 'startOnRing', 'rotateLoop', 'windingAt', 'findCorners', 'pointAt',
             'h3i', 'vnoise3', 'polyVertices', 'containPolygon', 'polygonize', 'mapPts']:
    assert re.search(r'\b(function|const) ' + name + r'\b', block), name
sys.stdout.write(block + '\n')
