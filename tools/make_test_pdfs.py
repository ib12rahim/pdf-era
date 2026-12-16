"""Generate the synthetic test PDFs used by CI (no project drawings are stored in the repository).

sample.pdf - vector pages with tags, a rotated page, AutoCAD-style hidden SHX comments, a FreeText box,
             layers, bookmarks and an attachment.
scan.pdf   - a raster "scan" of a P&ID-like sheet with horizontal and vertical tags for OCR tests.
bubbles.pdf - vector bubbles in tight CAD stroke lettering (TIT, TI, FI, FQI ...) for the bubble reader.
"""
import sys, io, random
import pymupdf
from PIL import Image, ImageDraw, ImageFont

out = sys.argv[1] if len(sys.argv) > 1 else "tests/data"
random.seed(7)

# ---------------------------------------------------------------- sample.pdf
doc = pymupdf.open()
ocg_pip = doc.add_ocg("PIP", on=True)
ocg_ins = doc.add_ocg("INS", on=True)
for i in range(4):
    page = doc.new_page(width=1191, height=842)  # A3 landscape
    page.insert_text((60, 60), f"SAMPLE P&ID SHEET {i+1}", fontsize=18)
    page.draw_line((100, 300), (1000, 300), width=1.5, oc=ocg_pip)
    page.insert_text((120, 290), f"6\"-PR-02{i}-B1", fontsize=9, oc=ocg_pip)
    page.insert_text((400, 330), f"200-HV-01{i:02d}", fontsize=9, oc=ocg_ins)
    page.insert_text((700, 200), "PROCESS LINE, MAJOR", fontsize=9)
    # AutoCAD SHX text: hidden read-only Square comments carrying the text
    if i == 0:
        a = page.add_rect_annot(pymupdf.Rect(690, 190, 800, 205))
        a.set_info(content="PROCESS LINE, MAJOR", title="AutoCAD SHX Text")
        a.set_flags(pymupdf.PDF_ANNOT_IS_READ_ONLY)
        a.update()
        doc.xref_set_key(a.xref, "AP", "null")
    # instrument bubble: area / function / loop stacked in a circle
    page.draw_circle((600, 520), 22, width=1)
    page.insert_text((588, 510), "200", fontsize=8)
    page.insert_text((588, 523), f"PIT", fontsize=8)
    page.insert_text((588, 536), f"60{i+1}", fontsize=8)
    ft = page.add_freetext_annot(pymupdf.Rect(900, 600, 1080, 640), f"25{i}-UT-00{i+1}", fontsize=16)
    ft.update()
doc[3].set_rotation(90)
doc.set_toc([[1, "Sheet 1", 1], [2, "Line 6\"-PR-020", 1], [1, "Sheet 2", 2], [1, "Sheet 3", 3], [1, "Sheet 4 (rotated)", 4]])
doc.embfile_add("readme.txt", b"PDF ERA test attachment", filename="readme.txt")
doc.save(f"{out}/sample.pdf", garbage=3, deflate=True)

# ---------------------------------------------------------------- scan.pdf
W, H = 3508, 2480  # A3 at 200 dpi
img = Image.new("L", (W, H), 255)
d = ImageDraw.Draw(img)
try:
    font = ImageFont.truetype("DejaVuSansCondensed.ttf", 26)
except OSError:
    font = ImageFont.truetype("/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf", 26)
d.rectangle((40, 40, W - 40, H - 40), outline=0, width=4)
tags = []
for r in range(6):
    y = 300 + r * 330
    d.line((150, y, W - 400, y), fill=0, width=4)
    for c in range(5):
        x = 250 + c * 560
        tag = f"200-HV-01{r*5+c:02d}"
        tags.append(tag)
        # valve symbol
        d.polygon([(x, y - 18), (x, y + 18), (x + 40, y)], fill=0)
        d.polygon([(x + 80, y - 18), (x + 80, y + 18), (x + 40, y)], fill=0)
        d.text((x - 40, y + 30), tag, font=font, fill=0)
    # instrument bubble on the first four rows: 200 / PIT / 60x stacked in a circle with a leader line
    if r < 4:
        cx, cy, rad = 250 + 330, y + 165, 55
        d.ellipse((cx - rad, cy - rad, cx + rad, cy + rad), outline=0, width=3)
        d.line((cx, cy - rad, cx, y), fill=0, width=3)
        for k, row in enumerate(("200", "PIT", f"60{r+1}")):
            tw = d.textlength(row, font=font)
            d.text((cx - tw / 2, cy - 46 + k * 30), row, font=font, fill=0)
    # vertical line number
    lbl = Image.new("L", (300, 40), 255)
    ImageDraw.Draw(lbl).text((4, 2), f"2\"-P-2000{r:02d}-DQ3", font=font, fill=0)
    lbl = lbl.rotate(90, expand=True)
    img.paste(lbl, (W - 330, max(60, y - 150)))
buf = io.BytesIO()
img.save(buf, format="PNG")
scan = pymupdf.open()
p = scan.new_page(width=1191, height=842)
p.insert_image(p.rect, stream=buf.getvalue())
scan.save(f"{out}/scan.pdf", deflate=True)
print("tags:", len(tags))

