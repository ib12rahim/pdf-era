// PDF ERA - P&ID tools in the document: measurement comments (/Measure, value and label kept in step with
// the geometry), PDF ERA's own stamps (text, image, system limit flag, legend) with appearances that stay
// upright on rotated sheets, and legends for highlight sets (test packs, systems).
#include "PdfDocument.h"
#include "PdfEditPage.inl"

#include <QFile>
#include <QUuid>
#include <QStringList>
#include <cmath>

namespace era {

namespace {

QByteArray num(double v)
{
    if (std::abs(v) < 1e-9)
        v = 0;
    return QByteArray::number(v, 'f', 3);
}

QByteArray hexText(const QString &s)
{
    QByteArray l1;
    for (QChar c : s)
        l1.append(c.unicode() < 256 ? char(c.unicode()) : '?');
    return '<' + l1.toHex().toUpper() + '>';
}

QByteArray rgb(const QColor &c, const char *op)
{
    return num(c.redF()) + ' ' + num(c.greenF()) + ' ' + num(c.blueF()) + ' ' + op + '\n';
}

int pageRotation(fz_context *ctx, pdf_page *pg)
{
    return ((pdf_dict_get_inheritable_int(ctx, pg->obj, PDF_NAME(Rotate)) % 360) + 360) % 360;
}

QColor annotColor(fz_context *ctx, pdf_annot *a, QColor def)
{
    float c[4] = { 0, 0, 0, 0 };
    int n = 0;
    pdf_annot_color(ctx, a, &n, c);
    if (n == 3)
        return QColor::fromRgbF(c[0], c[1], c[2]);
    if (n == 1)
        return QColor::fromRgbF(c[0], c[0], c[0]);
    return def;
}

// Width of a Helvetica / Helvetica-Bold string in text space units per point of font size (approximate
// average glyph widths are not good enough for centring labels, so use the real metrics).
double textWidth(fz_context *ctx, fz_font *font, const QString &s)
{
    double w = 0;
    for (QChar ch : s) {
        const int gid = fz_encode_character(ctx, font, ch.unicode() < 256 ? ch.unicode() : '?');
        w += fz_advance_glyph(ctx, font, gid, 0);
    }
    return w;
}

struct Fonts {
    fz_font *regular = nullptr;
    fz_font *bold = nullptr;
    Fonts(fz_context *c) : ctx(c)
    {
        regular = fz_new_base14_font(ctx, "Helvetica");
        bold = fz_new_base14_font(ctx, "Helvetica-Bold");
    }
    ~Fonts()
    {
        fz_drop_font(ctx, regular);
        fz_drop_font(ctx, bold);
    }
    fz_context *ctx;
};

// Resources for an appearance: Helvetica (/ERAH), Helvetica-Bold (/ERAHB), opacity (/ERAGS).
pdf_obj *newResources(fz_context *ctx, pdf_document *doc, const Fonts &f, double opacity)
{
    pdf_obj *res = pdf_new_dict(ctx, doc, 3);
    pdf_obj *fonts = pdf_dict_put_dict(ctx, res, PDF_NAME(Font), 2);
    pdf_dict_puts_drop(ctx, fonts, "ERAH", pdf_add_simple_font(ctx, doc, f.regular, PDF_SIMPLE_ENCODING_LATIN));
    pdf_dict_puts_drop(ctx, fonts, "ERAHB", pdf_add_simple_font(ctx, doc, f.bold, PDF_SIMPLE_ENCODING_LATIN));
    pdf_obj *gsd = pdf_dict_put_dict(ctx, res, PDF_NAME(ExtGState), 1);
    pdf_obj *gs = pdf_dict_puts_dict(ctx, gsd, "ERAGS", 2);
    pdf_dict_put_real(ctx, gs, PDF_NAME(CA), opacity);
    pdf_dict_put_real(ctx, gs, PDF_NAME(ca), opacity);
    return res;
}

// Rounded rectangle path.
QByteArray roundRect(double x0, double y0, double x1, double y1, double rad)
{
    const double k = 0.5523 * rad;
    QByteArray o;
    o += num(x0 + rad) + ' ' + num(y0) + " m " + num(x1 - rad) + ' ' + num(y0) + " l ";
    o += num(x1 - rad + k) + ' ' + num(y0) + ' ' + num(x1) + ' ' + num(y0 + rad - k) + ' ' + num(x1) + ' ' + num(y0 + rad) + " c ";
    o += num(x1) + ' ' + num(y1 - rad) + " l ";
    o += num(x1) + ' ' + num(y1 - rad + k) + ' ' + num(x1 - rad + k) + ' ' + num(y1) + ' ' + num(x1 - rad) + ' ' + num(y1) + " c ";
    o += num(x0 + rad) + ' ' + num(y1) + " l ";
    o += num(x0 + rad - k) + ' ' + num(y1) + ' ' + num(x0) + ' ' + num(y1 - rad + k) + ' ' + num(x0) + ' ' + num(y1 - rad) + " c ";
    o += num(x0) + ' ' + num(y0 + rad) + " l ";
    o += num(x0) + ' ' + num(y0 + rad - k) + ' ' + num(x0 + rad - k) + ' ' + num(y0) + ' ' + num(x0 + rad) + ' ' + num(y0) + " c h\n";
    return o;
}

} // namespace

// The annotation's appearance as a form drawn in display orientation (dw x dh, y up), turned with the page.
void putFormAppearance(fz_context *ctx, pdf_annot *a, double dw, double dh, const QByteArray &ops, pdf_obj *res)
{
    pdf_page *pg = pdf_annot_page(ctx, a);
    pdf_document *doc = pg->doc;
    pdf_obj *o = pdf_annot_obj(ctx, a);
    const int rot = pageRotation(ctx, pg);
    fz_matrix m = fz_identity;
    if (rot == 90)
        m = fz_make_matrix(0, 1, -1, 0, 0, 0);
    else if (rot == 180)
        m = fz_make_matrix(-1, 0, 0, -1, 0, 0);
    else if (rot == 270)
        m = fz_make_matrix(0, -1, 1, 0, 0, 0);
    fz_buffer *buf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>(ops.constData()), size_t(ops.size()));
    fz_try(ctx)
    {
        pdf_obj *xo = pdf_new_xobject(ctx, doc, fz_make_rect(0, 0, float(dw), float(dh)), m, res, buf);
        pdf_obj *ap = pdf_dict_put_dict(ctx, o, PDF_NAME(AP), 1);
        pdf_dict_put_drop(ctx, ap, PDF_NAME(N), xo);
        if (rot)
            pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), rot);
        else
            pdf_dict_del(ctx, o, PDF_NAME(Rotate));
    }
    fz_always(ctx)
        fz_drop_buffer(ctx, buf);
    fz_catch(ctx)
        fz_rethrow(ctx);
}

