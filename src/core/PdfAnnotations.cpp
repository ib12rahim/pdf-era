// PDF ERA - comments (annotations): read, create, edit, delete, group, undo/redo and save.
// Everything is written as standard PDF annotations with their own appearance streams (MuPDF synthesis),
// using the same keys Foxit writes: /C /IC /CA /BS /W /BE /LE /NM /T /Subj /IRT /RT /Group /IT.
#include "PdfDocument.h"

#include <QFile>
#include <QFileInfo>
#include <QUuid>
#include <cmath>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace era {

QString annotKindName(AnnotKind k)
{
    switch (k) {
    case AnnotKind::Note: return QStringLiteral("Note");
    case AnnotKind::Highlight: return QStringLiteral("Highlight");
    case AnnotKind::Underline: return QStringLiteral("Underline");
    case AnnotKind::Squiggly: return QStringLiteral("Squiggly");
    case AnnotKind::StrikeOut: return QStringLiteral("Strikeout");
    case AnnotKind::ReplaceText: return QStringLiteral("Replace text");
    case AnnotKind::InsertText: return QStringLiteral("Insert text");
    case AnnotKind::Typewriter: return QStringLiteral("Typewriter");
    case AnnotKind::TextBox: return QStringLiteral("Text box");
    case AnnotKind::Callout: return QStringLiteral("Callout");
    case AnnotKind::Line: return QStringLiteral("Line");
    case AnnotKind::Arrow: return QStringLiteral("Arrow");
    case AnnotKind::Polyline: return QStringLiteral("Polyline");
    case AnnotKind::Polygon: return QStringLiteral("Polygon");
    case AnnotKind::Rectangle: return QStringLiteral("Rectangle");
    case AnnotKind::Oval: return QStringLiteral("Oval");
    case AnnotKind::Cloud: return QStringLiteral("Cloud");
    case AnnotKind::Pencil: return QStringLiteral("Pencil");
    case AnnotKind::AreaHighlight: return QStringLiteral("Area highlight");
    case AnnotKind::Stamp: return QStringLiteral("Stamp");
    case AnnotKind::FileAttachment: return QStringLiteral("File attachment");
    case AnnotKind::Other: return QStringLiteral("Other");
    default: return QString();
    }
}

AnnotKind annotKindFromSubtype(const QString &st, const QString &it, double cloud, bool area)
{
    if (st == QLatin1String("Text")) return AnnotKind::Note;
    if (st == QLatin1String("Highlight")) return area ? AnnotKind::AreaHighlight : AnnotKind::Highlight;
    if (st == QLatin1String("Underline")) return AnnotKind::Underline;
    if (st == QLatin1String("Squiggly")) return AnnotKind::Squiggly;
    if (st == QLatin1String("StrikeOut")) return it == QLatin1String("StrikeOutTextEdit") ? AnnotKind::ReplaceText : AnnotKind::StrikeOut;
    if (st == QLatin1String("Caret")) return AnnotKind::InsertText;
    if (st == QLatin1String("FreeText")) {
        if (it == QLatin1String("FreeTextTypeWriter")) return AnnotKind::Typewriter;
        if (it == QLatin1String("FreeTextCallout")) return AnnotKind::Callout;
        return AnnotKind::TextBox;
    }
    if (st == QLatin1String("Line")) return AnnotKind::Line;
    if (st == QLatin1String("PolyLine")) return AnnotKind::Polyline;
    if (st == QLatin1String("Polygon")) return cloud > 0 ? AnnotKind::Cloud : AnnotKind::Polygon;
    if (st == QLatin1String("Square")) return area ? AnnotKind::AreaHighlight : AnnotKind::Rectangle;
    if (st == QLatin1String("Circle")) return AnnotKind::Oval;
    if (st == QLatin1String("Ink")) return AnnotKind::Pencil;
    if (st == QLatin1String("Stamp")) return AnnotKind::Stamp;
    if (st == QLatin1String("FileAttachment")) return AnnotKind::FileAttachment;
    return AnnotKind::Other;
}

