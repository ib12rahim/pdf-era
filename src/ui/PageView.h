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

namespace era {

class PageView : public QAbstractScrollArea {
    Q_OBJECT
public:
    enum Layout { SinglePage, Continuous, Facing, ContinuousFacing };
    enum Tool { HandTool, SelectTextTool, SnapshotTool, MarqueeZoomTool, LoupeTool };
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

signals:
    void currentPageChanged(int page);
    void zoomChanged(double zoom);
    void viewChanged();
    void statusMessage(const QString &msg);
    void toolChanged(int tool);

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

private slots:
    void onRendered(int viewId, quint64 key, int revision, const QImage &img);
    void onDocRenderingChanged();

private:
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
