"""Trim one-sided polygon borders. Standard library, Python 3.10+.

    python trim_border.py
    python trim_border.py STAR 15 15.5 17
    python trim_border.py "30,30 200,30 140,180" 35 --maps

Import trim_border(shape, f) for a pair of [y][x] arrays. To render many
frames, use prepare(shape) once and then result.mask(f) / result.png(f, path).
"""

import argparse
import colorsys
import csv
from dataclasses import dataclass
import math
from pathlib import Path
import struct
import zlib

from cases import CASES
from geometry import (Q, HALF, add, sub, mul, dot, det, norm, edges, parse,
                      outward_signs, raster, pixels, split)

FRAMES = (2, 5, 8, 10, 15, 20, 30, 50, 75, 100)
OUT = Path(__file__).resolve().parent / "out"
PAPER = (250, 251, 253)
FILL = (154, 161, 172)
INK = ((0, 119, 173), (232, 93, 42), (20, 158, 104), (143, 83, 197))


def pigment(i):
    if i < len(INK):
        return INK[i]
    return tuple(round(v*255) for v in colorsys.hsv_to_rgb(i*0.61803398875 % 1, .78, .8))


def write_png(path, width, height, rgb):
    """PNG, RGB8 with no interpolation or coverage rounding."""
    def chunk(key, payload):
        return (struct.pack(">I", len(payload)) + key + payload +
                struct.pack(">I", zlib.crc32(key + payload)))
    stride = 3*width
    assert len(rgb) == stride*height
    data = b"".join(b"\0" + rgb[i:i+stride] for i in range(0, len(rgb), stride))
    header = struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0)
    Path(path).write_bytes(b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header) +
                           chunk(b"IDAT", zlib.compress(data, 6)) + chunk(b"IEND", b""))


@dataclass
class Piece:
    ring: int
    index: int             # edge i or the convex turn immediately after it
    kind: str
    support: list
    start: float
    length: float
    origin: tuple
    axis: tuple
    normal: tuple
    ahead: float = 0.
    end_axis: tuple = ()
    end_normal: tuple = ()
    radius: float = 0.
    total: float = 0.

    def time(self, x, y):
        rx, ry = x-self.origin[0], y-self.origin[1]
        u = rx*self.axis[0] + ry*self.axis[1]
        if self.kind == "edge":
            # Close the outgoing cross sections already reached by the
            # previous end face. No cap is EVER subtracted from a prefix.
            # Keep the original duration of the edge. Move uniformly over
            # its remaining length, without a pause to catch up to the cap.
            if self.ahead >= self.length or u <= self.ahead:
                d = 0.
            elif self.ahead:
                d = self.length * ((u-self.ahead) / (self.length-self.ahead))
            else:
                d = u
        else:
            # Intersection of the moving ray with the two outer sides.
            # Cost is half the distance walked by the outer endpoint.
            h = rx*self.normal[0] + ry*self.normal[1]
            k = rx*self.end_normal[0] + ry*self.end_normal[1]
            if h >= k:
                d = self.radius * u / (2*h)
            else:
                v = rx*self.end_axis[0] + ry*self.end_axis[1]
                d = self.length + self.radius * v / (2*k)
        return 100*((self.start + min(self.length, max(0., d))) / self.total)


def floats(v):
    return tuple(map(float, v))


def plan(ring, sign, radius, owner):
    """Traversal is never reversed, even for a hole with the wrong winding."""
    delta = [sub(b,a) for a,b in edges(ring)]
    lengths = list(map(norm, delta))
    axes = [mul(d, 1/l) for d,l in zip(delta, lengths)]
    normals = [(sign*y, -sign*x) for x,y in axes]
    offsets = [mul(n, radius) for n in normals]
    pieces = []
    s = 0.
    for i,(a,b) in enumerate(edges(ring)):
        j = (i+1) % len(ring)
        p, q = add(a, offsets[i]), add(b, offsets[i])
        # Put the source at support[0] to disambiguate the two boundary arcs.
        body = [mul(add(a,b), HALF), b, q, p, a]
        # Only the part of the previous end face projecting INTO this
        # exterior half-plane can stick out beyond a new cap.
        reach = 0.
        if i and dot(normals[i-1], normals[i]) > 0:
            reach = max(0., float(dot(offsets[i-1], axes[i])))
        length = float(lengths[i])
        pieces.append(Piece(owner, i, "edge", body, s, length, floats(a),
                            floats(axes[i]), floats(normals[i]), reach))
        s += length
        if sign*det(delta[i],delta[j]) > 0:
            r = add(b, offsets[j])
            t = det(sub(r,q), axes[j]) / det(axes[i], axes[j])
            m = add(q, mul(axes[i], t))
            length = float(t)
            pieces.append(Piece(owner, i, "turn", [b,q,m,r], s, length,
                                floats(b), floats(axes[i]), floats(normals[i]),
                                end_axis=floats(axes[j]), end_normal=floats(normals[j]),
                                radius=float(radius)))
            s += length
    for part in pieces:
        part.total = s
    return pieces


