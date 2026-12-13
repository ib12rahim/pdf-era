// PDF ERA - the page canvas: layout, tiled rendering, zoom, pan, text selection, highlights.
#pragma once

#include "../core/PdfDocument.h"
#include "../core/RenderService.h"

#include <QAbstractScrollArea>
#include <QCache>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QPointer>
#include <QElapsedTimer>
#include <QPlainTextEdit>

namespace era {

class PageView : public QAbstractScrollArea {
    Q_OBJECT
public:
    enum Layout { SinglePage, Continuous, Facing, ContinuousFacing };
    enum Tool { HandTool, SelectTextTool, SnapshotTool, MarqueeZoomTool, LoupeTool, CommentTool, AreaTool };
    // Area tool modes: page content editing and cropping (a click or a dragged box on a page).
    enum AreaMode { AreaAddText, AreaAddImage, AreaWhiteout, AreaEditText, AreaCrop };
    enum FitMode { FitNone, FitPage, FitWidth };
    Q_ENUM(Layout)
    Q_ENUM(Tool)

    explicit PageView(QWidget *parent = nullptr);
    ~PageView() override;

    void setDocument(const DocPtr &doc);
    DocPtr document() const { return m_doc; }

    // Zoom: 1.0 == 100% (actual size on screen).
    double zoom() const { return m_zoom; }
    void setZoom(double zoom, QPointF anchorViewport = QPointF(-1, -1));
    void zoomIn();
    void zoomOut();
    void setFitMode(FitMode m);
    FitMode fitMode() const { return m_fit; }
    void zoomToRect(int page, const QRectF &pageRect);

    Layout layoutMode() const { return m_layout; }
    void setLayoutMode(Layout l);
    int rotation() const { return m_rotation; }
    void rotateView(int delta);

    Tool tool() const { return m_tool; }
    void setTool(Tool t);

    int currentPage() const { return m_currentPage; }
    void goToPage(int page);
    void goToPoint(int page, QPointF pagePoint, bool center = true);
    void nextPage();
    void prevPage();
    QPointF scrollPosition() const;
    void setScrollPosition(QPointF p);

    // Search highlights (page space polygons).
    void setHighlights(const QHash<int, QVector<QPolygonF>> &hl);
    void setActiveHighlight(int page, const QVector<QPolygonF> &polys);
    void clearHighlights();

    QString selectedText() const;
    bool hasSelection() const { return !m_selQuads.isEmpty(); }
    void copySelection();
    void selectAllOnPage();

    // Visible area of a page in normalized coordinates (0..1), for the thumbnail frame.
    QRectF visibleAreaOnPage(int page) const;
    // Render a page region at a given scale synchronously (used by snapshot).
    QImage renderRegion(int page, const QRectF &pageRect, double scale);

