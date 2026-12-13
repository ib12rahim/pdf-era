// PDF ERA - thread-aware wrapper around a MuPDF document.
#pragma once

#include "MuCore.h"
#include "Annotations.h"

#include <QObject>
#include <QSizeF>
#include <QRectF>
#include <QVector>
#include <QImage>
#include <QMutex>
#include <QString>
#include <QStringList>
#include <QPolygonF>
#include <QColor>
#include <QPointF>
#include <memory>
#include <list>
#include <atomic>

namespace era {

struct OutlineItem {
    QString title;
    int page = -1;
    QString uri;
    QVector<OutlineItem> children;
};

struct LayerUi {
    QString text;
    int depth = 0;
    int type = 0;      // 0 label, 1 checkbox, 2 radio
    bool selected = false;
    bool locked = false;
};

struct Attachment {
    QString name;
    qint64 size = -1;
    int objNum = 0;
};

// Text of a comment/annotation on a page (used by search: AutoCAD SHX text lives here).
struct AnnotText {
    QString text;
    QString author;
    QString subtype;
    QRectF rect; // page space (points, top-left origin, rotated as displayed)
};

// One character of page text with its quad (page space).
struct TextChar {
    QChar c;
    QPolygonF quad; // 4 points: ul, ur, lr, ll
};

// Flattened page text with a parallel array of character quads.
struct PageText {
    QString text;              // lines separated by '\n'
    QVector<QPolygonF> quads;  // one per QChar in text ('\n' -> empty polygon)
};

using DisplayListPtr = std::shared_ptr<fz_display_list>;
using StextPtr = std::shared_ptr<fz_stext_page>;

class PdfDocument : public QObject {
    Q_OBJECT
public:
    // Opens the file; returns nullptr and sets error on failure.
    static std::shared_ptr<PdfDocument> open(const QString &path, QString *error, const QString &password = QString());
    ~PdfDocument() override;

    QString path() const { return m_path; }
    QString title() const { return m_title; }
    int pageCount() const { return m_pageBounds.size(); }
    QSizeF pageSize(int page) const { return m_pageBounds.value(page).size(); }
    QRectF pageBounds(int page) const { return m_pageBounds.value(page); }
    const QVector<QRectF> &allPageBounds() const { return m_pageBounds; }
    QString pageLabel(int page) const;
    bool isPdf() const { return m_isPdf; }
    bool needsPassword() const { return m_needsPassword; }

    const QVector<OutlineItem> &outline() const { return m_outline; }
    QVector<LayerUi> layers();
    void toggleLayer(int ui);
    void setAllLayers(bool on);
    QVector<Attachment> attachments();
    bool saveAttachment(int index, const QString &target, QString *error);
    QStringList metadata(); // "Key: value" lines

    // Revision bumps when rendering output changes (layers toggled).
    int revision() const { return m_revision.load(); }

    // Thread-safe: build or fetch the display list of a page.
    DisplayListPtr displayList(fz_context *ctx, int page);
    // Thread-safe: structured text of a page (built from display list).
    StextPtr stext(fz_context *ctx, int page);
    // Thread-safe: flattened text + quads.
    PageText pageText(fz_context *ctx, int page);
    // Thread-safe: page content text (no annotations) with quads; matches TextIndex output.
    PageText contentText(fz_context *ctx, int page);
    // Thread-safe: annotation contents for the page.
    QVector<AnnotText> annotTexts(fz_context *ctx, int page);
    // True if the page already has extractable text (for OCR skip).
    bool pageHasText(fz_context *ctx, int page);

    // Transform from page space to device pixels for zoom (px per point) and view rotation.
    static fz_matrix deviceMatrix(const QRectF &pageBounds, double zoom, int rotation);
    // Render an area (device pixel rect) of a page display list.
    static QImage renderArea(fz_context *ctx, fz_display_list *list, const QRectF &pageBounds, double zoom,
                             int rotation, const QRect &deviceRect, fz_cookie *cookie = nullptr);

    // Exclusive access for code that must talk to the document directly.
    QMutex &docMutex() { return m_docMutex; }
    fz_document *raw() const { return m_doc; }

    void clearCaches();