namespace {

QColor toQColor(int n, const float c[4])
{
    if (n == 1) return QColor::fromRgbF(c[0], c[0], c[0]);
    if (n == 3) return QColor::fromRgbF(c[0], c[1], c[2]);
    if (n == 4) {
        const float k = c[3];
        return QColor::fromRgbF((1 - c[0]) * (1 - k), (1 - c[1]) * (1 - k), (1 - c[2]) * (1 - k));
    }
    return QColor();
}

QDateTime fromPdfTime(int64_t t)
{
    return t > 0 ? QDateTime::fromSecsSinceEpoch(t) : QDateTime();
}

pdf_annot *findAnnot(fz_context *ctx, pdf_page *page, int obj)
{
    for (pdf_annot *a = pdf_first_annot(ctx, page); a; a = pdf_next_annot(ctx, a))
        if (pdf_to_num(ctx, pdf_annot_obj(ctx, a)) == obj)
            return a;
    return nullptr;
}

QString nameOf(fz_context *ctx, pdf_obj *o)
{
    return o && pdf_is_name(ctx, o) ? QString::fromLatin1(pdf_to_name(ctx, o)) : QString();
}

void readInfo(fz_context *ctx, pdf_annot *a, int page, AnnotInfo &info)
{
    pdf_obj *o = pdf_annot_obj(ctx, a);
    info.obj = pdf_to_num(ctx, o);
    info.page = page;
    info.subtype = QString::fromLatin1(pdf_string_from_annot_type(ctx, pdf_annot_type(ctx, a)));
    const int flags = pdf_annot_flags(ctx, a);
    info.hidden = flags & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_NO_VIEW);
    info.locked = flags & PDF_ANNOT_IS_LOCKED;
    const fz_rect b = pdf_annot_has_rect(ctx, a) ? pdf_annot_rect(ctx, a) : pdf_bound_annot(ctx, a);
    info.rect = QRectF(QPointF(b.x0, b.y0), QPointF(b.x1, b.y1)).normalized();
    float c[4];
    int n = 0;
    pdf_annot_color(ctx, a, &n, c);
    info.style.color = toQColor(n, c);
    if (pdf_annot_has_interior_color(ctx, a)) {
        n = 0;
        pdf_annot_interior_color(ctx, a, &n, c);
        info.style.fill = toQColor(n, c);
    }
    info.style.opacity = pdf_annot_opacity(ctx, a);
    if (pdf_annot_has_border(ctx, a)) {
        info.style.width = pdf_annot_border_width(ctx, a);
        info.style.dash = pdf_annot_border_style(ctx, a) == PDF_BORDER_STYLE_DASHED
                              ? (pdf_annot_border_dash_count(ctx, a) > 0 && pdf_annot_border_dash_item(ctx, a, 0) <= 1.5f ? 2 : 1)
                              : 0;
    }
    if (pdf_annot_has_border_effect(ctx, a) && pdf_annot_border_effect(ctx, a) == PDF_BORDER_EFFECT_CLOUDY)
        info.style.cloud = pdf_annot_border_effect_intensity(ctx, a);
    if (pdf_annot_has_line_ending_styles(ctx, a)) {
        enum pdf_line_ending s, e;
        pdf_annot_line_ending_styles(ctx, a, &s, &e);
        info.style.startEnd = s;
        info.style.endEnd = e;
    }
    if (pdf_annot_has_line(ctx, a)) {
        fz_point p, q;
        pdf_annot_line(ctx, a, &p, &q);
        info.points = { QPointF(p.x, p.y), QPointF(q.x, q.y) };
    } else if (pdf_annot_has_vertices(ctx, a)) {
        const int nv = pdf_annot_vertex_count(ctx, a);
        for (int i = 0; i < nv; ++i) {
            const fz_point p = pdf_annot_vertex(ctx, a, i);
            info.points << QPointF(p.x, p.y);
        }
    } else if (pdf_annot_has_ink_list(ctx, a)) {
        const int ns = pdf_annot_ink_list_count(ctx, a);
        for (int s = 0; s < ns; ++s) {
            QVector<QPointF> stroke;
            const int nv = pdf_annot_ink_list_stroke_count(ctx, a, s);
            for (int i = 0; i < nv; ++i) {
                const fz_point p = pdf_annot_ink_list_stroke_vertex(ctx, a, s, i);
                stroke << QPointF(p.x, p.y);
            }
            info.ink << stroke;
        }
    } else if (pdf_annot_has_callout(ctx, a)) {
        fz_point cl[3];
        int nc = 0;
        pdf_annot_callout_line(ctx, a, cl, &nc);
        for (int i = 0; i < nc; ++i)
            info.points << QPointF(cl[i].x, cl[i].y);
    }
    if (pdf_annot_has_quad_points(ctx, a)) {
        const int nq = pdf_annot_quad_point_count(ctx, a);
        for (int i = 0; i < nq; ++i) {
            const fz_quad q = pdf_annot_quad_point(ctx, a, i);
            info.quads << QPolygonF({ QPointF(q.ul.x, q.ul.y), QPointF(q.ur.x, q.ur.y), QPointF(q.lr.x, q.lr.y),
                                      QPointF(q.ll.x, q.ll.y) });
        }
    }
    if (pdf_annot_has_default_appearance(ctx, a)) {
        const char *font = nullptr;
        float size = 10;
        n = 0;
        pdf_annot_default_appearance(ctx, a, &font, &size, &n, c);
        info.style.fontName = QString::fromLatin1(font ? font : "Helv");
        info.style.fontSize = size;
        info.style.textColor = toQColor(n, c);
        info.style.align = pdf_annot_quadding(ctx, a);
        if (pdf_annot_type(ctx, a) == PDF_ANNOT_FREE_TEXT) {
            info.style.fill = info.style.color; // /C is the background of a FreeText
            info.style.color = info.style.textColor;
        }
    }
    info.contents = QString::fromUtf8(pdf_annot_contents(ctx, a));
    if (pdf_annot_has_author(ctx, a))
        info.author = QString::fromUtf8(pdf_annot_author(ctx, a));
    // AutoCAD SHX text: searchable text stored as comments without an appearance. Not a markup the user
    // drew, so it is kept out of the comment tools (but still searched).
    if (info.author == QLatin1String("AutoCAD SHX Text")
        || (!pdf_dict_get(ctx, o, PDF_NAME(AP)) && (flags & PDF_ANNOT_IS_READ_ONLY) && !info.contents.isEmpty()))
        info.hidden = true;
    if (pdf_annot_has_subject(ctx, a))
        info.subject = QString::fromUtf8(pdf_annot_subject(ctx, a));
    if (pdf_annot_has_icon_name(ctx, a))
        info.icon = QString::fromUtf8(pdf_annot_icon_name(ctx, a));
    info.modified = fromPdfTime(pdf_annot_modification_date(ctx, a));
    info.created = fromPdfTime(pdf_annot_creation_date(ctx, a));
    pdf_obj *irt = pdf_dict_get(ctx, o, PDF_NAME(IRT));
    if (irt) {
        info.inReplyTo = pdf_to_num(ctx, irt);
        const QString rt = nameOf(ctx, pdf_dict_get(ctx, o, PDF_NAME(RT)));
        info.groupChild = rt == QLatin1String("Group");
        info.reply = !info.groupChild;
    }
    info.status = QString::fromUtf8(pdf_to_text_string(ctx, pdf_dict_gets(ctx, o, "State")));
    info.rotation = pdf_dict_get_real(ctx, o, PDF_NAME(Rotate));
    const QString it = nameOf(ctx, pdf_dict_get(ctx, o, PDF_NAME(IT)));
    const bool area = (info.subtype == QLatin1String("Highlight") || info.subtype == QLatin1String("Square"))
                      && info.subject.contains(QLatin1String("Area"), Qt::CaseInsensitive);
    info.kind = annotKindFromSubtype(info.subtype, it, info.style.cloud, area);
    if (info.kind == AnnotKind::Line && info.style.endEnd >= PDF_ANNOT_LE_OPEN_ARROW
        && info.style.endEnd <= PDF_ANNOT_LE_CLOSED_ARROW && info.style.startEnd == PDF_ANNOT_LE_NONE)
        info.kind = AnnotKind::Arrow;
}

