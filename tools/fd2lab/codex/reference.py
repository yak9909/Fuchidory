"""Independent full-frame oracle, with no trim clock or support clipping.

Build one positive-winding offset from *all* contours. Traverse with paint
on the right. At a reentrant corner connect the two translated edge ends
through their common original vertex. This retains the overlap multiplicity
and works even after a hole has vanished. Use Decimal and scanline winding
instead of the renderer's rational parity rasterizer.
"""

from decimal import Decimal as D, localcontext


def read_rings(shape):
    if isinstance(shape, str):
        shape = [[p.split(",") for p in r.split()] for r in shape.split("/")]
    return [[(D(str(x)),D(str(y))) for x,y in ring] for ring in shape]


def right_side(rings, path):
    # Count enclosing rings with a vertical ray. No change to the test input.
    x,y = path[0]
    depth = 0
    for other in rings:
        if other is path:
            continue
        passes = 0
        for (a,b),(c,d) in zip(other,other[1:]+other[:1]):
            if (a > x) != (c > x) and b + (d-b)*(x-a)/(c-a) > y:
                passes += 1
        depth += passes % 2
    area = sum((a-c)*(b+d) for (a,b),(c,d) in zip(path,path[1:]+path[:1]))
    return path if (area > 0) == (depth % 2 == 0) else path[::-1]


def parallel(path, size):
    vectors = []
    for (a,b),(c,d) in zip(path,path[1:]+path[:1]):
        u,v = c-a,d-b
        length = (u*u+v*v).sqrt()
        vectors.append((u,v,length))
    boundary = []
    for i,(x,y) in enumerate(path):
        u,v,l = vectors[i-1]
        w,z,m = vectors[i]
        cross = u*z-v*w
        if cross > 0:
            # Solve the two translated line equations with Cramer's rule.
            boundary.append((x+size*(u*m-w*l)/cross, y+size*(v*m-z*l)/cross))
        else:
            boundary.append((x+size*v/l, y-size*u/l))
            if cross < 0:
                boundary.extend([(x,y),(x+size*z/m,y-size*w/m)])
    return boundary


def _ceil(x):
    return int(x.to_integral_value(rounding="ROUND_CEILING"))


def _floor(x):
    return int(x.to_integral_value(rounding="ROUND_FLOOR"))


def wind(paths, width, height):
    change = [[0]*(width+1) for _ in range(height)]
    boundary = [0]*height
    half = D("0.5")
    for path in paths:
        for (x,y),(xx,yy) in zip(path,path[1:]+path[:1]):
            if y == yy:
                j = int(y-half)
                if j == y-half and 0 <= j < height:
                    for i in range(max(0,_ceil(min(x,xx)-half)),
                                   min(width,1+_floor(max(x,xx)-half))):
                        boundary[j] |= 1 << i
                continue
            for j in range(max(0,_ceil(min(y,yy)-half)), min(height,1+_floor(max(y,yy)-half))):
                p = (x*(yy-j-half) + xx*(j+half-y))/(yy-y) - half
                if j+half < max(y,yy):
                    change[j][max(0,min(width,_ceil(p)))] += 1 if y > yy else -1
                if p == int(p) and 0 <= p < width:
                    boundary[j] |= 1 << int(p)
    for j,row in enumerate(change):
        count = 0
        for i in range(width):
            count += row[i]
            if count > 0:
                boundary[j] |= 1 << i
    return boundary


def reference(shape, S=30, width=260, height=260):
    with localcontext() as ctx:
        ctx.prec = 64
        raw = read_rings(shape)
        contours = [right_side(raw,r) for r in raw]
        offset = [parallel(path, D(str(S))) for path in contours]
        paint = wind(contours,width,height)
        expanded = wind(offset,width,height)
        return paint, [a & ~b for a,b in zip(expanded,paint)]
