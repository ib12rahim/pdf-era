"""Generate tests/data/strokes.pdf: a P&ID-like sheet lettered with hairline pen strokes (AutoCAD "simplex"),
the way vendor drawings are plotted, with made-up tags. No project drawing is stored in the repository.

The letters come from src/core/StrokeFont.h. Coordinates are rounded to a 600 dpi plotter grid, some straight
strokes are drawn backwards, and page 2 is rotated, as in real plots.
"""
import math, os, re, sys
import pymupdf

here = os.path.dirname(os.path.abspath(__file__))
src = open(os.path.join(here, "../src/core/StrokeFont.h"), encoding="utf-8").read()
pts = [(int(a) / 10, int(b) / 10) for a, b in re.findall(r"\{ (-?\d+), (-?\d+) \}", src.split("kStrokePoints")[1])]
font = {}
for ch, lb, rb, n, counts, first in re.findall(r"\{ 0x([0-9A-F]+), (-?\d+), (-?\d+), (\d), \{ ([\d, ]+) \}, (\d+) \}", src):
    k, strokes = int(first), []
    for c in map(int, counts.split(",")):
        strokes.append(pts[k:k + c])
        k += c
    font.setdefault(chr(int(ch, 16)), (int(lb), int(rb), strokes))


def text(out, s, x, y, h=3.27, angle=0, wf=0.75):
    """s with its baseline starting at x, y (page points, y down); angle in degrees, anticlockwise."""
    c, sn, u, pen, q = math.cos(math.radians(angle)), math.sin(math.radians(angle)), h / 21, 0, 72 / 600
    for ch in s:
        if ch == " ":
            pen += 16
            continue
        lb, rb, strokes = font[ch]
        pen += lb
        for i, st in enumerate(strokes):
            p = []
            for px, py in st:
                a, b = (pen + px) * u * wf, py * u
                p.append((round((x + a * c - b * sn) / q) * q, round((y - a * sn - b * c) / q) * q))
            if len(p) == 2 and i % 2:
                p.reverse()
            out.append(" ".join(f"{a:.3f} {842 - b:.3f} {'l' if j else 'm'}" for j, (a, b) in enumerate(p)) + " S")
        pen += max(px for st in strokes for px, _ in st) + rb


def width(s, h=3.27, wf=0.75):
    return sum(16 if ch == " " else font[ch][0] + font[ch][1] + max(p[0] for st in font[ch][2] for p in st) for ch in s) * h / 21 * wf


def bubble(out, top, bottom, x, y, r=9):
    k = 0.5523 * r
    Y = 842 - y
    for s in (1, -1):  # two half circles
        out.append(f"{x - r} {Y} m {x - r} {Y + s * k} {x - k} {Y + s * r} {x} {Y + s * r} c "
                   f"{x + k} {Y + s * r} {x + r} {Y + s * k} {x + r} {Y} c S")
    text(out, top, x - width(top) / 2, y - 1.6)
    text(out, bottom, x - width(bottom) / 2, y + 5)


doc = pymupdf.open()
for sheet in range(2):
    out = ["q 0 w 1 J 1 j"]  # zero-width pen: one device pixel, however large the zoom
    n = f"{sheet + 7}"
    out.append("100 442 m 1000 442 l S")
    text(out, f'3"-570B10-040-FG-0{n}05A-1"ET', 420, 396)
    text(out, f'1/2"-570T73-0.049"-DC-0{n}11A-1"ET', 300, 640, angle=90)
    text(out, "VBB10F", 500, 410)
    text(out, "LO", 505, 415)
    text(out, f"HAP-{n}20A", 200, 120, h=4.9, wf=1)
    text(out, "SET @ 570 PSIG (39.3 BARG)", 700, 300)
    text(out, "PRESSURE INSTRUMENTS ARE FURNISHED WITH INTEGRAL MANIFOLDS.", 700, 330, h=3.7)
    text(out, "570B10", 800, 500, angle=45)
    for i, (a, b) in enumerate([("PSV", f"{n}16A"), ("PDIT", f"{n}100A"), ("TI", f"{n}05A"), ("ZSO", f"{n}13A"), ("LSHH", f"{n}00A")]):
        bubble(out, a, b, 150 + 60 * i, 250)
    out.append("Q")
    page = doc.new_page(width=1191, height=842)
    page.insert_text((1000, 800), "SAMPLE VENDOR DRAWING, PRINTED TITLE BLOCK", fontsize=5)  # some real text
    xref = doc.get_new_xref()
    doc.update_object(xref, "<<>>")
    doc.update_stream(xref, "\n".join(out).encode())
    old = page.get_contents()
    doc.xref_set_key(page.xref, "Contents", "[" + " ".join(f"{x} 0 R" for x in old + [xref]) + "]")
doc[1].set_rotation(270)
target = sys.argv[1] if len(sys.argv) > 1 else os.path.join(here, "../tests/data/strokes.pdf")
doc.save(target, garbage=3, deflate=True)
print(target, os.path.getsize(target))
