"""Run without -O. Test the geometry, arrival field, masks and exported PNGs.

    python verify.py                # also write the test frames and reports
    python verify.py --check-files  # compare existing frames instead
"""

import argparse
import csv
import math
from random import Random
import struct
import zlib

from cases import CASES
from reference import reference
from trim_border import FRAMES, OUT, prepare, trim_border

EXTRA = {
    "L": (18, 19, 22, 24),
    "STAR": (5.27, 5.28, 6, 12, 14, 17, 19, 25.16, 25.18, 35, 54.5, 70),
    "SLOT": (11, 12, 24, 35, 40),
    "SLOTM": (11, 12, 24, 35, 40),
    "BAR": (35, 39, 43, 49, 51),
    "RING": (24, 25),
    "PAIR": (18, 25, 36, 45),
    "BEAM": (18, 19, 25, 42, 60),
    "SQDOT": (19, 21, 22, 23, 24, 25, 26),
    "JOINED": (38, 39, 39.6, 40.2, 40.6, 41, 41.5, 42, 45),
    "VAL10": (12, 13, 13.16, 13.17, 13.6, 14, 16),
    "VAL30": (12, 13, 13.22, 13.23, 14, 15.5, 16),
    "BOWL": (5.66, 5.67, 11, 11.32, 11.34, 12, 13, 14, 16),
    "HOLE": (4.16, 4.17, 6, 12, 12.51, 25, 35, 65),
}


def count(rows):
    return sum(row.bit_count() for row in rows)


def check_reference(spec, res):
    fill, ref = reference(spec,width=res.width,height=res.height)
    assert res.fill == fill, "Different paint masks"
    got = [sum(1 << x for x,v in enumerate(row) if v) for row in res.mask(100)]
    diff = count([a ^ b for a,b in zip(got,ref)])
    assert not diff, f"Offset XOR = {diff}"
    return count(ref), diff


def compare_png(path, res, f, binary=False):
    data = path.read_bytes()
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at = 8
    compressed = bytearray()
    while at < len(data):
        length, name = struct.unpack_from(">I4s", data, at)
        part = data[at+8:at+8+length]
        assert zlib.crc32(name+part) == struct.unpack_from(">I", data, at+8+length)[0]
        if name == b"IHDR":
            assert struct.unpack(">IIBBBBB",part) == (res.width,res.height,8,2,0,0,0)
        if name == b"IDAT":
            compressed.extend(part)
        at += 12 + length
    rows = zlib.decompress(compressed)
    stride = 3*res.width+1
    assert len(rows) == stride*res.height and not any(rows[::stride])
    rgb = b"".join(rows[i+1:i+stride] for i in range(0,len(rows),stride))
    if binary:
        expected = bytes(255 if t <= f else 0 for row in res.arrival for t in row)
        assert rgb[::3] == rgb[1::3] == rgb[2::3] == expected
    else:
        assert rgb == res.rgb(f)


def check_maps(name, res, check_files):
    if not check_files:
        res.save_maps(name,FRAMES)
    maps = OUT/"maps"
    with (maps/f"{name}_arrival.csv").open(newline="") as fp:
        loaded = [list(map(float,row)) for row in csv.reader(fp)]
    assert loaded == res.arrival
    for f in FRAMES:
        compare_png(maps/f"{name}_{f}_mask.png",res,f,binary=True)


def rectangle(res,f,x0,y0,x1,y1):
    for y,row in enumerate(res.mask(f)):
        expect = [False]*res.width
        if y0 <= y < y1:
            expect[x0:x1] = [True]*(x1-x0)
        assert row == expect, (f,y)


def check_l(res):
    for f in (10,15,18,19,20,22):
        last = min(130,math.floor(70+f*6.3-60+.5))
        for y in range(70,130):
            assert all((t <= f) == (y < last) for t in res.arrival[y][130:160])
    assert all(t <= 100*120/630 for row in res.arrival[70:130] for t in row[130:160])


def check_slots(left,right):
    for res,x in ((left,80),(right,116)):
        for f in (2,5,8,10,11,12,15,20,24):
            rectangle(res,f,x,40,x+4,40+min(90,math.floor(f*7.6+.5)))
        assert count(res.separated) == 6*90
        assert all(t >= 100*264/760 for row in res.arrival[40:130]
                   for t in row[54:60] + row[140:146])
    for a,b in zip(left.arrival,right.arrival):
        assert a[:200] == b[199::-1]


