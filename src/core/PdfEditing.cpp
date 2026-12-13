// PDF ERA - document editing: comment rotation, stamp appearances, XFDF import/export, flattening,
// page operations (insert, delete, extract, rotate, move, crop) and page content (image, text, white-out,
// text replacement). Every change is one undo step through the MuPDF journal.
#include "PdfDocument.h"
#include "PdfEditPage.inl"

#include <QFile>
#include <QFileInfo>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>
#include <QUuid>
#include <QRegularExpression>
#include <cmath>
#include <algorithm>
#include <functional>
#include <vector>

namespace era {

namespace {

pdf_annot *findAnnotIn(fz_context *ctx, pdf_page *page, int obj)
{
    for (pdf_annot *a = pdf_first_annot(ctx, page); a; a = pdf_next_annot(ctx, a))
        if (pdf_to_num(ctx, pdf_annot_obj(ctx, a)) == obj)
            return a;
    return nullptr;
}

int pageRotation(fz_context *ctx, pdf_page *pg)
{
    return ((pdf_dict_get_inheritable_int(ctx, pg->obj, PDF_NAME(Rotate)) % 360) + 360) % 360;
}

// Make sure the page has its own /Resources dictionary (not only an inherited one) and return it.
pdf_obj *ownResources(fz_context *ctx, pdf_document *doc, pdf_obj *pageObj)
{
    pdf_obj *res = pdf_dict_get(ctx, pageObj, PDF_NAME(Resources));
    if (!res) {
        pdf_obj *inh = pdf_dict_get_inheritable(ctx, pageObj, PDF_NAME(Resources));
        res = inh ? pdf_deep_copy_obj(ctx, inh) : pdf_new_dict(ctx, doc, 4);
        pdf_dict_put_drop(ctx, pageObj, PDF_NAME(Resources), res);
    }
    return res;
}

// Unique resource name under /Resources/<kind>.
QByteArray freeName(fz_context *ctx, pdf_document *doc, pdf_obj *res, pdf_obj *kind, const char *prefix)
{
    pdf_obj *dict = pdf_dict_get(ctx, res, kind);
    if (!dict) {
        dict = pdf_new_dict(ctx, doc, 4);
        pdf_dict_put_drop(ctx, res, kind, dict);
    }
    for (int i = 1;; ++i) {
        const QByteArray n = QByteArray(prefix) + QByteArray::number(i);
        if (!pdf_dict_gets(ctx, dict, n.constData()))
            return n;
    }
}

// Append drawing operators to the page, isolated from the existing content: [q, original..., Q + ops].
void appendContent(fz_context *ctx, pdf_document *doc, pdf_obj *pageObj, const QByteArray &ops)
{
    pdf_obj *contents = pdf_dict_get(ctx, pageObj, PDF_NAME(Contents));
    pdf_obj *arr = pdf_new_array(ctx, doc, 4);
    fz_try(ctx)
    {
        fz_buffer *qb = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>("q\n"), 2);
        pdf_array_push_drop(ctx, arr, pdf_add_stream(ctx, doc, qb, nullptr, 0));
        fz_drop_buffer(ctx, qb);
        if (pdf_is_array(ctx, contents)) {
            for (int i = 0; i < pdf_array_len(ctx, contents); ++i)
                pdf_array_push(ctx, arr, pdf_array_get(ctx, contents, i));
        } else if (contents) {
            pdf_array_push(ctx, arr, contents);
        }
        const QByteArray body = QByteArray("\nQ\n") + ops;
        fz_buffer *ob = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>(body.constData()),
                                                       size_t(body.size()));
        pdf_array_push_drop(ctx, arr, pdf_add_stream(ctx, doc, ob, nullptr, 0));
        fz_drop_buffer(ctx, ob);
        pdf_dict_put(ctx, pageObj, PDF_NAME(Contents), arr);
    }
    fz_always(ctx)
        pdf_drop_obj(ctx, arr);
    fz_catch(ctx)
        fz_rethrow(ctx);
}

QByteArray num(double v)
{
    if (std::abs(v) < 1e-9)
        v = 0;
    return QByteArray::number(v, 'f', 4);
}

QByteArray mat(const fz_matrix &m)
{
    return num(m.a) + ' ' + num(m.b) + ' ' + num(m.c) + ' ' + num(m.d) + ' ' + num(m.e) + ' ' + num(m.f);
}

// Page space (as displayed) -> PDF user space.
fz_matrix inversePageCtm(fz_context *ctx, pdf_page *pg)
{
    fz_rect mb;
    fz_matrix ctm;
    pdf_page_transform(ctx, pg, &mb, &ctm);
    return fz_invert_matrix(ctm);
}

QByteArray latin1Hex(const QString &s)
{
    QByteArray l1;
    for (QChar c : s)
        l1.append(c.unicode() < 256 ? char(c.unicode()) : '?');
    return l1.toHex().toUpper();
}

QString pdfName(fz_context *ctx, pdf_obj *o)
{
    return pdf_is_name(ctx, o) ? QString::fromLatin1(pdf_to_name(ctx, o)) : QString();
}

QString numList(fz_context *ctx, pdf_obj *arr, const char *pairSep, const char *itemSep)
{
    QStringList out;
    const int n = pdf_array_len(ctx, arr);
    for (int i = 0; i + 1 < n; i += 2)
        out << QStringLiteral("%1%2%3").arg(pdf_array_get_real(ctx, arr, i), 0, 'f', 3).arg(QLatin1String(pairSep))
                   .arg(pdf_array_get_real(ctx, arr, i + 1), 0, 'f', 3);
    return out.join(QLatin1String(itemSep));
}

pdf_obj *numArray(fz_context *ctx, pdf_document *doc, const QString &s)
{
    const QStringList parts = s.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts);
    pdf_obj *a = pdf_new_array(ctx, doc, parts.size());
    for (const QString &p : parts)
        pdf_array_push_real(ctx, a, p.toDouble());
    return a;
}