// ------------------------------------------------------------------------------------------ stamps

void setStampImage(fz_context *ctx, pdf_annot *a, const QString &file)
{
    pdf_document *doc = pdf_annot_page(ctx, a)->doc;
    fz_image *img = fz_new_image_from_file(ctx, fzPath(file).constData());
    fz_try(ctx)
        pdf_dict_puts_drop(ctx, pdf_annot_obj(ctx, a), "ERAImage", pdf_add_image(ctx, doc, img));
    fz_always(ctx)
        fz_drop_image(ctx, img);
    fz_catch(ctx)
        fz_rethrow(ctx);
}

bool writeEraStampAppearance(fz_context *ctx, pdf_annot *a)
{
    if (pdf_annot_type(ctx, a) != PDF_ANNOT_STAMP)
        return false;
    const QString name = QString::fromUtf8(pdf_annot_icon_name(ctx, a));
    if (!name.startsWith(QLatin1String("ERA_")))
        return false;
    pdf_page *pg = pdf_annot_page(ctx, a);
    pdf_document *doc = pg->doc;
    pdf_obj *o = pdf_annot_obj(ctx, a);
    const int rot = pageRotation(ctx, pg);
    const fz_rect r = pdf_dict_get_rect(ctx, o, PDF_NAME(Rect));
    const double w = r.x1 - r.x0, h = r.y1 - r.y0;
    const double dw = (rot == 90 || rot == 270) ? h : w;
    const double dh = (rot == 90 || rot == 270) ? w : h;
    const QColor col = annotColor(ctx, a, QColor(200, 30, 30));
    const double opacity = pdf_annot_opacity(ctx, a);
    Fonts f(ctx);
    pdf_obj *res = newResources(ctx, doc, f, opacity);
    QByteArray ops = "q /ERAGS gs\n";
    fz_try(ctx)
    {
        if (name == QLatin1String(kEraImageStamp)) {
            pdf_obj *img = pdf_dict_gets(ctx, o, "ERAImage");
            if (img) {
                pdf_obj *xd = pdf_dict_put_dict(ctx, res, PDF_NAME(XObject), 1);
                pdf_dict_puts(ctx, xd, "ERAIm", img);
                ops += num(dw) + " 0 0 " + num(dh) + " 0 0 cm /ERAIm Do\n";
            }
        } else if (name == QLatin1String(kEraTextStamp)) {
            // Double rounded border; first line bold and large, the rest (name, date) smaller.
            QStringList lines = QString::fromUtf8(pdf_annot_contents(ctx, a)).split(QLatin1Char('\n'));
            while (!lines.isEmpty() && lines.last().trimmed().isEmpty())
                lines.removeLast();
            if (lines.isEmpty())
                lines << QStringLiteral("APPROVED");
            const double lw = qMax(0.8, qMin(dw, dh) * 0.035);
            ops += rgb(col, "RG") + rgb(col, "rg") + num(lw) + " w\n";
            ops += roundRect(lw, lw, dw - lw, dh - lw, qMin(dw, dh) * 0.12) + "S\n";
            const double in = lw * 3;
            ops += num(lw * 0.6) + " w\n" + roundRect(in, in, dw - in, dh - in, qMin(dw, dh) * 0.08) + "S\n";
            // Weights: first line 1.7, others 1.
            const double units = 1.7 + (lines.size() - 1) * 1.0;
            const double avail = dh - in * 2 - lw * 2;
            const double unitH = avail / (units * 1.18);
            double y = dh - in - lw;
            for (int i = 0; i < lines.size(); ++i) {
                const bool first = i == 0;
                fz_font *font = first ? f.bold : f.regular;
                double fs = unitH * (first ? 1.7 : 1.0);
                const double tw = textWidth(ctx, font, lines[i]);
                fs = qMin(fs, (dw - in * 2 - lw * 4) / qMax(0.01, tw));
                y -= fs * 1.18;
                const double x = (dw - tw * fs) / 2;
                ops += QByteArray("BT /") + (first ? "ERAHB " : "ERAH ") + num(fs) + " Tf " + num(x) + ' ' + num(y + fs * 0.22)
                       + " Td " + hexText(lines[i]) + " Tj ET\n";
            }
        } else if (name == QLatin1String(kEraLimitFlag)) {
            // A pole with a pennant at the top-left; the label (system / test pack) in the pennant.
            const QString label = QString::fromUtf8(pdf_annot_contents(ctx, a)).section(QLatin1Char('\n'), 0, 0);
            const double pole = qMax(1.0, dw * 0.04);
            const double fx0 = pole * 1.5, fy1 = dh - 0.5, fy0 = dh * 0.45;
            ops += rgb(QColor(40, 40, 40), "RG") + num(pole) + " w " + num(pole) + " 0 m " + num(pole) + ' ' + num(dh) + " l S\n";
            ops += rgb(col, "rg") + rgb(col.darker(140), "RG") + "0.8 w " + num(fx0) + ' ' + num(fy1) + " m " + num(dw - 0.5) + ' '
                   + num((fy0 + fy1) / 2) + " l " + num(fx0) + ' ' + num(fy0) + " l h B\n";
            if (!label.isEmpty()) {
                const double tw = textWidth(ctx, f.bold, label);
                const double maxW = (dw - fx0) * 0.62;
                const double fs = qMin((fy1 - fy0) * 0.42, maxW / qMax(0.01, tw));
                const QColor tc = col.lightnessF() > 0.6 ? QColor(0, 0, 0) : QColor(255, 255, 255);
                ops += rgb(tc, "rg") + "BT /ERAHB " + num(fs) + " Tf " + num(fx0 + fs * 0.4) + ' '
                       + num((fy0 + fy1) / 2 - fs * 0.35) + " Td " + hexText(label) + " Tj ET\n";
            }
        } else if (name == QLatin1String(kEraLegend)) {
            // Title row and one row per set: a swatch (thick line) and the set name.
            pdf_obj *rows = pdf_dict_gets(ctx, o, "ERALegend");
            const int n = pdf_array_len(ctx, rows) / 3;
            const QString title = QString::fromUtf8(pdf_to_text_string(ctx, pdf_dict_gets(ctx, o, "ERALegendTitle")));
            const double rowH = dh / (n + 1.4);
            const double fs = rowH * 0.5;
            ops += "1 1 1 rg 0.15 0.15 0.15 RG 0.8 w 0.4 0.4 " + num(dw - 0.8) + ' ' + num(dh - 0.8) + " re B\n";
            ops += "0.15 0.15 0.15 rg BT /ERAHB " + num(fs * 1.1) + " Tf " + num(rowH * 0.35) + ' ' + num(dh - rowH * 0.95) + " Td "
                   + hexText(title.isEmpty() ? QStringLiteral("LEGEND") : title) + " Tj ET\n";
            ops += "0.5 w " + num(0) + ' ' + num(dh - rowH * 1.25) + " m " + num(dw) + ' ' + num(dh - rowH * 1.25) + " l S\n";
            for (int i = 0; i < n; ++i) {
                const QString nm = QString::fromUtf8(pdf_to_text_string(ctx, pdf_array_get(ctx, rows, i * 3)));
                pdf_obj *c = pdf_array_get(ctx, rows, i * 3 + 1);
                const QString note = QString::fromUtf8(pdf_to_text_string(ctx, pdf_array_get(ctx, rows, i * 3 + 2)));
                const QColor sc = QColor::fromRgbF(pdf_array_get_real(ctx, c, 0), pdf_array_get_real(ctx, c, 1), pdf_array_get_real(ctx, c, 2));
                const double cy = dh - rowH * (1.4 + i + 0.5);
                ops += rgb(sc, "RG") + num(rowH * 0.32) + " w 1 J " + num(rowH * 0.4) + ' ' + num(cy) + " m " + num(rowH * 1.6) + ' '
                       + num(cy) + " l S 0 J\n";
                const QString text = note.isEmpty() ? nm : nm + QStringLiteral("  -  ") + note;
                ops += "0.1 0.1 0.1 rg BT /ERAH " + num(fs) + " Tf " + num(rowH * 2.0) + ' ' + num(cy - fs * 0.35) + " Td "
                       + hexText(text) + " Tj ET\n";
            }
        }
        ops += "Q\n";
        putFormAppearance(ctx, a, dw, dh, ops, res);
    }
    fz_always(ctx)
        pdf_drop_obj(ctx, res);
    fz_catch(ctx)
        fz_rethrow(ctx);
    return true;
}