void colorArray(const QColor &c, float out[3])
{
    out[0] = float(c.redF());
    out[1] = float(c.greenF());
    out[2] = float(c.blueF());
}

fz_point fp(QPointF p) { return fz_make_point(float(p.x()), float(p.y())); }

void applyGeometry(fz_context *ctx, pdf_annot *a, const AnnotInfo &g)
{
    if (pdf_annot_has_line(ctx, a) && g.points.size() >= 2) {
        pdf_set_annot_line(ctx, a, fp(g.points[0]), fp(g.points[1]));
    } else if (pdf_annot_has_vertices(ctx, a) && g.points.size() >= 2) {
        std::vector<fz_point> v;
        for (const QPointF &p : g.points)
            v.push_back(fp(p));
        pdf_set_annot_vertices(ctx, a, int(v.size()), v.data());
    } else if (pdf_annot_has_ink_list(ctx, a) && !g.ink.isEmpty()) {
        std::vector<int> counts;
        std::vector<fz_point> v;
        for (const auto &s : g.ink) {
            counts.push_back(int(s.size()));
            for (const QPointF &p : s)
                v.push_back(fp(p));
        }
        pdf_set_annot_ink_list(ctx, a, int(counts.size()), counts.data(), v.data());
    } else if (pdf_annot_has_quad_points(ctx, a) && !g.quads.isEmpty()) {
        std::vector<fz_quad> qv;
        for (const QPolygonF &q : g.quads)
            if (q.size() == 4)
                qv.push_back(fz_make_quad(float(q[0].x()), float(q[0].y()), float(q[1].x()), float(q[1].y()), float(q[3].x()),
                                          float(q[3].y()), float(q[2].x()), float(q[2].y())));
        pdf_set_annot_quad_points(ctx, a, int(qv.size()), qv.data());
    }
    if (pdf_annot_has_rect(ctx, a) && !g.rect.isNull() && !pdf_annot_has_line(ctx, a) && !pdf_annot_has_vertices(ctx, a)
        && !pdf_annot_has_ink_list(ctx, a) && !pdf_annot_has_quad_points(ctx, a)) {
        const QRectF r = g.rect.normalized();
        pdf_set_annot_rect(ctx, a, fz_make_rect(float(r.left()), float(r.top()), float(r.right()), float(r.bottom())));
    }
    if (pdf_annot_has_callout(ctx, a) && g.points.size() >= 2) {
        fz_point cl[3];
        const int nc = qMin(3, int(g.points.size()));
        for (int i = 0; i < nc; ++i)
            cl[i] = fp(g.points[i]);
        pdf_set_annot_callout_line(ctx, a, cl, nc);
    }
}