QString colorHex(fz_context *ctx, pdf_obj *arr)
{
    const int n = pdf_array_len(ctx, arr);
    if (n == 3)
        return QColor::fromRgbF(pdf_array_get_real(ctx, arr, 0), pdf_array_get_real(ctx, arr, 1),
                                pdf_array_get_real(ctx, arr, 2)).name().toUpper();
    if (n == 1) {
        const float g = pdf_array_get_real(ctx, arr, 0);
        return QColor::fromRgbF(g, g, g).name().toUpper();
    }
    return QString();
}

pdf_obj *colorArray(fz_context *ctx, pdf_document *doc, const QString &hex)
{
    const QColor c(hex);
    if (!c.isValid())
        return nullptr;
    pdf_obj *a = pdf_new_array(ctx, doc, 3);
    pdf_array_push_real(ctx, a, c.redF());
    pdf_array_push_real(ctx, a, c.greenF());
    pdf_array_push_real(ctx, a, c.blueF());
    return a;
}

} // namespace

// ---------------------------------------------------------------------------------------- stamps

// Standard review stamps drawn by PDF ERA: a rounded border and bold centred text, always upright on
// screen whatever the page rotation (MuPDF's own stamps assume an unrotated page).
void writeStampAppearance(fz_context *ctx, pdf_annot *a)
{
    if (pdf_annot_type(ctx, a) != PDF_ANNOT_STAMP)
        return;
    if (writeEraStampAppearance(ctx, a))
        return;
    pdf_obj *o = pdf_annot_obj(ctx, a);
    if (!pdf_annot_is_standard_stamp(ctx, a) && pdf_dict_get(ctx, o, PDF_NAME(AP)))
        return; // image or custom stamp: keep its own appearance
    pdf_page *pg = pdf_annot_page(ctx, a);
    pdf_document *doc = pg->doc;
    const int rot = pageRotation(ctx, pg);
    const fz_rect r = pdf_dict_get_rect(ctx, o, PDF_NAME(Rect));
    const double w = r.x1 - r.x0, h = r.y1 - r.y0;
    const double dw = (rot == 90 || rot == 270) ? h : w;
    const double dh = (rot == 90 || rot == 270) ? w : h;
    QString name = QString::fromUtf8(pdf_annot_icon_name(ctx, a));
    // "NotApproved" -> "NOT APPROVED"
    QString text;
    for (int i = 0; i < name.size(); ++i) {
        if (i > 0 && name[i].isUpper() && name[i - 1].isLower())
            text += QLatin1Char(' ');
        text += name[i];
    }
    text = text.toUpper();
    if (text.isEmpty())
        text = QStringLiteral("DRAFT");
    float c[4] = { 0.85f, 0.1f, 0.1f, 0 };
    int n = 0;
    pdf_annot_color(ctx, a, &n, c);
    if (n != 3) {
        c[0] = 0.85f; c[1] = 0.1f; c[2] = 0.1f;
    }
    const double opacity = pdf_annot_opacity(ctx, a);
    const double lw = qMax(1.0, qMin(dw, dh) * 0.06);
    const double fs = qMin(dh * 0.55, dw * 0.92 / (0.68 * qMax(1, int(text.size()))));
    const double tw = 0.68 * fs * text.size();
    QByteArray ops;
    ops += "q /ERAGS gs " + num(c[0]) + ' ' + num(c[1]) + ' ' + num(c[2]) + " RG " + num(c[0]) + ' ' + num(c[1]) + ' '
           + num(c[2]) + " rg " + num(lw) + " w\n";
    const double inset = lw / 2 + 0.5, rad = qMin(dw, dh) * 0.18;
    const double x0 = inset, y0 = inset, x1 = dw - inset, y1 = dh - inset;
    const double k = 0.5523 * rad;
    ops += num(x0 + rad) + ' ' + num(y0) + " m " + num(x1 - rad) + ' ' + num(y0) + " l ";
    ops += num(x1 - rad + k) + ' ' + num(y0) + ' ' + num(x1) + ' ' + num(y0 + rad - k) + ' ' + num(x1) + ' ' + num(y0 + rad) + " c ";
    ops += num(x1) + ' ' + num(y1 - rad) + " l ";
    ops += num(x1) + ' ' + num(y1 - rad + k) + ' ' + num(x1 - rad + k) + ' ' + num(y1) + ' ' + num(x1 - rad) + ' ' + num(y1) + " c ";
    ops += num(x0 + rad) + ' ' + num(y1) + " l ";
    ops += num(x0 + rad - k) + ' ' + num(y1) + ' ' + num(x0) + ' ' + num(y1 - rad + k) + ' ' + num(x0) + ' ' + num(y1 - rad) + " c ";
    ops += num(x0) + ' ' + num(y0 + rad) + " l ";
    ops += num(x0) + ' ' + num(y0 + rad - k) + ' ' + num(x0 + rad - k) + ' ' + num(y0) + ' ' + num(x0 + rad) + ' ' + num(y0) + " c S\n";
    ops += "BT /ERAHB " + num(fs) + " Tf " + num((dw - tw) / 2) + ' ' + num((dh - fs * 0.7) / 2) + " Td <" + latin1Hex(text)
           + "> Tj ET Q\n";
    fz_matrix m = fz_identity;
    if (rot == 90)
        m = fz_make_matrix(0, 1, -1, 0, 0, 0);
    else if (rot == 180)
        m = fz_make_matrix(-1, 0, 0, -1, 0, 0);
    else if (rot == 270)
        m = fz_make_matrix(0, -1, 1, 0, 0, 0);
    pdf_obj *res = pdf_new_dict(ctx, doc, 2);
    fz_buffer *buf = nullptr;
    fz_font *font = nullptr;
    fz_var(buf);
    fz_var(font);
    fz_try(ctx)
    {
        font = fz_new_base14_font(ctx, "Helvetica-Bold");
        pdf_obj *fobj = pdf_add_simple_font(ctx, doc, font, PDF_SIMPLE_ENCODING_LATIN);
        pdf_obj *fonts = pdf_dict_put_dict(ctx, res, PDF_NAME(Font), 1);
        pdf_dict_puts_drop(ctx, fonts, "ERAHB", fobj);
        pdf_obj *gsd = pdf_dict_put_dict(ctx, res, PDF_NAME(ExtGState), 1);
        pdf_obj *gs = pdf_dict_puts_dict(ctx, gsd, "ERAGS", 2);
        pdf_dict_put_real(ctx, gs, PDF_NAME(CA), opacity);
        pdf_dict_put_real(ctx, gs, PDF_NAME(ca), opacity);
        buf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>(ops.constData()), size_t(ops.size()));
        pdf_obj *xo = pdf_new_xobject(ctx, doc, fz_make_rect(0, 0, float(dw), float(dh)), m, res, buf);
        pdf_obj *ap = pdf_dict_put_dict(ctx, o, PDF_NAME(AP), 1);
        pdf_dict_put_drop(ctx, ap, PDF_NAME(N), xo);
        if (rot)
            pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), rot);
        else
            pdf_dict_del(ctx, o, PDF_NAME(Rotate));
    }
    fz_always(ctx)
    {
        fz_drop_buffer(ctx, buf);
        fz_drop_font(ctx, font);
        pdf_drop_obj(ctx, res);
    }
    fz_catch(ctx)
        fz_rethrow(ctx);
}