def closest_clocks(plans, rings):
    # Features for the part of a support separated from its generator by
    # a wall. Select the facing boundary by Euclidean closest point.
    features = []
    for pieces, ring in zip(plans, rings):
        bodies = {p.index:p for p in pieces if p.kind == "edge"}
        turns = {p.index:p for p in pieces if p.kind == "turn"}
        for i,(a,b) in enumerate(edges(ring)):
            v = sub(b,a)
            features.append((a, v, dot(v,v), bodies[i], turns.get(i)))
    return features


def facing_time(x, y, features):
    """Voronoi site on the boundary. Use the same clock as on its own patch."""
    point = Q(2*x+1,2), Q(2*y+1,2)
    best = None
    sites = []
    for a,v,vv,body,turn in features:
        r = sub(point,a)
        k = dot(v,r)
        if 0 <= k <= vv:
            dd, feature = det(v,r)**2/vv, body
        elif k > vv and turn:
            w = sub(r,v)
            dd, feature = dot(w,w), turn
        else:
            continue
        if best is None or dd < best:
            best, sites = dd, [feature]
        elif dd == best:
            sites.append(feature)
    return min((piece.time(x+.5,y+.5), piece.ring) for piece in sites)


def check_f(f):
    if not 0 <= f <= 100:
        raise ValueError("Expected a percentage in [0, 100]")


@dataclass
class Result:
    width: int
    height: int
    fill: list              # one bitset per row
    arrival: list           # [y][x], in percent. +inf outside the border
    owner: list             # [y][x], -1 outside the border
    plans: list
    separated: list

    def mask(self, f):
        check_f(f)
        return [[0 < f and time <= f for time in row] for row in self.arrival]

    def rgb(self, f):
        check_f(f)
        table = [bytes(pigment(i)) for i in range(len(self.plans))]
        gray, bg = bytes(FILL), bytes(PAPER)
        out = bytearray()
        for y, (times,owners) in enumerate(zip(self.arrival,self.owner)):
            bits = self.fill[y]
            for x,t in enumerate(times):
                out.extend(gray if bits & (1 << x) else
                           table[owners[x]] if 0 < f and t <= f else bg)
        return out

    def png(self, f, path):
        write_png(path, self.width, self.height, self.rgb(f))

    def save_maps(self, name, frames):
        maps = OUT / "maps"
        maps.mkdir(parents=True, exist_ok=True)
        with (maps / f"{name}_arrival.csv").open("w", newline="") as file:
            csv.writer(file).writerows(self.arrival)
        for f in frames:
            mask = self.mask(f)
            data = bytearray()
            for row in mask:
                for bit in row:
                    data.extend(b"\xff\xff\xff" if bit else b"\0\0\0")
            write_png(maps / f"{name}_{f:g}_mask.png", self.width, self.height, data)


def prepare(shape, S=30, width=260, height=260):
    """Precompute one immutable ordering of border pixels for every f."""
    if isinstance(shape,str):
        shape = CASES.get(shape.upper(), shape)
    rings = parse(shape)
    radius = Q(str(S))
    if radius <= 0:
        raise ValueError("S must be positive")
    fill = raster(rings, width, height)
    plans = [plan(r,sign,radius,i) for i,(r,sign) in enumerate(zip(rings, outward_signs(rings)))]
    arrival = [[math.inf]*width for _ in range(height)]
    owner = [[-1]*width for _ in range(height)]
    separated = [0]*height
    for pieces in plans:
        for part in pieces:
            near, far = split(part.support, rings, fill, width, height)
            for y,bits in enumerate(near):
                at, ids = arrival[y], owner[y]
                for x in pixels(bits):
                    t = part.time(x+.5, y+.5)
                    if t < at[x]:
                        at[x], ids[x] = t, part.ring
                separated[y] |= far[y]
    # The second domain of the same geometric partition. These candidates
    # compete by minimum time even when a direct sweep ALSO reaches them.
    features = closest_clocks(plans, rings)
    for y,bits in enumerate(separated):
        for x in pixels(bits):
            t, i = facing_time(x,y,features)
            if (t,i) < (arrival[y][x],owner[y][x]):
                arrival[y][x], owner[y][x] = t,i
    return Result(width, height, fill, arrival, owner, plans, separated)


def trim_border(shape, f, S=30, width=260, height=260):
    """Return (bool mask, float arrival in percent), both indexed [y][x]."""
    result = prepare(shape, S, width, height)
    return result.mask(f), result.arrival


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("shape", nargs="?", help="case name or quoted list of rings")
    parser.add_argument("f", nargs="*", type=float)
    parser.add_argument("--maps", action="store_true", help="also write CSV times and mask PNGs")
    parser.add_argument("--width", type=int, default=260)
    parser.add_argument("--height", type=int, default=260)
    parser.add_argument("--size", type=float, default=30, help="border width S")
    args = parser.parse_args()
    OUT.mkdir(exist_ok=True)
    frames = args.f or FRAMES
    for shape in [args.shape] if args.shape else CASES:
        name = shape.upper() if shape.upper() in CASES else "CUSTOM"
        result = prepare(shape, args.size, args.width, args.height)
        for f in frames:
            result.png(f, OUT / f"{name}_{f:g}.png")
        if args.maps:
            result.save_maps(name, frames)
        print(name, len(frames), "frames", flush=True)


if __name__ == "__main__":
    main()