void applyStyle(fz_context *ctx, pdf_annot *a, const AnnotStyle &s, int fields)
{
    float c[3];
    const bool freeText = pdf_annot_type(ctx, a) == PDF_ANNOT_FREE_TEXT;
    if (freeText) {
        // FreeText: /C is the background; the text (and border) colour lives in /DA.
        if (fields & StyleFill) {
            if (s.fill.isValid()) {
                colorArray(s.fill, c);
                pdf_set_annot_color(ctx, a, 3, c);
            } else {
                pdf_set_annot_color(ctx, a, 0, c);
            }
        }
        if ((fields & (StyleColor | StyleFont)) && pdf_annot_has_default_appearance(ctx, a)) {
            colorArray(s.color.isValid() ? s.color : QColor(Qt::black), c);
            const QByteArray f = s.fontName.toLatin1();
            pdf_set_annot_default_appearance(ctx, a, f.isEmpty() ? "Helv" : f.constData(), float(qMax(1.0, s.fontSize)), 3, c);
            pdf_set_annot_quadding(ctx, a, qBound(0, s.align, 2));
        }
        fields &= ~(StyleColor | StyleFill | StyleFont);
    }
    if ((fields & StyleColor) && s.color.isValid()) {
        colorArray(s.color, c);
        pdf_set_annot_color(ctx, a, 3, c);
    }
    if ((fields & StyleFill) && pdf_annot_has_interior_color(ctx, a)) {
        if (s.fill.isValid()) {
            colorArray(s.fill, c);
            pdf_set_annot_interior_color(ctx, a, 3, c);
        } else {
            // No fill: remove /IC (an empty array confuses some viewers).
            pdf_dict_del(ctx, pdf_annot_obj(ctx, a), PDF_NAME(IC));
        }
    }
    if (fields & StyleOpacity)
        pdf_set_annot_opacity(ctx, a, float(qBound(0.0, s.opacity, 1.0)));
    if ((fields & StyleWidth) && pdf_annot_has_border(ctx, a))
        pdf_set_annot_border_width(ctx, a, float(qMax(0.0, s.width)));
    if ((fields & StyleDash) && pdf_annot_has_border(ctx, a)) {
        pdf_clear_annot_border_dash(ctx, a);
        if (s.dash == 0) {
            pdf_set_annot_border_style(ctx, a, PDF_BORDER_STYLE_SOLID);
        } else {
            pdf_set_annot_border_style(ctx, a, PDF_BORDER_STYLE_DASHED);
            const float w = float(qMax(1.0, s.width));
            pdf_add_annot_border_dash_item(ctx, a, s.dash == 2 ? w : 3 * w);
            pdf_add_annot_border_dash_item(ctx, a, s.dash == 2 ? w : 2 * w);
        }
    }
    if ((fields & StyleEnds) && pdf_annot_has_line_ending_styles(ctx, a))
        pdf_set_annot_line_ending_styles(ctx, a, pdf_line_ending(s.startEnd), pdf_line_ending(s.endEnd));
    if ((fields & StyleCloud) && pdf_annot_has_border_effect(ctx, a)) {
        pdf_set_annot_border_effect(ctx, a, s.cloud > 0 ? PDF_BORDER_EFFECT_CLOUDY : PDF_BORDER_EFFECT_NONE);
        if (s.cloud > 0)
            pdf_set_annot_border_effect_intensity(ctx, a, float(s.cloud));
    }
    if ((fields & StyleFont) && pdf_annot_has_default_appearance(ctx, a)) {
        colorArray(s.textColor.isValid() ? s.textColor : QColor(Qt::black), c);
        const QByteArray f = s.fontName.toLatin1();
        pdf_set_annot_default_appearance(ctx, a, f.isEmpty() ? "Helv" : f.constData(), float(s.fontSize), 3, c);
        pdf_set_annot_quadding(ctx, a, qBound(0, s.align, 2));
    }
}

// MuPDF draws stamp appearances in unrotated page space; on a page shown upside down (/Rotate 180, common
// on scanned or re-plotted sheets) the stamp would read upside down. Turn its appearance with the page.
void fixStampRotation(fz_context *ctx, pdf_annot *a)
{
    if (pdf_annot_type(ctx, a) != PDF_ANNOT_STAMP)
        return;
    pdf_page *pg = pdf_annot_page(ctx, a);
    const int rot = ((pdf_dict_get_inheritable_int(ctx, pg->obj, PDF_NAME(Rotate)) % 360) + 360) % 360;
    if (rot != 180)
        return;
    pdf_obj *o = pdf_annot_obj(ctx, a);
    pdf_obj *n = pdf_dict_getl(ctx, o, PDF_NAME(AP), PDF_NAME(N), nullptr);
    if (!n || !pdf_is_stream(ctx, n))
        return;
    pdf_dict_put_matrix(ctx, n, PDF_NAME(Matrix), fz_make_matrix(-1, 0, 0, -1, 0, 0));
    pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), 180);
}

} // namespace

// ------------------------------------------------------------------------------------------------

template <typename F>
bool PdfDocument::editPage(int page, const char *opName, F &&fn, QString *error)
{
    if (!m_isPdf || page < 0 || page >= pageCount())
        return false;
    fz_context *ctx = tctx();
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        pdf_page *pg = nullptr;
        fz_var(pg);
        fz_try(ctx)
        {
            if (!m_journal) {
                pdf_enable_journal(ctx, pdf);
                m_journal = true;
            }
            pg = pdf_load_page(ctx, pdf, page);
            pdf_begin_operation(ctx, pdf, opName);
            fz_try(ctx)
            {
                fn(ctx, pdf, pg);
                pdf_end_operation(ctx, pdf);
            }
            fz_catch(ctx)
            {
                pdf_abandon_operation(ctx, pdf);
                fz_rethrow(ctx);
            }
        }
        fz_always(ctx)
            fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
        fz_catch(ctx)
        {
            ok = false;
            if (error)
                *error = lastError(ctx);
        }
    }
    if (ok)
        documentEdited(page);
    return ok;
}

void PdfDocument::documentEdited(int page)
{
    clearCaches();
    {
        QMutexLocker l(&m_cacheMutex);
        m_ctCache.clear();
    }
    ++m_revision;
    m_modified = true;
    emit annotationsChanged(page);
    emit renderingChanged();
}

