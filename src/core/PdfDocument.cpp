#include "PdfDocument.h"
#include "TextIndex.h"

#include <QFileInfo>
#include <QFile>
#include <QMutexLocker>
#include <QDateTime>
#include <QThread>
#include <vector>
#include <string>

namespace era {

namespace {

struct RawOutline {
    std::string title;
    std::string uri;
    int page;
    std::vector<RawOutline> children;
};

void convertOutline(fz_context *ctx, fz_document *doc, fz_outline *node, std::vector<RawOutline> &out)
{
    for (; node; node = node->next) {
        RawOutline r;
        r.title = node->title ? node->title : "";
        r.uri = node->uri ? node->uri : "";
        r.page = fz_page_number_from_location(ctx, doc, node->page);
        if (node->down)
            convertOutline(ctx, doc, node->down, r.children);
        out.push_back(std::move(r));
    }
}

QVector<OutlineItem> toQt(const std::vector<RawOutline> &in)
{
    QVector<OutlineItem> out;
    out.reserve(int(in.size()));
    for (const auto &r : in) {
        OutlineItem o;
        o.title = QString::fromUtf8(r.title.c_str()).simplified();
        o.uri = QString::fromUtf8(r.uri.c_str());
        o.page = r.page;
        o.children = toQt(r.children);
        out.push_back(o);
    }
    return out;
}

void collectText(fz_stext_block *block, PageText &pt)
{
    for (; block; block = block->next) {
        if (block->type == FZ_STEXT_BLOCK_STRUCT) {
            if (block->u.s.down)
                collectText(block->u.s.down->first_block, pt);
            continue;
        }
        if (block->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *line = block->u.t.first_line; line; line = line->next) {
            for (fz_stext_char *ch = line->first_char; ch; ch = ch->next) {
                QPolygonF q;
                q << QPointF(ch->quad.ul.x, ch->quad.ul.y) << QPointF(ch->quad.ur.x, ch->quad.ur.y)
                  << QPointF(ch->quad.lr.x, ch->quad.lr.y) << QPointF(ch->quad.ll.x, ch->quad.ll.y);
                const char32_t cp = char32_t(ch->c);
                if (cp > 0xFFFF) {
                    const QString s = QString::fromUcs4(&cp, 1);
                    for (QChar c : s) {
                        pt.text.append(c);
                        pt.quads.append(q);
                    }
                } else {
                    pt.text.append(QChar(char16_t(cp)));
                    pt.quads.append(q);
                }
            }
            pt.text.append(QLatin1Char('\n'));
            pt.quads.append(QPolygonF());
        }
    }
}

} // namespace

std::shared_ptr<PdfDocument> PdfDocument::open(const QString &path, QString *error, const QString &password)
{
    fz_context *ctx = tctx();
    // Jobs on worker threads may hold the last reference; always destroy on the owning thread.
    std::shared_ptr<PdfDocument> d(new PdfDocument, [](PdfDocument *p) {
        if (QThread::currentThread() == p->thread())
            delete p;
        else
            p->deleteLater();
    });
    d->m_path = path;
    d->m_title = QFileInfo(path).completeBaseName();
    const QByteArray p = fzPath(path);
    const QByteArray pw = password.toUtf8();
    fz_document *doc = nullptr;
    bool needsPw = false;
    bool authOk = true;
    fz_var(doc);
    fz_try(ctx)
    {
        doc = fz_open_document(ctx, p.constData());
        needsPw = fz_needs_password(ctx, doc);
        if (needsPw)
            authOk = fz_authenticate_password(ctx, doc, pw.constData()) != 0;
    }
    fz_catch(ctx)
    {
        if (error)
            *error = lastError(ctx);
        fz_drop_document(ctx, doc);
        return nullptr;
    }
    d->m_doc = doc;
    d->m_needsPassword = needsPw && !authOk;
    if (d->m_needsPassword) {
        if (error)
            *error = QStringLiteral("password");
        return d;
    }
    try {
        d->loadStructure(ctx);
    } catch (const MuError &e) {
        if (error)
            *error = QString::fromStdString(e.what());
        return nullptr;
    }
    return d;
}

PdfDocument::~PdfDocument()
{
    {
        QMutexLocker l(&m_cacheMutex);
        m_dlCache.clear();
        m_stCache.clear();
        m_ctCache.clear();
    }
    if (m_doc)
        fz_drop_document(tctx(), m_doc);
}

void PdfDocument::loadStructure(fz_context *ctx)
{
    QMutexLocker lock(&m_docMutex);
    int n = 0;
    fz_try(ctx)
        n = fz_count_pages(ctx, m_doc);
    fz_catch(ctx)
        throw MuError(lastError(ctx));

    m_isPdf = pdf_specifics(ctx, m_doc) != nullptr;
    m_pageBounds.resize(n);
    m_labels.reserve(n);
    for (int i = 0; i < n; ++i) {
        fz_page *page = nullptr;
        fz_rect b = fz_make_rect(0, 0, 612, 792);
        char label[64] = { 0 };
        fz_var(page);
        fz_try(ctx)
        {
            page = fz_load_page(ctx, m_doc, i);
            b = fz_bound_page(ctx, page);
            fz_page_label(ctx, page, label, sizeof label);
        }
        fz_always(ctx)
            fz_drop_page(ctx, page);
        fz_catch(ctx)
        {
            // Broken page: keep a Letter-size placeholder so the document still opens.
        }
        if (fz_is_empty_rect(b))
            b = fz_make_rect(0, 0, 612, 792);
        m_pageBounds[i] = QRectF(b.x0, b.y0, b.x1 - b.x0, b.y1 - b.y0);
        m_labels << QString::fromUtf8(label);
    }

    std::vector<RawOutline> raw;
    fz_outline *ol = nullptr;
    fz_var(ol);
    fz_try(ctx)
    {
        ol = fz_load_outline(ctx, m_doc);
        convertOutline(ctx, m_doc, ol, raw);
    }
    fz_always(ctx)
        fz_drop_outline(ctx, ol);
    fz_catch(ctx)
    {
        raw.clear();
    }
    m_outline = toQt(raw);

    char buf[512] = { 0 };
    fz_try(ctx)
    {
        if (fz_lookup_metadata(ctx, m_doc, FZ_META_INFO_TITLE, buf, sizeof buf) > 0 && buf[0]) {
            // keep file name as tab title; PDF title is shown in properties.
        }
    }
    fz_catch(ctx) {}
}

QString PdfDocument::pageLabel(int page) const
{
    const QString l = m_labels.value(page);
    return l.isEmpty() ? QString::number(page + 1) : l;
}

QVector<LayerUi> PdfDocument::layers()
{
    QVector<LayerUi> out;
    if (!m_isPdf)
        return out;
    fz_context *ctx = tctx();
    QMutexLocker lock(&m_docMutex);
    pdf_document *pdf = pdf_specifics(ctx, m_doc);
    int n = 0;
    fz_try(ctx)
        n = pdf_count_layer_config_ui(ctx, pdf);
    fz_catch(ctx)
        n = 0;
    for (int i = 0; i < n; ++i) {
        pdf_layer_config_ui info;
        memset(&info, 0, sizeof info);
        bool ok = true;
        fz_try(ctx)
            pdf_layer_config_ui_info(ctx, pdf, i, &info);
        fz_catch(ctx)
            ok = false;
        LayerUi l;
        if (ok) {
            l.text = qs(info.text);
            l.depth = info.depth;
            l.type = int(info.type);
            l.selected = info.selected != 0;
            l.locked = info.locked != 0;
        }
        out.push_back(l);
    }
    return out;
}

void PdfDocument::toggleLayer(int ui)
{
    if (!m_isPdf)
        return;
    fz_context *ctx = tctx();
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        fz_try(ctx)
            pdf_toggle_layer_config_ui(ctx, pdf, ui);
        fz_catch(ctx) {}
    }
    clearCaches();
    ++m_revision;
    emit renderingChanged();
}