// pdf_update_annot, but standard stamps keep the box the user drew (MuPDF would shrink it to its own
// 190:50 proportions in unrotated space, which is wrong on rotated sheets) and get PDF ERA's appearance.
void updateAnnot(fz_context *ctx, pdf_annot *a)
{
    const bool stamp = pdf_annot_type(ctx, a) == PDF_ANNOT_STAMP
                       && (pdf_annot_is_standard_stamp(ctx, a)
                           || QByteArray(pdf_annot_icon_name(ctx, a)).startsWith("ERA_"));
    pdf_obj *o = pdf_annot_obj(ctx, a);
    const fz_rect keep = pdf_dict_get_rect(ctx, o, PDF_NAME(Rect));
    remeasure(ctx, a);
    pdf_update_annot(ctx, a);
    labelMeasurement(ctx, a);
    if (!stamp)
        return;
    if (!fz_is_empty_rect(keep))
        pdf_dict_put_rect(ctx, o, PDF_NAME(Rect), keep);
    writeStampAppearance(ctx, a);
}

bool PdfDocument::setAnnotRotation(int page, int obj, int degrees)
{
    return editPage(page, "Rotate comment", [&](fz_context *ctx, pdf_document *, pdf_page *pg) {
        pdf_annot *a = findAnnotIn(ctx, pg, obj);
        if (!a)
            fz_throw(ctx, FZ_ERROR_ARGUMENT, "comment not found");
        const int deg = ((degrees % 360) + 360) % 360;
        pdf_obj *o = pdf_annot_obj(ctx, a);
        if (deg)
            pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), deg);
        else
            pdf_dict_del(ctx, o, PDF_NAME(Rotate));
        pdf_annot_request_resynthesis(ctx, a);
        updateAnnot(ctx, a);
    });
}

// ---------------------------------------------------------------------------------------- XFDF