QVector<AnnotInfo> PdfDocument::annotations(int page, bool includeHidden)
{
    QVector<AnnotInfo> out;
    if (!m_isPdf || page < 0 || page >= pageCount())
        return out;
    fz_context *ctx = tctx();
    QMutexLocker lock(&m_docMutex);
    pdf_document *pdf = pdf_specifics(ctx, m_doc);
    pdf_page *pg = nullptr;
    fz_var(pg);
    fz_try(ctx)
    {
        pg = pdf_load_page(ctx, pdf, page);
        for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
            const enum pdf_annot_type t = pdf_annot_type(ctx, a);
            if (t == PDF_ANNOT_POPUP || t == PDF_ANNOT_WIDGET || t == PDF_ANNOT_LINK)
                continue;
            if (!includeHidden && (pdf_annot_flags(ctx, a) & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_NO_VIEW)))
                continue;
            AnnotInfo info;
            fz_try(ctx)
                readInfo(ctx, a, page, info);
            fz_catch(ctx)
                continue;
            if (info.hidden && !includeHidden)
                continue;
            out.push_back(info);
        }
    }
    fz_always(ctx)
        fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
    fz_catch(ctx)
        out.clear();
    return out;
}

int PdfDocument::createAnnot(const AnnotInfo &in, QString *error)
{
    int newObj = 0;
    const bool ok = editPage(in.page, "Add comment", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        enum pdf_annot_type t = PDF_ANNOT_SQUARE;
        switch (in.kind) {
        case AnnotKind::Note: t = PDF_ANNOT_TEXT; break;
        case AnnotKind::Highlight: t = PDF_ANNOT_HIGHLIGHT; break;
        case AnnotKind::AreaHighlight: t = PDF_ANNOT_SQUARE; break;
        case AnnotKind::Underline: t = PDF_ANNOT_UNDERLINE; break;
        case AnnotKind::Squiggly: t = PDF_ANNOT_SQUIGGLY; break;
        case AnnotKind::StrikeOut: case AnnotKind::ReplaceText: t = PDF_ANNOT_STRIKE_OUT; break;
        case AnnotKind::InsertText: t = PDF_ANNOT_CARET; break;
        case AnnotKind::Typewriter: case AnnotKind::TextBox: case AnnotKind::Callout: t = PDF_ANNOT_FREE_TEXT; break;
        case AnnotKind::Line: case AnnotKind::Arrow: t = PDF_ANNOT_LINE; break;
        case AnnotKind::Polyline: t = PDF_ANNOT_POLY_LINE; break;
        case AnnotKind::Polygon: case AnnotKind::Cloud: t = PDF_ANNOT_POLYGON; break;
        case AnnotKind::Rectangle: t = PDF_ANNOT_SQUARE; break;
        case AnnotKind::Oval: t = PDF_ANNOT_CIRCLE; break;
        case AnnotKind::Pencil: t = PDF_ANNOT_INK; break;
        case AnnotKind::Stamp: t = PDF_ANNOT_STAMP; break;
        case AnnotKind::FileAttachment: t = PDF_ANNOT_FILE_ATTACHMENT; break;
        default: fz_throw(ctx, FZ_ERROR_ARGUMENT, "unsupported comment type");
        }
        pdf_annot *a = pdf_create_annot(ctx, pg, t);
        fz_try(ctx)
        {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            // Identity and review metadata, as Foxit writes them.
            const QByteArray nm = QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
            pdf_dict_put_text_string(ctx, o, PDF_NAME(NM), nm.constData());
            const QByteArray author = (in.author.isEmpty() ? m_author : in.author).toUtf8();
            pdf_set_annot_author(ctx, a, author.constData());
            const QByteArray subj = (in.subject.isEmpty() ? annotKindName(in.kind) : in.subject).toUtf8();
            pdf_dict_put_text_string(ctx, o, PDF_NAME(Subj), subj.constData());
            switch (in.kind) {
            case AnnotKind::Typewriter: pdf_dict_put_name(ctx, o, PDF_NAME(IT), "FreeTextTypeWriter"); break;
            case AnnotKind::Callout: pdf_dict_put_name(ctx, o, PDF_NAME(IT), "FreeTextCallout"); break;
            case AnnotKind::ReplaceText: pdf_dict_put_name(ctx, o, PDF_NAME(IT), "StrikeOutTextEdit"); break;
            case AnnotKind::Cloud:
                pdf_dict_put_name(ctx, o, PDF_NAME(IT), "PolygonCloud");
                break;
            default: break;
            }
            if (!in.icon.isEmpty() && pdf_annot_has_icon_name(ctx, a)) {
                const QByteArray ic = in.icon.toLatin1();
                pdf_set_annot_icon_name(ctx, a, ic.constData());
            }
            AnnotStyle st = in.style;
            if (in.kind == AnnotKind::Cloud && st.cloud <= 0)
                st.cloud = 1;
            if (in.kind == AnnotKind::Typewriter)
                st.width = 0;
            if (in.kind == AnnotKind::AreaHighlight) {
                // A filled rectangle without border: square corners in every viewer (MuPDF and others round a
                // large Highlight). Kept as an area highlight by its subject.
                st.fill = st.color;
                st.width = 0;
                if (st.opacity > 0.6)
                    st.opacity = 0.4;
            }
            int fields = StyleAll;
            if (in.kind == AnnotKind::Typewriter || in.kind == AnnotKind::TextBox || in.kind == AnnotKind::Callout)
                fields &= ~StyleEnds;
            applyStyle(ctx, a, st, fields);
            applyGeometry(ctx, a, in);
            if (in.kind == AnnotKind::Callout && in.points.size() >= 2) {
                fz_point cl[3];
                const int nc = qMin(3, int(in.points.size()));
                for (int i = 0; i < nc; ++i)
                    cl[i] = fp(in.points[i]);
                pdf_set_annot_callout_line(ctx, a, cl, nc);
                pdf_set_annot_line_end_style(ctx, a, PDF_ANNOT_LE_OPEN_ARROW);
            }
            if (!in.contents.isEmpty()) {
                const QByteArray ct = in.contents.toUtf8();
                pdf_set_annot_contents(ctx, a, ct.constData());
            }
            if (in.rotation != 0)
                pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), qRound(in.rotation));
            pdf_set_annot_creation_date(ctx, a, time(nullptr));
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            pdf_update_annot(ctx, a);
            fixStampRotation(ctx, a);
            newObj = pdf_to_num(ctx, o);
        }
        fz_always(ctx)
            pdf_drop_annot(ctx, a);
        fz_catch(ctx)
            fz_rethrow(ctx);
    }, error);
    return ok ? newObj : 0;
}

