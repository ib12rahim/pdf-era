# Third-party components

| Component | Use in PDF ERA | Licence |
| --- | --- | --- |
| MuPDF (Artifex Software) | PDF parsing, rendering, text extraction, PDF writing | AGPL-3.0 |
| Tesseract OCR 5 (bundled in MuPDF) | OCR engine | Apache-2.0 |
| Leptonica (bundled in MuPDF) | Image handling for OCR | BSD-2-Clause style |
| FreeType, HarfBuzz, libjpeg, OpenJPEG, jbig2dec, zlib, lcms2, Brotli, gumbo, MuJS (bundled in MuPDF) | Fonts, images, compression, colour | Various permissive / AGPL per MuPDF |
| Qt 6 (The Qt Company) | User interface | LGPL-3.0 (dynamically linked) |
| tessdata_best eng / ara models | OCR language data | Apache-2.0 |

PDF ERA itself is released under the GNU Affero General Public License v3.0 (see LICENSE),
because it links MuPDF. The complete source is at https://github.com/ib12rahim/pdf-era.
The icon set is original to PDF ERA.