bool PdfDocument::exportXfdf(const QString &path, QString *error)
{
    if (!m_isPdf)
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QXmlStreamWriter x(&f);
    x.setAutoFormatting(true);
    x.writeStartDocument();
    x.writeStartElement(QStringLiteral("xfdf"));
    x.writeDefaultNamespace(QStringLiteral("http://ns.adobe.com/xfdf/"));
    x.writeAttribute(QStringLiteral("xml:space"), QStringLiteral("preserve"));
    x.writeStartElement(QStringLiteral("annots"));
    fz_context *ctx = tctx();
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        for (int p = 0; p < pageCount() && ok; ++p) {
            pdf_page *pg = nullptr;
            fz_var(pg);
            fz_try(ctx)
            {
                pg = pdf_load_page(ctx, pdf, p);
                for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
                    pdf_obj *o = pdf_annot_obj(ctx, a);
                    const QString st = pdfName(ctx, pdf_dict_get(ctx, o, PDF_NAME(Subtype)));
                    static const QStringList known = { QStringLiteral("Text"), QStringLiteral("FreeText"), QStringLiteral("Line"),
                                                       QStringLiteral("Square"), QStringLiteral("Circle"), QStringLiteral("Polygon"),
                                                       QStringLiteral("PolyLine"), QStringLiteral("Ink"), QStringLiteral("Highlight"),
                                                       QStringLiteral("Underline"), QStringLiteral("StrikeOut"), QStringLiteral("Squiggly"),
                                                       QStringLiteral("Stamp"), QStringLiteral("Caret") };
                    if (!known.contains(st))
                        continue;
                    if (QString::fromUtf8(pdf_dict_get_text_string(ctx, o, PDF_NAME(T))) == QLatin1String("AutoCAD SHX Text"))
                        continue;
                    x.writeStartElement(st.toLower());
                    x.writeAttribute(QStringLiteral("page"), QString::number(p));
                    x.writeAttribute(QStringLiteral("rect"), numList(ctx, pdf_dict_get(ctx, o, PDF_NAME(Rect)), ",", ","));
                    auto attrText = [&](pdf_obj *key, const char *name) {
                        const char *v = pdf_dict_get_text_string(ctx, o, key);
                        if (v && *v)
                            x.writeAttribute(QLatin1String(name), QString::fromUtf8(v));
                    };
                    attrText(PDF_NAME(NM), "name");
                    attrText(PDF_NAME(T), "title");
                    attrText(PDF_NAME(Subj), "subject");
                    attrText(PDF_NAME(M), "date");
                    attrText(PDF_NAME(CreationDate), "creationdate");
                    x.writeAttribute(QStringLiteral("flags"), QString::number(pdf_dict_get_int(ctx, o, PDF_NAME(F))));
                    const QString col = colorHex(ctx, pdf_dict_get(ctx, o, PDF_NAME(C)));
                    if (!col.isEmpty())
                        x.writeAttribute(QStringLiteral("color"), col);
                    const QString ic = colorHex(ctx, pdf_dict_get(ctx, o, PDF_NAME(IC)));
                    if (!ic.isEmpty())
                        x.writeAttribute(QStringLiteral("interior-color"), ic);
                    if (pdf_dict_get(ctx, o, PDF_NAME(CA)))
                        x.writeAttribute(QStringLiteral("opacity"), QString::number(pdf_dict_get_real(ctx, o, PDF_NAME(CA))));
                    pdf_obj *bs = pdf_dict_get(ctx, o, PDF_NAME(BS));
                    if (bs && pdf_dict_get(ctx, bs, PDF_NAME(W)))
                        x.writeAttribute(QStringLiteral("width"), QString::number(pdf_dict_get_real(ctx, bs, PDF_NAME(W))));
                    if (bs && pdfName(ctx, pdf_dict_get(ctx, bs, PDF_NAME(S))) == QLatin1String("D")) {
                        x.writeAttribute(QStringLiteral("style"), QStringLiteral("dash"));
                        x.writeAttribute(QStringLiteral("dashes"), numList(ctx, pdf_dict_get(ctx, bs, PDF_NAME(D)), ",", ","));
                    }
                    pdf_obj *be = pdf_dict_get(ctx, o, PDF_NAME(BE));
                    if (be && pdfName(ctx, pdf_dict_get(ctx, be, PDF_NAME(S))) == QLatin1String("C")) {
                        x.writeAttribute(QStringLiteral("style"), QStringLiteral("cloudy"));
                        x.writeAttribute(QStringLiteral("intensity"), QString::number(pdf_dict_get_real(ctx, be, PDF_NAME(I))));
                    }
                    pdf_obj *irt = pdf_dict_get(ctx, o, PDF_NAME(IRT));
                    if (irt) {
                        const char *pn = pdf_dict_get_text_string(ctx, irt, PDF_NAME(NM));
                        if (pn && *pn)
                            x.writeAttribute(QStringLiteral("inreplyto"), QString::fromUtf8(pn));
                        if (pdfName(ctx, pdf_dict_get(ctx, o, PDF_NAME(RT))) == QLatin1String("Group"))
                            x.writeAttribute(QStringLiteral("replyType"), QStringLiteral("group"));
                    }
                    if (pdf_dict_get(ctx, o, PDF_NAME(Rotate)))
                        x.writeAttribute(QStringLiteral("rotation"), QString::number(pdf_dict_get_int(ctx, o, PDF_NAME(Rotate))));
                    const QString it = pdfName(ctx, pdf_dict_get(ctx, o, PDF_NAME(IT)));
                    if (!it.isEmpty())
                        x.writeAttribute(QStringLiteral("intent"), it);
                    if (st == QLatin1String("Text") || st == QLatin1String("Stamp")) {
                        const QString icon = pdfName(ctx, pdf_dict_get(ctx, o, PDF_NAME(Name)));
                        if (!icon.isEmpty())
                            x.writeAttribute(QStringLiteral("icon"), icon);
                    }
                    pdf_obj *le = pdf_dict_get(ctx, o, PDF_NAME(LE));
                    if (pdf_array_len(ctx, le) == 2) {
                        x.writeAttribute(QStringLiteral("head"), pdfName(ctx, pdf_array_get(ctx, le, 0)));
                        x.writeAttribute(QStringLiteral("tail"), pdfName(ctx, pdf_array_get(ctx, le, 1)));
                    }
                    if (st == QLatin1String("Line")) {
                        pdf_obj *l = pdf_dict_get(ctx, o, PDF_NAME(L));
                        x.writeAttribute(QStringLiteral("start"), QStringLiteral("%1,%2").arg(pdf_array_get_real(ctx, l, 0)).arg(pdf_array_get_real(ctx, l, 1)));
                        x.writeAttribute(QStringLiteral("end"), QStringLiteral("%1,%2").arg(pdf_array_get_real(ctx, l, 2)).arg(pdf_array_get_real(ctx, l, 3)));
                    }
                    pdf_obj *qp = pdf_dict_get(ctx, o, PDF_NAME(QuadPoints));
                    if (qp)
                        x.writeAttribute(QStringLiteral("coords"), numList(ctx, qp, ",", ","));
                    const char *contents = pdf_dict_get_text_string(ctx, o, PDF_NAME(Contents));
                    if (contents && *contents)
                        x.writeTextElement(QStringLiteral("contents"), QString::fromUtf8(contents));
                    pdf_obj *da = pdf_dict_get(ctx, o, PDF_NAME(DA));
                    if (da)
                        x.writeTextElement(QStringLiteral("defaultappearance"), QString::fromUtf8(pdf_to_text_string(ctx, da)));
                    pdf_obj *cl = pdf_dict_get(ctx, o, PDF_NAME(CL));
                    if (cl)
                        x.writeTextElement(QStringLiteral("callout"), numList(ctx, cl, ",", ","));
                    pdf_obj *v = pdf_dict_get(ctx, o, PDF_NAME(Vertices));
                    if (v)
                        x.writeTextElement(QStringLiteral("vertices"), numList(ctx, v, ",", ";"));
                    pdf_obj *ink = pdf_dict_get(ctx, o, PDF_NAME(InkList));
                    if (ink) {
                        x.writeStartElement(QStringLiteral("inklist"));
                        for (int s = 0; s < pdf_array_len(ctx, ink); ++s)
                            x.writeTextElement(QStringLiteral("gesture"), numList(ctx, pdf_array_get(ctx, ink, s), ",", ";"));
                        x.writeEndElement();
                    }
                    x.writeEndElement();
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
    }
    x.writeEndElement(); // annots
    x.writeStartElement(QStringLiteral("f"));
    x.writeAttribute(QStringLiteral("href"), QFileInfo(m_path).fileName());
    x.writeEndElement();
    x.writeEndElement(); // xfdf
    x.writeEndDocument();
    return ok;
}

int PdfDocument::importXfdf(const QString &path, QString *error)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error)
            *error = f.errorString();
        return -1;
    }
    struct Item {
        QString type;
        QXmlStreamAttributes attrs;
        QString contents, da, callout, vertices;
        QStringList gestures;
    };
    QVector<Item> items;
    QXmlStreamReader x(&f);
    bool inAnnots = false;
    Item cur;
    int depth = 0;
    QString textTag;
    while (!x.atEnd()) {
        x.readNext();
        if (x.isStartElement()) {
            const QString n = x.name().toString();
            if (n == QLatin1String("annots")) {
                inAnnots = true;
            } else if (inAnnots && depth == 0) {
                cur = Item();
                cur.type = n;
                cur.attrs = x.attributes();
                depth = 1;
            } else if (depth >= 1) {
                textTag = n;
                if (n == QLatin1String("contents") || n == QLatin1String("defaultappearance") || n == QLatin1String("callout")
                    || n == QLatin1String("vertices") || n == QLatin1String("gesture")) {
                    const QString t = x.readElementText(QXmlStreamReader::IncludeChildElements);
                    if (n == QLatin1String("contents")) cur.contents = t;
                    else if (n == QLatin1String("defaultappearance")) cur.da = t;
                    else if (n == QLatin1String("callout")) cur.callout = t;
                    else if (n == QLatin1String("vertices")) cur.vertices = t;
                    else cur.gestures << t;
                } else {
                    ++depth;
                }
            }
        } else if (x.isEndElement()) {
            const QString n = x.name().toString();
            if (n == QLatin1String("annots"))
                inAnnots = false;
            else if (depth == 1 && n == cur.type) {
                items << cur;
                depth = 0;
            } else if (depth > 1) {
                --depth;
            }
        }
    }
    if (x.hasError()) {
        if (error)
            *error = x.errorString();
        return -1;
    }
    // Skip comments already in the document (same /NM).
    QSet<QString> existing;
    {
        fz_context *ctx = tctx();
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        for (int p = 0; p < pageCount(); ++p) {
            pdf_page *pg = nullptr;
            fz_var(pg);
            fz_try(ctx)
            {
                pg = pdf_load_page(ctx, pdf, p);
                for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
                    const char *nm = pdf_dict_get_text_string(ctx, pdf_annot_obj(ctx, a), PDF_NAME(NM));
                    if (nm && *nm)
                        existing.insert(QString::fromUtf8(nm));
                }
            }
            fz_always(ctx)
                fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
            fz_catch(ctx) {}
        }
    }
    QMap<int, QVector<Item>> byPage;
    for (const Item &it : items) {
        if (existing.contains(it.attrs.value(QStringLiteral("name")).toString()))
            continue;
        const int p = it.attrs.value(QStringLiteral("page")).toInt();
        if (p >= 0 && p < pageCount())
            byPage[p] << it;
    }
    int added = 0;
    for (auto pit = byPage.cbegin(); pit != byPage.cend(); ++pit) {
        editPage(pit.key(), "Import comments", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
            QHash<QString, pdf_obj *> byNm;
            for (const Item &it : pit.value()) {
                static const QHash<QString, int> types = {
                    { QStringLiteral("text"), PDF_ANNOT_TEXT }, { QStringLiteral("freetext"), PDF_ANNOT_FREE_TEXT },
                    { QStringLiteral("line"), PDF_ANNOT_LINE }, { QStringLiteral("square"), PDF_ANNOT_SQUARE },
                    { QStringLiteral("circle"), PDF_ANNOT_CIRCLE }, { QStringLiteral("polygon"), PDF_ANNOT_POLYGON },
                    { QStringLiteral("polyline"), PDF_ANNOT_POLY_LINE }, { QStringLiteral("ink"), PDF_ANNOT_INK },
                    { QStringLiteral("highlight"), PDF_ANNOT_HIGHLIGHT }, { QStringLiteral("underline"), PDF_ANNOT_UNDERLINE },
                    { QStringLiteral("strikeout"), PDF_ANNOT_STRIKE_OUT }, { QStringLiteral("squiggly"), PDF_ANNOT_SQUIGGLY },
                    { QStringLiteral("stamp"), PDF_ANNOT_STAMP }, { QStringLiteral("caret"), PDF_ANNOT_CARET } };
                if (!types.contains(it.type))
                    continue;
                pdf_annot *a = pdf_create_annot_raw(ctx, pg, static_cast<decltype(PDF_ANNOT_TEXT)>(types.value(it.type)));
                pdf_obj *o = pdf_annot_obj(ctx, a);
                const auto at = [&](const char *k) { return it.attrs.value(QLatin1String(k)).toString(); };
                pdf_dict_put_drop(ctx, o, PDF_NAME(Rect), numArray(ctx, doc, at("rect")));
                auto putText = [&](pdf_obj *key, const QString &v) {
                    if (!v.isEmpty()) {
                        const QByteArray u = v.toUtf8();
                        pdf_dict_put_text_string(ctx, o, key, u.constData());
                    }
                };
                putText(PDF_NAME(NM), at("name").isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : at("name"));
                putText(PDF_NAME(T), at("title"));
                putText(PDF_NAME(Subj), at("subject"));
                putText(PDF_NAME(M), at("date"));
                putText(PDF_NAME(CreationDate), at("creationdate"));
                putText(PDF_NAME(Contents), it.contents);
                pdf_dict_put_int(ctx, o, PDF_NAME(F), at("flags").isEmpty() ? 4 : at("flags").toInt());
                if (pdf_obj *c = colorArray(ctx, doc, at("color")))
                    pdf_dict_put_drop(ctx, o, PDF_NAME(C), c);
                if (pdf_obj *c = colorArray(ctx, doc, at("interior-color")))
                    pdf_dict_put_drop(ctx, o, PDF_NAME(IC), c);
                if (!at("opacity").isEmpty())
                    pdf_dict_put_real(ctx, o, PDF_NAME(CA), at("opacity").toDouble());
                if (!at("width").isEmpty() || at("style") == QLatin1String("dash")) {
                    pdf_obj *bs = pdf_dict_put_dict(ctx, o, PDF_NAME(BS), 3);
                    pdf_dict_put_real(ctx, bs, PDF_NAME(W), at("width").isEmpty() ? 1.0 : at("width").toDouble());
                    if (at("style") == QLatin1String("dash")) {
                        pdf_dict_put(ctx, bs, PDF_NAME(S), PDF_NAME(D));
                        pdf_dict_put_drop(ctx, bs, PDF_NAME(D), numArray(ctx, doc, at("dashes")));
                    }
                }
                if (at("style") == QLatin1String("cloudy")) {
                    pdf_obj *be = pdf_dict_put_dict(ctx, o, PDF_NAME(BE), 2);
                    pdf_dict_put(ctx, be, PDF_NAME(S), PDF_NAME(C));
                    pdf_dict_put_real(ctx, be, PDF_NAME(I), at("intensity").isEmpty() ? 1.0 : at("intensity").toDouble());
                }
                if (!at("intent").isEmpty()) {
                    const QByteArray v = at("intent").toLatin1();
                    pdf_dict_put_name(ctx, o, PDF_NAME(IT), v.constData());
                }
                if (!at("icon").isEmpty()) {
                    const QByteArray v = at("icon").toLatin1();
                    pdf_dict_put_name(ctx, o, PDF_NAME(Name), v.constData());
                }
                if (!at("rotation").isEmpty())
                    pdf_dict_put_int(ctx, o, PDF_NAME(Rotate), at("rotation").toInt());
                if (!at("head").isEmpty() || !at("tail").isEmpty()) {
                    pdf_obj *le = pdf_dict_put_array(ctx, o, PDF_NAME(LE), 2);
                    const QByteArray h = (at("head").isEmpty() ? QStringLiteral("None") : at("head")).toLatin1();
                    const QByteArray t = (at("tail").isEmpty() ? QStringLiteral("None") : at("tail")).toLatin1();
                    pdf_array_push_name(ctx, le, h.constData());
                    pdf_array_push_name(ctx, le, t.constData());
                }
                if (it.type == QLatin1String("line"))
                    pdf_dict_put_drop(ctx, o, PDF_NAME(L), numArray(ctx, doc, at("start") + QLatin1Char(',') + at("end")));
                if (!at("coords").isEmpty())
                    pdf_dict_put_drop(ctx, o, PDF_NAME(QuadPoints), numArray(ctx, doc, at("coords")));
                if (!it.vertices.isEmpty())
                    pdf_dict_put_drop(ctx, o, PDF_NAME(Vertices), numArray(ctx, doc, it.vertices));
                if (!it.callout.isEmpty())
                    pdf_dict_put_drop(ctx, o, PDF_NAME(CL), numArray(ctx, doc, it.callout));
                if (!it.da.isEmpty()) {
                    const QByteArray v = it.da.toUtf8();
                    pdf_dict_put_string(ctx, o, PDF_NAME(DA), v.constData(), size_t(v.size()));
                }
                if (!it.gestures.isEmpty()) {
                    pdf_obj *ink = pdf_dict_put_array(ctx, o, PDF_NAME(InkList), it.gestures.size());
                    for (const QString &g : it.gestures)
                        pdf_array_push_drop(ctx, ink, numArray(ctx, doc, g));
                }
                byNm.insert(at("name"), o);
                const QString irt = at("inreplyto");
                if (!irt.isEmpty() && byNm.contains(irt)) {
                    pdf_dict_put(ctx, o, PDF_NAME(IRT), byNm.value(irt));
                    pdf_dict_put(ctx, o, PDF_NAME(RT), at("replyType") == QLatin1String("group") ? PDF_NAME(Group) : PDF_NAME(R));
                }
                pdf_annot_request_resynthesis(ctx, a);
                updateAnnot(ctx, a);
                pdf_drop_annot(ctx, a);
                ++added;
            }
        }, error);
    }
    return added;
}