// ------------------------------------------------------------------------------------------ measurement

void writeMeasure(fz_context *ctx, pdf_obj *annot, double scale, const QString &unit)
{
    pdf_document *doc = pdf_get_bound_document(ctx, annot);
    pdf_obj *m = pdf_dict_puts_dict(ctx, annot, "Measure", 5);
    pdf_dict_put_drop(ctx, m, PDF_NAME(Type), pdf_new_name(ctx, "Measure"));
    pdf_dict_put(ctx, m, PDF_NAME(Subtype), PDF_NAME(RL));
    const QByteArray u = unit.toUtf8();
    const QByteArray ratio = QStringLiteral("1 in = %1 %2").arg(72 * scale, 0, 'g', 6).arg(unit).toUtf8();
    pdf_dict_put_text_string(ctx, m, PDF_NAME(R), ratio.constData());
    auto fmt = [&](const char *key, double c, const QByteArray &label) {
        pdf_obj *arr = pdf_new_array(ctx, doc, 1);
        pdf_dict_puts_drop(ctx, m, key, arr);
        pdf_obj *nf = pdf_new_dict(ctx, doc, 5);
        pdf_dict_put_drop(ctx, nf, PDF_NAME(Type), pdf_new_name(ctx, "NumberFormat"));
        pdf_dict_put_text_string(ctx, nf, PDF_NAME(U), label.constData());
        pdf_dict_put_real(ctx, nf, PDF_NAME(C), c);
        pdf_dict_put_int(ctx, nf, PDF_NAME(D), 100);
        pdf_dict_puts(ctx, nf, "FD", PDF_FALSE);
        pdf_array_push_drop(ctx, arr, nf);
    };
    fmt("X", scale, u);
    fmt("D", 1, u);
    fmt("A", 1, QByteArray("sq ") + u);
}