void PdfDocument::setAllLayers(bool on)
{
    if (!m_isPdf)
        return;
    fz_context *ctx = tctx();
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        int n = 0;
        fz_try(ctx)
            n = pdf_count_layer_config_ui(ctx, pdf);
        fz_catch(ctx)
            n = 0;
        for (int i = 0; i < n; ++i) {
            fz_try(ctx)
            {
                pdf_layer_config_ui info;
                pdf_layer_config_ui_info(ctx, pdf, i, &info);
                if (info.type == PDF_LAYER_UI_CHECKBOX && !info.locked) {
                    if (on)
                        pdf_select_layer_config_ui(ctx, pdf, i);
                    else
                        pdf_deselect_layer_config_ui(ctx, pdf, i);
                }
            }
            fz_catch(ctx) {}
        }
    }
    clearCaches();
    ++m_revision;
    emit renderingChanged();
}

QVector<Attachment> PdfDocument::attachments()
{
    QVector<Attachment> out;
    if (!m_isPdf)
        return out;
    fz_context *ctx = tctx();
    QMutexLocker lock(&m_docMutex);
    pdf_document *pdf = pdf_specifics(ctx, m_doc);
    pdf_obj *tree = nullptr;
    fz_var(tree);
    fz_try(ctx)
    {
        tree = pdf_load_name_tree(ctx, pdf, PDF_NAME(EmbeddedFiles));
        int n = tree ? pdf_dict_len(ctx, tree) : 0;
        for (int i = 0; i < n; ++i) {
            pdf_obj *fs = pdf_dict_get_val(ctx, tree, i);
            if (!pdf_is_embedded_file(ctx, fs))
                continue;
            pdf_filespec_params params;
            pdf_get_filespec_params(ctx, fs, &params);
            Attachment a;
            a.name = qs(params.filename);
            if (a.name.isEmpty())
                a.name = qs(pdf_to_text_string(ctx, pdf_dict_get_key(ctx, tree, i)));
            a.size = params.size;
            a.objNum = pdf_to_num(ctx, fs);
            out.push_back(a);
        }
    }
    fz_always(ctx)
        pdf_drop_obj(ctx, tree);
    fz_catch(ctx) {}
    return out;
}