// ---------------------------------------------------------------------------------------- flatten

int PdfDocument::flattenPages(const QVector<int> &pages, QString *error)
{
    int flattened = 0;
    for (int p : pages) {
        editPage(p, "Flatten comments", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
            QByteArray ops;
            std::vector<pdf_annot *> done;
            pdf_obj *res = ownResources(ctx, doc, pg->obj);
            for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
                const enum pdf_annot_type t = pdf_annot_type(ctx, a);
                if (t == PDF_ANNOT_POPUP || t == PDF_ANNOT_LINK || t == PDF_ANNOT_WIDGET)
                    continue;
                const int flags = pdf_annot_flags(ctx, a);
                if (flags & (PDF_ANNOT_IS_HIDDEN | PDF_ANNOT_IS_NO_VIEW | PDF_ANNOT_IS_INVISIBLE))
                    continue;
                pdf_obj *ap = pdf_annot_ap(ctx, a);
                if (!ap)
                    continue;
                const fz_matrix m = pdf_annot_transform(ctx, a);
                const QByteArray name = freeName(ctx, doc, res, PDF_NAME(XObject), "ERAFl");
                pdf_obj *xo = pdf_dict_get(ctx, res, PDF_NAME(XObject));
                pdf_dict_puts(ctx, xo, name.constData(), ap);
                ops += "q " + mat(m) + " cm /" + name + " Do Q\n";
                done.push_back(a);
            }
            if (!ops.isEmpty())
                appendContent(ctx, doc, pg->obj, ops);
            for (pdf_annot *a : done) {
                pdf_delete_annot(ctx, pg, a);
                ++flattened;
            }
        }, error);
    }
    return flattened;
}

