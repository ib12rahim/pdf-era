#include "TextIndex.h"
#include "PdfDocument.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSet>
#include <cmath>
#include <algorithm>
#include <list>
#include <string>
#include <vector>

namespace era {

namespace {
QMutex g_memMutex;
std::list<IndexedFilePtr> g_mem; // LRU, front = newest
constexpr int kMemFiles = 24;
QString g_cacheDir;
constexpr quint32 kMagic = 0x45524149; // "ERAI"
constexpr quint32 kVersion = 4;

QString cacheFileFor(const QString &path)
{
    const QByteArray h = QCryptographicHash::hash(QFileInfo(path).absoluteFilePath().toLower().toUtf8(),
                                                  QCryptographicHash::Sha1).toHex();
    return TextIndex::cacheDir() + QLatin1Char('/') + QString::fromLatin1(h) + QStringLiteral(".idx");
}

bool loadDisk(const QString &path, qint64 size, qint64 mtime, IndexedFile *out)
{
    QFile f(cacheFileFor(path));
    if (!f.open(QIODevice::ReadOnly))
        return false;
    QDataStream in(&f);
    in.setVersion(QDataStream::Qt_6_0);
    quint32 magic, ver;
    qint64 sz, mt;
    in >> magic >> ver >> sz >> mt;
    if (magic != kMagic || ver != kVersion || sz != size || mt != mtime)
        return false;
    QByteArray payload;
    in >> payload;
    payload = qUncompress(payload);
    if (payload.isEmpty())
        return false;
    QDataStream p(payload);
    p.setVersion(QDataStream::Qt_6_0);
    qint32 pages;
    p >> pages;
    if (pages < 0 || pages > 1000000)
        return false;
    out->pages.resize(pages);
    for (auto &pg : out->pages) {
        qint32 na;
        p >> pg.text >> na;
        if (na < 0 || na > 10000000)
            return false;
        pg.annots.resize(na);
        for (auto &a : pg.annots)
            p >> a.text >> a.subtype >> a.author >> a.rect;
        qint32 nt;
        p >> nt;
        if (nt < 0 || nt > 10000000)
            return false;
        pg.tags.resize(nt);
        for (auto &a : pg.tags)
            p >> a.text >> a.subtype >> a.author >> a.rect;
    }
    qint32 nb;
    p >> nb;
    if (nb < 0 || nb > 10000000)
        return false;
    out->bookmarks.resize(nb);
    for (auto &b : out->bookmarks)
        p >> b.first >> b.second;
    p >> out->docInfo;
    if (p.status() != QDataStream::Ok)
        return false;
    out->size = size;
    out->mtime = mtime;
    out->ok = true;
    return true;
}

void saveDisk(const IndexedFile &f)
{
    QDir().mkpath(TextIndex::cacheDir());
    QByteArray payload;
    {
        QDataStream p(&payload, QIODevice::WriteOnly);
        p.setVersion(QDataStream::Qt_6_0);
        p << qint32(f.pages.size());
        for (const auto &pg : f.pages) {
            p << pg.text << qint32(pg.annots.size());
            for (const auto &a : pg.annots)
                p << a.text << a.subtype << a.author << a.rect;
            p << qint32(pg.tags.size());
            for (const auto &a : pg.tags)
                p << a.text << a.subtype << a.author << a.rect;
        }
        p << qint32(f.bookmarks.size());
        for (const auto &b : f.bookmarks)
            p << b.first << b.second;
        p << f.docInfo;
    }
    QSaveFile out(cacheFileFor(f.path));
    if (!out.open(QIODevice::WriteOnly))
        return;
    QDataStream s(&out);
    s.setVersion(QDataStream::Qt_6_0);
    s << kMagic << kVersion << f.size << f.mtime << qCompress(payload, 6);
    out.commit();
}

void flattenStext(fz_stext_block *block, QString &text, QVector<QPolygonF> *quads, QVector<TextItem> *lines)
{
    for (; block; block = block->next) {
        if (block->type == FZ_STEXT_BLOCK_STRUCT) {
            if (block->u.s.down)
                flattenStext(block->u.s.down->first_block, text, quads, lines);
            continue;
        }
        if (block->type != FZ_STEXT_BLOCK_TEXT)
            continue;
        for (fz_stext_line *line = block->u.t.first_line; line; line = line->next) {
            const int lineStart = text.size();
            for (fz_stext_char *ch = line->first_char; ch; ch = ch->next) {
                const char32_t cp = char32_t(ch->c);
                QPolygonF q;
                if (quads)
                    q << QPointF(ch->quad.ul.x, ch->quad.ul.y) << QPointF(ch->quad.ur.x, ch->quad.ur.y)
                      << QPointF(ch->quad.lr.x, ch->quad.lr.y) << QPointF(ch->quad.ll.x, ch->quad.ll.y);
                if (cp > 0xFFFF) {
                    const QString s = QString::fromUcs4(&cp, 1);
                    for (QChar c : s) {
                        text.append(c);
                        if (quads)
                            quads->append(q);
                    }
                } else {
                    text.append(QChar(char16_t(cp)));
                    if (quads)
                        quads->append(q);
                }
            }
            if (lines) {
                const QString t = text.mid(lineStart).trimmed();
                if (!t.isEmpty() && t.size() <= 12)
                    lines->append({ t, QRectF(QPointF(line->bbox.x0, line->bbox.y0), QPointF(line->bbox.x1, line->bbox.y1)) });
            }
            text.append(QLatin1Char('\n'));
            if (quads)
                quads->append(QPolygonF());
        }
    }
}

void collectBookmarks(fz_context *ctx, fz_document *doc, fz_outline *o, std::vector<std::pair<std::string, int>> &out)
{
    for (; o; o = o->next) {
        out.emplace_back(o->title ? o->title : "", fz_page_number_from_location(ctx, doc, o->page));
        if (o->down)
            collectBookmarks(ctx, doc, o->down, out);
    }
}

} // namespace

QVector<IndexedAnnot> assembleStackedTags(const QVector<TextItem> &items, const QString &source)
{
    static const QRegularExpression letters(QStringLiteral("^[A-Z]{1,5}$"));
    static const QRegularExpression loop(QStringLiteral("^\\d{1,6}[A-Z]{0,2}$"));
    static const QRegularExpression area(QStringLiteral("^\\d{1,5}[A-Z]?$"));
    QVector<IndexedAnnot> out;
    auto centred = [](const QRectF &a, const QRectF &b) {
        return std::abs(a.center().x() - b.center().x()) < 0.6 * std::max(a.width(), b.width());
    };
    auto stacked = [&](const QRectF &top, const QRectF &bottom) {
        const double h = std::max(top.height(), bottom.height());
        const double gap = bottom.top() - top.bottom();
        return gap > -0.45 * h && gap < 1.2 * h && centred(top, bottom)
               && std::max(top.height(), bottom.height()) < 2.0 * std::min(top.height(), bottom.height()) + 0.5;
    };
    QSet<int> used;
    for (int i = 0; i < items.size(); ++i) {
        const TextItem &f = items[i];
        if (!letters.match(f.text).hasMatch())
            continue;
        int below = -1, above = -1;
        double bestBelow = 1e9, bestAbove = 1e9;
        for (int k = 0; k < items.size(); ++k) {
            if (k == i)
                continue;
            const TextItem &o = items[k];
            if (o.rect.top() > f.rect.center().y() && loop.match(o.text).hasMatch() && stacked(f.rect, o.rect)) {
                const double d = o.rect.top() - f.rect.bottom();
                if (d < bestBelow) {
                    bestBelow = d;
                    below = k;
                }
            } else if (o.rect.bottom() < f.rect.center().y() && area.match(o.text).hasMatch() && stacked(o.rect, f.rect)) {
                const double d = f.rect.top() - o.rect.bottom();
                if (d < bestAbove) {
                    bestAbove = d;
                    above = k;
                }
            }
        }
        if (below < 0 || used.contains(i))
            continue;
        used.insert(i);
        IndexedAnnot t;
        QRectF r = f.rect.united(items[below].rect);
        QString s = f.text + QLatin1Char(' ') + items[below].text;
        if (above >= 0) {
            r = r.united(items[above].rect);
            s = items[above].text + QLatin1Char(' ') + s;
        }
        t.text = s;
        t.rect = r;
        t.subtype = QStringLiteral("Instrument tag");
        t.author = source;
        out.push_back(t);
    }
    return out;
}

fz_stext_options stextOptions()
{
    fz_stext_options o;
    memset(&o, 0, sizeof o);
    o.flags = FZ_STEXT_MEDIABOX_CLIP;
    return o;
}

bool extractPageContentText(fz_context *ctx, fz_page *page, QString *text, QVector<QPolygonF> *quads,
                            QVector<TextItem> *lines)
{
    fz_stext_page *st = nullptr;
    fz_device *dev = nullptr;
    bool ok = true;
    fz_var(st);
    fz_var(dev);
    fz_try(ctx)
    {
        fz_stext_options opts = stextOptions();
        st = fz_new_stext_page(ctx, fz_bound_page(ctx, page));
        dev = fz_new_stext_device(ctx, st, &opts);
        fz_run_page_contents(ctx, page, dev, fz_identity, nullptr);
        fz_close_device(ctx, dev);
    }
    fz_always(ctx)
        fz_drop_device(ctx, dev);
    fz_catch(ctx)
        ok = false;
    if (ok && st)
        flattenStext(st->first_block, *text, quads, lines);
    fz_drop_stext_page(ctx, st);
    return ok;
}

QString TextIndex::cacheDir()
{
    if (g_cacheDir.isEmpty())
        g_cacheDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/index");
    return g_cacheDir;
}

void TextIndex::setCacheDir(const QString &dir) { g_cacheDir = dir; }

void TextIndex::invalidate(const QString &path)
{
    const QString abs = QFileInfo(path).absoluteFilePath();
    QMutexLocker l(&g_memMutex);
    g_mem.remove_if([&](const IndexedFilePtr &p) { return p->path.compare(abs, Qt::CaseInsensitive) == 0; });
    QFile::remove(cacheFileFor(abs));
}

IndexedFilePtr TextIndex::get(const QString &pathIn, const std::atomic<bool> *cancel,
                              const std::function<void(int, int)> &progress)
{
    const QFileInfo fi(pathIn);
    const QString path = fi.absoluteFilePath();
    const qint64 size = fi.size();
    const qint64 mtime = fi.lastModified().toMSecsSinceEpoch();
    {
        QMutexLocker l(&g_memMutex);
        for (auto it = g_mem.begin(); it != g_mem.end(); ++it) {
            if ((*it)->path.compare(path, Qt::CaseInsensitive) == 0) {
                if ((*it)->size == size && (*it)->mtime == mtime) {
                    g_mem.splice(g_mem.begin(), g_mem, it);
                    return g_mem.front();
                }
                g_mem.erase(it);
                break;
            }
        }
    }
    auto f = std::make_shared<IndexedFile>();
    f->path = path;
    if (!loadDisk(path, size, mtime, f.get())) {
        f->pages.clear();
        f->bookmarks.clear();
        f->docInfo.clear();
        f->size = size;
        f->mtime = mtime;
        fz_context *ctx = tctx();
        const QByteArray p = fzPath(path);
        fz_document *doc = nullptr;
        int n = 0;
        fz_var(doc);
        fz_try(ctx)
        {
            doc = fz_open_document(ctx, p.constData());
            if (fz_needs_password(ctx, doc) && !fz_authenticate_password(ctx, doc, ""))
                fz_throw(ctx, FZ_ERROR_GENERIC, "password protected");
            n = fz_count_pages(ctx, doc);
        }
        fz_catch(ctx)
        {
            f->error = lastError(ctx);
            fz_drop_document(ctx, doc);
            return f;
        }
        pdf_document *pdf = pdf_specifics(ctx, doc);
        f->pages.resize(n);
        for (int i = 0; i < n; ++i) {
            if (cancel && cancel->load()) {
                fz_drop_document(ctx, doc);
                f->error = QStringLiteral("cancelled");
                return f;
            }
            fz_page *page = nullptr;
            fz_var(page);
            fz_try(ctx)
                page = fz_load_page(ctx, doc, i);
            fz_catch(ctx)
                page = nullptr;
            if (page) {
                QVector<TextItem> lines;
                extractPageContentText(ctx, page, &f->pages[i].text, nullptr, &lines);
                f->pages[i].tags = assembleStackedTags(lines, QStringLiteral("text"));
                // Stacks the page text already reads in order (PDF ERA's own OCR writes bubbles that way)
                // are found by the page-text search; keep only the others, so a tag is not listed twice.
                {
                    const QString &pt = f->pages[i].text;
                    auto &tg = f->pages[i].tags;
                    tg.erase(std::remove_if(tg.begin(), tg.end(), [&](const IndexedAnnot &t) {
                                 const QStringList parts = t.text.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                                 QStringList esc;
                                 for (const QString &x : parts)
                                     esc << QRegularExpression::escape(x);
                                 const QRegularExpression re(QStringLiteral("(?<![A-Za-z0-9])") + esc.join(QStringLiteral("\\s+"))
                                                             + QStringLiteral("(?![A-Za-z0-9])"));
                                 return re.match(pt).hasMatch();
                             }), tg.end());
                }
                if (pdf) {
                    struct Raw { std::string t, s, a; fz_rect r; };
                    std::vector<Raw> raw;
                    fz_try(ctx)
                    {
                        pdf_page *pp = reinterpret_cast<pdf_page *>(page);
                        for (pdf_annot *a = pdf_first_annot(ctx, pp); a; a = pdf_next_annot(ctx, a)) {
                            pdf_obj *obj = pdf_annot_obj(ctx, a);
                            const char *c = pdf_dict_get_text_string(ctx, obj, PDF_NAME(Contents));
                            if (!c || !c[0])
                                continue;
                            Raw r;
                            r.t = c;
                            r.s = pdf_to_name(ctx, pdf_dict_get(ctx, obj, PDF_NAME(Subtype)));
                            r.a = pdf_dict_get_text_string(ctx, obj, PDF_NAME(T));
                            r.r = pdf_bound_annot(ctx, a);
                            raw.push_back(std::move(r));
                        }
                    }
                    fz_catch(ctx) {}
                    auto &annots = f->pages[i].annots;
                    annots.reserve(int(raw.size()));
                    QVector<TextItem> shx;
                    for (const auto &r : raw) {
                        annots.push_back({ QString::fromUtf8(r.t.c_str()), QString::fromUtf8(r.s.c_str()),
                                           QString::fromUtf8(r.a.c_str()),
                                           QRectF(r.r.x0, r.r.y0, r.r.x1 - r.r.x0, r.r.y1 - r.r.y0) });
                        if (annots.last().text.size() <= 12)
                            shx.append({ annots.last().text.trimmed(), annots.last().rect });
                    }
                    // AutoCAD SHX text keeps each bubble line as its own comment: assemble those too.
                    f->pages[i].tags += assembleStackedTags(shx, QStringLiteral("comments"));
                }
                fz_drop_page(ctx, page);
            }
            if (progress)
                progress(i + 1, n);
        }
        std::vector<std::pair<std::string, int>> bm;
        fz_outline *ol = nullptr;
        fz_var(ol);
        fz_try(ctx)
        {
            ol = fz_load_outline(ctx, doc);
            collectBookmarks(ctx, doc, ol, bm);
        }
        fz_always(ctx)
            fz_drop_outline(ctx, ol);
        fz_catch(ctx) {}
        for (const auto &b : bm)
            f->bookmarks.push_back({ QString::fromUtf8(b.first.c_str()), b.second });
        static const char *keys[] = { FZ_META_INFO_TITLE, FZ_META_INFO_AUTHOR, FZ_META_INFO_SUBJECT,
                                      FZ_META_INFO_KEYWORDS, FZ_META_INFO_CREATOR, FZ_META_INFO_PRODUCER };
        for (const char *k : keys) {
            char buf[1024] = { 0 };
            int r = -1;
            fz_try(ctx)
                r = fz_lookup_metadata(ctx, doc, k, buf, sizeof buf);
            fz_catch(ctx)
                r = -1;
            if (r > 0 && buf[0])
                f->docInfo << QString::fromUtf8(buf);
        }
        fz_drop_document(ctx, doc);
        f->ok = true;
        saveDisk(*f);
    }
    QMutexLocker l(&g_memMutex);
    g_mem.push_front(f);
    while (int(g_mem.size()) > kMemFiles)
        g_mem.pop_back();
    return f;
}

// ---------------------------------------------------------------------------
// Matching

QString stripDiacritics(const QString &s, QVector<int> *map)
{
    QString out;
    out.reserve(s.size());
    if (map) {
        map->clear();
        map->reserve(s.size());
    }
    for (int i = 0; i < s.size(); ++i) {
        const QChar c = s.at(i);
        const QChar::Category cat = c.category();
        // Skip combining marks (Latin accents, Arabic harakat) and the Arabic tatweel.
        if (cat == QChar::Mark_NonSpacing || cat == QChar::Mark_SpacingCombining || cat == QChar::Mark_Enclosing
            || c.unicode() == 0x0640)
            continue;
        QChar base = c;
        switch (c.unicode()) { // dash and quote look-alikes match what people type
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212:
        case 0xFE58: case 0xFE63: case 0xFF0D:
            base = QLatin1Char('-');
            break;
        case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033: case 0x2036: case 0xFF02:
            base = QLatin1Char('"');
            break;
        case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0xFF07:
            base = QLatin1Char('\'');
            break;
        default:
            break;
        }
        if (base == c && c.decompositionTag() == QChar::Canonical) {
            const QString d = c.decomposition();
            if (!d.isEmpty())
                base = d.at(0);
        }
        out.append(base);
        if (map)
            map->append(i);
    }
    return out;
}

static bool isTagSeparator(QChar c)
{
    return c.isSpace() || c == QLatin1Char('-') || c == QLatin1Char('_') || c == QLatin1Char('/')
           || c == QLatin1Char('"') || c == QLatin1Char('\'');
}

// Short queries made of letters, digits and separators with at least one digit, e.g. PIT-601, 200 TIT 406.
static bool looksLikeTagQuery(const QString &t)
{
    static const QRegularExpression re(QStringLiteral("^[A-Za-z0-9\"']+([\\s\\-_/\"']+[A-Za-z0-9\"']+)*$"));
    bool digit = false;
    for (QChar c : t)
        digit |= c.isDigit();
    return digit && t.size() <= 40 && re.match(t.trimmed()).hasMatch();
}

Matcher::Matcher(const SearchOptions &o)
    : m_opts(o)
{
    QString pat;
    QString text = o.ignoreDiacritics ? stripDiacritics(o.text, nullptr) : o.text;
    if (o.regex) {
        pat = text;
    } else if (o.wildcard && (text.contains(QLatin1Char('*')) || text.contains(QLatin1Char('?')))) {
        for (QChar c : text) {
            if (c == QLatin1Char('*'))
                pat += QStringLiteral("[^\\s]*");
            else if (c == QLatin1Char('?'))
                pat += QStringLiteral("[^\\s]");
            else if (isTagSeparator(c))
                pat += QStringLiteral("[\\s\\-_/\"']*");
            else
                pat += QRegularExpression::escape(QString(c));
        }
        // '*' and '?' never cross white space, so a wildcard stays inside one tag.
    } else if (looksLikeTagQuery(text)) {
        // Tag queries ignore how the parts are joined: PIT-601, PIT 601 and PIT601 all match.
        // Also split where letters meet digits, so PIT601 finds a bubble printed as PIT over 601.
        QString spaced;
        for (int i = 0; i < text.size(); ++i) {
            if (i > 0 && ((text[i].isDigit() && text[i - 1].isLetter()) || (text[i].isLetter() && text[i - 1].isDigit())))
                spaced += QLatin1Char(' ');
            spaced += text[i];
        }
        // Inch and foot marks are optional too: 40-P-240043 finds 40"-P-240043.
        const QStringList parts = spaced.split(QRegularExpression(QStringLiteral("[\\s\\-_/\"']+")), Qt::SkipEmptyParts);
        QStringList esc;
        for (const QString &p : parts)
            esc << QRegularExpression::escape(p);
        pat = esc.join(QStringLiteral("[\\s\\-_/\"']*"));
    } else {
        // Literal; collapse runs of whitespace so a query matches across line-wrapped OCR spacing.
        const QStringList parts = text.simplified().split(QLatin1Char(' '), Qt::SkipEmptyParts);
        QStringList esc;
        for (const QString &p : parts)
            esc << QRegularExpression::escape(p);
        pat = esc.join(QStringLiteral("\\s+"));
    }
    if (o.wholeWords && !o.regex)
        pat = QStringLiteral("(?<!\\w)(?:") + pat + QStringLiteral(")(?!\\w)");
    QRegularExpression::PatternOptions po = QRegularExpression::UseUnicodePropertiesOption;
    if (!o.caseSensitive)
        po |= QRegularExpression::CaseInsensitiveOption;
    m_re = QRegularExpression(pat, po);
    m_re.optimize();
}

QVector<MatchSpan> Matcher::find(const QString &hay) const
{
    QVector<MatchSpan> out;
    if (!isValid() || hay.isEmpty())
        return out;
    QVector<int> map;
    const QString h = m_opts.ignoreDiacritics ? stripDiacritics(hay, &map) : hay;
    auto it = m_re.globalMatch(h);
    while (it.hasNext()) {
        const QRegularExpressionMatch m = it.next();
        if (m.capturedLength() == 0)
            continue;
        int s = m.capturedStart();
        int e = m.capturedEnd();
        if (!map.isEmpty()) {
            const int os = map.value(s, hay.size());
            const int oe = e < map.size() ? map.value(e) : hay.size();
            s = os;
            e = oe;
        }
        out.push_back({ s, e - s });
        if (out.size() > 200000)
            break;
    }
    return out;
}

QVector<SearchHit> searchIndexed(const IndexedFile &f, const Matcher &m, int maxHits)
{
    QVector<SearchHit> hits;
    const SearchOptions &o = m.options();
    for (int p = 0; p < f.pages.size() && hits.size() < maxHits; ++p) {
        const IndexedPage &pg = f.pages[p];
        if (o.pageText) {
            const QVector<MatchSpan> spans = m.find(pg.text);
            int nth = 0;
            for (const MatchSpan &s : spans) {
                int ls = pg.text.lastIndexOf(QLatin1Char('\n'), s.start - 1) + 1;
                int le = pg.text.indexOf(QLatin1Char('\n'), s.start + s.length);
                if (le < 0)
                    le = pg.text.size();
                // Keep context short.
                if (s.start - ls > 60)
                    ls = s.start - 60;
                if (le - (s.start + s.length) > 80)
                    le = s.start + s.length + 80;
                SearchHit h;
                h.path = f.path;
                h.page = p;
                h.source = SearchHit::PageText;
                h.context = pg.text.mid(ls, le - ls);
                h.context.replace(QLatin1Char('\n'), QLatin1Char(' '));
                h.ctxStart = s.start - ls;
                h.ctxLength = s.length;
                h.nth = nth++;
                hits.push_back(h);
            }
        }
        if (o.comments) {
            for (const IndexedAnnot &a : pg.annots) {
                const QVector<MatchSpan> spans = m.find(a.text);
                if (spans.isEmpty())
                    continue;
                SearchHit h;
                h.path = f.path;
                h.page = p;
                h.source = SearchHit::Comment;
                h.context = a.text.left(160);
                h.context.replace(QLatin1Char('\n'), QLatin1Char(' '));
                h.ctxStart = spans.first().start < 160 ? spans.first().start : 0;
                h.ctxLength = qMin(spans.first().length, 160 - h.ctxStart);
                h.rect = a.rect;
                h.detail = a.subtype + (a.author.isEmpty() ? QString() : QStringLiteral(" - ") + a.author);
                hits.push_back(h);
            }
        }
    }
    // Instrument bubble tags (stacked lines joined), searched with page text or comments.
    for (int p = 0; p < f.pages.size() && hits.size() < maxHits; ++p) {
        for (const IndexedAnnot &t : f.pages[p].tags) {
            if (t.author == QLatin1String("text") ? !o.pageText : !o.comments)
                continue;
            const QVector<MatchSpan> spans = m.find(t.text);
            if (spans.isEmpty())
                continue;
            SearchHit h;
            h.path = f.path;
            h.page = p;
            h.source = SearchHit::Tag;
            h.context = t.text;
            h.ctxStart = spans.first().start;
            h.ctxLength = spans.first().length;
            h.rect = t.rect;
            h.detail = QStringLiteral("Instrument tag (from %1)").arg(t.author);
            hits.push_back(h);
        }
    }
    if (o.bookmarks) {
        for (const auto &b : f.bookmarks) {
            const QVector<MatchSpan> spans = m.find(b.first);
            if (spans.isEmpty())
                continue;
            SearchHit h;
            h.path = f.path;
            h.page = b.second;
            h.source = SearchHit::Bookmark;
            h.context = b.first;
            h.ctxStart = spans.first().start;
            h.ctxLength = spans.first().length;
            hits.push_back(h);
        }
    }
    if (o.docInfo) {
        for (const QString &s : f.docInfo) {
            const QVector<MatchSpan> spans = m.find(s);
            if (spans.isEmpty())
                continue;
            SearchHit h;
            h.path = f.path;
            h.page = 0;
            h.source = SearchHit::DocInfo;
            h.context = s;
            h.ctxStart = spans.first().start;
            h.ctxLength = spans.first().length;
            hits.push_back(h);
        }
    }
    return hits;
}

QVector<QVector<QPolygonF>> matchQuads(const PageText &pt, const Matcher &m)
{
    QVector<QVector<QPolygonF>> out;
    const QVector<MatchSpan> spans = m.find(pt.text);
    for (const MatchSpan &s : spans) {
        QVector<QPolygonF> polys;
        QPolygonF cur;
        for (int i = s.start; i < s.start + s.length && i < pt.quads.size(); ++i) {
            const QPolygonF &q = pt.quads[i];
            if (q.isEmpty()) {
                if (!cur.isEmpty())
                    polys << cur;
                cur.clear();
                continue;
            }
            if (cur.isEmpty()) {
                cur = q;
            } else {
                // extend: keep ul/ll of the first char, take ur/lr of this one
                cur[1] = q[1];
                cur[2] = q[2];
            }
        }
        if (!cur.isEmpty())
            polys << cur;
        out << polys;
    }
    return out;
}

} // namespace era