bool PdfDocument::setAnnotGeometry(const AnnotInfo &g)
{
    return editPage(g.page, "Edit comment", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        pdf_annot *a = findAnnot(ctx, pg, g.obj);
        if (!a)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "comment not found");
        applyGeometry(ctx, a, g);
        pdf_set_annot_modification_date(ctx, a, time(nullptr));
        pdf_update_annot(ctx, a);
            fixStampRotation(ctx, a);
    });
}

bool PdfDocument::setAnnotStyle(int page, const QVector<int> &objs, const AnnotStyle &s, int fields)
{
    return editPage(page, "Change comment properties", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        for (int obj : objs) {
            pdf_annot *a = findAnnot(ctx, pg, obj);
            if (!a)
                continue;
            applyStyle(ctx, a, s, fields);
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            pdf_update_annot(ctx, a);
            fixStampRotation(ctx, a);
        }
    });
}

bool PdfDocument::setAnnotText(int page, int obj, const QString &contents, const QString &author, const QString &subject,
                               const QString &status)
{
    return editPage(page, "Edit comment text", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        pdf_annot *a = findAnnot(ctx, pg, obj);
        if (!a)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "comment not found");
        pdf_obj *o = pdf_annot_obj(ctx, a);
        const QByteArray ct = contents.toUtf8();
        pdf_set_annot_contents(ctx, a, ct.constData());
        if (!author.isNull()) {
            const QByteArray au = author.toUtf8();
            pdf_set_annot_author(ctx, a, au.constData());
        }
        if (!subject.isNull()) {
            const QByteArray su = subject.toUtf8();
            pdf_dict_put_text_string(ctx, o, PDF_NAME(Subj), su.constData());
        }
        if (!status.isNull()) {
            const QByteArray stt = status.toUtf8();
            pdf_dict_puts_drop(ctx, o, "State", pdf_new_text_string(ctx, stt.constData()));
            pdf_dict_puts_drop(ctx, o, "StateModel", pdf_new_text_string(ctx, "Review"));
        }
        pdf_set_annot_modification_date(ctx, a, time(nullptr));
        pdf_update_annot(ctx, a);
            fixStampRotation(ctx, a);
    });
}

bool PdfDocument::translateAnnots(int page, const QVector<int> &objs, QPointF d)
{
    // Read the current geometry, then write it back shifted (one undo step for the whole move).
    QVector<AnnotInfo> all = annotations(page, false);
    return editPage(page, "Move comments", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        for (AnnotInfo g : all) {
            if (!objs.contains(g.obj))
                continue;
            pdf_annot *a = findAnnot(ctx, pg, g.obj);
            if (!a)
                continue;
            g.rect.translate(d);
            for (QPointF &p : g.points)
                p += d;
            for (auto &s : g.ink)
                for (QPointF &p : s)
                    p += d;
            for (QPolygonF &q : g.quads)
                q.translate(d);
            applyGeometry(ctx, a, g);
            if (pdf_annot_has_rect(ctx, a) && (pdf_annot_has_line(ctx, a) || pdf_annot_has_vertices(ctx, a)
                                               || pdf_annot_has_ink_list(ctx, a) || pdf_annot_has_quad_points(ctx, a))) {
                // MuPDF recomputes /Rect for these on update.
            }
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            pdf_update_annot(ctx, a);
            fixStampRotation(ctx, a);
        }
    });
}

bool PdfDocument::deleteAnnots(int page, const QVector<int> &objs)
{
    return editPage(page, "Delete comments", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        // Replies and group members of a deleted comment go with it.
        QVector<int> doomed = objs;
        bool grew = true;
        while (grew) {
            grew = false;
            for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
                pdf_obj *o = pdf_annot_obj(ctx, a);
                const int num = pdf_to_num(ctx, o);
                pdf_obj *irt = pdf_dict_get(ctx, o, PDF_NAME(IRT));
                if (irt && doomed.contains(pdf_to_num(ctx, irt)) && !doomed.contains(num)) {
                    doomed << num;
                    grew = true;
                }
            }
        }
        for (int obj : doomed) {
            pdf_annot *a = findAnnot(ctx, pg, obj);
            if (a)
                pdf_delete_annot(ctx, pg, a);
        }
    });
}

