# PDF ERA

PDF reader, search and OCR tool for engineering documents (P&IDs, isometrics, layouts, datasheets, A0/A1 drawings),
built for Windows with a Foxit-style interface.

**Phase 1 (this release): viewer, search, OCR**

- Fast tiled rendering of large drawings (multi-threaded, progressive), tabs, thumbnails, bookmarks, layers, attachments
- Zoom 1-6400 %, fit page / width, marquee zoom, loupe, snapshot, rotate view, single / continuous / facing layouts
- Quick find (Ctrl+F) and advanced search (Ctrl+Shift+F) in the current document, all open documents or a whole folder,
  with wildcards (`*-UT-00?`), regular expressions, whole words, case and diacritic options; searches AutoCAD SHX text
  stored as hidden comments; folder text index cached for instant repeat searches; export results to CSV
- CAD lettering drawn as pen strokes (AutoCAD "simplex", as on Solar Turbines P&IDs) is read from the strokes themselves,
  without OCR guessing: instrument bubbles, line numbers, valve tags, vertical and angled text
- OCR for scanned drawings and documents (English and Arabic): text-line detection for P&IDs, vertical text,
  ruled-line removal, tag-grammar correction; writes an invisible text layer readable by Foxit, PDF-XChange and Adobe
- OCR page report: lists the pages that could not be read well, with the cause (low resolution, blurred, faint, tilted,
  upside down ...) and marks the doubtful places; "Check Pages First" finds them before OCR by reading a sample of each page

Planned: Phase 2 comments and markup, Phase 3 content and page editing, Phase 4 P&ID tools (reference line,
system-limit and test-pack colouring with legend, measurement, custom stamps).

## Download

GitHub Actions builds every push. Open **Actions > Build PDF ERA (Windows) > latest run > Artifacts**:

- `PDF-ERA-Setup-x.y.z` - installer (per-user, no admin rights needed)
- `PDF-ERA-Portable-x.y.z` - unzip and run `PDF-ERA.exe`; settings stay in the `data` folder beside it

Tagged versions (`v0.1.0`, ...) are also published under **Releases**.

## Build

Windows: see `.github/workflows/build.yml` (MuPDF 1.28 built from source with Tesseract, Qt 6.8, MSVC 2022).

Linux (development): build MuPDF with `make build=release tesseract=yes libs`, then
`cmake -S . -B build -DMUPDF_DIR=/path/to/mupdf && cmake --build build`.

`era-cli` is a command-line test tool using the same core (info, render, search, ocr).

## Licence

AGPL-3.0 (PDF ERA links MuPDF). See LICENSE and THIRD-PARTY-NOTICES.md.
