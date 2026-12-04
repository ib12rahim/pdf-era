# Phase 1 study notes (reference apps and sample output files)

Behavioural study of Foxit PDF Editor and PDF-XChange Editor (screens and workflows) and structural
analysis of a marked-up P&ID set saved by Foxit. No reference application code was decompiled.

## Structures found in the sample marked-up P&ID (147 pages)

| Structure | Detail | Consequence for PDF ERA |
| --- | --- | --- |
| AutoCAD SHX text | ~43,000 `/Square` annots, `/T (AutoCAD SHX Text)`, `/F 64` (ReadOnly), no `/AP`, text in `/Contents` | Search indexes annotation contents; quick find and folder search include them |
| OCR layer | Every page: `BT 3 Tr ... ET` with Type0 font `HiddenHorzOCR` (Adobe Paper Capture) | OCR writes the same kind of layer (render mode 3, Type0/Identity-H glyph-less font, ToUnicode); "skip pages with text" detects it |
| Layers | 1,067 OCGs (153 names) grouped per source drawing in `/OCProperties/D/Order` | Layers pane shows the Order tree with check boxes |
| Bookmarks | 409 | Bookmarks pane with filter |
| Page sizes | A3 landscape and 34 x 22 in, `/Rotate` 0/90/180/270 | Renderer honours `/Rotate` and mixed sizes |
| Line / PolyLine markup | `/BS /W 5`, `/CA 0.72` (Foxit default) or `0.6`, `/C` colour per system, `/NM` UUID, `/IRT` + `/RT /Group` for grouped marks, `/RC` rich text | Phase 2/4: write the same keys and appearance streams |
| Foxit appearance streams | Line AP uses an ExtGState named `/FOXIT` with `/CA` `/ca`; PolyLine AP = `/GS0 gs /Fm0 Do` | Phase 2: generate standard APs so Foxit, PDF-XChange and Adobe render identically |
| FreeText | `/DA`, `/DS` (CSS-like), `/IT /FreeTextCallout` / `/FreeTextTypewriter`, `/Rotation` | Phase 2 |
| Stamps | Image stamps with `/Name /#23<name>` and rotated `/AP` form | Phase 4 custom stamps |
| Measurement | No `/Measure` dictionaries in this file | Phase 4 will write standard `/Measure` (`/RL`) dictionaries |

## Foxit reference line (for Phase 4)

When a Line or PolyLine annotation is selected, Foxit draws a 1 px light-blue line exactly along the
annotation's vertices (the geometric centre line) with round vertex handles, on top of the translucent
thick stroke. With 60-72 % opacity the drawing's own line shows through the thick stroke and the thin
centre line shows where the vertices sit, which is what lets the user align the mark with the P&ID line.
The centre line disappears when the annotation is deselected. PDF ERA Phase 4 will draw it while
drawing and while selected, with an option to keep it visible, and will add snapping to the vector lines
of the drawing underneath.

## Foxit look (dark theme)

Chrome #333333, document tab strip and left icon bar #424242, active tab text and underline violet
(#D3A0E8), input fields #242424. Ribbon tabs: File, Home, Convert, Edit, Organize, Comment, View, Form,
Protect, Share, Accessibility, Help. Large icons (about 28 px) with text below, small icon columns,
thin separators, no group captions.

## PDF-XChange search and OCR

Search pane: What / Where (document or folder) / Options (case, whole words, diacritics, page text,
bookmarks, comments, form fields, attachments, document info, subfolders), results grouped per file.
OCR dialog: page range and subset, skip pages with text, language, accuracy, deskew, rotation detection,
output type. PDF ERA Phase 1 covers the same options.