static QString formatValue(double v, const QString &unit, bool area)
{
    const int decimals = std::abs(v) >= 1000 ? 0 : std::abs(v) >= 100 ? 1 : 2;
    return QStringLiteral("%1 %2%3").arg(v, 0, 'f', decimals).arg(unit, area ? QStringLiteral("²") : QString());
}

void remeasure(fz_context *ctx, pdf_annot *a)
{
    pdf_obj *o = pdf_annot_obj(ctx, a);
    pdf_obj *it = pdf_dict_get(ctx, o, PDF_NAME(IT));
    const bool line = pdf_name_eq(ctx, it, PDF_NAME(LineDimension));
    const bool perim = pdf_name_eq(ctx, it, PDF_NAME(PolyLineDimension));
    const bool area = pdf_name_eq(ctx, it, PDF_NAME(PolygonDimension));
    if (!line && !perim && !area)
        return;
    pdf_obj *x = pdf_array_get(ctx, pdf_dict_gets(ctx, pdf_dict_gets(ctx, o, "Measure"), "X"), 0);
    const double scale = x ? pdf_dict_get_real(ctx, x, PDF_NAME(C)) : 1;
    QString unit = x ? QString::fromUtf8(pdf_to_text_string(ctx, pdf_dict_get(ctx, x, PDF_NAME(U)))) : QStringLiteral("pt");
    double value = 0;
    if (line) {
        fz_point p, q;
        pdf_annot_line(ctx, a, &p, &q);
        value = std::hypot(q.x - p.x, q.y - p.y) * scale;
    } else {
        const int n = pdf_annot_vertex_count(ctx, a);
        double len = 0, twice = 0;
        for (int i = 0; i < n; ++i) {
            const fz_point p = pdf_annot_vertex(ctx, a, i);
            const fz_point q = pdf_annot_vertex(ctx, a, (i + 1) % n);
            if (i + 1 < n || area)
                len += std::hypot(q.x - p.x, q.y - p.y);
            twice += double(p.x) * q.y - double(q.x) * p.y;
        }
        value = area ? std::abs(twice) / 2 * scale * scale : len * scale;
    }
    pdf_dict_puts_drop(ctx, o, "ERAValue", pdf_new_real(ctx, float(value)));
    const QByteArray text = formatValue(value, unit, area).toUtf8();
    if (QString::fromUtf8(pdf_annot_contents(ctx, a)) != QString::fromUtf8(text))
        pdf_set_annot_contents(ctx, a, text.constData());
}