QVector<int> PdfDocument::duplicateAnnots(int page, const QVector<int> &objs, QPointF offset, int targetPage)
{
    QVector<int> created;
    const QVector<AnnotInfo> all = annotations(page, false);
    for (AnnotInfo g : all) {
        if (!objs.contains(g.obj) || g.reply)
            continue;
        g.page = targetPage < 0 ? page : targetPage;
        g.rect.translate(offset);
        for (QPointF &p : g.points)
            p += offset;
        for (auto &s : g.ink)
            for (QPointF &p : s)
                p += offset;
        for (QPolygonF &q : g.quads)
            q.translate(offset);
        g.author.clear();
        const int n = createAnnot(g);
        if (n)
            created << n;
    }
    return created;
}

bool PdfDocument::groupAnnots(int page, const QVector<int> &objs, bool group)
{
    if (objs.isEmpty())
        return false;
    return editPage(page, group ? "Group comments" : "Ungroup comments", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        // A group is written as Foxit and Acrobat do: the first comment is the primary, every other
        // member has /IRT -> primary and /RT /Group.
        pdf_annot *primary = findAnnot(ctx, pg, objs.first());
        if (!primary)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "comment not found");
        pdf_obj *po = pdf_annot_obj(ctx, primary);
        for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            const int num = pdf_to_num(ctx, o);
            const bool member = objs.contains(num);
            pdf_obj *irt = pdf_dict_get(ctx, o, PDF_NAME(IRT));
            const bool isGroupChild = irt && pdf_name_eq(ctx, pdf_dict_get(ctx, o, PDF_NAME(RT)), PDF_NAME(Group));
            if (group) {
                if (member && num != objs.first()) {
                    pdf_dict_put(ctx, o, PDF_NAME(IRT), po);
                    pdf_dict_put(ctx, o, PDF_NAME(RT), PDF_NAME(Group));
                }
            } else if (isGroupChild && (member || objs.contains(pdf_to_num(ctx, irt)))) {
                pdf_dict_del(ctx, o, PDF_NAME(IRT));
                pdf_dict_del(ctx, o, PDF_NAME(RT));
            }
        }
    });
}

bool PdfDocument::setAnnotLocked(int page, const QVector<int> &objs, bool locked)
{
    return editPage(page, locked ? "Lock comments" : "Unlock comments", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        for (int obj : objs) {
            pdf_annot *a = findAnnot(ctx, pg, obj);
            if (!a)
                continue;
            int f = pdf_annot_flags(ctx, a);
            f = locked ? (f | PDF_ANNOT_IS_LOCKED) : (f & ~PDF_ANNOT_IS_LOCKED);
            pdf_set_annot_flags(ctx, a, f);
        }
    });
}

int PdfDocument::addReply(int page, int parentObj, const QString &text)
{
    int newObj = 0;
    editPage(page, "Reply", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        pdf_annot *parent = findAnnot(ctx, pg, parentObj);
        if (!parent)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "comment not found");
        const fz_rect r = pdf_bound_annot(ctx, parent);
        pdf_annot *a = pdf_create_annot(ctx, pg, PDF_ANNOT_TEXT);
        fz_try(ctx)
        {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            pdf_set_annot_rect(ctx, a, fz_make_rect(r.x0, r.y0, r.x0 + 20, r.y0 + 20));
            pdf_dict_put(ctx, o, PDF_NAME(IRT), pdf_annot_obj(ctx, parent));
            pdf_dict_put(ctx, o, PDF_NAME(RT), PDF_NAME(R));
            const QByteArray nm = QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
            pdf_dict_put_text_string(ctx, o, PDF_NAME(NM), nm.constData());
            const QByteArray au = m_author.toUtf8(), ct = text.toUtf8();
            pdf_set_annot_author(ctx, a, au.constData());
            pdf_set_annot_contents(ctx, a, ct.constData());
            pdf_set_annot_flags(ctx, a, PDF_ANNOT_IS_PRINT | PDF_ANNOT_IS_NO_ZOOM | PDF_ANNOT_IS_NO_ROTATE | PDF_ANNOT_IS_HIDDEN);
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            newObj = pdf_to_num(ctx, o);
        }
        fz_always(ctx)
            pdf_drop_annot(ctx, a);
        fz_catch(ctx)
            fz_rethrow(ctx);
    });
    return newObj;
}

QVector<AnnotInfo> PdfDocument::replies(int page, int parentObj)
{
    QVector<AnnotInfo> out;
    for (const AnnotInfo &a : annotations(page, true))
        if (a.reply && a.inReplyTo == parentObj)
            out << a;
    return out;
}

bool PdfDocument::canUndo()
{
    if (!m_isPdf || !m_journal)
        return false;
    QMutexLocker lock(&m_docMutex);
    fz_context *ctx = tctx();
    return pdf_can_undo(ctx, pdf_specifics(ctx, m_doc));
}

bool PdfDocument::canRedo()
{
    if (!m_isPdf || !m_journal)
        return false;
    QMutexLocker lock(&m_docMutex);
    fz_context *ctx = tctx();
    return pdf_can_redo(ctx, pdf_specifics(ctx, m_doc));
}

