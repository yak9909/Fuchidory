"""Planar operations. Points are pairs of Fractions, including off-screen ones."""

from fractions import Fraction as Q
from math import ceil, floor, isqrt

HALF = Q(1, 2)


def add(a, b):
    return a[0] + b[0], a[1] + b[1]


def sub(a, b):
    return a[0] - b[0], a[1] - b[1]


def mul(a, k):
    return a[0] * k, a[1] * k


def dot(a, b):
    return a[0]*b[0] + a[1]*b[1]


def det(a, b):
    return a[0]*b[1] - a[1]*b[0]


def edges(ring):
    return zip(ring, ring[1:] + ring[:1])


def norm(v):
    """Rational length, exact for rational roots, otherwise 36 decimal places."""
    q = dot(v, v)
    k = isqrt(q.numerator * q.denominator)
    if k*k == q.numerator * q.denominator:
        return Q(k, q.denominator)
    unit = 10**36
    return Q(isqrt(q.numerator * unit**2 // q.denominator), unit)


def inside(p, poly):
    """Parity at a point known not to lie on the other contour."""
    x, y = p
    result = False
    for (a, b), (c, d) in edges(poly):
        if (b > y) != (d > y) and a + (y-b)*(c-a)/(d-b) > x:
            result = not result
    return result


def parse(shape):
    if isinstance(shape, str):
        shape = [[item.split(',') for item in group.split()] for group in shape.split('/')]
    rings = []
    for raw in shape:
        ring = []
        for x, y in raw:
            p = Q(str(x)), Q(str(y))
            if not ring or p != ring[-1]:
                ring.append(p)
        if len(ring) > 1 and ring[0] == ring[-1]:
            ring.pop()
        if len(ring) < 3 or not sum(det(a, b) for a, b in edges(ring)):
            raise ValueError("Expected a simple ring with nonzero area")
        rings.append(ring)
    return rings


def outward_signs(rings):
    for ring in rings:
        clockwise = sum(det(a, b) for a, b in edges(ring)) > 0
        depth = sum(inside(ring[0], r) for r in rings if r is not ring)
        yield 1 if clockwise == (depth % 2 == 0) else -1


def raster(rings, width, height):
    """Closed even-odd polygons as row bitsets. Sample (column+.5, row+.5).

    Count crossings with a half-open y interval, then include boundary
    separately. No epsilon or rounded point-in-polygon test.
    """
    rows = [0]*height
    on = [0]*height
    for ring in rings:
        for (a, b), (c, d) in edges(ring):
            if b > d:
                a, b, c, d = c, d, a, b
            a, b, c, d = a-HALF, b-HALF, c-HALF, d-HALF
            if b == d:
                if b.denominator == 1 and 0 <= b < height:
                    l = max(0, ceil(min(a, c)))
                    r = min(width, 1 + floor(max(a, c)))
                    if r > l:
                        on[int(b)] |= (1 << r) - (1 << l)
                continue
            step = (c-a)/(d-b)
            first, last = max(0, ceil(b)), min(height, floor(d)+1)
            x = a + step*(first-b)
            for y in range(first, last):
                if y < d:
                    rows[y] ^= (1 << min(width, max(0, ceil(x)))) - 1
                if x.denominator == 1 and 0 <= x < width:
                    on[y] |= 1 << int(x)
                x += step
    return [a | b for a, b in zip(rows, on)]


def pixels(bits):
    while bits:
        low = bits & -bits
        yield low.bit_length() - 1
        bits ^= low


def _clip(a, b, sides):
    """Clip an edge against the OPEN interior of a convex support.

    Return endpoints in the closure and mark which are boundary contacts.
    A touch, including a line lying on a side, does not connect two cuts.
    """
    lo, hi = Q(0), Q(1)
    contact_a = contact_b = False
    for origin, inward in sides:
        h = dot(sub(a, origin), inward)
        k = dot(sub(b, origin), inward)
        if h <= 0 and k <= 0:
            return None
        if h <= 0:
            contact_a = True
            lo = max(lo, h/(h-k))
        elif k <= 0:
            contact_b = True
            hi = min(hi, h/(h-k))
        if lo >= hi:
            return None
    return (add(a, mul(sub(b,a), lo)), add(a, mul(sub(b,a), hi)),
            contact_a, contact_b)


def cuts(support, rings):
    """Yield the side away from the source for every crosscut / interior ring.

    support[0] is the source on the perimeter. Close a crosscut by the
    unique perimeter arc that DOES NOT contain that source. In the interior
    of a convex disk a simple crosscut separates exactly these two sides.
    """
    sign = 1 if sum(det(a,b) for a,b in edges(support)) > 0 else -1
    sides = [(a, (sign*(a[1]-b[1]), sign*(b[0]-a[0]))) for a,b in edges(support)]

    def parameter(p):
        for i, (a,b) in enumerate(edges(support)):
            v, u = sub(b,a), sub(p,a)
            t = dot(u,v)/dot(v,v)
            if det(v,u) == 0 and 0 <= t <= 1:
                return i+t
        raise ArithmeticError("Missing contact on support")

    for ring in rings:
        parts = [s for a,b in edges(ring) if (s := _clip(a,b,sides))]
        if not parts:
            continue
        start = next((i for i, s in enumerate(parts) if s[2]), None)
        if start is None:
            yield ring  # A closed obstacle wholly inside the support.
            continue
        chain = []
        for a,b,enter,leave in parts[start:] + parts[:start]:
            if enter:
                chain = [a]
            chain.append(b)
            if leave:
                ta, tb = parameter(chain[0]), parameter(chain[-1])
                if ta < tb:
                    ta, tb = tb, ta
                    chain.reverse()
                yield chain + [support[i] for i in range(floor(tb)+1, ceil(ta))]
                chain = []


def split(support, rings, fill, width, height):
    """Return the free pixels on the source side and those on other sides."""
    footprint = raster([support], width, height)
    barrier = [0]*height
    for poly in cuts(support, rings):
        for y, bits in enumerate(raster([poly], width, height)):
            barrier[y] |= bits
    free = [a & ~b for a,b in zip(footprint, fill)]
    return ([a & ~b for a,b in zip(free, barrier)],
            [a & b for a,b in zip(free, barrier)])
