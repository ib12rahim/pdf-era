// PDF ERA - text extraction cache and search matching shared by quick find, document search and folder search.
#pragma once

#include "MuCore.h"

#include <QString>
#include <QVector>
#include <QRectF>
#include <QRegularExpression>
#include <QPolygonF>
#include <QMetaType>
#include <memory>
#include <atomic>
#include <functional>

namespace era {

struct IndexedAnnot {
    QString text;
    QString subtype;
    QString author;
    QRectF rect;
};

struct IndexedPage {
    QString text;
    QVector<IndexedAnnot> annots;
    QVector<IndexedAnnot> tags; // instrument bubble tags assembled from stacked lines, e.g. "200 TIT 406"
};

// A short line of text with its box (page space), used to assemble stacked instrument tags.
struct TextItem {
    QString text;
    QRectF rect;
};

// Instrument bubbles print the tag as stacked lines (optional area number / function letters /
// loop number). Join each stack into one searchable string such as "200 TIT 406".
QVector<IndexedAnnot> assembleStackedTags(const QVector<TextItem> &items, const QString &source);

struct IndexedFile {
    QString path;
    qint64 size = 0;
    qint64 mtime = 0;
    QVector<IndexedPage> pages;
    QVector<QPair<QString, int>> bookmarks;
    QStringList docInfo;
    bool ok = false;
    QString error;
};
using IndexedFilePtr = std::shared_ptr<const IndexedFile>;

// Page content text (no annotation appearances) with optional per-char quads.
bool extractPageContentText(fz_context *ctx, fz_page *page, QString *text, QVector<QPolygonF> *quads,
                            QVector<TextItem> *lines = nullptr);

// stext options used everywhere so match indices agree between index and viewer.
fz_stext_options stextOptions();

class TextIndex {
public:
    // Returns the indexed text of a file, from memory, disk cache, or by extracting it now.
    static IndexedFilePtr get(const QString &path, const std::atomic<bool> *cancel = nullptr,
                              const std::function<void(int, int)> &progress = {});
    static void invalidate(const QString &path);
    static QString cacheDir();
    static void setCacheDir(const QString &dir);
};

struct SearchOptions {
    QString text;
    bool caseSensitive = false;
    bool wholeWords = false;
    bool regex = false;
    bool wildcard = true;        // '*' and '?' act as wildcards when regex is off
    bool ignoreDiacritics = true;
    bool pageText = true;
    bool comments = true;        // includes AutoCAD SHX text stored as hidden comments
    bool bookmarks = false;
    bool docInfo = false;
};

struct MatchSpan { int start; int length; };

class Matcher {
public:
    explicit Matcher(const SearchOptions &o);
    bool isValid() const { return m_re.isValid() && !m_opts.text.isEmpty(); }
    QString errorString() const { return m_re.errorString(); }
    QVector<MatchSpan> find(const QString &hay) const;
    const SearchOptions &options() const { return m_opts; }

private:
    SearchOptions m_opts;
    QRegularExpression m_re;
};

// Normalise text for diacritic-insensitive matching; map[i] = index into the original string.
QString stripDiacritics(const QString &s, QVector<int> *map);

struct SearchHit {
    enum Source { PageText, Comment, Bookmark, DocInfo, Tag };
    QString path;
    int page = -1;
    Source source = PageText;
    QString context;     // line or comment text
    int ctxStart = 0;    // match inside context
    int ctxLength = 0;
    int nth = 0;         // nth page-text match on the page (to locate quads later)
    QRectF rect;         // comment rectangle (page space)
    QString detail;      // e.g. "Square - AutoCAD SHX Text"
};

// Search a single indexed file.
QVector<SearchHit> searchIndexed(const IndexedFile &f, const Matcher &m, int maxHits = 100000);

// Quads (page space) of the page-text matches on a page, from a flattened page text.
struct PageText;
QVector<QVector<QPolygonF>> matchQuads(const PageText &pt, const Matcher &m);

} // namespace era

Q_DECLARE_METATYPE(era::SearchHit)
Q_DECLARE_METATYPE(era::SearchOptions)