bool PdfDocument::undo()
{
    if (!canUndo())
        return false;
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        fz_context *ctx = tctx();
        fz_try(ctx)
            pdf_undo(ctx, pdf_specifics(ctx, m_doc));
        fz_catch(ctx)
            ok = false;
    }
    documentEdited(-1);
    return ok;
}

bool PdfDocument::redo()
{
    if (!canRedo())
        return false;
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        fz_context *ctx = tctx();
        fz_try(ctx)
            pdf_redo(ctx, pdf_specifics(ctx, m_doc));
        fz_catch(ctx)
            ok = false;
    }
    documentEdited(-1);
    return ok;
}

bool PdfDocument::isModified()
{
    if (!m_isPdf)
        return false;
    QMutexLocker lock(&m_docMutex);
    fz_context *ctx = tctx();
    return pdf_has_unsaved_changes(ctx, pdf_specifics(ctx, m_doc));
}

// Save. Incremental (only the changes are appended) when possible, else a full rewrite. Always written to a
// temporary file first; saving over the open file closes and reopens the document from the result.
bool PdfDocument::save(const QString &target, bool incremental, QString *error)
{
    if (!m_isPdf)
        return false;
    const QString dest = target.isEmpty() ? m_path : target;
    const QString tmp = dest + QStringLiteral(".era-saving");
    QFile::remove(tmp);
    fz_context *ctx = tctx();
    QMutexLocker lock(&m_docMutex);
    pdf_document *pdf = pdf_specifics(ctx, m_doc);
    const QByteArray tp = fzPath(tmp);
    bool ok = false;
    pdf_write_options opts = pdf_default_write_options;
    opts.do_compress = 1;
    opts.do_incremental = incremental ? 1 : 0;
    fz_try(ctx)
    {
        if (incremental && !pdf_can_be_saved_incrementally(ctx, pdf))
            fz_throw(ctx, FZ_ERROR_GENERIC, "incremental save not possible");
        pdf_save_document(ctx, pdf, tp.constData(), &opts);
        ok = true;
    }
    fz_catch(ctx)
    {
        if (incremental) {
            QFile::remove(tmp);
            opts.do_incremental = 0;
            opts.do_garbage = 1;
            fz_try(ctx)
            {
                pdf_save_document(ctx, pdf, tp.constData(), &opts);
                ok = true;
            }
            fz_catch(ctx)
            {
                if (error)
                    *error = lastError(ctx);
            }
        } else if (error) {
            *error = lastError(ctx);
        }
    }
    if (!ok) {
        QFile::remove(tmp);
        return false;
    }
    const bool overOpen = QFileInfo(dest) == QFileInfo(m_path);
    bool moved = false;
    if (overOpen && opts.do_incremental) {
        // Incremental save over the open file: the temporary file is the original bytes plus the update, so
        // append just the update. Works while the file is open here and in other programs.
        const qint64 origSize = QFileInfo(dest).size();
        QFile src(tmp), dst(dest);
        if (src.size() > origSize && src.open(QIODevice::ReadOnly) && dst.open(QIODevice::Append)) {
            src.seek(origSize);
            const QByteArray tail = src.readAll();
            moved = dst.write(tail) == tail.size() && dst.flush();
            dst.close();
        }
        src.close();
        if (moved)
            QFile::remove(tmp);
    }
    if (!moved) {
        if (overOpen) {
            // A full rewrite replaces the file: release our handle on it first.
            fz_drop_document(ctx, m_doc);
            m_doc = nullptr;
            m_journal = false;
        }
#ifdef Q_OS_WIN
        moved = MoveFileExW(reinterpret_cast<LPCWSTR>(tmp.utf16()), reinterpret_cast<LPCWSTR>(dest.utf16()),
                            MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
#else
        moved = std::rename(QFile::encodeName(tmp).constData(), QFile::encodeName(dest).constData()) == 0;
#endif
    }
    QString reopenPath = dest;
    if (!moved) {
        // Never lose the work: keep what was written next to the original and continue from there.
        const QFileInfo fi(dest);
        const QString keep = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(" (saved by PDF ERA).pdf");
        QFile::remove(keep);
        if (QFile::rename(tmp, keep)) {
            reopenPath = keep;
            moved = true;
            if (error)
                *error = QStringLiteral("%1 is locked by another program; saved as %2").arg(dest, keep);
        } else if (error) {
            *error = QStringLiteral("could not write %1 - is it open in another program?").arg(dest);
        }
    }
    if (overOpen || moved) {
        const QString reopen = moved ? reopenPath : m_path;
        if (m_doc) {
            fz_drop_document(ctx, m_doc);
            m_doc = nullptr;
            m_journal = false;
        }
        fz_try(ctx)
            m_doc = fz_open_document(ctx, fzPath(reopen).constData());
        fz_catch(ctx)
        {
            if (error)
                *error = lastError(ctx);
            return false;
        }
        m_path = reopen;
        m_title = QFileInfo(reopen).completeBaseName();
    }
    lock.unlock();
    clearCaches();
    {
        QMutexLocker l(&m_cacheMutex);
        m_ctCache.clear();
    }
    ++m_revision;
    m_modified = false;
    emit renderingChanged();
    emit annotationsChanged(-1);
    emit saved();
    return moved;
}

} // namespace era
