"""Generate the synthetic test PDFs used by CI (no project drawings are stored in the repository).

sample.pdf - vector pages with tags, a rotated page, AutoCAD-style hidden SHX comments, a FreeText box,
             layers, bookmarks and an attachment.
scan.pdf   - a raster "scan" of a P&ID-like sheet with horizontal and vertical tags for OCR tests.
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