    // --- Comments ---
    void setCommentTool(AnnotKind k);                 // switches to CommentTool with this kind
    AnnotKind commentKind() const { return m_tool == CommentTool ? m_commentKind : AnnotKind::None; }
    void setKeepTool(bool keep) { m_keepTool = keep; }
    bool keepTool() const { return m_keepTool; }
    void setStampName(const QString &n) { m_stampName = n; }
    QString stampName() const { return m_stampName; }
    static AnnotStyle defaultStyle(AnnotKind k);      // from settings (Set as default) or built-in
    static void setDefaultStyle(AnnotKind k, const AnnotStyle &s);
    int annotPage() const { return m_annPage; }
    QVector<int> selectedAnnots() const { return m_annSel; }
    QVector<AnnotInfo> selectedAnnotInfos();
    void selectAnnots(int page, const QVector<int> &objs, bool reveal = false);
    void clearAnnotSelection();
    void deleteSelectedAnnots();
    void copySelectedAnnots();
    void pasteAnnots();
    void duplicateSelectedAnnots();
    void groupSelectedAnnots(bool group);
    void lockSelectedAnnots(bool lock);
    void editAnnotText(int page, int obj);
    void selectAllAnnotsOnPage();
    void cancelCommentDrawing();
    QPointF pageToViewport(int page, QPointF p) const { return pageToViewportTransform(page).map(p); }
    void setAreaTool(AreaMode m);
    // P&ID tools: the active highlight set, the line-highlighter preset, custom stamps, measurement scale.
    enum StylePreset { PresetNone, PresetLineHighlight };
    void setActiveSet(const QString &name, const QColor &color) { m_activeSet = name; m_activeSetColor = color; }
    QString activeSet() const { return m_activeSet; }
    QColor activeSetColor() const { return m_activeSetColor; }
    void setStylePreset(StylePreset p) { m_stylePreset = p; }
    void setStampText(const QString &text, const QColor &color) { m_stampText = text; m_stampColor = color; }
    void setStampImage(const QString &file) { m_stampImage = file; }
    QPair<double, QString> measureScale(int page) const;      // real units per point and the unit
    void setMeasureScale(int page, double scale, const QString &unit); // page -1: every page without its own
    void clearMeasureScales() { m_scales.clear(); }
    QString measureText(int page, const QVector<QPointF> &pts, AnnotKind k) const;
    AreaMode areaMode() const { return m_areaMode; }

signals:
    void annotSelectionChanged();
    void commentToolDone();          // a one-shot comment tool went back to the Hand tool
    void annotContextMenu(QPoint globalPos);
    void currentPageChanged(int page);
    void zoomChanged(double zoom);
    void viewChanged();
    void statusMessage(const QString &msg);
    void toolChanged(int tool);
    void areaPicked(int mode, int page, const QRectF &pageRect); // empty rect: a click at its top-left

protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void scrollContentsBy(int dx, int dy) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void keyReleaseEvent(QKeyEvent *) override;
    void leaveEvent(QEvent *) override;
    bool viewportEvent(QEvent *) override;
    bool eventFilter(QObject *o, QEvent *e) override;

private slots:
    void onRendered(int viewId, quint64 key, int revision, const QImage &img);
    void onDocRenderingChanged();
    void onDocStructureChanged();

private:
    // comments (PageViewAnnot.cpp)
    bool annotMousePress(QMouseEvent *e);
    bool annotMouseMove(QMouseEvent *e);
    bool annotMouseRelease(QMouseEvent *e);
    bool annotDoubleClick(QMouseEvent *e);
    bool annotKeyPress(QKeyEvent *e);
    void paintAnnotOverlay(QPainter &p, int page, const QTransform &t);
    const QVector<AnnotInfo> &pageAnnots(int page);
    int hitAnnot(int page, QPointF pp) ;
    int hitHandle(QPointF vp) const;
    QVector<QPointF> handlePoints(const AnnotInfo &a) const;   // page space
    AnnotInfo annotById(int page, int obj);
    QVector<int> withGroup(int page, const QVector<int> &objs);
    void finishDrawing(bool closeShape = false);
    void commitTextEdit();
    QPointF snapPoint(QPointF from, QPointF to, Qt::KeyboardModifiers m) const;
    void onAnnotationsChanged(int page);
    AreaMode m_areaMode = AreaAddText;
    QString m_activeSet;
    QColor m_activeSetColor;
    StylePreset m_stylePreset = PresetNone;
    QString m_stampText;
    QColor m_stampColor;
    QString m_stampImage;
    QHash<int, QPair<double, QString>> m_scales;
    AnnotKind m_commentKind = AnnotKind::None;
    bool m_keepTool = false;
    QString m_stampName = QStringLiteral("Approved");
    QHash<int, QVector<AnnotInfo>> m_annotCache;
    int m_annPage = -1;
    QVector<int> m_annSel;
    enum AnnDrag { AdNone, AdDraw, AdPoly, AdMove, AdHandle, AdMarkup };
    AnnDrag m_ad = AdNone;
    int m_drawPage = -1;
    QVector<QPointF> m_drawPts;   // page space
    QPointF m_hoverPt;            // page space, rubber segment of polylines
    QPointF m_movePress;          // page space
    QPointF m_moveDelta;
    int m_handle = -1;            // 0..7 box handles, 100+i vertex i
    AnnotInfo m_editGeom;
    bool m_dragMoved = false;
    QPointer<QPlainTextEdit> m_textEdit;
    int m_textPage = -1, m_textObj = 0;
    QVector<AnnotInfo> m_annotClipboard;
    int m_clipPage = -1;
    struct TileKey {
        int page, scaleKey, rot, tx, ty, rev;
        bool operator==(const TileKey &o) const
        {
            return page == o.page && scaleKey == o.scaleKey && rot == o.rot && tx == o.tx && ty == o.ty && rev == o.rev;
        }
    };
    friend size_t qHash(const TileKey &k, size_t seed) noexcept
    {
        return qHashMulti(seed, k.page, k.scaleKey, k.rot, k.tx, k.ty, k.rev);
    }
    struct PreviewKey {
        int page, rot, rev;
        bool operator==(const PreviewKey &o) const { return page == o.page && rot == o.rot && rev == o.rev; }
    };
    friend size_t qHash(const PreviewKey &k, size_t seed) noexcept { return qHashMulti(seed, k.page, k.rot, k.rev); }

