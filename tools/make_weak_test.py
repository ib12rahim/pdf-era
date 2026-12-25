"""Generate tests/data/weak.pdf: one sheet scanned well and badly, for the OCR page report.

Every page carries the same kind of tags and notes, so the text that should be found is known. The page list below is
what CI expects from "era-cli ocr-check".
"""
import io, random, sys
import pymupdf
from PIL import Image, ImageDraw, ImageFilter, ImageFont

out = sys.argv[1] if len(sys.argv) > 1 else "tests/data"
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSansCondensed.ttf"
W_IN, H_IN = 11.69, 8.27  # A4 landscape
NOTES = ["ALL VALVES SHALL BE LOCKED OPEN DURING NORMAL OPERATION",
         "FOR CONTINUATION SEE DRAWING NUMBER 240 SHEET 2",
         "MINIMUM STRAIGHT RUN UPSTREAM OF FLOW METER",
         "VENDOR PACKAGE LIMIT SHOWN BY DASHED LINE"]


def sheet(seed, dpi=300, ink=0, size=0.115):
    """A drawing-like sheet: pipes, valves, tags, line numbers and notes. size: letter height in inches."""
    rnd = random.Random(seed)
    img = Image.new("L", (int(W_IN * dpi), int(H_IN * dpi)), 255)
    d = ImageDraw.Draw(img)
    f = ImageFont.truetype(FONT, int(size * 1.3 * dpi))
    s = lambda v: int(v * dpi)
    words = []
    d.rectangle((s(.3), s(.3), s(W_IN - .3), s(H_IN - .3)), outline=ink, width=max(1, s(.012)))
    for r in range(4):
        y = 1.1 + r * 1.25
        d.line((s(.8), s(y), s(10.6), s(y)), fill=ink, width=max(1, s(.012)))
        for c in range(5):
            x = 1.2 + c * 1.95
            d.polygon([(s(x), s(y - .07)), (s(x), s(y + .07)), (s(x + .14), s(y))], fill=ink)
            d.polygon([(s(x + .28), s(y - .07)), (s(x + .28), s(y + .07)), (s(x + .14), s(y))], fill=ink)
            t = f"{rnd.choice((200, 240, 250))}-HV-0{rnd.randint(100, 999)}"
            d.text((s(x - .1), s(y + .14)), t, font=f, fill=ink)
            words.append(t)
        t = f"{rnd.choice((6, 8, 12))}-P-{rnd.randint(200000, 259999)}-DBB2-N"
        d.text((s(4.2), s(y - .3)), t, font=f, fill=ink)
        words.append(t)
    for i, n in enumerate(NOTES):
        d.text((s(.8), s(6.2 + i * .33)), n, font=f, fill=ink)
        words += n.split()
    return img, words


def add(doc, img, quality=None):
    page = doc.new_page(width=W_IN * 72, height=H_IN * 72)
    b = io.BytesIO()
    if quality:
        img.save(b, format="JPEG", quality=quality)
    else:
        img.save(b, format="PNG")
    page.insert_image(page.rect, stream=b.getvalue())


def build(path, seed=1):
    doc, truth = pymupdf.open(), []

    def put(img, words, quality=None):
        add(doc, img, quality)
        truth.append(words)

    im, w = sheet(seed, 300); put(im, w)                                            # 1 good scan
    im, w = sheet(seed + 1, 70); put(im, w)                                         # 2 low resolution
    im, w = sheet(seed + 2, 200, ink=226); put(im, w)                               # 3 very light print
    put(Image.new("L", (1169, 827), 255), [])                                       # 4 blank
    im, w = sheet(seed + 4, 200); put(im.filter(ImageFilter.GaussianBlur(5.5)), w, 60)  # 5 blurred
    im, w = sheet(seed + 5, 200); put(im.rotate(180), w)                            # 6 upside down
    im, w = sheet(seed + 6, 200); put(im.rotate(-5, fillcolor=255), w)              # 7 tilted 5 degrees
    page = doc.new_page(width=W_IN * 72, height=H_IN * 72)                          # 8 real text
    for i, n in enumerate(NOTES * 4):
        page.insert_text((60, 80 + 26 * i), n, fontsize=11)
    truth.append([])
    im = Image.radial_gradient("L").resize((1169, 827))                             # 9 a picture without text
    put(im, [], 70)
    im, w = sheet(seed + 9, 200)                                                    # 10 lying on its side
    im = im.rotate(-90, expand=True)
    page = doc.new_page(width=H_IN * 72, height=W_IN * 72)
    b = io.BytesIO(); im.save(b, format="PNG"); page.insert_image(page.rect, stream=b.getvalue()); truth.append(w)
    doc.save(path, garbage=3, deflate=True)
    return truth


if __name__ == "__main__":
    build(f"{out}/weak.pdf")