bool PdfDocument::saveAttachment(int index, const QString &target, QString *error)
{
    const QVector<Attachment> list = attachments();
    if (index < 0 || index >= list.size())
        return false;
    fz_context *ctx = tctx();
    QByteArray data;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        fz_buffer *buf = nullptr;
        pdf_obj *fs = nullptr;
        fz_var(buf);
        fz_var(fs);
        bool ok = true;
        fz_try(ctx)
        {
            fs = pdf_load_object(ctx, pdf, list[index].objNum);
            buf = pdf_load_embedded_file_contents(ctx, fs);
        }
        fz_catch(ctx)
        {
            ok = false;
            if (error)
                *error = lastError(ctx);
        }
        if (ok && buf) {
            unsigned char *d = nullptr;
            size_t len = fz_buffer_storage(ctx, buf, &d);
            data = QByteArray(reinterpret_cast<const char *>(d), int(len));
        }
        fz_drop_buffer(ctx, buf);
        pdf_drop_obj(ctx, fs);
        if (!ok)
            return false;
    }
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    f.write(data);
    return true;
}

QStringList PdfDocument::metadata()
{
    QStringList out;
    fz_context *ctx = tctx();
    QMutexLocker lock(&m_docMutex);
    static const struct { const char *key; const char *label; } keys[] = {
        { FZ_META_FORMAT, "Format" }, { FZ_META_ENCRYPTION, "Encryption" },
        { FZ_META_INFO_TITLE, "Title" }, { FZ_META_INFO_AUTHOR, "Author" },
        { FZ_META_INFO_SUBJECT, "Subject" }, { FZ_META_INFO_KEYWORDS, "Keywords" },
        { FZ_META_INFO_CREATOR, "Creator" }, { FZ_META_INFO_PRODUCER, "Producer" },
        { FZ_META_INFO_CREATIONDATE, "Created" }, { FZ_META_INFO_MODIFICATIONDATE, "Modified" },
    };
    for (const auto &k : keys) {
        char buf[1024] = { 0 };
        int r = -1;
        fz_try(ctx)
            r = fz_lookup_metadata(ctx, m_doc, k.key, buf, sizeof buf);
        fz_catch(ctx)
            r = -1;
        if (r > 0 && buf[0])
            out << QStringLiteral("%1: %2").arg(QLatin1String(k.label), QString::fromUtf8(buf));
    }
    return out;
}

