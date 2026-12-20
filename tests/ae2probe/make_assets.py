"""Assets for tests/ae2probe: an asymmetric "F" (so rotation and mirroring show) as PNG (raster) and PDF (vector).
Usage: python make_assets.py <out dir>. The F is drawn in a 200 x 200 box; the same polygon is used by setup.jsx for the shape layer."""
import sys
from pathlib import Path

from PIL import Image, ImageDraw

# the F in box coordinates (x right, y down), 200 x 200, centre (100, 100)
F = [(50, 20), (150, 20), (150, 50), (80, 50), (80, 85), (130, 85), (130, 115), (80, 115), (80, 180), (50, 180)]


def png(path: Path) -> None:
    s = 4  # supersample, then reduce: smooth edges like AE's own
    im = Image.new("RGBA", (200 * s, 200 * s), (0, 0, 0, 0))
    ImageDraw.Draw(im).polygon([(x * s, y * s) for x, y in F], fill=(240, 120, 30, 255))
    im.resize((200, 200), Image.LANCZOS).save(path)


def pdf(path: Path) -> None:
    # PDF y goes up: flip
    pts = [(x, 200 - y) for x, y in F]
    ops = [f"{pts[0][0]} {pts[0][1]} m"] + [f"{x} {y} l" for x, y in pts[1:]] + ["h", "f"]
    content = ("0.2 0.5 0.9 rg\n" + "\n".join(ops) + "\n").encode("ascii")
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 200 200] /Contents 4 0 R /Resources << >> >>",
        b"<< /Length " + str(len(content)).encode() + b" >>\nstream\n" + content + b"endstream",
    ]
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for i, o in enumerate(objs, 1):
        offs.append(len(out))
        out += f"{i} 0 obj\n".encode() + o + b"\nendobj\n"
    xref = len(out)
    out += f"xref\n0 {len(objs) + 1}\n0000000000 65535 f \n".encode()
    for o in offs:
        out += f"{o:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {len(objs) + 1} /Root 1 0 R >>\nstartxref\n{xref}\n%%EOF\n".encode()
    path.write_bytes(bytes(out))


if __name__ == "__main__":
    d = Path(sys.argv[1])
    d.mkdir(parents=True, exist_ok=True)
    png(d / "F.png")
    pdf(d / "F.pdf")
    print("wrote", d / "F.png", d / "F.pdf")