def check_shadow(res,name):
    # For every unpainted sample in the corner, predict arrival using the
    # perimeter of the square. An obstacle may cover it sooner, never later.
    start, total = (100,520) if name == "SQDOT" else (410,1054)
    tested = 0
    for y in range(30,60):
        for x in range(160,190):
            if res.fill[y] & (1 << x):
                continue
            a,b = x+.5-160, 60-y-.5
            walk = 15*a/b if a <= b else 30-15*b/a
            expected = 100*(start+walk)/total
            t = res.arrival[y][x]
            assert t <= expected + 1.e-11, (name,x,y,t,expected)
            if name == "JOINED":
                assert math.isclose(t,expected,abs_tol=1.e-11)
            tested += 1
    assert tested == (884 if name == "SQDOT" else 840), tested
    return tested


def check_open_turns(res):
    # In outgoing coordinates, the old end face reaches h = S*sin(angle).
    # Every new cross section through that projection must already be full
    # when we leave the vertex, including the triangles on BOTH sides.
    checked = 0
    for ps in res.plans:
        bodies = [p for p in ps if p.kind == "edge"]
        for prev,cur in zip(bodies,bodies[1:]):
            ux,uy = cur.axis
            nx,ny = cur.normal
            x0,y0 = cur.origin
            cosine = ux*prev.axis[0]+uy*prev.axis[1]
            sine = ux*prev.normal[0]+uy*prev.normal[1]
            if sine <= 0 or cosine <= 0:
                continue
            span = min(cur.length, 30*sine)
            f = 100*cur.start/cur.total
            for y in range(max(0,int(y0)-43), min(res.height,int(y0)+44)):
                for x in range(max(0,int(x0)-43), min(res.width,int(x0)+44)):
                    if res.fill[y] & (1<<x):
                        continue
                    a,b = x+.5-x0, y+.5-y0
                    if 0 < a*ux+b*uy < span and 0 < a*nx+b*ny < 30:
                        assert res.arrival[y][x] <= f+1.e-11, (x,y,f)
                        checked += 1
    assert checked > 0
    return checked


def check_valley(res, height):
    # Compare the WHOLE prefix against two analytic half strips.
    length = math.hypot(90,height)
    c,s = 90/length,height/length
    total = res.plans[0][0].total
    hinge = 100*length/total
    for f in (10, hinge-.0001,hinge+.0001,14,15,16,20):
        distance = total*f/100
        first = min(length,distance)
        reach = 60*c*s
        second = reach+(length-reach)*(distance/length-1) if distance >= length else -1
        for y,row in enumerate(res.mask(f)):
            for x,shown in enumerate(row):
                a,b = x+.5-40,y+.5-100
                on1 = 0 <= a*c+b*s <= first and 0 <= a*s-b*c <= 30
                a,b = a-90,b-height
                on2 = 0 <= a*c-b*s <= second and 0 <= -a*s-b*c <= 30
                assert shown == ((on1 or on2) and not (res.fill[y] & (1<<x))), (x,y,f)


def check_star(res):
    # First side, before any part of the opposite face has arrived.
    l = math.hypot(15,55)
    for f in (2,5,5.27):
        end = res.plans[0][0].total*f/100
        for y,row in enumerate(res.mask(f)):
            for x,b in enumerate(row):
                u,v = x+.5-110,y+.5-30
                want = 0 <= 15*u+55*v <= l*end and 0 <= 55*u-15*v <= 30*l
                assert b == (want and not (res.fill[y] & (1<<x))), (x,y,f)
    assert max(p.length for p in res.plans[0] if p.kind == "turn") > 97
    # At the rightmost point, no early band under the departing side.
    for y in range(85,118):
        for x in range(137,185):
            a,b = x+.5-185,y+.5-85
            if -48*a+33*b > 0 and 0 < 33*a+48*b < 30*math.hypot(48,33):
                assert res.arrival[y][x] >= 100*res.plans[0][3].start/res.plans[0][3].total