    // --- Comments (annotations). UI thread. Every change is one undo step. ---
    bool canEditComments() const { return m_isPdf; }
    void setAuthor(const QString &a) { m_author = a; }
    QString author() const { return m_author; }
    QVector<AnnotInfo> annotations(int page, bool includeHidden = false);
    int createAnnot(const AnnotInfo &a, QString *error = nullptr); // returns the new object number, 0 on failure
    bool setAnnotGeometry(const AnnotInfo &a);                       // rect / points / ink / quads of a.obj
    bool setAnnotStyle(int page, const QVector<int> &objs, const AnnotStyle &s, int fields);
    bool setAnnotText(int page, int obj, const QString &contents, const QString &author = QString(),
                      const QString &subject = QString(), const QString &status = QString());
    bool translateAnnots(int page, const QVector<int> &objs, QPointF delta);
    bool deleteAnnots(int page, const QVector<int> &objs);
    QVector<int> duplicateAnnots(int page, const QVector<int> &objs, QPointF offset, int targetPage = -1);
    bool groupAnnots(int page, const QVector<int> &objs, bool group);
    bool setAnnotLocked(int page, const QVector<int> &objs, bool locked);
    int addReply(int page, int parentObj, const QString &text);
    QVector<AnnotInfo> replies(int page, int parentObj);
    bool canUndo();
    bool canRedo();
    bool undo();
    bool redo();
    bool isModified();
    // Saves to target (empty = this file). Incremental appends only the changes.
    bool save(const QString &target, bool incremental, QString *error);

    // --- More comment tools ---
    bool setAnnotRotation(int page, int obj, int degrees);   // text box / stamp rotation (0, 90, 180, 270)
    bool exportXfdf(const QString &path, QString *error = nullptr);
    int importXfdf(const QString &path, QString *error = nullptr); // number of comments added, -1 on failure
    int flattenPages(const QVector<int> &pages, QString *error = nullptr); // comments burnt into page content

    // Crash recovery: writes a complete copy with the unsaved changes; the document is not touched.
    bool saveRecovery(const QString &copyPath, QString *error = nullptr);

    // --- P&ID tools ---
    bool setMeasureScale(int page, const QVector<int> &objs, double scale, const QString &unit); // recalibrate
    int createLegend(int page, const QRectF &box, const QString &title, const QVector<LegendRow> &rows,
                     QString *error = nullptr);
    bool updateLegend(int page, int obj, const QString &title, const QVector<LegendRow> &rows);
    QVector<LegendRow> setsOnPage(int page);   // highlight sets used by the comments on a page
    bool assignSet(int page, const QVector<int> &objs, const QString &set, const QColor &color);

    // --- Pages (one undo step each) ---
    bool insertBlankPages(int at, int count, QSizeF sizePt, QString *error = nullptr);
    bool insertPagesFromFile(int at, const QString &file, QString *error = nullptr);
    bool deletePages(QVector<int> pages, QString *error = nullptr);
    bool rotatePages(const QVector<int> &pages, int delta, QString *error = nullptr);
    bool movePages(const QVector<int> &pages, int before, QString *error = nullptr); // before = pageCount() -> end
    bool cropPages(const QVector<int> &pages, const QRectF &pageRect, QString *error = nullptr);
    bool extractPages(const QVector<int> &pages, const QString &target, QString *error = nullptr);

    // --- Page content (page space, as displayed) ---
    bool addImageToPage(int page, const QRectF &rect, const QString &imageFile, QString *error = nullptr);
    bool addTextToPage(int page, const QPointF &baseline, const QString &text, double size, const QColor &color,
                       bool bold, QString *error = nullptr);
    bool whiteoutArea(int page, const QRectF &rect, QString *error = nullptr);
    bool replaceText(int page, const QVector<QRectF> &lineRects, const QString &newText, double size,
                     const QColor &color, QString *error = nullptr);

signals:
    void renderingChanged();
    void annotationsChanged(int page); // -1: any page
    void saved();
    void structureChanged(); // page count, sizes or rotation changed

private:
    PdfDocument() = default;
    void loadStructure(fz_context *ctx);
    template <typename F> bool editPage(int page, const char *opName, F &&fn, QString *error = nullptr);
    void documentEdited(int page);
    template <typename F> bool editDocument(const char *opName, F &&fn, QString *error);
    void setLegendRows(fz_context *ctx, pdf_document *doc, pdf_annot *a, const QString &title,
                       const QVector<LegendRow> &rows);
    void reloadStructure();
    bool m_journal = false;
    bool m_modified = false;
    QString m_author;

    QString m_path;
    QString m_title;
    fz_document *m_doc = nullptr;
    bool m_isPdf = false;
    bool m_needsPassword = false;
    QVector<QRectF> m_pageBounds;
    QStringList m_labels;
    QVector<OutlineItem> m_outline;
    std::atomic<int> m_revision{0};

    QMutex m_docMutex;     // serialises access to m_doc
    QMutex m_cacheMutex;   // guards the caches below
    struct DlEntry { int page; int rev; DisplayListPtr list; };
    std::list<DlEntry> m_dlCache; // LRU, front = most recent
    struct StEntry { int page; int rev; StextPtr st; };
    std::list<StEntry> m_stCache;
    struct CtEntry { int page; std::shared_ptr<PageText> text; };
    std::list<CtEntry> m_ctCache;
    static constexpr int kMaxDisplayLists = 24;
    static constexpr int kMaxStext = 16;
};

using DocPtr = std::shared_ptr<PdfDocument>;

} // namespace era
