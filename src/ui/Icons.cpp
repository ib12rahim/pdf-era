#include "Icons.h"
#include "Theme.h"

#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>
#include <QByteArray>

namespace era {

namespace {

// Each entry: SVG body on a 24x24 grid. "S" = stroke colour, "A" = accent colour.
const QHash<QString, QString> &bodies()
{
    static const QHash<QString, QString> b = {
        { "open", R"(<path d="M3 6.5h6l2 2h9.5V19H3z" stroke="S"/><path d="M3 10h17.5" stroke="A"/>)" },
        { "save", R"(<path d="M4 4h13l3 3v13H4z" stroke="S"/><path d="M8 4v5h7V4" stroke="S"/><rect x="8" y="13" width="8" height="7" stroke="A"/>)" },
        { "save-as", R"(<path d="M4 4h13l3 3v6M13 20H4V4" stroke="S"/><path d="M8 4v5h7V4" stroke="S"/><path d="M15 21l1-3 4.5-4.5 2 2L18 20z" stroke="A"/>)" },
        { "print", R"(<path d="M7 9V4h10v5" stroke="S"/><rect x="3.5" y="9" width="17" height="7.5" rx="1.5" stroke="S"/><path d="M7 14h10v6.5H7z" stroke="A"/>)" },
        { "note", R"(<path d="M4 4h16v12h-7l-5 4v-4H4z" stroke="S"/><path d="M8 8.5h8M8 11.5h5" stroke="A"/>)" },
        { "highlight", R"(<rect x="3" y="13" width="18" height="6" rx="1" stroke="A" fill="A" fill-opacity="0.35"/><path d="M7 15l4.5-11h1L17 15M8.8 11h6.4" stroke="S"/>)" },
        { "underline", R"(<path d="M7 4v7a5 5 0 0010 0V4" stroke="S"/><path d="M5 20h14" stroke="A" stroke-width="2"/>)" },
        { "squiggly", R"(<path d="M7 3v6a5 5 0 0010 0V3" stroke="S"/><path d="M3 19l2-2 2 2 2-2 2 2 2-2 2 2 2-2 2 2 2-2" stroke="A"/>)" },
        { "strikeout", R"(<path d="M16.5 6.5C15.6 5 14 4 12 4c-2.8 0-4.5 1.6-4.5 3.5 0 4.4 9.5 2.6 9.5 7.6 0 2.1-2 3.9-5 3.9-2.3 0-4-1-5-2.6" stroke="S"/><path d="M3 12h18" stroke="A" stroke-width="2"/>)" },
        { "replace-text", R"(<path d="M3 8h10" stroke="A" stroke-width="2"/><path d="M4 5h8M4 11h8" stroke="S"/><path d="M15 13l3 3 3-3M18 16V6" stroke="S"/><path d="M5 19h14" stroke="A"/>)" },
        { "insert-text", R"(<path d="M12 6l-6 12M12 6l6 12" stroke="A" stroke-width="1.8"/><path d="M4 20h16" stroke="S"/>)" },
        { "typewriter", R"(<path d="M5 5h14M12 5v14M9 19h6" stroke="S"/><path d="M17 14v6" stroke="A"/>)" },
        { "textbox", R"(<rect x="3" y="5" width="18" height="14" rx="1" stroke="S"/><path d="M7 9h10M12 9v7" stroke="A"/>)" },
        { "callout", R"(<rect x="9" y="4" width="12" height="9" rx="1" stroke="S"/><path d="M12 7.5h6M12 10h4" stroke="A"/><path d="M9 10l-6 9" stroke="S"/><path d="M3 19l3.5-1.2M3 19l.5-3.7" stroke="S"/>)" },
        { "line", R"(<path d="M4 20L20 4" stroke="A" stroke-width="2"/>)" },
        { "arrow", R"(<path d="M4 20L19 5" stroke="S" stroke-width="1.8"/><path d="M11 5h8v8" stroke="A" stroke-width="1.8"/>)" },
        { "polyline", R"(<path d="M3 18l5-9 6 6 7-11" stroke="A" stroke-width="1.8"/><circle cx="8" cy="9" r="1.3" stroke="S"/><circle cx="14" cy="15" r="1.3" stroke="S"/>)" },
        { "polygon", R"(<path d="M12 3l9 7-3.5 10h-11L3 10z" stroke="A" stroke-width="1.8"/>)" },
        { "rectangle", R"(<rect x="3.5" y="6" width="17" height="12" stroke="A" stroke-width="1.8"/>)" },
        { "oval", R"(<ellipse cx="12" cy="12" rx="9" ry="6.5" stroke="A" stroke-width="1.8"/>)" },
        { "cloud", R"(<path d="M6 9a3 3 0 015-2.2A3.2 3.2 0 0116.5 7 3 3 0 0119 12a3 3 0 01-2 5.4A3 3 0 0112 18a3 3 0 01-5.2-.6A3 3 0 015 12a3 3 0 011-3z" stroke="A" stroke-width="1.6"/>)" },
        { "pencil", R"(<path d="M4 20l1.2-4.6L16 4.6a2 2 0 012.8 0l.6.6a2 2 0 010 2.8L8.6 18.8z" stroke="S"/><path d="M14 7l3 3" stroke="A"/>)" },
        { "area-highlight", R"(<rect x="3" y="5" width="18" height="14" stroke="S" stroke-dasharray="2 2"/><rect x="6" y="8" width="12" height="8" stroke="A" fill="A" fill-opacity="0.4"/>)" },
        { "stamp", R"(<path d="M9 13V9.5a3 3 0 116 0V13" stroke="S"/><rect x="4" y="13" width="16" height="4" rx="1" stroke="A"/><path d="M5 20h14" stroke="S"/>)" },
        { "comments", R"(<path d="M3 5h12v8H8l-4 3v-3H3z" stroke="S"/><path d="M17 9h4v8h-1v3l-3-3h-6v-2" stroke="A"/>)" },
        { "format", R"(<circle cx="12" cy="12" r="8.5" stroke="S"/><circle cx="8.5" cy="9.5" r="1.4" stroke="A" fill="A"/><circle cx="12.5" cy="7.5" r="1.4" stroke="A" fill="A"/><circle cx="16" cy="10.5" r="1.4" stroke="A" fill="A"/><path d="M12 20.5a2.5 2.5 0 010-5h2" stroke="S"/>)" },
        { "group", R"(<rect x="3" y="3" width="8" height="8" stroke="S"/><rect x="13" y="13" width="8" height="8" stroke="S"/><path d="M3 15v6h6M21 9V3h-6" stroke="A"/>)" },
        { "ungroup", R"(<rect x="3" y="3" width="8" height="8" stroke="S"/><rect x="13" y="13" width="8" height="8" stroke="S"/><path d="M14 4l6 6M20 4l-6 6" stroke="A"/>)" },
        { "delete", R"(<path d="M4 7h16M9 7V4.5h6V7M6.5 7l1 13h9l1-13" stroke="S"/><path d="M10 11v6M14 11v6" stroke="A"/>)" },
        { "keep-tool", R"(<path d="M9 3h6l-1 6 3 3H7l3-3z" stroke="S"/><path d="M12 12v9" stroke="A"/>)" },
        { "summarize", R"(<path d="M6 3h9l4 4v14H6z" stroke="S"/><path d="M9 10h7M9 13h7M9 16h4" stroke="A"/>)" },
        { "lock", R"(<rect x="5" y="11" width="14" height="10" rx="1.5" stroke="S"/><path d="M8 11V8a4 4 0 018 0v3" stroke="A"/>)" },
        { "undo", R"(<path d="M9 6L4.5 10.5 9 15" stroke="S"/><path d="M4.5 10.5H15a4.5 4.5 0 010 9h-3" stroke="S"/>)" },
        { "redo", R"(<path d="M15 6l4.5 4.5L15 15" stroke="S"/><path d="M19.5 10.5H9a4.5 4.5 0 000 9h3" stroke="S"/>)" },
        { "hand", R"(<path d="M8 13V6.5a1.5 1.5 0 013 0V11M11 10.5V4.8a1.5 1.5 0 013 0V11M14 11V6.3a1.5 1.5 0 013 0v7.2c0 4.2-2.6 7.5-6.2 7.5-2.6 0-4.3-1.3-5.6-3.6l-2.4-4.2a1.5 1.5 0 012.5-1.6L8 15" stroke="S"/>)" },
        { "select", R"(<path d="M4 4.5h11M9.5 4.5v14M7 18.5h5" stroke="S"/><path d="M14.5 12.5l6 2.6-2.6.9-.9 2.6z" stroke="A" fill="A"/>)" },
        { "snapshot", R"(<rect x="3" y="7" width="18" height="13" rx="2" stroke="S"/><circle cx="12" cy="13.5" r="3.6" stroke="A"/><path d="M8.5 7l1.5-2.5h4L15.5 7" stroke="S"/>)" },
        { "zoom-in", R"(<circle cx="10.5" cy="10.5" r="6.5" stroke="S"/><path d="M15.3 15.3L20.5 20.5" stroke="S"/><path d="M7.5 10.5h6M10.5 7.5v6" stroke="A"/>)" },
        { "zoom-out", R"(<circle cx="10.5" cy="10.5" r="6.5" stroke="S"/><path d="M15.3 15.3L20.5 20.5" stroke="S"/><path d="M7.5 10.5h6" stroke="A"/>)" },
        { "marquee", R"(<path d="M3 3h3M9 3h3M15 3h2M3 6v3M3 12v3M3 18v1h3M17 3h1v3" stroke="S"/><circle cx="14" cy="14" r="4.5" stroke="A"/><path d="M17.3 17.3L21 21" stroke="S"/>)" },
        { "loupe", R"(<circle cx="10" cy="10" r="7" stroke="S"/><circle cx="10" cy="10" r="3.2" stroke="A"/><path d="M15 15l6 6" stroke="S" stroke-width="2.4"/>)" },
        { "fit-page", R"(<rect x="6" y="3" width="12" height="18" rx="1" stroke="S"/><path d="M9.5 8.5L12 6l2.5 2.5M9.5 15.5L12 18l2.5-2.5" stroke="A"/>)" },
        { "fit-width", R"(<rect x="3" y="6" width="18" height="12" rx="1" stroke="S"/><path d="M8.5 9.5L6 12l2.5 2.5M15.5 9.5L18 12l-2.5 2.5" stroke="A"/>)" },
        { "actual-size", R"(<rect x="3" y="5" width="18" height="14" rx="1" stroke="S"/><path d="M8 9.5v5M6.8 10.5L8 9.5M16 9.5v5M14.8 10.5L16 9.5" stroke="A"/><path d="M12 11v.1M12 13.9v.1" stroke="A" stroke-width="2"/>)" },
        { "rotate-cw", R"(<path d="M19.5 12A7.5 7.5 0 1117 6.4" stroke="S"/><path d="M19 3.5V7.5h-4" stroke="A"/>)" },
        { "rotate-ccw", R"(<path d="M4.5 12A7.5 7.5 0 107 6.4" stroke="S"/><path d="M5 3.5V7.5h4" stroke="A"/>)" },
        { "single", R"(<rect x="7" y="3.5" width="10" height="17" rx="1" stroke="S"/><path d="M9.5 8h5M9.5 11h5M9.5 14h3" stroke="A"/>)" },
        { "continuous", R"(<rect x="7" y="2" width="10" height="9" rx="1" stroke="S"/><rect x="7" y="13" width="10" height="9" rx="1" stroke="S"/><path d="M20 6v12" stroke="A"/>)" },
        { "facing", R"(<rect x="3" y="5" width="8" height="14" rx="1" stroke="S"/><rect x="13" y="5" width="8" height="14" rx="1" stroke="S"/>)" },
        { "continuous-facing", R"(<rect x="3" y="2" width="8" height="9" rx="1" stroke="S"/><rect x="13" y="2" width="8" height="9" rx="1" stroke="S"/><rect x="3" y="13" width="8" height="9" rx="1" stroke="S"/><rect x="13" y="13" width="8" height="9" rx="1" stroke="S"/>)" },
        { "bookmark", R"(<path d="M7 3h10v18l-5-4-5 4z" stroke="S"/><path d="M10 8h4" stroke="A"/>)" },
        { "pages", R"(<rect x="4" y="3" width="7" height="8.5" rx="1" stroke="S"/><rect x="13" y="3" width="7" height="8.5" rx="1" stroke="A"/><rect x="4" y="13.5" width="7" height="7.5" rx="1" stroke="S"/><rect x="13" y="13.5" width="7" height="7.5" rx="1" stroke="S"/>)" },
        { "layers", R"(<path d="M12 3l9 4.8-9 4.8-9-4.8z" stroke="S"/><path d="M3 12l9 4.8 9-4.8" stroke="A"/><path d="M3 16.2L12 21l9-4.8" stroke="S"/>)" },
        { "attachment", R"(<path d="M16.5 7.5l-7.3 7.3a2 2 0 002.9 2.9l7.6-7.6a4 4 0 00-5.7-5.7l-8 8a6 6 0 008.5 8.5l6-6" stroke="S"/>)" },
        { "search", R"(<circle cx="10.5" cy="10.5" r="6.5" stroke="S"/><path d="M15.3 15.3L20.5 20.5" stroke="A" stroke-width="2"/>)" },
        { "search-folder", R"(<path d="M2.5 6h5.5l2 2h9.5v4" stroke="S"/><path d="M2.5 6v13h9" stroke="S"/><circle cx="16.5" cy="16" r="3.5" stroke="A"/><path d="M19 18.5l2.5 2.5" stroke="A"/>)" },
        { "ocr", R"(<path d="M4 8.5V4h4.5M15.5 4H20v4.5M20 15.5V20h-4.5M8.5 20H4v-4.5" stroke="S"/><path d="M8.5 8.5h7M12 8.5v7.5" stroke="A"/>)" },
        { "ocr-batch", R"(<path d="M6 3h11v14" stroke="S"/><path d="M3 6h11v15H3z" stroke="S"/><path d="M6 10h5M8.5 10v7" stroke="A"/>)" },
        { "first", R"(<path d="M6 5v14M17 6l-6 6 6 6" stroke="S"/>)" },
        { "prev", R"(<path d="M15 6l-6 6 6 6" stroke="S"/>)" },
        { "next", R"(<path d="M9 6l6 6-6 6" stroke="S"/>)" },
        { "last", R"(<path d="M18 5v14M7 6l6 6-6 6" stroke="S"/>)" },
        { "theme", R"(<circle cx="12" cy="12" r="8" stroke="S"/><path d="M12 4a8 8 0 010 16z" fill="A" stroke="A"/>)" },
        { "info", R"(<circle cx="12" cy="12" r="8.5" stroke="S"/><path d="M12 11v5.5" stroke="A"/><path d="M12 7.6v.2" stroke="A" stroke-width="2.2"/>)" },
        { "close", R"(<path d="M6 6l12 12M18 6L6 18" stroke="S"/>)" },
        { "export", R"(<path d="M14 3H6v18h12V7z" stroke="S"/><path d="M14 3v4h4" stroke="S"/><path d="M12 10v7M9 14l3 3 3-3" stroke="A"/>)" },
        { "help", R"(<circle cx="12" cy="12" r="8.5" stroke="S"/><path d="M9.5 9.5a2.5 2.5 0 114 2c-1 .7-1.5 1.2-1.5 2.5" stroke="A"/><path d="M12 16.6v.2" stroke="A" stroke-width="2.2"/>)" },
        { "eye", R"(<path d="M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12z" stroke="S"/><circle cx="12" cy="12" r="3" stroke="A"/>)" },
        { "eye-off", R"(<path d="M2.5 12S6 5.5 12 5.5 21.5 12 21.5 12 18 18.5 12 18.5 2.5 12 2.5 12z" stroke="S"/><path d="M4 20L20 4" stroke="A"/>)" },
        { "properties", R"(<path d="M14 3H6v18h12V7z" stroke="S"/><path d="M14 3v4h4" stroke="S"/><path d="M9 11h6M9 14h6M9 17h4" stroke="A"/>)" },
        { "copy", R"(<rect x="8" y="8" width="12" height="12" rx="1.5" stroke="S"/><path d="M16 8V5.5A1.5 1.5 0 0014.5 4h-9A1.5 1.5 0 004 5.5v9A1.5 1.5 0 005.5 16H8" stroke="A"/>)" },
        { "new-window", R"(<rect x="3" y="5" width="18" height="15" rx="1.5" stroke="S"/><path d="M3 9h18" stroke="A"/>)" },
        { "exit", R"(<path d="M14 4H5v16h9" stroke="S"/><path d="M10 12h10M17 9l3 3-3 3" stroke="A"/>)" },
        { "recent", R"(<circle cx="12" cy="12" r="8.5" stroke="S"/><path d="M12 7v5l3.5 2" stroke="A"/>)" },
        { "collapse", R"(<path d="M6 15l6-6 6 6" stroke="S"/>)" },
        { "expand", R"(<path d="M6 9l6 6 6-6" stroke="S"/>)" },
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
            icon.addPixmap(render(body, stroke, accent, px), QIcon::Normal);
            icon.addPixmap(render(body, dis, dis, px), QIcon::Disabled);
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