    void relayout();
    QSizeF rotatedPageSize(int page) const;   // points
    double pxPerPoint() const;                // logical px per point at current zoom
    double screenScale() const;               // logical px per point at 100%
    int pageAt(QPointF docPoint, bool nearest = false) const;
    QPointF viewportToDoc(QPointF vp) const;
    QPointF docToViewport(QPointF doc) const;
    bool viewportToPage(QPointF vp, int *page, QPointF *pagePoint, bool nearest = false) const;
    QTransform pageToViewportTransform(int page) const;
    QVector<int> visiblePages() const;
    void updateScrollBars();
    void updateCurrentPage();
    void bumpGeneration();
    void requestPreview(int page);
    void computeFit();
    double fitZoom(FitMode m) const;
    void updateSelection();
    void updateLoupe(QPointF vp);
    void finishSnapshot(const QRectF &vpRect);
    void updateCursor();

    DocPtr m_doc;
    int m_viewId = 0;
    std::shared_ptr<std::atomic<quint64>> m_gen;
    Layout m_layout = Continuous;
    Tool m_tool = HandTool;
    FitMode m_fit = FitWidth;
    double m_zoom = 1.0;
    int m_rotation = 0;
    int m_currentPage = 0;
    QVector<QRectF> m_pageRects; // document coordinates (logical px)
    QSizeF m_docSize;
    static constexpr int kGap = 10;
    static constexpr int kMargin = 12;
    static constexpr int kTile = 512;

    QCache<TileKey, QImage> m_tiles;
    QCache<PreviewKey, QImage> m_previews;
    QHash<quint64, TileKey> m_pendingTiles;
    QSet<TileKey> m_pendingTileSet;
    QHash<quint64, PreviewKey> m_pendingPreviews;
    QSet<PreviewKey> m_pendingPreviewSet;
    quint64 m_nextKey = 1;
    QPointF m_lastGenScroll;

    QHash<int, QVector<QPolygonF>> m_highlights;
    int m_activePage = -1;
    QVector<QPolygonF> m_activePolys;

    // interaction
    bool m_dragging = false;
    bool m_panning = false;
    bool m_spaceDown = false;
    QPoint m_pressPos;
    QPoint m_lastMouse;
    QRectF m_rubber; // viewport coords
    int m_selPage = -1;
    QPointF m_selA, m_selB;
    QVector<QPolygonF> m_selQuads;

    // loupe
    bool m_loupeVisible = false;
    QPointF m_loupeVp;
    QImage m_loupeImage;
    quint64 m_loupeKey = 0;
    bool m_loupeBusy = false;
    bool m_loupeDirty = false;
    static constexpr int kLoupeW = 360;
    static constexpr int kLoupeH = 220;
    static constexpr double kLoupeFactor = 4.0;
};

} // namespace era