// ---------------------------------------------------------------------------------------- pages

template <typename F>
bool PdfDocument::editDocument(const char *opName, F &&fn, QString *error)
{
    if (!m_isPdf)
        return false;
    fz_context *ctx = tctx();
    bool ok = true;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        fz_try(ctx)
        {
            if (!m_journal) {
                pdf_enable_journal(ctx, pdf);
                m_journal = true;
            }
            pdf_begin_operation(ctx, pdf, opName);
            fz_try(ctx)
            {
                fn(ctx, pdf);
                pdf_end_operation(ctx, pdf);
            }
            fz_catch(ctx)
            {
                pdf_abandon_operation(ctx, pdf);
                fz_rethrow(ctx);
            }
        }
        fz_catch(ctx)
        {
            ok = false;
            if (error)
                *error = lastError(ctx);
        }
    }
    reloadStructure();
    documentEdited(-1);
    return ok;
}

void PdfDocument::reloadStructure()
{
    m_labels.clear();
    m_outline.clear();
    try {
        loadStructure(tctx());
    } catch (...) {
    }
    emit structureChanged();
}

bool PdfDocument::insertBlankPages(int at, int count, QSizeF sizePt, QString *error)
{
    return editDocument("Insert pages", [&](fz_context *ctx, pdf_document *doc) {
        for (int i = 0; i < count; ++i) {
            pdf_obj *page = pdf_add_page(ctx, doc, fz_make_rect(0, 0, float(sizePt.width()), float(sizePt.height())), 0, nullptr, nullptr);
            pdf_insert_page(ctx, doc, at + i, page);
            pdf_drop_obj(ctx, page);
        }
    }, error);
}