DisplayListPtr PdfDocument::displayList(fz_context *ctx, int page)
{
    if (page < 0 || page >= pageCount())
        return {};
    const int rev = m_revision.load();
    {
        QMutexLocker l(&m_cacheMutex);
        for (auto it = m_dlCache.begin(); it != m_dlCache.end(); ++it) {
            if (it->page == page && it->rev == rev) {
                m_dlCache.splice(m_dlCache.begin(), m_dlCache, it);
                return m_dlCache.front().list;
            }
        }
    }
    fz_display_list *dl = nullptr;
    {
        QMutexLocker lock(&m_docMutex);
        // Another thread may have built it while we waited.
        {
            QMutexLocker l(&m_cacheMutex);
            for (auto &e : m_dlCache)
                if (e.page == page && e.rev == rev)
                    return e.list;
        }
        fz_page *pg = nullptr;
        fz_var(pg);
        fz_var(dl);
        fz_try(ctx)
        {
            pg = fz_load_page(ctx, m_doc, page);
            dl = fz_new_display_list_from_page(ctx, pg);
        }
        fz_always(ctx)
            fz_drop_page(ctx, pg);
        fz_catch(ctx)
        {
            fz_drop_display_list(ctx, dl);
            dl = nullptr;
        }
    }
    if (!dl)
        return {};
    DisplayListPtr ptr(dl, [](fz_display_list *d) { fz_drop_display_list(tctx(), d); });
    QMutexLocker l(&m_cacheMutex);
    m_dlCache.push_front({ page, rev, ptr });
    while (int(m_dlCache.size()) > kMaxDisplayLists)
        m_dlCache.pop_back();
    return ptr;
}

StextPtr PdfDocument::stext(fz_context *ctx, int page)
{
    const int rev = m_revision.load();
    {
        QMutexLocker l(&m_cacheMutex);
        for (auto it = m_stCache.begin(); it != m_stCache.end(); ++it) {
            if (it->page == page && it->rev == rev) {
                m_stCache.splice(m_stCache.begin(), m_stCache, it);
                return m_stCache.front().st;
            }
        }
    }
    DisplayListPtr dl = displayList(ctx, page);
    if (!dl)
        return {};
    fz_stext_page *st = nullptr;
    fz_stext_options opts = stextOptions();
    fz_var(st);
    fz_try(ctx)
        st = fz_new_stext_page_from_display_list(ctx, dl.get(), &opts);
    fz_catch(ctx)
        st = nullptr;
    if (!st)
        return {};
    StextPtr ptr(st, [](fz_stext_page *s) { fz_drop_stext_page(tctx(), s); });
    QMutexLocker l(&m_cacheMutex);
    m_stCache.push_front({ page, rev, ptr });
    while (int(m_stCache.size()) > kMaxStext)
        m_stCache.pop_back();
    return ptr;
}

PageText PdfDocument::pageText(fz_context *ctx, int page)
{
    PageText pt;
    StextPtr st = stext(ctx, page);
    if (!st)
        return pt;
    collectText(st->first_block, pt);
    return pt;
}

PageText PdfDocument::contentText(fz_context *ctx, int page)
{
    {
        QMutexLocker l(&m_cacheMutex);
        for (auto it = m_ctCache.begin(); it != m_ctCache.end(); ++it)
            if (it->page == page) {
                m_ctCache.splice(m_ctCache.begin(), m_ctCache, it);
                return *m_ctCache.front().text;
            }
    }
    auto pt = std::make_shared<PageText>();
    {
        QMutexLocker lock(&m_docMutex);
        fz_page *pg = nullptr;
        fz_var(pg);
        fz_try(ctx)
            pg = fz_load_page(ctx, m_doc, page);
        fz_catch(ctx)
            pg = nullptr;
        if (pg) {
            extractPageContentText(ctx, pg, &pt->text, &pt->quads);
            fz_drop_page(ctx, pg);
        }
    }
    QMutexLocker l(&m_cacheMutex);
    m_ctCache.push_front({ page, pt });
    while (m_ctCache.size() > 32)
        m_ctCache.pop_back();
    return *pt;
}

QVector<AnnotText> PdfDocument::annotTexts(fz_context *ctx, int page)
{
    QVector<AnnotText> out;
    if (!m_isPdf)
        return out;
    struct Raw { std::string text, author, subtype; fz_rect r; };
    std::vector<Raw> raw;
    {
        QMutexLocker lock(&m_docMutex);
        pdf_document *pdf = pdf_specifics(ctx, m_doc);
        pdf_page *pg = nullptr;
        fz_var(pg);
        fz_try(ctx)
        {
            pg = pdf_load_page(ctx, pdf, page);
            for (pdf_annot *a = pdf_first_annot(ctx, pg); a; a = pdf_next_annot(ctx, a)) {
                pdf_obj *obj = pdf_annot_obj(ctx, a);
                const char *contents = pdf_dict_get_text_string(ctx, obj, PDF_NAME(Contents));
                if (!contents || !contents[0])
                    continue;
                Raw r;
                r.text = contents;
                r.author = pdf_dict_get_text_string(ctx, obj, PDF_NAME(T));
                r.subtype = pdf_to_name(ctx, pdf_dict_get(ctx, obj, PDF_NAME(Subtype)));
                r.r = pdf_bound_annot(ctx, a);
                raw.push_back(std::move(r));
            }
        }
        fz_always(ctx)
            fz_drop_page(ctx, reinterpret_cast<fz_page *>(pg));
        fz_catch(ctx) {}
    }
    out.reserve(int(raw.size()));
    for (const auto &r : raw) {
        AnnotText t;
        t.text = QString::fromUtf8(r.text.c_str());
        t.author = QString::fromUtf8(r.author.c_str());
        t.subtype = QString::fromUtf8(r.subtype.c_str());
        t.rect = QRectF(r.r.x0, r.r.y0, r.r.x1 - r.r.x0, r.r.y1 - r.r.y0);
        out.push_back(t);
    }
    return out;
}

