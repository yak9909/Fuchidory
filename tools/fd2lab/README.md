# fd2lab: border + trimming from the reference implementations only

A light test bed for Fuchidory2's border and trimming, built from library code with no geometry of our own:
Clipper (offset, as AE's Offset Paths) -> Skia PathMeasure.getSegment (trim, Rive's synchronized mode) -> Skia's stroker
(width, join, cap, anti-aliasing). See lab.py's docstring.

    uv venv tools/fd2lab/.venv --python 3.12
    uv pip install --python tools/fd2lab/.venv/Scripts/python.exe skia-python pyclipper numpy pillow
    tools/fd2lab/.venv/Scripts/python.exe tools/fd2lab/lab.py --poly "40,60 100,60 100,140 40,140" --w 220 --h 200 --out x --size 30 --trimEnd 0.5

Checked against AE's own Offset Paths -> Trim Paths -> Stroke (tests/ae2ref/corner2.jsx, slot.jsx, pair.jsx, ring.jsx;
frames in %LOCALAPPDATA%\fuchidory2_test\<name>): cmp_ae.py matches every frame of trim end 0 -> 100 % to a few
anti-aliasing pixels (square, L, slot, two paths, a ring's outside).

What AE showed (12/16):
- the offset line starts at the bottom edge's right end and runs clockwise (screen), whatever the input's direction
- each path is offset on its own (two paths 12 px apart: the lines cross in the gap; not merged)
- a hole path is offset outwards too (under the fill: no line in the hole). lab.py offsets an outer loop with its
  holes as one region instead, so holes get their line inside (away from the fill) - the one deliberate difference
- a slot narrower than twice the offset is closed by the offset: no line inside it, none through the bar beside it