// Perimeter and area: MuPDF draws no caption for these, so add the value to the appearance at the
// centroid (area) or the middle of the longest segment (perimeter), upright on rotated pages.
void labelMeasurement(fz_context *ctx, pdf_annot *a)
{
    pdf_obj *o = pdf_annot_obj(ctx, a);
    pdf_obj *it = pdf_dict_get(ctx, o, PDF_NAME(IT));
    const bool perim = pdf_name_eq(ctx, it, PDF_NAME(PolyLineDimension));
    const bool area = pdf_name_eq(ctx, it, PDF_NAME(PolygonDimension));
    if (!perim && !area)
        return;
    pdf_obj *ap = pdf_dict_getl(ctx, o, PDF_NAME(AP), PDF_NAME(N), nullptr);
    if (!ap || !pdf_is_stream(ctx, ap))
        return;
    const QString text = QString::fromUtf8(pdf_annot_contents(ctx, a));
    if (text.isEmpty())
        return;
    pdf_page *pg = pdf_annot_page(ctx, a);
    pdf_document *doc = pg->doc;
    // Anchor in page space (as displayed).
    const int n = pdf_annot_vertex_count(ctx, a);
    QPointF anchor;
    if (area) {
        double cx = 0, cy = 0;
        for (int i = 0; i < n; ++i) {
            const fz_point p = pdf_annot_vertex(ctx, a, i);
            cx += p.x;
            cy += p.y;
        }
        anchor = QPointF(cx / qMax(1, n), cy / qMax(1, n));
    } else {
        double best = -1;
        for (int i = 0; i + 1 < n; ++i) {
            const fz_point p = pdf_annot_vertex(ctx, a, i), q = pdf_annot_vertex(ctx, a, i + 1);
            const double l = std::hypot(q.x - p.x, q.y - p.y);
            if (l > best) {
                best = l;
                anchor = QPointF((p.x + q.x) / 2, (p.y + q.y) / 2 - 9);
            }
        }
    }
    Fonts f(ctx);
    const double fs = 9;
    const double tw = textWidth(ctx, f.bold, text) * fs;
    // Page space (y down) -> PDF user space; the appearance is drawn in PDF space (identity matrix).
    fz_rect mb;
    fz_matrix ctm;
    pdf_page_transform(ctx, pg, &mb, &ctm);
    const fz_matrix inv = fz_invert_matrix(ctm);
    const fz_matrix disp = fz_make_matrix(1, 0, 0, -1, float(anchor.x() - tw / 2), float(anchor.y() + fs * 0.35));
    const fz_matrix tm = fz_concat(disp, inv);
    QByteArray ops = "\nq ";
    // White backing box behind the text, in text space.
    ops += num(tm.a) + ' ' + num(tm.b) + ' ' + num(tm.c) + ' ' + num(tm.d) + ' ' + num(tm.e) + ' ' + num(tm.f) + " cm\n";
    ops += "1 1 1 rg -2 " + num(-fs * 0.3) + ' ' + num(tw + 4) + ' ' + num(fs * 1.25) + " re f\n";
    QColor col = annotColor(ctx, a, QColor(0, 0, 0));
    ops += rgb(col.darker(130), "rg") + "BT /ERAHB " + num(fs) + " Tf 0 0 Td " + hexText(text) + " Tj ET Q\n";
    fz_buffer *old = nullptr, *nb = nullptr;
    fz_var(old);
    fz_var(nb);
    fz_try(ctx)
    {
        old = pdf_load_stream(ctx, ap);
        nb = fz_new_buffer(ctx, old->len + ops.size() + 16);
        fz_append_buffer(ctx, nb, old);
        fz_append_data(ctx, nb, ops.constData(), size_t(ops.size()));
        pdf_obj *res = pdf_dict_get(ctx, ap, PDF_NAME(Resources));
        if (!res)
            res = pdf_dict_put_dict(ctx, ap, PDF_NAME(Resources), 1);
        pdf_obj *fonts = pdf_dict_get(ctx, res, PDF_NAME(Font));
        if (!fonts)
            fonts = pdf_dict_put_dict(ctx, res, PDF_NAME(Font), 1);
        pdf_dict_puts_drop(ctx, fonts, "ERAHB", pdf_add_simple_font(ctx, doc, f.bold, PDF_SIMPLE_ENCODING_LATIN));
        pdf_update_stream(ctx, doc, ap, nb, 0);
        // Grow the box (BBox and /Rect, PDF space) so the label is not clipped.
        const fz_rect lab = fz_transform_rect(fz_make_rect(-3, float(-fs * 0.4), float(tw + 3), float(fs * 1.0)), tm);
        fz_rect bb = pdf_dict_get_rect(ctx, ap, PDF_NAME(BBox));
        bb = fz_union_rect(bb, lab);
        pdf_dict_put_rect(ctx, ap, PDF_NAME(BBox), bb);
        fz_rect rr = pdf_dict_get_rect(ctx, o, PDF_NAME(Rect));
        rr = fz_union_rect(rr, lab);
        pdf_dict_put_rect(ctx, o, PDF_NAME(Rect), rr);
    }
    fz_always(ctx)
    {
        fz_drop_buffer(ctx, old);
        fz_drop_buffer(ctx, nb);
    }
    fz_catch(ctx)
        fz_rethrow(ctx);
}