bool PdfDocument::pageHasText(fz_context *ctx, int page)
{
    // Parse the page directly (no display list) to keep the render cache untouched.
    int count = 0;
    {
        QMutexLocker lock(&m_docMutex);
        fz_page *pg = nullptr;
        fz_stext_page *st = nullptr;
        fz_var(pg);
        fz_var(st);
        fz_try(ctx)
        {
            pg = fz_load_page(ctx, m_doc, page);
            fz_stext_options opts;
            memset(&opts, 0, sizeof opts);
            st = fz_new_stext_page_from_page(ctx, pg, &opts);
            for (fz_stext_block *b = st->first_block; b && count < 20; b = b->next) {
                if (b->type != FZ_STEXT_BLOCK_TEXT)
                    continue;
                for (fz_stext_line *l = b->u.t.first_line; l; l = l->next)
                    for (fz_stext_char *c = l->first_char; c; c = c->next)
                        if (c->c > 32)
                            ++count;
            }
        }
        fz_always(ctx)
        {
            fz_drop_stext_page(ctx, st);
            fz_drop_page(ctx, pg);
        }
        fz_catch(ctx) {}
    }
    return count >= 20;
}

fz_matrix PdfDocument::deviceMatrix(const QRectF &pageBounds, double zoom, int rotation)
{
    fz_matrix ctm = fz_translate(float(-pageBounds.x()), float(-pageBounds.y()));
    ctm = fz_concat(ctm, fz_scale(float(zoom), float(zoom)));
    ctm = fz_concat(ctm, fz_rotate(float(rotation)));
    fz_rect b = fz_make_rect(float(pageBounds.left()), float(pageBounds.top()),
                             float(pageBounds.right()), float(pageBounds.bottom()));
    b = fz_transform_rect(b, ctm);
    return fz_concat(ctm, fz_translate(-b.x0, -b.y0));
}

QImage PdfDocument::renderArea(fz_context *ctx, fz_display_list *list, const QRectF &pageBounds, double zoom,
                               int rotation, const QRect &r, fz_cookie *cookie)
{
    if (!list || r.isEmpty())
        return QImage();
    QImage img(r.size(), QImage::Format_ARGB32_Premultiplied);
    if (img.isNull())
        return QImage();
    const fz_matrix ctm = deviceMatrix(pageBounds, zoom, rotation);
    fz_irect ib = fz_make_irect(r.x(), r.y(), r.x() + r.width(), r.y() + r.height());
    fz_pixmap *pix = nullptr;
    fz_device *dev = nullptr;
    bool ok = true;
    fz_var(pix);
    fz_var(dev);
    fz_try(ctx)
    {
        // BGRA premultiplied == QImage::Format_ARGB32_Premultiplied on little-endian.
        pix = fz_new_pixmap_with_bbox_and_data(ctx, fz_device_bgr(ctx), ib, nullptr, 1, img.bits());
        fz_clear_pixmap_with_value(ctx, pix, 255);
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        fz_run_display_list(ctx, list, dev, ctm, fz_rect_from_irect(ib), cookie);
        fz_close_device(ctx, dev);
    }
    fz_always(ctx)
    {
        fz_drop_device(ctx, dev);
        fz_drop_pixmap(ctx, pix);
    }
    fz_catch(ctx)
        ok = false;
    if (!ok || (cookie && cookie->abort))
        return QImage();
    return img;
}

void PdfDocument::clearCaches()
{
    QMutexLocker l(&m_cacheMutex);
    m_dlCache.clear();
    m_stCache.clear();
}

} // namespace era