bool PdfDocument::insertPagesFromFile(int at, const QString &file, QString *error)
{
    return editDocument("Insert pages from file", [&](fz_context *ctx, pdf_document *doc) {
        fz_document *src = fz_open_document(ctx, fzPath(file).constData());
        pdf_graft_map *map = nullptr;
        fz_var(map);
        fz_try(ctx)
        {
            pdf_document *spdf = pdf_specifics(ctx, src);
            if (!spdf)
                fz_throw(ctx, FZ_ERROR_ARGUMENT, "only PDF files can be inserted");
            map = pdf_new_graft_map(ctx, doc);
            const int n = pdf_count_pages(ctx, spdf);
            for (int i = 0; i < n; ++i)
                pdf_graft_mapped_page(ctx, map, at + i, spdf, i);
        }
        fz_always(ctx)
        {
            pdf_drop_graft_map(ctx, map);
            fz_drop_document(ctx, src);
        }
        fz_catch(ctx)
            fz_rethrow(ctx);
    }, error);
}

bool PdfDocument::deletePages(QVector<int> pages, QString *error)
{
    std::sort(pages.begin(), pages.end(), std::greater<int>());
    if (pages.size() >= pageCount()) {
        if (error)
            *error = QStringLiteral("a document must keep at least one page");
        return false;
    }
    return editDocument("Delete pages", [&](fz_context *ctx, pdf_document *doc) {
        for (int p : pages)
            pdf_delete_page(ctx, doc, p);
    }, error);
}

bool PdfDocument::rotatePages(const QVector<int> &pages, int delta, QString *error)
{
    return editDocument("Rotate pages", [&](fz_context *ctx, pdf_document *doc) {
        for (int p : pages) {
            pdf_obj *po = pdf_lookup_page_obj(ctx, doc, p);
            const int r = ((pdf_dict_get_inheritable_int(ctx, po, PDF_NAME(Rotate)) + delta) % 360 + 360) % 360;
            pdf_dict_put_int(ctx, po, PDF_NAME(Rotate), r);
        }
    }, error);
}

bool PdfDocument::movePages(const QVector<int> &pages, int before, QString *error)
{
    // New order: the moved pages, in order, placed before page "before" (pageCount() = end).
    QVector<int> order;
    for (int i = 0; i < pageCount(); ++i) {
        if (i == before)
            order += pages;
        if (!pages.contains(i))
            order << i;
    }
    if (before >= pageCount())
        order += pages;
    return editDocument("Move pages", [&](fz_context *ctx, pdf_document *doc) {
        std::vector<int> o(order.begin(), order.end());
        pdf_rearrange_pages(ctx, doc, int(o.size()), o.data(), PDF_CLEAN_STRUCTURE_KEEP);
    }, error);
}

bool PdfDocument::cropPages(const QVector<int> &pages, const QRectF &pageRect, QString *error)
{
    return editDocument("Crop pages", [&](fz_context *ctx, pdf_document *doc) {
        for (int p : pages) {
            pdf_page *pg = pdf_load_page(ctx, doc, p);
            fz_try(ctx)
            {
                // pdf_set_page_box takes the box in page space (as displayed).
                pdf_set_page_box(ctx, pg, FZ_CROP_BOX,
                                 fz_make_rect(float(pageRect.left()), float(pageRect.top()), float(pageRect.right()),
                                              float(pageRect.bottom())));
            }
            fz_always(ctx)
                fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
            fz_catch(ctx)
                fz_rethrow(ctx);
        }
    }, error);
}

bool PdfDocument::extractPages(const QVector<int> &pages, const QString &target, QString *error)
{
    if (!m_isPdf)
        return false;
    fz_context *ctx = tctx();
    bool ok = true;
    QMutexLocker lock(&m_docMutex);
    pdf_document *src = pdf_specifics(ctx, m_doc);
    pdf_document *dst = nullptr;
    pdf_graft_map *map = nullptr;
    fz_var(dst);
    fz_var(map);
    fz_try(ctx)
    {
        dst = pdf_create_document(ctx);
        map = pdf_new_graft_map(ctx, dst);
        int at = 0;
        for (int p : pages)
            pdf_graft_mapped_page(ctx, map, at++, src, p);
        pdf_write_options opts = pdf_default_write_options;
        opts.do_compress = 1;
        opts.do_garbage = 1;
        pdf_save_document(ctx, dst, fzPath(target).constData(), &opts);
    }
    fz_always(ctx)
    {
        pdf_drop_graft_map(ctx, map);
        pdf_drop_document(ctx, dst);
    }
    fz_catch(ctx)
    {
        ok = false;
        if (error)
            *error = lastError(ctx);
    }
    return ok;
}

// ---------------------------------------------------------------------------------------- page content

bool PdfDocument::addImageToPage(int page, const QRectF &rect, const QString &imageFile, QString *error)
{
    return editPage(page, "Add image", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        fz_image *img = fz_new_image_from_file(ctx, fzPath(imageFile).constData());
        fz_try(ctx)
        {
            pdf_obj *ref = pdf_add_image(ctx, doc, img);
            pdf_obj *res = ownResources(ctx, doc, pg->obj);
            const QByteArray name = freeName(ctx, doc, res, PDF_NAME(XObject), "ERAIm");
            pdf_dict_puts_drop(ctx, pdf_dict_get(ctx, res, PDF_NAME(XObject)), name.constData(), ref);
            // Unit square (image space, y up) -> display rect -> PDF space: upright on any rotated page.
            const fz_matrix disp = fz_make_matrix(float(rect.width()), 0, 0, float(-rect.height()), float(rect.left()),
                                                  float(rect.bottom()));
            const fz_matrix m = fz_concat(disp, inversePageCtm(ctx, pg));
            appendContent(ctx, doc, pg->obj, "q " + mat(m) + " cm /" + name + " Do Q\n");
        }
        fz_always(ctx)
            fz_drop_image(ctx, img);
        fz_catch(ctx)
            fz_rethrow(ctx);
    }, error);
}