// ------------------------------------------------------------------------------------------ document API

bool PdfDocument::setMeasureScale(int page, const QVector<int> &objs, double scale, const QString &unit)
{
    return editPage(page, "Change scale", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            if (!objs.contains(pdf_to_num(ctx, o)) || !pdf_dict_gets(ctx, o, "Measure"))
                continue;
            writeMeasure(ctx, o, scale, unit);
            updateAnnot(ctx, a);
        }
    });
}

int PdfDocument::createLegend(int page, const QRectF &box, const QString &title, const QVector<LegendRow> &rows, QString *error)
{
    int newObj = 0;
    const bool ok = editPage(page, "Insert legend", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        pdf_annot *a = pdf_create_annot(ctx, pg, PDF_ANNOT_STAMP);
        fz_try(ctx)
        {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            pdf_set_annot_icon_name(ctx, a, kEraLegend);
            const QByteArray au = m_author.toUtf8();
            pdf_set_annot_author(ctx, a, au.constData());
            pdf_dict_put_text_string(ctx, o, PDF_NAME(Subj), "Legend");
            const QByteArray nm = QUuid::createUuid().toString(QUuid::WithoutBraces).toUtf8();
            pdf_dict_put_text_string(ctx, o, PDF_NAME(NM), nm.constData());
            pdf_set_annot_rect(ctx, a, fz_make_rect(float(box.left()), float(box.top()), float(box.right()), float(box.bottom())));
            setLegendRows(ctx, doc, a, title, rows);
            pdf_set_annot_creation_date(ctx, a, time(nullptr));
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            updateAnnot(ctx, a);
            newObj = pdf_to_num(ctx, o);
        }
        fz_always(ctx)
            pdf_drop_annot(ctx, a);
        fz_catch(ctx)
            fz_rethrow(ctx);
    }, error);
    return ok ? newObj : 0;
}