def check_special(results):
    check_l(results["L"])
    check_slots(results["SLOT"],results["SLOTM"])
    check_star(results["STAR"])
    for n in ("SQDOT","JOINED"):
        print(n,"corner samples:", check_shadow(results[n],n))
    for n in ("VAL10","VAL30","STAR","BOWL","HOLE"):
        print(n,"joint samples:",check_open_turns(results[n]))
    check_valley(results["VAL10"],7.87)
    check_valley(results["VAL30"],24.12)
    for f in (2,10,20,30,35):
        rectangle(results["BAR"],f,20,66,20+math.floor(f*4.56+.5),96)
    assert all(t >= 50 for row in results["BAR"].arrival[104:] for t in row[20:180])
    for y,row in enumerate(results["PAIR"].arrival[60:140]):
        assert all(t == 100*((90.5+y)/400) for t in row[100:112])
    beam = results["BEAM"]
    for y in range(120,130):
        assert [x for x in range(30,230) if beam.arrival[y][x] <= 20] == [129,130]
        assert all(beam.fill[y] & (1<<x) for x in (128,131))
    assert all(t <= 25 for row in results["RING"].arrival[100:110] for t in row[100:110])
    hole = results["HOLE"]
    for y in range(100,160):
        for x in range(100,160):
            if math.hypot(x-129.5,y-129.5) < 29:
                assert math.isinf(hole.arrival[y][x]) and not (hole.fill[y] & (1<<x))
    mask,times = trim_border("L",15)
    assert mask == results["L"].mask(15) and times == results["L"].arrival


def obstacles(check_files):
    # Diamond touches the sides of a strip at its two vertices. Second
    # specimen is thinner than a pixel and leaves no raster sample inside.
    for block in ("60,35 85,31 110,35 85,39","60,35 110,35 110,35.2 60,35.2"):
        spec = "60,50 110,50 110,150 60,150 / "+block
        test = prepare(spec)
        check_reference(spec,test)
        assert all(test.separated[y] & (1 << x) for y in range(20,31) for x in range(60,110))
        assert all(test.owner[y][x] != 0 for y in range(20,31) for x in range(60,110))
    # The distal part of a sharp miter is farther than S from *any* contour.
    spec = "100,100 180,130 100,160 / 200,170 197,170 197,90 200,90"
    res = prepare(spec,width=300)
    check_reference(spec,res)
    assert res.owner[130][245] == 1 and 75 < res.arrival[130][245] < 76
    last = math.floor(180 + math.hypot(80,30) - .5*80/30 - .5)
    assert res.mask(100)[130][last] and not res.mask(100)[130][last+1]
    for f in (40,75,80,100):
        path = OUT / f"TIPWALL_{f}.png"
        if not check_files:
            res.png(f,path)
        compare_png(path,res,f)
    # Move the entire star inside a larger canvas and test all five tips.
    star = [[tuple(float(z)+100 for z in p.split(",")) for p in CASES["STAR"].split()]]
    check_reference(star,prepare(star,width=460,height=460))
    print("vertex contact, subpixel wall, interrupted miter, uncropped star OK")


def irregular():
    rng = Random(6157)
    for i in range(20):
        n = rng.randrange(4,11)
        ring = []
        for j in range(n):
            a = math.tau*(j+.3*rng.random())/n
            d = rng.uniform(12,67)
            ring.append((round(75+d*math.cos(a),2),round(75+d*math.sin(a),2)))
        if i%2:
            ring.reverse()
        check_reference([ring], prepare([ring],width=150,height=150))
    print("20 additional irregular polygons OK")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check-files", action="store_true")
    args = parser.parse_args()
    if not __debug__:
        raise RuntimeError("Tests require Python assertions")
    OUT.mkdir(exist_ok=True)
    results,summary = {},[]
    for name,spec in CASES.items():
        res = results[name] = prepare(spec)
        area, diff = check_reference(spec,res)
        prev = res.mask(0)
        assert not any(map(any,prev))
        lost = 0
        for f in range(1,101):
            mask = res.mask(f)
            lost += sum(sum(a and not b for a,b in zip(before,after))
                        for before,after in zip(prev,mask))
            prev = mask
        assert not lost
        frames = sorted(set(FRAMES + EXTRA[name]))
        for f in frames:
            path = OUT / f"{name}_{f:g}.png"
            if not args.check_files:
                res.png(f,path)
            compare_png(path,res,f)
        check_maps(name,res,args.check_files)
        counts = [sum(map(sum,res.mask(f))) for f in FRAMES]
        summary.append([name,len(frames),*counts,area,diff,lost,count(res.separated)])
        print(name,*summary[-1][1:],flush=True)
    check_special(results)
    obstacles(args.check_files)
    irregular()
    with (OUT / "results.csv").open("w",newline="") as f:
        out = csv.writer(f)
        out.writerow(["shape","frames",*[f"f{f}" for f in FRAMES],
                      "reference","xor","lost","separated"])
        out.writerows(summary)
    print(sum(r[1] for r in summary), "case PNGs + 4 TIPWALL. All checks passed.")


if __name__ == "__main__":
    main()
