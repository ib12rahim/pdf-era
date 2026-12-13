#include "Icons.h"
#include "Theme.h"

#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QImage>
#include <QSvgRenderer>
#include <QByteArray>

namespace era {

namespace {

// PDF-XChange-style colour icons, drawn for PDF ERA. 24x24 SVG bodies; "S" = theme outline colour.
const QHash<QString, QString> &bodies()
{
    static const QHash<QString, QString> b = {
        { "open", R"(<path d="M2.5 6.5V19a1 1 0 0 0 1 1h15.5l3-9H7.3L4.5 19" fill="#e9b740" stroke="#a87a14" stroke-width="1"/><path d="M2.5 6.5a1 1 0 0 1 1-1H9l2 2h7.5a1 1 0 0 1 1 1V11" fill="#f6cf5a" stroke="#a87a14" stroke-width="1"/><path d="M7.3 11H21.5l-3 9H3.5z" fill="#ffd968" stroke="#a87a14" stroke-width="1"/>)" },
        { "save", R"(<rect x="3" y="3" width="18" height="18" rx="1.5" fill="#6f55c9" stroke="#47358c" stroke-width="1"/><rect x="7" y="3.5" width="10" height="6" fill="#e8e6f2"/><rect x="13.5" y="4.5" width="2" height="4" fill="#47358c"/><rect x="6" y="13" width="12" height="7.5" fill="#ffffff" stroke="#47358c" stroke-width="0.8"/>)" },
        { "save-as", R"(<rect x="3" y="3" width="16" height="16" rx="1.5" fill="#6f55c9" stroke="#47358c" stroke-width="1"/><rect x="6.5" y="3.5" width="9" height="5" fill="#e8e6f2"/><rect x="5.5" y="12" width="11" height="6.5" fill="#ffffff"/><path d="M14 22l1-3.5 5.5-5.5 2.5 2.5-5.5 5.5z" fill="#f3a32b" stroke="#a86a0c" stroke-width="0.9"/>)" },
        { "print", R"(<rect x="6.5" y="2.5" width="11" height="7" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="2.5" y="8.5" width="19" height="9" rx="1.5" fill="#8f99a6" stroke="#59626e" stroke-width="1"/><rect x="6.5" y="14" width="11" height="7.5" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><circle cx="18.2" cy="11.3" r="1" fill="#55d06b"/>)" },
        { "undo", R"(<path d="M9 5.5L4 10.5l5 5" stroke="#3b8fe8" stroke-width="2.2"/><path d="M4.5 10.5H15a5 5 0 0 1 0 10h-3" stroke="#3b8fe8" stroke-width="2.2"/>)" },
        { "redo", R"(<path d="M15 5.5l5 5-5 5" stroke="#3b8fe8" stroke-width="2.2"/><path d="M19.5 10.5H9a5 5 0 0 0 0 10h3" stroke="#3b8fe8" stroke-width="2.2"/>)" },
        { "close", R"(<path d="M6 6l12 12M18 6L6 18" stroke="S" stroke-width="1.8"/>)" },
        { "exit", R"(<path d="M13 4H5v16h8" stroke="S" stroke-width="1.6"/><path d="M10 12h11M17.5 8.5L21 12l-3.5 3.5" stroke="#e0393e" stroke-width="2"/>)" },
        { "recent", R"(<circle cx="12" cy="12" r="9" fill="#ffffff" stroke="#3b8fe8" stroke-width="1.6"/><path d="M12 7v5l3.5 2" stroke="#2b3a4c" stroke-width="1.7"/>)" },
        { "properties", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><circle cx="15.5" cy="16.5" r="5" fill="#3b8fe8"/><path d="M15.5 15v4M15.5 13.2v.2" stroke="#ffffff" stroke-width="1.6"/>)" },
        { "info", R"(<circle cx="12" cy="12" r="9.5" fill="#3b8fe8"/><path d="M12 10.5v7M12 7v.3" stroke="#ffffff" stroke-width="2.2"/>)" },
        { "help", R"(<circle cx="12" cy="12" r="9.5" fill="#3b8fe8"/><path d="M9.3 9.3a2.8 2.8 0 1 1 3.9 2.6c-.8.4-1.2.9-1.2 1.8V14.5M12 17.6v.2" stroke="#ffffff" stroke-width="2"/>)" },
        { "copy", R"(<rect x="8" y="7" width="12" height="14" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="4" y="3" width="12" height="14" rx="1" fill="#e9eef5" stroke="#7d8692" stroke-width="1"/><path d="M7 7h6M7 10h6M7 13h4" stroke="#3b8fe8" stroke-width="1.2"/>)" },
        { "export", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M8 14h10M14.5 10.5L18 14l-3.5 3.5" stroke="#3baa48" stroke-width="2"/>)" },
        { "new-window", R"(<rect x="2.5" y="4.5" width="19" height="15" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="2.5" y="4.5" width="19" height="3.5" fill="#3b8fe8"/>)" },
        { "theme", R"(<circle cx="12" cy="12" r="9" fill="#ffffff" stroke="S" stroke-width="1.2"/><path d="M12 3a9 9 0 0 1 0 18z" fill="#2b2b2b"/>)" },
        { "collapse", R"(<path d="M7 14l5-5 5 5" stroke="S" stroke-width="1.6"/>)" },
        { "expand", R"(<path d="M7 10l5 5 5-5" stroke="S" stroke-width="1.6"/>)" },
        { "eye", R"(<path d="M2 12s3.6-6.5 10-6.5S22 12 22 12s-3.6 6.5-10 6.5S2 12 2 12z" fill="#ffffff" stroke="#59626e" stroke-width="1.2"/><circle cx="12" cy="12" r="3.3" fill="#3b8fe8"/>)" },
        { "eye-off", R"(<path d="M2 12s3.6-6.5 10-6.5S22 12 22 12s-3.6 6.5-10 6.5S2 12 2 12z" fill="#ffffff" stroke="#59626e" stroke-width="1.2"/><path d="M4 20L20 4" stroke="#e0393e" stroke-width="2"/>)" },
        { "hand", R"(<path d="M8 13.5V6.2a1.6 1.6 0 0 1 3.2 0V11M11.2 10.5V4.6a1.6 1.6 0 0 1 3.2 0V11M14.4 11V6.1a1.6 1.6 0 0 1 3.2 0v7.6c0 4.3-2.7 7.8-6.4 7.8-2.7 0-4.4-1.3-5.8-3.7l-2.4-4.2a1.5 1.5 0 0 1 2.6-1.5L8 15.4" fill="#ffffff" stroke="#59626e" stroke-width="1.1"/>)" },
        { "select", R"(<path d="M4 4.5h10M9 4.5v13M6.5 17.5h5" stroke="S" stroke-width="1.6"/><path d="M14 11.5l7 3-3 1-1 3z" fill="#ffffff" stroke="#2b3a4c" stroke-width="1"/>)" },
        { "snapshot", R"(<rect x="2.5" y="6.5" width="19" height="14" rx="2" fill="#8f99a6" stroke="#59626e" stroke-width="1"/><circle cx="12" cy="13.5" r="4.2" fill="#2b3a4c" stroke="#ffffff" stroke-width="1"/><circle cx="12" cy="13.5" r="2" fill="#3b8fe8"/><path d="M8.5 6.5L10 4h4l1.5 2.5" fill="#8f99a6" stroke="#59626e" stroke-width="1"/>)" },
        { "zoom-in", R"(<circle cx="10" cy="10" r="6.8" fill="#ffffff" fill-opacity="0.9" stroke="#3b8fe8" stroke-width="1.8"/><path d="M15 15l6 6" stroke="#59626e" stroke-width="3"/><path d="M7 10h6M10 7v6" stroke="#3baa48" stroke-width="2"/>)" },
        { "zoom-out", R"(<circle cx="10" cy="10" r="6.8" fill="#ffffff" fill-opacity="0.9" stroke="#3b8fe8" stroke-width="1.8"/><path d="M15 15l6 6" stroke="#59626e" stroke-width="3"/><path d="M7 10h6" stroke="#e0393e" stroke-width="2"/>)" },
        { "marquee", R"(<rect x="2.5" y="2.5" width="13" height="11" fill="#3b8fe8" fill-opacity="0.2" stroke="#3b8fe8" stroke-width="1.2" stroke-dasharray="2 1.5"/><circle cx="15" cy="15" r="4.3" fill="#ffffff" stroke="#3b8fe8" stroke-width="1.5"/><path d="M18.2 18.2L21.5 21.5" stroke="#59626e" stroke-width="2.4"/>)" },
        { "loupe", R"(<circle cx="10" cy="10" r="7.5" fill="#bfe0ff" stroke="#59626e" stroke-width="1.6"/><path d="M15.5 15.5l6 6" stroke="#59626e" stroke-width="3"/><path d="M6.5 9a4 4 0 0 1 3-3" stroke="#ffffff" stroke-width="1.5"/>)" },
        { "fit-page", R"(<rect x="5" y="2.5" width="14" height="19" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M8 7h8M8 10h8M8 13h5" stroke="#3b8fe8" stroke-width="1.2"/><path d="M2 8V3h3M22 8V3h-3M2 16v5h3M22 16v5h-3" stroke="#3baa48" stroke-width="1.4"/>)" },
        { "fit-width", R"(<rect x="5" y="3" width="14" height="18" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M1.5 12h6M16.5 12h6M4 9.5L1.5 12 4 14.5M20 9.5l2.5 2.5-2.5 2.5" stroke="#3baa48" stroke-width="1.5"/>)" },
        { "actual-size", R"(<rect x="3" y="3" width="18" height="18" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><text x="12" y="16" font-family="Segoe UI, Arial" font-size="9" font-weight="700" fill="#3b8fe8" text-anchor="middle">1:1</text>)" },
        { "rotate-cw", R"(<path d="M5 4.5h8l4 4V20H5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M8 14a5 5 0 0 1 9.3-2.5" stroke="#3baa48" stroke-width="2"/><path d="M18.5 8.5v3.5h-3.5" stroke="#3baa48" stroke-width="2"/>)" },
        { "rotate-ccw", R"(<path d="M7 4.5h8l4 4V20H7z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M16 14a5 5 0 0 0-9.3-2.5" stroke="#3baa48" stroke-width="2"/><path d="M5.5 8.5v3.5H9" stroke="#3baa48" stroke-width="2"/>)" },
        { "single", R"(<rect x="6" y="2.5" width="12" height="19" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/>)" },
        { "continuous", R"(<rect x="6" y="1" width="12" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="6" y="13" width="12" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/>)" },
        { "facing", R"(<rect x="2" y="3" width="9.5" height="18" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="12.5" y="3" width="9.5" height="18" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/>)" },
        { "continuous-facing", R"(<rect x="2" y="1" width="9.5" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="12.5" y="1" width="9.5" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="2" y="13" width="9.5" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="12.5" y="13" width="9.5" height="10" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/>)" },
        { "first", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M8.5 8v8M16 8l-5 4 5 4" stroke="#ffffff" stroke-width="1.8"/>)" },
        { "prev", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M14 8l-4.5 4 4.5 4" stroke="#ffffff" stroke-width="1.9"/>)" },
        { "next", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M10 8l4.5 4-4.5 4" stroke="#ffffff" stroke-width="1.9"/>)" },
        { "last", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M15.5 8v8M8 8l5 4-5 4" stroke="#ffffff" stroke-width="1.8"/>)" },
        { "zoom-minus", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M7.5 12h9" stroke="#ffffff" stroke-width="2.2"/>)" },
        { "zoom-plus", R"(<circle cx="12" cy="12" r="9.5" fill="#2f6fbd" stroke="#8ec0f5" stroke-width="1"/><path d="M7.5 12h9M12 7.5v9" stroke="#ffffff" stroke-width="2.2"/>)" },
        { "bookmark", R"(<path d="M6 2.5h12v19l-6-4.5-6 4.5z" fill="#3b8fe8" stroke="#1f5fa8" stroke-width="1"/>)" },
        { "pages", R"(<rect x="3" y="2.5" width="11" height="14" rx="1" fill="#e9eef5" stroke="#7d8692" stroke-width="1"/><rect x="9" y="7.5" width="11" height="14" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M11.5 12h6M11.5 15h6M11.5 18h4" stroke="#3b8fe8" stroke-width="1.1"/>)" },
        { "layers", R"(<path d="M12 3l9.5 5L12 13 2.5 8z" fill="#3b8fe8" stroke="#1f5fa8" stroke-width="1"/><path d="M2.5 12L12 17l9.5-5" stroke="#3baa48" stroke-width="1.6"/><path d="M2.5 16L12 21l9.5-5" stroke="#f08c1a" stroke-width="1.6"/>)" },
        { "attachment", R"(<path d="M16.5 7.5l-7.6 7.6a2.2 2.2 0 0 0 3.1 3.1l8.2-8.2a4 4 0 0 0-5.7-5.7L5.9 12.9a5.8 5.8 0 0 0 8.2 8.2l5.4-5.4" stroke="#8f99a6" stroke-width="1.9"/>)" },
        { "comments", R"(<path d="M2.5 4.5h12.5v9H8l-3.5 3v-3h-2z" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M17 9h4.5v9H20v3l-3.5-3H11v-2.5" fill="#fff1a8" stroke="#b08a00" stroke-width="1"/>)" },
        { "search", R"(<circle cx="10" cy="10" r="6.5" fill="#ffffff" fill-opacity="0.85" stroke="#59626e" stroke-width="1.8"/><path d="M15 15l6 6" stroke="#59626e" stroke-width="3"/>)" },
        { "search-folder", R"(<path d="M2.5 6.5a1 1 0 0 1 1-1H9l2 2h8.5a1 1 0 0 1 1 1V18a1 1 0 0 1-1 1h-16a1 1 0 0 1-1-1z" fill="#f6cf5a" stroke="#a87a14" stroke-width="1"/><circle cx="14" cy="13.5" r="3.6" fill="#ffffff" stroke="#59626e" stroke-width="1.5"/><path d="M16.6 16.1l4.4 4.4" stroke="#59626e" stroke-width="2.4"/>)" },
        { "ocr", R"(<rect x="2.5" y="4.5" width="19" height="15" rx="1.5" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><text x="12" y="15.8" font-family="Segoe UI, Arial" font-size="8.5" font-weight="700" fill="#3b8fe8" text-anchor="middle">OCR</text><path d="M2 9V3h6M22 9V3h-6M2 15v6h6M22 15v6h-6" stroke="#3baa48" stroke-width="1.3"/>)" },
        { "ocr-batch", R"(<rect x="5.5" y="2.5" width="16" height="13" rx="1.5" fill="#e9eef5" stroke="#7d8692" stroke-width="1"/><rect x="2.5" y="7.5" width="16" height="13" rx="1.5" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><text x="10.5" y="17.3" font-family="Segoe UI, Arial" font-size="7.5" font-weight="700" fill="#3b8fe8" text-anchor="middle">OCR</text>)" },
        { "format", R"(<circle cx="12" cy="12" r="9" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><circle cx="8.3" cy="9.3" r="1.8" fill="#e0393e"/><circle cx="12.5" cy="7.2" r="1.8" fill="#f5c518"/><circle cx="16.2" cy="10.3" r="1.8" fill="#3baa48"/><circle cx="15.5" cy="15" r="1.8" fill="#3b8fe8"/>)" },
        { "summarize", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M2.5 5.5h9v6H7l-2.5 2v-2h-2z" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M8 15h8M8 18h6" stroke="#3b8fe8" stroke-width="1.3"/>)" },
        { "keep-tool", R"(<path d="M9 3h6l-1 6 3.5 3h-11L10 9z" fill="#e0393e" stroke="#8c1c1f" stroke-width="1"/><path d="M12 12v9" stroke="#59626e" stroke-width="1.6"/>)" },
        { "delete", R"(<path d="M5 7h14l-1.2 13.2a1 1 0 0 1-1 .8H7.2a1 1 0 0 1-1-.8z" fill="#e9eef5" stroke="#59626e" stroke-width="1"/><path d="M3.5 6.5h17M9 6.5V4h6v2.5" stroke="#59626e" stroke-width="1.4"/><path d="M9.5 10l5 7M14.5 10l-5 7" stroke="#e0393e" stroke-width="1.8"/>)" },
        { "group", R"(<rect x="2.5" y="2.5" width="9" height="9" fill="#3b8fe8" fill-opacity="0.35" stroke="#3b8fe8" stroke-width="1.2"/><rect x="12.5" y="12.5" width="9" height="9" fill="#3baa48" fill-opacity="0.35" stroke="#3baa48" stroke-width="1.2"/><rect x="1.5" y="1.5" width="21" height="21" stroke="S" stroke-width="1" stroke-dasharray="2 1.5"/>)" },
        { "ungroup", R"(<rect x="2.5" y="2.5" width="9" height="9" fill="#3b8fe8" fill-opacity="0.35" stroke="#3b8fe8" stroke-width="1.2"/><rect x="12.5" y="12.5" width="9" height="9" fill="#3baa48" fill-opacity="0.35" stroke="#3baa48" stroke-width="1.2"/><path d="M15 4l5 5M20 4l-5 5" stroke="#e0393e" stroke-width="1.6"/>)" },
        { "lock", R"(<rect x="4.5" y="10.5" width="15" height="11" rx="1.5" fill="#f5c518" stroke="#a87a14" stroke-width="1"/><path d="M8 10.5V7.5a4 4 0 0 1 8 0v3" stroke="#8f99a6" stroke-width="2"/><circle cx="12" cy="15.5" r="1.4" fill="#59626e"/>)" },
        { "note", R"(<path d="M3 3.5h18v12.5h-8.5L7 20.5V16H3z" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M6.5 7.5h11M6.5 10.5h11M6.5 13.2h6" stroke="#8a6d00" stroke-width="1.1"/>)" },
        { "highlight", R"(<rect x="2.5" y="2.5" width="19" height="19" rx="1" fill="#fff200" stroke="#b0a400" stroke-width="1"/><path d="M8 6.5h8M12 6.5v11" stroke="#1b1b1b" stroke-width="2.4"/>)" },
        { "underline", R"(<path d="M7.5 4v6.5a4.5 4.5 0 0 0 9 0V4" stroke="S" stroke-width="1.6"/><path d="M4.5 20.5h15" stroke="#3baa48" stroke-width="2.4"/>)" },
        { "squiggly", R"(<path d="M7.5 3v6a4.5 4.5 0 0 0 9 0V3" stroke="S" stroke-width="1.6"/><path d="M3 19.5l2-2 2 2 2-2 2 2 2-2 2 2 2-2 2 2 2-2" stroke="#3b8fe8" stroke-width="1.6"/>)" },
        { "strikeout", R"(<path d="M16.5 6.5C15.6 5 14 4 12 4c-2.8 0-4.5 1.6-4.5 3.5 0 4.4 9.5 2.6 9.5 7.6 0 2.1-2 3.9-5 3.9-2.3 0-4-1-5-2.6" stroke="S" stroke-width="1.6"/><path d="M3 12h18" stroke="#e0393e" stroke-width="2.2"/>)" },
        { "replace-text", R"(<path d="M3 6h9" stroke="#e0393e" stroke-width="2"/><path d="M3 9.5h9" stroke="S" stroke-width="1.2"/><path d="M15 4h6v6h-6z" fill="#3b8fe8"/><path d="M16.5 7h3" stroke="#ffffff" stroke-width="1.2"/><path d="M4 15l3-2.5M4 15l3 2.5M4 15h10" stroke="#3b8fe8" stroke-width="1.5"/><path d="M3 20.5h18" stroke="#3b8fe8" stroke-width="1.5"/>)" },
        { "insert-text", R"(<path d="M5 21l7-15 7 15" stroke="#3b8fe8" stroke-width="2.2"/><path d="M3 3.5h18" stroke="S" stroke-width="1.2"/>)" },
        { "typewriter", R"(<path d="M4 4.5h16M12 4.5v15M9 19.5h6" stroke="S" stroke-width="2"/><path d="M16.5 14v7" stroke="#e0393e" stroke-width="1.6"/>)" },
        { "textbox", R"(<rect x="2.5" y="3.5" width="19" height="17" rx="1" fill="#ffffff" stroke="#e0393e" stroke-width="1.6"/><path d="M7 8h10M12 8v8" stroke="#1b1b1b" stroke-width="2"/>)" },
        { "callout", R"(<rect x="8.5" y="2.5" width="13" height="10" rx="1" fill="#ffffff" stroke="#e0393e" stroke-width="1.5"/><path d="M11.5 6h7M11.5 9h5" stroke="#1b1b1b" stroke-width="1.3"/><path d="M8.5 9.5L3 20" stroke="#e0393e" stroke-width="1.5"/><path d="M3 20l.5-4M3 20l3.6-1.7" stroke="#e0393e" stroke-width="1.5"/>)" },
        { "line", R"(<path d="M3.5 20.5L20.5 3.5" stroke="#e0393e" stroke-width="2.2"/>)" },
        { "arrow", R"(<path d="M3.5 20.5L19 5" stroke="#e0393e" stroke-width="2.2"/><path d="M11 4.5h8.5V13" stroke="#e0393e" stroke-width="2.2"/>)" },
        { "polyline", R"(<path d="M2.5 18.5l5-10 7 7 7-12" stroke="#e0393e" stroke-width="2.2"/><circle cx="7.5" cy="8.5" r="1.6" fill="#ffffff" stroke="#3b8fe8" stroke-width="1"/><circle cx="14.5" cy="15.5" r="1.6" fill="#ffffff" stroke="#3b8fe8" stroke-width="1"/>)" },
        { "polygon", R"(<path d="M12 2.5l9.5 7.2-3.6 11.3H6.1L2.5 9.7z" stroke="#e0393e" stroke-width="2"/>)" },
        { "rectangle", R"(<rect x="3" y="5.5" width="18" height="13" stroke="#e0393e" stroke-width="2.2"/>)" },
        { "oval", R"(<ellipse cx="12" cy="12" rx="9.3" ry="7" stroke="#e0393e" stroke-width="2.2"/>)" },
        { "cloud", R"(<path d="M6 9.2a3 3 0 0 1 5-2.3 3.2 3.2 0 0 1 5.5.1A3 3 0 0 1 19 12a3 3 0 0 1-2 5.3 3 3 0 0 1-5 .7 3 3 0 0 1-5.2-.6A3 3 0 0 1 5 12a3 3 0 0 1 1-2.8z" stroke="#e0393e" stroke-width="1.8"/>)" },
        { "pencil", R"(<path d="M4 20l1.2-4.6L15.6 5a2 2 0 0 1 2.8 0l.6.6a2 2 0 0 1 0 2.8L8.6 18.8z" fill="#f3a32b" stroke="#8a5a0a" stroke-width="1"/><path d="M4 20l1.2-4.6 3.4 3.4z" fill="#f6dcb0"/><path d="M14 6.6l3.4 3.4" stroke="#8a5a0a" stroke-width="1"/>)" },
        { "area-highlight", R"(<rect x="2.5" y="4.5" width="19" height="15" fill="#fff200" fill-opacity="0.85" stroke="#b0a400" stroke-width="1"/><path d="M5.5 8.5h13M5.5 11.5h13M5.5 14.5h9" stroke="#1b1b1b" stroke-width="1"/>)" },
        { "add-text", R"(<rect x="2.5" y="3.5" width="19" height="17" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M6 8h9M10.5 8v9" stroke="#2b3a4c" stroke-width="2"/><path d="M17 13v6M14 16h6" stroke="#3baa48" stroke-width="1.8"/>)" },
        { "add-image", R"(<rect x="2.5" y="4.5" width="17" height="14" rx="1" fill="#bfe0ff" stroke="#59626e" stroke-width="1"/><path d="M2.5 16l5-5 4 4 3-3 5 5" fill="#3baa48" stroke="#2c7d36" stroke-width="1"/><circle cx="14.5" cy="8.5" r="1.6" fill="#ffd23f"/><circle cx="19" cy="18.5" r="4" fill="#3baa48"/><path d="M19 16.5v4M17 18.5h4" stroke="#ffffff" stroke-width="1.5"/>)" },
        { "edit-text", R"(<rect x="2.5" y="3.5" width="17" height="13" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M5.5 7.5h10M5.5 10.5h7M5.5 13.5h5" stroke="#2b3a4c" stroke-width="1.4"/><path d="M12 22l1-3.5 6.5-6.5 2.5 2.5-6.5 6.5z" fill="#f3a32b" stroke="#a86a0c" stroke-width="0.9"/>)" },
        { "whiteout", R"(<rect x="2.5" y="3.5" width="19" height="17" rx="1" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M5.5 7.5h13M5.5 11h13M5.5 14.5h13M5.5 18h8" stroke="#8f99a6" stroke-width="1.2"/><rect x="8" y="9" width="10" height="7" fill="#ffffff" stroke="#e0393e" stroke-width="1.3" stroke-dasharray="2 1.2"/>)" },
        { "crop", R"(<path d="M6.5 2v15.5H22" stroke="#59626e" stroke-width="2"/><path d="M2 6.5h15.5V22" stroke="#59626e" stroke-width="2"/><rect x="7.5" y="7.5" width="9" height="9" fill="#3b8fe8" fill-opacity="0.3"/>)" },
        { "insert-page", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><circle cx="17.5" cy="17.5" r="5" fill="#3baa48"/><path d="M17.5 15v5M15 17.5h5" stroke="#ffffff" stroke-width="1.6"/>)" },
        { "insert-file", R"(<path d="M2.5 6.5V19a1 1 0 0 0 1 1h12" fill="none" stroke="#a87a14" stroke-width="1"/><path d="M2.5 6.5a1 1 0 0 1 1-1H8l2 2h6a1 1 0 0 1 1 1v3" fill="#f6cf5a" stroke="#a87a14" stroke-width="1"/><path d="M2.5 9H16v10H3.5a1 1 0 0 1-1-1z" fill="#ffd968" stroke="#a87a14" stroke-width="1"/><circle cx="18" cy="17.5" r="5" fill="#3baa48"/><path d="M18 15v5M15.5 17.5h5" stroke="#ffffff" stroke-width="1.6"/>)" },
        { "delete-page", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><circle cx="17.5" cy="17.5" r="5" fill="#e0393e"/><path d="M15 17.5h5" stroke="#ffffff" stroke-width="1.8"/>)" },
        { "extract-page", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M8 14h10M14.5 10.5L18 14l-3.5 3.5" stroke="#3b8fe8" stroke-width="2"/>)" },
        { "rotate-page-cw", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M8 15a4.5 4.5 0 0 1 8.5-2" stroke="#e08a1e" stroke-width="2"/><path d="M17.5 10v3.5H14" stroke="#e08a1e" stroke-width="2"/>)" },
        { "rotate-page-ccw", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M16 15a4.5 4.5 0 0 0-8.5-2" stroke="#e08a1e" stroke-width="2"/><path d="M6.5 10v3.5H10" stroke="#e08a1e" stroke-width="2"/>)" },
        { "move-page", R"(<rect x="2.5" y="3" width="9" height="12" rx="0.5" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><rect x="12.5" y="9" width="9" height="12" rx="0.5" fill="#e9eef5" stroke="#7d8692" stroke-width="1"/><path d="M7 17.5c0 2.5 1.5 3.5 4 3.5M5.5 16l1.5 1.5L8.5 16" stroke="#3b8fe8" stroke-width="1.6"/>)" },
        { "flatten", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M6 17h12" stroke="#2b3a4c" stroke-width="1.6"/><rect x="7" y="9" width="10" height="5" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M12 6v3M10.3 7.5L12 9l1.7-1.5" stroke="#e0393e" stroke-width="1.4"/>)" },
        { "import-comments", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M2.5 5.5h7v5H6l-2 1.6V10.5H2.5z" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M18 14H8M11.5 10.5L8 14l3.5 3.5" stroke="#3baa48" stroke-width="2"/>)" },
        { "export-comments", R"(<path d="M5 2.5h9l5 5V21a.5.5 0 0 1-.5.5H5a.5.5 0 0 1-.5-.5V3a.5.5 0 0 1 .5-.5z" fill="#ffffff" stroke="#7d8692" stroke-width="1"/><path d="M14 2.5V7.5h5" fill="#dfe3e8" stroke="#7d8692" stroke-width="1"/><path d="M2.5 5.5h7v5H6l-2 1.6V10.5H2.5z" fill="#ffd23f" stroke="#b08a00" stroke-width="1"/><path d="M8 14h10M14.5 10.5L18 14l-3.5 3.5" stroke="#3b8fe8" stroke-width="2"/>)" },
        { "line-highlight", R"(<path d="M3 17L10 10l4 4 7-7" stroke="#e0393e" stroke-opacity="0.55" stroke-width="5" stroke-linecap="round" stroke-linejoin="round"/><path d="M3 17L10 10l4 4 7-7" stroke="#8c1c1f" stroke-width="1"/>)" },
        { "limit-flag", R"(<path d="M5.5 2.5v19" stroke="#59626e" stroke-width="1.8"/><path d="M6.5 3.5l13 4.5-13 4.5z" fill="#e0393e" stroke="#8c1c1f" stroke-width="1"/><path d="M2.5 21.5h7" stroke="#59626e" stroke-width="1.6"/>)" },
        { "legend", R"(<rect x="2.5" y="3.5" width="19" height="17" fill="#ffffff" stroke="#59626e" stroke-width="1"/><path d="M5 8h4" stroke="#e0393e" stroke-width="2.6" stroke-linecap="round"/><path d="M5 12.5h4" stroke="#3b8fe8" stroke-width="2.6" stroke-linecap="round"/><path d="M5 17h4" stroke="#3baa48" stroke-width="2.6" stroke-linecap="round"/><path d="M11.5 8h7M11.5 12.5h7M11.5 17h5" stroke="#7d8692" stroke-width="1.2"/>)" },
        { "legend-update", R"(<rect x="2.5" y="3.5" width="15" height="14" fill="#ffffff" stroke="#59626e" stroke-width="1"/><path d="M5 7.5h3" stroke="#e0393e" stroke-width="2.4" stroke-linecap="round"/><path d="M5 11.5h3" stroke="#3b8fe8" stroke-width="2.4" stroke-linecap="round"/><path d="M10 7.5h5M10 11.5h5" stroke="#7d8692" stroke-width="1.1"/><circle cx="17.5" cy="17.5" r="5" fill="#3baa48"/><path d="M15.2 17.3a2.4 2.4 0 0 1 4.3-1.2M19.8 17.7a2.4 2.4 0 0 1-4.3 1.2" stroke="#ffffff" stroke-width="1.2"/>)" },
        { "distance", R"(<path d="M3 15.5h18" stroke="#2f6fbd" stroke-width="1.6"/><path d="M3 12v7M21 12v7" stroke="#2f6fbd" stroke-width="1.4"/><path d="M6.5 13.2L3.8 15.5l2.7 2.3M17.5 13.2l2.7 2.3-2.7 2.3" stroke="#2f6fbd" stroke-width="1.3"/><text x="12" y="10" font-family="Segoe UI, Arial" font-size="7" font-weight="700" fill="#2b3a4c" text-anchor="middle">12.5</text>)" },
        { "perimeter", R"(<path d="M3.5 19.5l5-12 6 4 6-7" fill="none" stroke="#2f6fbd" stroke-width="1.8" stroke-linejoin="round"/><circle cx="3.5" cy="19.5" r="1.6" fill="#ffffff" stroke="#2f6fbd"/><circle cx="8.5" cy="7.5" r="1.6" fill="#ffffff" stroke="#2f6fbd"/><circle cx="14.5" cy="11.5" r="1.6" fill="#ffffff" stroke="#2f6fbd"/><circle cx="20.5" cy="4.5" r="1.6" fill="#ffffff" stroke="#2f6fbd"/>)" },
        { "area-measure", R"(<path d="M3.5 18.5l3-12 12-2 2 13z" fill="#3b8fe8" fill-opacity="0.3" stroke="#2f6fbd" stroke-width="1.6" stroke-linejoin="round"/><text x="12" y="15" font-family="Segoe UI, Arial" font-size="7" font-weight="700" fill="#2b3a4c" text-anchor="middle">m²</text>)" },
        { "calibrate", R"(<rect x="2" y="8" width="20" height="8" rx="1" fill="#f5c518" stroke="#a87a14" stroke-width="1"/><path d="M5 8v4M8 8v2.5M11 8v4M14 8v2.5M17 8v4M20 8v2.5" stroke="#59626e" stroke-width="1"/>)" },
        { "new-set", R"(<rect x="2.5" y="4.5" width="13" height="13" rx="2" fill="#e0393e" stroke="#8c1c1f" stroke-width="1"/><rect x="6" y="8" width="6" height="6" fill="#ffffff" fill-opacity="0.8"/><circle cx="18" cy="18" r="5" fill="#3baa48"/><path d="M18 15.5v5M15.5 18h5" stroke="#ffffff" stroke-width="1.6"/>)" },
        { "assign-set", R"(<path d="M3 14l6-6 3 3 6-6" stroke="#59626e" stroke-width="1.4" fill="none"/><rect x="12.5" y="12.5" width="9" height="9" rx="1.5" fill="#e0393e" stroke="#8c1c1f" stroke-width="1"/><path d="M14.8 17l1.8 1.8 3.2-3.6" stroke="#ffffff" stroke-width="1.5"/>)" },
        { "stamp", R"(<path d="M9 13V9.3a3 3 0 1 1 6 0V13" fill="#8f99a6" stroke="#59626e" stroke-width="1"/><rect x="3.5" y="13" width="17" height="4.5" rx="1" fill="#e0393e" stroke="#8c1c1f" stroke-width="1"/><path d="M4.5 20.5h15" stroke="S" stroke-width="1.6"/>)" }
    };
    return b;
}

QHash<QString, QIcon> &cache()
{
    static QHash<QString, QIcon> c;
    return c;
}

QPixmap render(const QString &body, const QColor &stroke, const QColor &accent, int px)
{
    QString b = body;
    b.replace(QLatin1String("\"S\""), QLatin1Char('"') + stroke.name() + QLatin1Char('"'));
    b.replace(QLatin1String("\"A\""), QLatin1Char('"') + accent.name() + QLatin1Char('"'));
    const QString svg = QStringLiteral("<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" fill=\"none\" "
                                       "stroke-width=\"1.5\" stroke-linecap=\"round\" stroke-linejoin=\"round\">%1</svg>")
                            .arg(b);
    QSvgRenderer r(svg.toUtf8());
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    r.render(&p);
    return pm;
}

} // namespace

QIcon Icons::get(const QString &name)
{
    const QString key = name + (Theme::mode() == Theme::Dark ? QLatin1String("#d") : QLatin1String("#l"));
    auto it = cache().constFind(key);
    if (it != cache().constEnd())
        return *it;
    const QString body = bodies().value(name);
    QIcon icon;
    if (!body.isEmpty()) {
        const QColor stroke = Theme::icon();
        const QColor accent = Theme::accent();
        QColor dis = Theme::textMuted();
        dis.setAlpha(140);
        for (int px : { 16, 20, 24, 32, 40, 48, 64 }) {
            const QPixmap pm = render(body, stroke, accent, px);
            icon.addPixmap(pm, QIcon::Normal);
            QImage g = pm.toImage().convertToFormat(QImage::Format_ARGB32);
            for (int y = 0; y < g.height(); ++y) {
                QRgb *row = reinterpret_cast<QRgb *>(g.scanLine(y));
                for (int x = 0; x < g.width(); ++x) {
                    const int v = qGray(row[x]);
                    row[x] = qRgba(v, v, v, qAlpha(row[x]) * 45 / 100);
                }
            }
            icon.addPixmap(QPixmap::fromImage(g), QIcon::Disabled);
        }
    }
    cache().insert(key, icon);
    return icon;
}

void Icons::clearCache()
{
    cache().clear();
}

QIcon Icons::appIcon()
{
    static QIcon icon;
    if (!icon.isNull())
        return icon;
    // PDF ERA mark: violet page with a folded corner and a cyan reference line.
    const QString svg = QStringLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 64 64\">"
        "<path d=\"M12 4h28l14 14v40a2 2 0 0 1-2 2H12a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z\" fill=\"#8e4fd6\"/>"
        "<path d=\"M40 4v12a2 2 0 0 0 2 2h12z\" fill=\"#c9a2f2\"/>"
        "<path d=\"M18 46V30h10v-8h14\" fill=\"none\" stroke=\"#6c63ff\" stroke-width=\"7\" stroke-opacity=\"0.75\" stroke-linejoin=\"miter\"/>"
        "<path d=\"M18 46V30h10v-8h14\" fill=\"none\" stroke=\"#7fd8ff\" stroke-width=\"1.4\"/>"
        "<circle cx=\"42\" cy=\"22\" r=\"2.2\" fill=\"#7fd8ff\"/>"
        "<text x=\"32\" y=\"58\" font-family=\"Segoe UI, Arial\" font-size=\"11\" font-weight=\"700\" fill=\"#ffffff\" text-anchor=\"middle\">ERA</text>"
        "</svg>");
    QSvgRenderer r(svg.toUtf8());
    for (int px : { 16, 24, 32, 48, 64, 128, 256 }) {
        QPixmap pm(px, px);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        r.render(&p);
        icon.addPixmap(pm);
    }
    return icon;
}

} // namespace era