# ---------------------------------------------------------------- bubbles.pdf
# Vector instrument bubbles lettered in a monoline CAD-style stroke font, kerned tight and drawn with a wide
# pen so letters touch (as AutoCAD plots of P&IDs do), on a small 792 x 524 pt sheet. Bubbles stand side by
# side at the same height (PIT 002 next to PI 002). OCR reads these wrongly without glyph-level reading:
# TIT as LLL, TI as T, FI as F.
STROKES = {  # unit box: x 0..0.6, y 0 (top)..1 (bottom)
    "T": [[(0, 0), (0.6, 0)], [(0.3, 0), (0.3, 1)]],
    "I": [[(0.0, 0), (0.0, 1)]],
    "P": [[(0, 1), (0, 0), (0.45, 0), (0.6, 0.12), (0.6, 0.38), (0.45, 0.5), (0, 0.5)]],
    "F": [[(0.6, 0), (0, 0), (0, 1)], [(0, 0.5), (0.45, 0.5)]],
    "Y": [[(0, 0), (0.3, 0.5), (0.6, 0)], [(0.3, 0.5), (0.3, 1)]],
    "Q": [[(0.15, 0), (0.45, 0), (0.6, 0.2), (0.6, 0.8), (0.45, 1), (0.15, 1), (0, 0.8), (0, 0.2), (0.15, 0)], [(0.35, 0.7), (0.65, 1.05)]],
    "H": [[(0, 0), (0, 1)], [(0.6, 0), (0.6, 1)], [(0, 0.5), (0.6, 0.5)]],
    "V": [[(0, 0), (0.3, 1), (0.6, 0)]],
    "0": [[(0.15, 0), (0.45, 0), (0.6, 0.2), (0.6, 0.8), (0.45, 1), (0.15, 1), (0, 0.8), (0, 0.2), (0.15, 0)]],
    "1": [[(0.15, 0.15), (0.3, 0), (0.3, 1)]],
    "2": [[(0.02, 0.18), (0.15, 0.02), (0.45, 0.02), (0.58, 0.18), (0.58, 0.36), (0.02, 1), (0.6, 1)]],
    "3": [[(0, 0.1), (0.15, 0), (0.45, 0), (0.6, 0.15), (0.6, 0.35), (0.45, 0.48), (0.2, 0.48)], [(0.45, 0.48), (0.6, 0.62), (0.6, 0.85), (0.45, 1), (0.15, 1), (0, 0.9)]],
}
ADV = {"I": 0.18}
DIGIT_GAP = 0.22  # digits are spaced more than letters on CAD plots

def stroke_text(page, text, cx, cy, h, pen):
    widths = [ADV.get(c, 0.6) * h for c in text]
    gap = (DIGIT_GAP if text[0].isdigit() else 0.1) * h
    total = sum(widths) + gap * (len(text) - 1)
    x = cx - total / 2
    for c, wdt in zip(text, widths):
        for path in STROKES[c]:
            off = wdt / 2 if c == "I" else 0
            pts = [pymupdf.Point(x + off + px * h, cy - h / 2 + py * h) for px, py in path]
            sh = page.new_shape()
            sh.draw_polyline(pts)
            sh.finish(width=pen, lineCap=1, lineJoin=1, color=(0, 0, 0), closePath=False)
            sh.commit()
        x += wdt + gap

bub = pymupdf.open()
page = bub.new_page(width=792, height=524)
page.insert_text((40, 40), "BUBBLE OCR TEST - CAD STROKE LETTERING", fontsize=8)
TAGS = [("PIT", "002", 120, 200), ("PI", "002", 150, 200), ("TIT", "002", 120, 240), ("TI", "002", 150, 240),
        ("TIT", "003", 260, 200), ("FIT", "003", 290, 200), ("FI", "003", 320, 200), ("FY", "003", 350, 200),
        ("FQI", "003", 260, 240), ("HV", "0311", 290, 240), ("PIT", "003", 320, 240)]
R = 5.15
for top, bottom, cx, cy in TAGS:
    page.draw_circle((cx, cy), R, width=0.45)
    stroke_text(page, top, cx, cy - 1.75, 2.3, 0.3)
    stroke_text(page, bottom, cx, cy + 2.0, 2.3, 0.3)
page.draw_line((40, 300), (700, 300), width=0.8)
bub.save(f"{out}/bubbles.pdf", deflate=True)

# ---------------------------------------------------------------- oldocr.pdf
# A drawing with an earlier OCR's hidden text layer (render mode 3) full of misreadings, and line numbers
# lettered as artwork: PDF ERA removes the old layer, reads the sheet itself and joins each pipe size to its
# line number, so "40-P-240043-DBB2AB8-N" is found (typed without the inch mark).
LINES = [('40"-P-240043-DBB2AB8-N', 80, 120), ('30"-P-250004-DBB2AB8-N', 80, 220), ('6"-P-250008-DBB2AB8-N', 420, 120),
         ('2"-CD-250165-ABB2AZZ-N', 420, 220), ('250-HV-0313', 80, 320), ('250-HV-0312', 260, 320)]
old = pymupdf.open()
pg = old.new_page(width=792, height=524)
pg.insert_text((40, 40), "LINE NUMBER OCR TEST", fontsize=8)
scale = 6  # render the lettering at 6 px per point, as CAD plots look when OCR renders them
for text, x, y in LINES:
    fnt = ImageFont.truetype(font.path, 9 * scale)
    w = int(fnt.getlength(text)) + 4 * scale
    im = Image.new("L", (w, 13 * scale), 255)
    ImageDraw.Draw(im).text((2 * scale, 1 * scale), text, font=fnt, fill=0)
    b = io.BytesIO()
    im.save(b, "PNG")
    pg.insert_image(pymupdf.Rect(x, y - 11, x + w / scale, y + 2), stream=b.getvalue())
    pg.draw_line((x - 20, y + 4), (x + w / scale + 20, y + 4), width=0.8)  # the pipe under the number
# the earlier OCR's hidden misreadings
for text, x, y in [("40”-P— 240043— DBB2ABB—N", 80, 120), ("ZQXOLDJUNK", 420, 120), ("250-HN-0313", 80, 320)]:
    pg.insert_text((x, y), text, fontsize=9, render_mode=3)
old.save(f"{out}/oldocr.pdf", deflate=True)