static QByteArray textOps(fz_context *ctx, pdf_page *pg, const QByteArray &fontName, const QPointF &baseline,
                          const QString &text, double size, const QColor &color)
{
    // Text space in display: x right, y up from the baseline; mapped to PDF space.
    const fz_matrix disp = fz_make_matrix(1, 0, 0, -1, float(baseline.x()), float(baseline.y()));
    const fz_matrix tm = fz_concat(disp, inversePageCtm(ctx, pg));
    QByteArray ops = "BT " + num(color.redF()) + ' ' + num(color.greenF()) + ' ' + num(color.blueF()) + " rg /" + fontName
                     + ' ' + num(size) + " Tf " + num(size * 1.2) + " TL " + mat(tm) + " Tm\n";
    const QStringList lines = text.split(QLatin1Char('\n'));
    for (int i = 0; i < lines.size(); ++i)
        ops += (i ? "T* " : "") + QByteArray("<") + latin1Hex(lines[i]) + "> Tj\n";
    ops += "ET\n";
    return ops;
}

static QByteArray addFont(fz_context *ctx, pdf_document *doc, pdf_obj *res, const char *base14)
{
    fz_font *font = fz_new_base14_font(ctx, base14);
    QByteArray name;
    fz_try(ctx)
    {
        pdf_obj *fobj = pdf_add_simple_font(ctx, doc, font, PDF_SIMPLE_ENCODING_LATIN);
        name = freeName(ctx, doc, res, PDF_NAME(Font), "ERAF");
        pdf_dict_puts_drop(ctx, pdf_dict_get(ctx, res, PDF_NAME(Font)), name.constData(), fobj);
    }
    fz_always(ctx)
        fz_drop_font(ctx, font);
    fz_catch(ctx)
        fz_rethrow(ctx);
    return name;
}

bool PdfDocument::addTextToPage(int page, const QPointF &baseline, const QString &text, double size, const QColor &color,
                                bool bold, QString *error)
{
    return editPage(page, "Add text", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        pdf_obj *res = ownResources(ctx, doc, pg->obj);
        const QByteArray fn = addFont(ctx, doc, res, bold ? "Helvetica-Bold" : "Helvetica");
        appendContent(ctx, doc, pg->obj, textOps(ctx, pg, fn, baseline, text, size, color));
    }, error);
}

// Removes page content inside the rectangles (text, line art and image pixels): what remains is the paper.
static void redactRects(fz_context *ctx, pdf_document *doc, pdf_page *pg, const QVector<QRectF> &rects, bool textOnly)
{
    for (const QRectF &r : rects) {
        pdf_annot *a = pdf_create_annot(ctx, pg, PDF_ANNOT_REDACT);
        pdf_set_annot_rect(ctx, a, fz_make_rect(float(r.left()), float(r.top()), float(r.right()), float(r.bottom())));
        pdf_drop_annot(ctx, a);
    }
    pdf_redact_options opts = {};
    opts.black_boxes = 0;
    opts.image_method = textOnly ? PDF_REDACT_IMAGE_NONE : PDF_REDACT_IMAGE_PIXELS;
    opts.line_art = textOnly ? PDF_REDACT_LINE_ART_NONE : PDF_REDACT_LINE_ART_REMOVE_IF_COVERED;
    opts.text = PDF_REDACT_TEXT_REMOVE;
    pdf_redact_page(ctx, doc, pg, &opts);
}

bool PdfDocument::whiteoutArea(int page, const QRectF &rect, QString *error)
{
    return editPage(page, "Delete content", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        redactRects(ctx, doc, pg, { rect }, false);
    }, error);
}

bool PdfDocument::replaceText(int page, const QVector<QRectF> &lineRects, const QString &newText, double size,
                              const QColor &color, QString *error)
{
    if (lineRects.isEmpty() || lineRects.first().isEmpty() || size <= 0) {
        if (error)
            *error = QStringLiteral("no text to replace");
        return false;
    }
    return editPage(page, "Edit text", [&](fz_context *ctx, pdf_document *doc, pdf_page *pg) {
        redactRects(ctx, doc, pg, lineRects, true);
        pdf_obj *res = ownResources(ctx, doc, pg->obj);
        const QByteArray fn = addFont(ctx, doc, res, "Helvetica");
        const QRectF &first = lineRects.first();
        const QPointF baseline(first.left(), first.bottom() - first.height() * 0.2);
        appendContent(ctx, doc, pg->obj, textOps(ctx, pg, fn, baseline, newText, size, color));
    }, error);
}

} // namespace era

namespace era {

// ---------------------------------------------------------------------------------------- recovery

// A snapshot is the original file with the unsaved changes appended as an update - a complete PDF -
// written without marking anything saved, so the document and its undo history are untouched.
bool PdfDocument::saveRecovery(const QString &copyPath, QString *error)
{
    if (!m_isPdf)
        return false;
    fz_context *ctx = tctx();
    bool ok = true;
    const QString tmpPath = copyPath + QStringLiteral(".part");
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        // MuPDF marks the update as saved after writing; it is not saved in the real file, so keep the
        // incremental state as it was or the next Save would leave these changes out.
        const int nis = pdf->num_incremental_sections;
        const int64_t endOfs = pdf->num_xref_sections > 0 ? pdf->xref_sections[0].end_ofs : 0;
        fz_try(ctx)
            pdf_save_snapshot(ctx, pdf, fzPath(tmpPath).constData());
        fz_always(ctx)
        {
            pdf->num_incremental_sections = nis;
            if (pdf->num_xref_sections > 0)
                pdf->xref_sections[0].end_ofs = endOfs;
        }
        fz_catch(ctx)
        {
            ok = false;
            if (error)
                *error = lastError(ctx);
        }
    }
    if (ok) {
        QFile::remove(copyPath);
        ok = QFile::rename(tmpPath, copyPath);
        if (!ok && error)
            *error = QStringLiteral("could not write %1").arg(copyPath);
    }
    QFile::remove(tmpPath);
    return ok;
}

} // namespace era