bool PdfDocument::updateLegend(int page, int obj, const QString &title, const QVector<LegendRow> &rows)
{
    return editPage(page, "Update legend", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a))
            if (pdf_to_num(ctx, pdf_annot_obj(ctx, a)) == obj) {
                // Keep the top-left corner, the width and the row height; the height follows the rows.
                pdf_obj *o = pdf_annot_obj(ctx, a);
                const int oldRows = pdf_array_len(ctx, pdf_dict_gets(ctx, o, "ERALegend")) / 3;
                const fz_rect r = pdf_annot_rect(ctx, a);
                const int rot = pageRotation(ctx, pg);
                const bool turned = rot == 90 || rot == 270;
                const double oldH = turned ? r.x1 - r.x0 : r.y1 - r.y0;
                const double newH = oldH / (oldRows + 1.4) * (rows.size() + 1.4);
                setLegendRows(ctx, doc, a, title, rows);
                // Page space is as displayed: the legend's height is always along y there.
                Q_UNUSED(turned);
                pdf_set_annot_rect(ctx, a, fz_make_rect(r.x0, r.y0, r.x1, float(r.y0 + (r.y1 - r.y0) / oldH * newH)));
                pdf_set_annot_modification_date(ctx, a, time(nullptr));
                updateAnnot(ctx, a);
                return;
            }
        fz_throw(ctx, FZ_ERROR_ARGUMENT, "legend not found");
    });
}

void PdfDocument::setLegendRows(fz_context *ctx, pdf_document *doc, pdf_annot *a, const QString &title,
                                const QVector<LegendRow> &rows)
{
    pdf_obj *o = pdf_annot_obj(ctx, a);
    pdf_obj *arr = pdf_new_array(ctx, doc, rows.size() * 3);
    QStringList names;
    fz_try(ctx)
    {
        for (const LegendRow &r : rows) {
            const QByteArray n = r.name.toUtf8(), note = r.note.toUtf8();
            pdf_array_push_drop(ctx, arr, pdf_new_text_string(ctx, n.constData()));
            pdf_obj *c = pdf_new_array(ctx, doc, 3);
            pdf_array_push_real(ctx, c, r.color.redF());
            pdf_array_push_real(ctx, c, r.color.greenF());
            pdf_array_push_real(ctx, c, r.color.blueF());
            pdf_array_push_drop(ctx, arr, c);
            pdf_array_push_drop(ctx, arr, pdf_new_text_string(ctx, note.constData()));
            names << r.name;
        }
        pdf_dict_puts(ctx, o, "ERALegend", arr);
    }
    fz_always(ctx)
        pdf_drop_obj(ctx, arr);
    fz_catch(ctx)
        fz_rethrow(ctx);
    const QByteArray t = title.toUtf8();
    pdf_dict_puts_drop(ctx, o, "ERALegendTitle", pdf_new_text_string(ctx, t.constData()));
    const QByteArray contents = (QStringLiteral("Legend: ") + names.join(QStringLiteral(", "))).toUtf8();
    pdf_set_annot_contents(ctx, a, contents.constData());
}

QVector<LegendRow> PdfDocument::setsOnPage(int page)
{
    QVector<LegendRow> out;
    for (const AnnotInfo &a : annotations(page)) {
        if (a.set.isEmpty())
            continue;
        bool known = false;
        for (const LegendRow &r : out)
            known = known || r.name == a.set;
        if (!known)
            out.append({ a.set, a.style.color, QString() });
    }
    std::sort(out.begin(), out.end(), [](const LegendRow &x, const LegendRow &y) { return x.name < y.name; });
    return out;
}

bool PdfDocument::assignSet(int page, const QVector<int> &objs, const QString &set, const QColor &color)
{
    return editPage(page, "Assign to set", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
            pdf_obj *o = pdf_annot_obj(ctx, a);
            if (!objs.contains(pdf_to_num(ctx, o)))
                continue;
            const QByteArray s = set.toUtf8();
            if (set.isEmpty()) {
                pdf_dict_dels(ctx, o, "ERASet");
            } else {
                pdf_dict_puts_drop(ctx, o, "ERASet", pdf_new_text_string(ctx, s.constData()));
                pdf_dict_put_text_string(ctx, o, PDF_NAME(Subj), s.constData());
            }
            if (color.isValid()) {
                float c[3] = { float(color.redF()), float(color.greenF()), float(color.blueF()) };
                if (pdf_annot_type(ctx, a) == PDF_ANNOT_FREE_TEXT) {
                    // FreeText: colour of the text and border.
                    if (pdf_annot_has_default_appearance(ctx, a)) {
                        const char *font = nullptr;
                        float size = 10, tc[4];
                        int n = 0;
                        pdf_annot_default_appearance(ctx, a, &font, &size, &n, tc);
                        pdf_set_annot_default_appearance(ctx, a, font ? font : "Helv", size, 3, c);
                    }
                } else {
                    pdf_set_annot_color(ctx, a, 3, c);
                    if (pdf_annot_has_interior_color(ctx, a) && pdf_dict_get(ctx, o, PDF_NAME(IC)))
                        pdf_set_annot_interior_color(ctx, a, 3, c);
                }
            }
            pdf_set_annot_modification_date(ctx, a, time(nullptr));
            updateAnnot(ctx, a);
        }
    });
}

} // namespace era
