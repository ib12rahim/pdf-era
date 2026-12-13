#include "PageView.h"
#include "Theme.h"

#include <QPainter>
#include <QScrollBar>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QApplication>
#include <QClipboard>
#include <QMimeData>
#include <QScreen>
#include <QtMath>
#include <algorithm>

namespace era {

namespace {
QTransform toQt(const fz_matrix &m) { return QTransform(m.a, m.b, m.c, m.d, m.e, m.f); }
constexpr double kMinZoom = 0.01;
constexpr double kMaxZoom = 64.0;
const double kZoomSteps[] = { 0.0833, 0.125, 0.25, 0.333, 0.5, 0.6667, 0.75, 1.0, 1.25, 1.5, 2.0, 3.0, 4.0,
                              6.0, 8.0, 12.0, 16.0, 24.0, 32.0, 48.0, 64.0 };
} // namespace

PageView::PageView(QWidget *parent)
    : QAbstractScrollArea(parent)
    , m_gen(std::make_shared<std::atomic<quint64>>(1))
{
    m_viewId = RenderService::instance()->newViewId();
    connect(RenderService::instance(), &RenderService::rendered, this, &PageView::onRendered);
    m_tiles.setMaxCost(384 * 1024);    // KB
    m_previews.setMaxCost(192 * 1024); // KB
    viewport()->setMouseTracking(true);
    viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
    setFrameShape(QFrame::NoFrame);
    setFocusPolicy(Qt::StrongFocus);
    horizontalScrollBar()->setSingleStep(40);
    verticalScrollBar()->setSingleStep(40);
    updateCursor();
}

PageView::~PageView()
{
    m_gen->store(0);
}

void PageView::setDocument(const DocPtr &doc)
{
    if (m_doc)
        disconnect(m_doc.get(), nullptr, this, nullptr);
    m_doc = doc;
    m_tiles.clear();
    m_previews.clear();
    m_pendingTiles.clear();
    m_pendingTileSet.clear();
    m_pendingPreviews.clear();
    m_pendingPreviewSet.clear();
    m_selQuads.clear();
    m_highlights.clear();
    m_activePolys.clear();
    m_currentPage = 0;
    m_annotCache.clear();
    m_annSel.clear();
    m_annPage = -1;
    m_ad = AdNone;
    if (m_doc) {
        connect(m_doc.get(), &PdfDocument::renderingChanged, this, &PageView::onDocRenderingChanged);
        connect(m_doc.get(), &PdfDocument::annotationsChanged, this, &PageView::onAnnotationsChanged);
        connect(m_doc.get(), &PdfDocument::structureChanged, this, &PageView::onDocStructureChanged);
    }
    bumpGeneration();
    computeFit();
    relayout();
    horizontalScrollBar()->setValue(0);
    verticalScrollBar()->setValue(0);
    viewport()->update();
}

double PageView::screenScale() const
{
    return logicalDpiX() / 72.0;
}

double PageView::pxPerPoint() const
{
    return m_zoom * screenScale();
}

QSizeF PageView::rotatedPageSize(int page) const
{
    QSizeF s = m_doc ? m_doc->pageSize(page) : QSizeF();
    if (m_rotation % 180 != 0)
        s.transpose();
    return s;
}

void PageView::relayout()
{
    m_pageRects.clear();
    if (!m_doc) {
        m_docSize = QSizeF();
        updateScrollBars();
        return;
    }
    const int n = m_doc->pageCount();
    const double s = pxPerPoint();
    m_pageRects.resize(n);
    auto sz = [&](int i) {
        QSizeF p = rotatedPageSize(i);
        return QSizeF(qRound(p.width() * s), qRound(p.height() * s));
    };

    // Build rows of page indices.
    QVector<QVector<int>> rows;
    const bool facing = m_layout == Facing || m_layout == ContinuousFacing;
    const bool single = m_layout == SinglePage || m_layout == Facing;
    if (single) {
        QVector<int> row;
        if (facing) {
            int first = m_currentPage - (m_currentPage % 2);
            row << first;
            if (first + 1 < n)
                row << first + 1;
        } else {
            row << qBound(0, m_currentPage, n - 1);
        }
        rows << row;
    } else {
        for (int i = 0; i < n; i += facing ? 2 : 1) {
            QVector<int> row;
            row << i;
            if (facing && i + 1 < n)
                row << i + 1;
            rows << row;
        }
    }

    double maxRowW = 0;
    QVector<double> rowW(rows.size()), rowH(rows.size());
    for (int r = 0; r < rows.size(); ++r) {
        double w = 0, h = 0;
        for (int k = 0; k < rows[r].size(); ++k) {
            QSizeF z = sz(rows[r][k]);
            w += z.width() + (k ? kGap : 0);
            h = qMax(h, z.height());
        }
        rowW[r] = w;
        rowH[r] = h;
        maxRowW = qMax(maxRowW, w);
    }
    const double vpW = viewport()->width();
    const double vpH = viewport()->height();
    const double docW = qMax(maxRowW + 2 * kMargin, vpW);
    double totalH = kMargin;
    for (int r = 0; r < rows.size(); ++r)
        totalH += rowH[r] + (r ? kGap : 0);
    totalH += kMargin;
    double y = kMargin;
    if (totalH < vpH)
        y += qFloor((vpH - totalH) / 2);
    for (int r = 0; r < rows.size(); ++r) {
        double x = qFloor((docW - rowW[r]) / 2);
        for (int k = 0; k < rows[r].size(); ++k) {
            const int i = rows[r][k];
            QSizeF z = sz(i);
            m_pageRects[i] = QRectF(x, y + qFloor((rowH[r] - z.height()) / 2), z.width(), z.height());
            x += z.width() + kGap;
        }
        y += rowH[r] + kGap;
    }
    m_docSize = QSizeF(docW, qMax(totalH, vpH));
    updateScrollBars();
}

void PageView::updateScrollBars()
{
    const QSize vp = viewport()->size();
    horizontalScrollBar()->setPageStep(vp.width());
    verticalScrollBar()->setPageStep(vp.height());
    horizontalScrollBar()->setRange(0, qMax(0, int(m_docSize.width()) - vp.width()));
    verticalScrollBar()->setRange(0, qMax(0, int(m_docSize.height()) - vp.height()));
}

QPointF PageView::scrollPosition() const
{
    return QPointF(horizontalScrollBar()->value(), verticalScrollBar()->value());
}

void PageView::setScrollPosition(QPointF p)
{
    horizontalScrollBar()->setValue(qRound(p.x()));
    verticalScrollBar()->setValue(qRound(p.y()));
}

QPointF PageView::viewportToDoc(QPointF vp) const { return vp + scrollPosition(); }
QPointF PageView::docToViewport(QPointF d) const { return d - scrollPosition(); }

int PageView::pageAt(QPointF docPoint, bool nearest) const
{
    int best = -1;
    double bestDist = 1e300;
    for (int i = 0; i < m_pageRects.size(); ++i) {
        const QRectF &r = m_pageRects[i];
        if (r.isNull())
            continue;
        if (r.contains(docPoint))
            return i;
        if (nearest) {
            const double dx = qMax(0.0, qMax(r.left() - docPoint.x(), docPoint.x() - r.right()));
            const double dy = qMax(0.0, qMax(r.top() - docPoint.y(), docPoint.y() - r.bottom()));
            const double d = dx * dx + dy * dy;
            if (d < bestDist) {
                bestDist = d;
                best = i;
            }
        }
    }
    return best;
}

QTransform PageView::pageToViewportTransform(int page) const
{
    if (!m_doc || page < 0 || page >= m_pageRects.size())
        return QTransform();
    const fz_matrix m = PdfDocument::deviceMatrix(m_doc->pageBounds(page), pxPerPoint(), m_rotation);
    const QPointF o = docToViewport(m_pageRects[page].topLeft());
    return toQt(m) * QTransform::fromTranslate(o.x(), o.y());
}

bool PageView::viewportToPage(QPointF vp, int *page, QPointF *pagePoint, bool nearest) const
{
    const int p = pageAt(viewportToDoc(vp), nearest);
    if (p < 0)
        return false;
    bool inv = false;
    const QTransform t = pageToViewportTransform(p).inverted(&inv);
    if (!inv)
        return false;
    *page = p;
    *pagePoint = t.map(vp);
    return true;
}

QVector<int> PageView::visiblePages() const
{
    QVector<int> out;
    const QRectF vis(scrollPosition(), QSizeF(viewport()->size()));
    for (int i = 0; i < m_pageRects.size(); ++i)
        if (!m_pageRects[i].isNull() && m_pageRects[i].intersects(vis))
            out << i;
    return out;
}

void PageView::bumpGeneration()
{
    m_gen->fetch_add(1);
    m_pendingTiles.clear();
    m_pendingTileSet.clear();
    m_lastGenScroll = scrollPosition();
}

double PageView::fitZoom(FitMode m) const
{
    if (!m_doc || m_doc->pageCount() == 0)
        return m_zoom;
    const int p = qBound(0, m_currentPage, m_doc->pageCount() - 1);
    QSizeF ps = rotatedPageSize(p);
    double rowW = ps.width();
    if ((m_layout == Facing || m_layout == ContinuousFacing)) {
        int other = (p % 2 == 0) ? p + 1 : p - 1;
        if (other >= 0 && other < m_doc->pageCount())
            rowW += rotatedPageSize(other).width() + kGap / screenScale();
    }
    const double sb = verticalScrollBar()->sizeHint().width();
    const double availW = qMax(50.0, viewport()->width() - 2.0 * kMargin - (m == FitWidth ? sb : 0));
    const double availH = qMax(50.0, viewport()->height() - 2.0 * kMargin);
    const double zw = availW / (rowW * screenScale());
    const double zh = availH / (ps.height() * screenScale());
    return m == FitWidth ? zw : qMin(zw, zh);
}

void PageView::computeFit()
{
    if (m_fit != FitNone) {
        const double z = qBound(kMinZoom, fitZoom(m_fit), kMaxZoom);
        if (!qFuzzyCompare(z, m_zoom)) {
            m_zoom = z;
            bumpGeneration();
            emit zoomChanged(m_zoom);
        }
    }
}

void PageView::setZoom(double zoom, QPointF anchor)
{
    zoom = qBound(kMinZoom, zoom, kMaxZoom);
    if (!m_doc) {
        m_zoom = zoom;
        emit zoomChanged(m_zoom);
        return;
    }
    if (anchor.x() < 0)
        anchor = QPointF(viewport()->width() / 2.0, viewport()->height() / 2.0);
    int page = -1;
    QPointF pp;
    const bool haveAnchor = viewportToPage(anchor, &page, &pp, true);
    m_fit = FitNone;
    m_zoom = zoom;
    bumpGeneration();
    relayout();
    if (haveAnchor) {
        const QPointF vp = pageToViewportTransform(page).map(pp);
        const QPointF delta = vp - anchor;
        setScrollPosition(scrollPosition() + delta);
    }
    updateCurrentPage();
    emit zoomChanged(m_zoom);
    emit viewChanged();
    viewport()->update();
}

void PageView::zoomIn()
{
    for (double s : kZoomSteps)
        if (s > m_zoom * 1.01) {
            setZoom(s);
            return;
        }
}

void PageView::zoomOut()
{
    for (int i = int(std::size(kZoomSteps)) - 1; i >= 0; --i)
        if (kZoomSteps[i] < m_zoom * 0.99) {
            setZoom(kZoomSteps[i]);
            return;
        }
}

void PageView::setFitMode(FitMode m)
{
    m_fit = m;
    const int page = m_currentPage;
    computeFit();
    relayout();
    if (page >= 0 && page < m_pageRects.size())
        goToPage(page);
    emit viewChanged();
    viewport()->update();
}

void PageView::zoomToRect(int page, const QRectF &pageRect)
{
    if (!m_doc || pageRect.width() < 1 || pageRect.height() < 1)
        return;
    QRectF r = pageRect;
    if (m_rotation % 180)
        r = QRectF(0, 0, r.height(), r.width());
    const double zw = (viewport()->width() - 20.0) / (r.width() * screenScale());
    const double zh = (viewport()->height() - 20.0) / (r.height() * screenScale());
    m_fit = FitNone;
    m_zoom = qBound(kMinZoom, qMin(zw, zh), kMaxZoom);
    bumpGeneration();
    relayout();
    goToPoint(page, pageRect.center(), true);
    emit zoomChanged(m_zoom);
    viewport()->update();
}

void PageView::setLayoutMode(Layout l)
{
    if (l == m_layout)
        return;
    const int page = m_currentPage;
    m_layout = l;
    bumpGeneration();
    computeFit();
    relayout();
    goToPage(page);
    emit viewChanged();
}

void PageView::rotateView(int delta)
{
    const int page = m_currentPage;
    m_rotation = ((m_rotation + delta) % 360 + 360) % 360;
    m_previews.clear();
    m_pendingPreviews.clear();
    m_pendingPreviewSet.clear();
    bumpGeneration();
    computeFit();
    relayout();
    goToPage(page);
    viewport()->update();
}

void PageView::setTool(Tool t)
{
    m_tool = t;
    m_loupeVisible = false;
    m_rubber = QRectF();
    updateCursor();
    emit toolChanged(int(t));
    viewport()->update();
}

void PageView::updateCursor()
{
    if (m_panning) {
        viewport()->setCursor(Qt::ClosedHandCursor);
        return;
    }
    if (m_spaceDown) {
        viewport()->setCursor(Qt::OpenHandCursor);
        return;
    }
    switch (m_tool) {
    case HandTool: viewport()->setCursor(Qt::OpenHandCursor); break;
    case SelectTextTool: viewport()->setCursor(Qt::IBeamCursor); break;
    case SnapshotTool:
    case MarqueeZoomTool: viewport()->setCursor(Qt::CrossCursor); break;
    case LoupeTool: viewport()->setCursor(Qt::CrossCursor); break;
    case AreaTool: viewport()->setCursor(m_areaMode == AreaAddText ? Qt::IBeamCursor : Qt::CrossCursor); break;
    case CommentTool:
        viewport()->setCursor(m_commentKind == AnnotKind::Highlight || m_commentKind == AnnotKind::Underline
                                      || m_commentKind == AnnotKind::Squiggly || m_commentKind == AnnotKind::StrikeOut
                                      || m_commentKind == AnnotKind::ReplaceText
                                  ? Qt::IBeamCursor
                                  : Qt::CrossCursor);
        break;
    }
}

void PageView::goToPage(int page)
{
    if (!m_doc || m_doc->pageCount() == 0)
        return;
    page = qBound(0, page, m_doc->pageCount() - 1);
    const bool single = m_layout == SinglePage || m_layout == Facing;
    if (single) {
        m_currentPage = page;
        relayout();
        setScrollPosition(QPointF(horizontalScrollBar()->value(), 0));
        bumpGeneration();
        viewport()->update();
        emit currentPageChanged(m_currentPage);
        emit viewChanged();
        return;
    }
    const QRectF r = m_pageRects.value(page);
    if (r.isNull())
        return;
    double x = horizontalScrollBar()->value();
    if (r.width() <= viewport()->width())
        x = r.center().x() - viewport()->width() / 2.0;
    setScrollPosition(QPointF(x, r.top() - kMargin / 2.0));
    m_currentPage = page;
    emit currentPageChanged(m_currentPage);
    emit viewChanged();
}

void PageView::goToPoint(int page, QPointF pagePoint, bool center)
{
    if (!m_doc)
        return;
    if (m_layout == SinglePage || m_layout == Facing) {
        m_currentPage = qBound(0, page, m_doc->pageCount() - 1);
        relayout();
    }
    const QPointF vp = pageToViewportTransform(page).map(pagePoint);
    QPointF target = center ? QPointF(viewport()->width() / 2.0, viewport()->height() / 2.0) : QPointF(40, 40);
    setScrollPosition(scrollPosition() + (vp - target));
    updateCurrentPage();
    viewport()->update();
}

void PageView::nextPage()
{
    if (!m_doc)
        return;
    const int step = (m_layout == Facing || m_layout == ContinuousFacing) ? 2 : 1;
    int target = m_currentPage + step;
    if (step == 2)
        target -= target % 2;
    goToPage(qMin(target, m_doc->pageCount() - 1));
}

void PageView::prevPage()
{
    if (!m_doc)
        return;
    const int step = (m_layout == Facing || m_layout == ContinuousFacing) ? 2 : 1;
    int target = m_currentPage - step;
    if (step == 2 && target >= 0)
        target -= target % 2;
    goToPage(qMax(0, target));
}

void PageView::updateCurrentPage()
{
    if (!m_doc)
        return;
    if (m_layout == SinglePage || m_layout == Facing)
        return;
    const QRectF vis(scrollPosition(), QSizeF(viewport()->size()));
    int best = m_currentPage;
    double bestArea = -1;
    for (int i : visiblePages()) {
        const QRectF in = m_pageRects[i].intersected(vis);
        const double a = in.width() * in.height();
        if (a > bestArea + 1) {
            bestArea = a;
            best = i;
        }
    }
    if (best != m_currentPage) {
        m_currentPage = best;
        emit currentPageChanged(best);
    }
}

QRectF PageView::visibleAreaOnPage(int page) const
{
    if (page < 0 || page >= m_pageRects.size() || m_pageRects[page].isNull())
        return QRectF();
    const QRectF r = m_pageRects[page];
    const QRectF vis(scrollPosition(), QSizeF(viewport()->size()));
    const QRectF in = r.intersected(vis);
    if (in.isEmpty())
        return QRectF();
    return QRectF((in.x() - r.x()) / r.width(), (in.y() - r.y()) / r.height(), in.width() / r.width(),
                  in.height() / r.height());
}

void PageView::setHighlights(const QHash<int, QVector<QPolygonF>> &hl)
{
    m_highlights = hl;
    viewport()->update();
}

void PageView::setActiveHighlight(int page, const QVector<QPolygonF> &polys)
{
    m_activePage = page;
    m_activePolys = polys;
    if (page >= 0 && !polys.isEmpty()) {
        QRectF bb;
        for (const auto &p : polys)
            bb = bb.united(p.boundingRect());
        const QTransform t = pageToViewportTransform(page);
        const QRectF vr = t.mapRect(bb);
        const QRectF vpRect(QPointF(0, 0), QSizeF(viewport()->size()));
        if (!vpRect.adjusted(20, 20, -20, -20).contains(vr) || (m_layout == SinglePage && page != m_currentPage))
            goToPoint(page, bb.center(), true);
    }
    viewport()->update();
}

void PageView::clearHighlights()
{
    m_highlights.clear();
    m_activePolys.clear();
    m_activePage = -1;
    viewport()->update();
}

void PageView::requestPreview(int page)
{
    const PreviewKey pk{ page, m_rotation, m_doc->revision() };
    if (m_pendingPreviewSet.contains(pk))
        return;
    const QSizeF ps = rotatedPageSize(page);
    const double longest = qMax(ps.width(), ps.height());
    if (longest <= 0)
        return;
    const double scale = 1000.0 / longest;
    RenderRequest r;
    r.viewId = m_viewId;
    r.doc = m_doc;
    r.page = page;
    r.scale = scale;
    r.rotation = m_rotation;
    r.area = QRect(0, 0, qCeil(ps.width() * scale), qCeil(ps.height() * scale));
    r.key = m_nextKey++;
    r.revision = pk.rev;
    r.priority = 50;
    m_pendingPreviews.insert(r.key, pk);
    m_pendingPreviewSet.insert(pk);
    RenderService::instance()->request(r);
}

void PageView::paintEvent(QPaintEvent *)
{
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), Theme::canvas());
    if (!m_doc)
        return;
    const double dpr = viewport()->devicePixelRatioF();
    const double phys = pxPerPoint() * dpr;
    const int scaleKey = qRound(phys * 10000);
    const int rev = m_doc->revision();
    const QRectF vpRect(QPointF(0, 0), QSizeF(viewport()->size()));
    const QPointF center = vpRect.center();

    struct Want { TileKey key; QRect area; double dist; };
    QVector<Want> wants;

    for (int page : visiblePages()) {
        const QRectF r = QRectF(docToViewport(m_pageRects[page].topLeft()), m_pageRects[page].size());
        p.fillRect(r.translated(2, 3), QColor(0, 0, 0, 70));
        p.fillRect(r, Qt::white);

        const QImage *preview = m_previews.object(PreviewKey{ page, m_rotation, rev });
        if (!preview) {
            requestPreview(page);
            for (int back = 1; back <= 4 && !preview; ++back)
                preview = m_previews.object(PreviewKey{ page, m_rotation, rev - back });
        }
        if (preview) {
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.drawImage(r, *preview);
        }

        const int wpx = qCeil(r.width() * dpr);
        const int hpx = qCeil(r.height() * dpr);
        const bool previewEnough = preview && preview->width() >= wpx;
        if (!previewEnough) {
            const QRectF vis = r.intersected(vpRect);
            if (!vis.isEmpty()) {
                const QRectF local((vis.x() - r.x()) * dpr, (vis.y() - r.y()) * dpr, vis.width() * dpr,
                                   vis.height() * dpr);
                const int tx0 = qMax(0, int(local.left()) / kTile);
                const int ty0 = qMax(0, int(local.top()) / kTile);
                const int tx1 = qMin((wpx - 1) / kTile, int(local.right()) / kTile);
                const int ty1 = qMin((hpx - 1) / kTile, int(local.bottom()) / kTile);
                p.setRenderHint(QPainter::SmoothPixmapTransform, false);
                for (int ty = ty0; ty <= ty1; ++ty) {
                    for (int tx = tx0; tx <= tx1; ++tx) {
                        TileKey k{ page, scaleKey, m_rotation, tx, ty, rev };
                        const QRect area(tx * kTile, ty * kTile, qMin(kTile, wpx - tx * kTile),
                                         qMin(kTile, hpx - ty * kTile));
                        const QRectF target(r.x() + area.x() / dpr, r.y() + area.y() / dpr, area.width() / dpr,
                                            area.height() / dpr);
                        if (QImage *img = m_tiles.object(k)) {
                            p.drawImage(target, *img);
                        } else {
                            // Until the new tile arrives, show the previous revision (no flash after an edit).
                            for (int back = 1; back <= 4; ++back) {
                                TileKey old = k;
                                old.rev = rev - back;
                                if (QImage *img = m_tiles.object(old)) {
                                    p.drawImage(target, *img);
                                    break;
                                }
                            }
                            if (!m_pendingTileSet.contains(k)) {
                                const QPointF c(r.x() + (area.center().x()) / dpr, r.y() + (area.center().y()) / dpr);
                                wants.push_back({ k, area, QLineF(c, center).length() });
                            }
                        }
                    }
                }
            }
        }

        // Search highlights.
        const QTransform t = pageToViewportTransform(page);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setPen(Qt::NoPen);
        auto hit = m_highlights.constFind(page);
        if (hit != m_highlights.constEnd()) {
            p.setBrush(Theme::searchHighlight());
            for (const QPolygonF &poly : *hit)
                p.drawPolygon(t.map(poly));
        }
        if (page == m_activePage) {
            p.setBrush(Theme::activeSearchHighlight());
            QPen pen(Theme::accent(), 1.5);
            p.setPen(pen);
            for (const QPolygonF &poly : m_activePolys)
                p.drawPolygon(t.map(poly));
            p.setPen(Qt::NoPen);
        }
        if (page == m_selPage && !m_selQuads.isEmpty()) {
            p.setBrush(Theme::textSelection());
            for (const QPolygonF &poly : m_selQuads)
                p.drawPolygon(t.map(poly));
        }
        p.setRenderHint(QPainter::Antialiasing, false);
        paintAnnotOverlay(p, page, t);
    }

    // Request missing tiles, nearest to the centre first.
    std::sort(wants.begin(), wants.end(), [](const Want &a, const Want &b) { return a.dist < b.dist; });
    int prio = 40;
    for (const Want &w : wants) {
        RenderRequest r;
        r.viewId = m_viewId;
        r.doc = m_doc;
        r.page = w.key.page;
        r.scale = phys;
        r.rotation = m_rotation;
        r.area = w.area;
        r.key = m_nextKey++;
        r.revision = rev;
        r.generation = m_gen;
        r.gen = m_gen->load();
        r.priority = qMax(1, prio--);
        m_pendingTiles.insert(r.key, w.key);
        m_pendingTileSet.insert(w.key);
        RenderService::instance()->request(r);
    }

    // Rubber band.
    if (!m_rubber.isNull()) {
        QPen pen(Theme::accent(), 1, Qt::DashLine);
        p.setPen(pen);
        QColor fill = Theme::accent();
        fill.setAlpha(40);
        p.setBrush(fill);
        p.drawRect(m_rubber.normalized());
    }

    // Loupe.
    if (m_loupeVisible) {
        QRectF box(m_loupeVp + QPointF(24, 24), QSizeF(kLoupeW, kLoupeH));
        if (box.right() > vpRect.right())
            box.moveRight(m_loupeVp.x() - 24);
        if (box.bottom() > vpRect.bottom())
            box.moveBottom(m_loupeVp.y() - 24);
        p.fillRect(box.translated(3, 3), QColor(0, 0, 0, 90));
        p.fillRect(box, Qt::white);
        if (!m_loupeImage.isNull())
            p.drawImage(box, m_loupeImage);
        p.setPen(QPen(Theme::accent(), 2));
        p.setBrush(Qt::NoBrush);
        p.drawRect(box);
        const QPointF c = box.center();
        p.setPen(QPen(QColor(255, 0, 0, 160), 1));
        p.drawLine(QPointF(c.x() - 8, c.y()), QPointF(c.x() + 8, c.y()));
        p.drawLine(QPointF(c.x(), c.y() - 8), QPointF(c.x(), c.y() + 8));
    }
}

void PageView::onRendered(int viewId, quint64 key, int revision, const QImage &img)
{
    if (viewId != m_viewId)
        return;
    if (key == m_loupeKey) {
        m_loupeBusy = false;
        if (!img.isNull()) {
            m_loupeImage = img;
            viewport()->update();
        }
        if (m_loupeDirty && m_loupeVisible) {
            m_loupeDirty = false;
            updateLoupe(m_loupeVp);
        }
        return;
    }
    auto pit = m_pendingPreviews.find(key);
    if (pit != m_pendingPreviews.end()) {
        const PreviewKey pk = pit.value();
        m_pendingPreviews.erase(pit);
        m_pendingPreviewSet.remove(pk);
        if (!img.isNull() && m_doc && revision == m_doc->revision())
            m_previews.insert(pk, new QImage(img), qMax<qsizetype>(1, img.sizeInBytes() / 1024));
        viewport()->update();
        return;
    }
    auto tit = m_pendingTiles.find(key);
    if (tit == m_pendingTiles.end())
        return; // stale generation
    const TileKey tk = tit.value();
    m_pendingTiles.erase(tit);
    m_pendingTileSet.remove(tk);
    if (!img.isNull())
        m_tiles.insert(tk, new QImage(img), qMax<qsizetype>(1, img.sizeInBytes() / 1024));
    viewport()->update();
}

void PageView::onDocRenderingChanged()
{
    // Old tiles stay in the cache (their revision no longer matches) so painting can show them until
    // the new ones arrive.
    m_pendingTiles.clear();
    m_pendingTileSet.clear();
    m_pendingPreviews.clear();
    m_pendingPreviewSet.clear();
    bumpGeneration();
    viewport()->update();
}

void PageView::onDocStructureChanged()
{
    // Pages were inserted, deleted, moved, rotated or cropped: page numbers no longer name the same pages,
    // so nothing cached by page number may be shown again.
    const QPointF pos = scrollPosition();
    m_tiles.clear();
    m_previews.clear();
    m_pendingTiles.clear();
    m_pendingTileSet.clear();
    m_pendingPreviews.clear();
    m_pendingPreviewSet.clear();
    m_selQuads.clear();
    m_selPage = -1;
    m_highlights.clear();
    m_activePolys.clear();
    m_activePage = -1;
    m_annotCache.clear();
    m_annSel.clear();
    m_annPage = -1;
    m_ad = AdNone;
    bumpGeneration();
    computeFit();
    relayout();
    setScrollPosition(pos);
    if (m_doc && m_currentPage >= m_doc->pageCount())
        goToPage(m_doc->pageCount() - 1);
    updateCurrentPage();
    emit annotSelectionChanged();
    viewport()->update();
}

void PageView::setAreaTool(AreaMode m)
{
    m_areaMode = m;
    setTool(AreaTool);
    static const char *const hints[] = {
        QT_TR_NOOP("Add Text: click where the text starts"),
        QT_TR_NOOP("Add Image: drag the box the image fills"),
        QT_TR_NOOP("Delete Content: drag a box - everything printed inside it is removed"),
        QT_TR_NOOP("Edit Text: drag a box around the printed text to change"),
        QT_TR_NOOP("Crop: drag the area of the page to keep"),
    };
    emit statusMessage(tr(hints[int(m)]));
}

void PageView::resizeEvent(QResizeEvent *e)
{
    QAbstractScrollArea::resizeEvent(e);
    const int page = m_currentPage;
    const QPointF before = scrollPosition();
    computeFit();
    relayout();
    if (m_fit != FitNone)
        goToPage(page);
    else
        setScrollPosition(before);
    emit viewChanged();
}

void PageView::scrollContentsBy(int, int)
{
    const QPointF pos = scrollPosition();
    if (QLineF(pos, m_lastGenScroll).length() > 2.0 * viewport()->height())
        bumpGeneration();
    updateCurrentPage();
    emit viewChanged();
    viewport()->update();
}

void PageView::wheelEvent(QWheelEvent *e)
{
    if (e->modifiers() & Qt::ControlModifier) {
        const double steps = e->angleDelta().y() / 120.0;
        if (steps != 0)
            setZoom(m_zoom * qPow(1.15, steps), e->position());
        e->accept();
        return;
    }
    const bool single = m_layout == SinglePage || m_layout == Facing;
    if (single && !(e->modifiers() & Qt::ShiftModifier)) {
        QScrollBar *vb = verticalScrollBar();
        if (e->angleDelta().y() < 0 && vb->value() >= vb->maximum()) {
            nextPage();
            e->accept();
            return;
        }
        if (e->angleDelta().y() > 0 && vb->value() <= vb->minimum() && m_currentPage > 0) {
            prevPage();
            vb->setValue(vb->maximum());
            e->accept();
            return;
        }
    }
    if (e->modifiers() & Qt::ShiftModifier) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - e->angleDelta().y());
        e->accept();
        return;
    }
    QAbstractScrollArea::wheelEvent(e);
}

void PageView::mousePressEvent(QMouseEvent *e)
{
    setFocus();
    m_pressPos = e->pos();
    m_lastMouse = e->pos();
    if (e->button() != Qt::MiddleButton && !m_spaceDown && annotMousePress(e))
        return;
    const bool pan = e->button() == Qt::MiddleButton || (e->button() == Qt::LeftButton && (m_tool == HandTool || m_spaceDown));
    if (pan) {
        m_panning = true;
        updateCursor();
        return;
    }
    if (e->button() != Qt::LeftButton)
        return;
    m_dragging = true;
    switch (m_tool) {
    case SelectTextTool: {
        int page;
        QPointF pp;
        if (viewportToPage(e->position(), &page, &pp, true)) {
            m_selPage = page;
            m_selA = m_selB = pp;
            m_selQuads.clear();
            viewport()->update();
        }
        break;
    }
    case SnapshotTool:
    case MarqueeZoomTool:
    case AreaTool:
        m_rubber = QRectF(e->position(), QSizeF(0, 0));
        break;
    case LoupeTool:
    case HandTool:
        break;
    }
}

void PageView::mouseMoveEvent(QMouseEvent *e)
{
    const QPoint delta = e->pos() - m_lastMouse;
    m_lastMouse = e->pos();
    if (m_panning) {
        horizontalScrollBar()->setValue(horizontalScrollBar()->value() - delta.x());
        verticalScrollBar()->setValue(verticalScrollBar()->value() - delta.y());
        return;
    }
    if (annotMouseMove(e))
        return;
    if (m_tool == LoupeTool) {
        updateLoupe(e->position());
        return;
    }
    if (!m_dragging)
        return;
    switch (m_tool) {
    case SelectTextTool: {
        if (m_selPage < 0)
            break;
        bool inv = false;
        const QTransform t = pageToViewportTransform(m_selPage).inverted(&inv);
        if (inv) {
            m_selB = t.map(e->position());
            updateSelection();
        }
        break;
    }
    case SnapshotTool:
    case MarqueeZoomTool:
    case AreaTool:
        m_rubber.setBottomRight(e->position());
        viewport()->update();
        break;
    default:
        break;
    }
}

void PageView::mouseReleaseEvent(QMouseEvent *e)
{
    if (m_panning) {
        m_panning = false;
        updateCursor();
        return;
    }
    if (annotMouseRelease(e))
        return;
    if (!m_dragging)
        return;
    m_dragging = false;
    const QRectF rect = m_rubber.normalized();
    m_rubber = QRectF();
    switch (m_tool) {
    case SelectTextTool:
        if (!m_selQuads.isEmpty())
            emit statusMessage(tr("%1 characters selected - Ctrl+C to copy").arg(selectedText().size()));
        break;
    case SnapshotTool:
        if (rect.width() > 4 && rect.height() > 4)
            finishSnapshot(rect);
        break;
    case AreaTool: {
        int page;
        QPointF pp;
        const bool box = rect.width() > 4 && rect.height() > 4;
        if (!box && m_areaMode != AreaAddText)
            break;
        if (!viewportToPage(box ? rect.center() : e->position(), &page, &pp, true))
            break;
        bool inv = false;
        const QTransform t = pageToViewportTransform(page).inverted(&inv);
        if (!inv)
            break;
        const QRectF pr = box ? t.mapRect(rect) : QRectF(pp, QSizeF(0, 0));
        const AreaMode mode = m_areaMode;
        if (!m_keepTool) {
            setTool(HandTool);
            emit commentToolDone();
        }
        emit areaPicked(int(mode), page, pr);
        break;
    }
    case MarqueeZoomTool: {
        int page;
        QPointF pp;
        if (rect.width() > 6 && rect.height() > 6) {
            if (viewportToPage(rect.center(), &page, &pp, true)) {
                bool inv = false;
                const QTransform t = pageToViewportTransform(page).inverted(&inv);
                if (inv)
                    zoomToRect(page, t.mapRect(rect));
            }
        } else if (e->modifiers() & Qt::AltModifier) {
            setZoom(m_zoom / 2, e->position());
        } else {
            setZoom(m_zoom * 2, e->position());
        }
        break;
    }
    default:
        break;
    }
    viewport()->update();
}

void PageView::mouseDoubleClickEvent(QMouseEvent *e)
{
    if (e->button() == Qt::LeftButton && annotDoubleClick(e))
        return;
    if (m_tool == SelectTextTool && e->button() == Qt::LeftButton && m_selPage >= 0) {
        // Select the line under the cursor.
        int page;
        QPointF pp;
        if (viewportToPage(e->position(), &page, &pp, true)) {
            m_selPage = page;
            m_selA = QPointF(pp.x() - 2000, pp.y());
            m_selB = QPointF(pp.x() + 2000, pp.y());
            updateSelection();
        }
        return;
    }
    QAbstractScrollArea::mouseDoubleClickEvent(e);
}

void PageView::keyPressEvent(QKeyEvent *e)
{
    if (annotKeyPress(e))
        return;
    if (e->matches(QKeySequence::Copy)) {
        copySelection();
        return;
    }
    switch (e->key()) {
    case Qt::Key_Space:
        if (!e->isAutoRepeat()) {
            m_spaceDown = true;
            updateCursor();
        }
        return;
    case Qt::Key_PageDown:
        if (m_layout == SinglePage || m_layout == Facing)
            nextPage();
        else
            verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepAdd);
        return;
    case Qt::Key_PageUp:
        if (m_layout == SinglePage || m_layout == Facing)
            prevPage();
        else
            verticalScrollBar()->triggerAction(QAbstractSlider::SliderPageStepSub);
        return;
    case Qt::Key_Home:
        goToPage(0);
        return;
    case Qt::Key_End:
        if (m_doc)
            goToPage(m_doc->pageCount() - 1);
        return;
    case Qt::Key_Escape:
        m_selQuads.clear();
        m_selPage = -1;
        m_loupeVisible = false;
        viewport()->update();
        return;
    default:
        break;
    }
    QAbstractScrollArea::keyPressEvent(e);
}

void PageView::keyReleaseEvent(QKeyEvent *e)
{
    if (e->key() == Qt::Key_Space && !e->isAutoRepeat()) {
        m_spaceDown = false;
        updateCursor();
        return;
    }
    QAbstractScrollArea::keyReleaseEvent(e);
}

void PageView::leaveEvent(QEvent *e)
{
    if (m_loupeVisible) {
        m_loupeVisible = false;
        viewport()->update();
    }
    QAbstractScrollArea::leaveEvent(e);
}

bool PageView::viewportEvent(QEvent *e)
{
    return QAbstractScrollArea::viewportEvent(e);
}

void PageView::updateSelection()
{
    if (!m_doc || m_selPage < 0)
        return;
    fz_context *ctx = tctx();
    StextPtr st = m_doc->stext(ctx, m_selPage);
    m_selQuads.clear();
    if (st) {
        static fz_quad quads[4096];
        int n = 0;
        fz_try(ctx)
            n = fz_highlight_selection(ctx, st.get(), fz_make_point(float(m_selA.x()), float(m_selA.y())),
                                       fz_make_point(float(m_selB.x()), float(m_selB.y())), quads, 4096);
        fz_catch(ctx)
            n = 0;
        for (int i = 0; i < n; ++i) {
            QPolygonF q;
            q << QPointF(quads[i].ul.x, quads[i].ul.y) << QPointF(quads[i].ur.x, quads[i].ur.y)
              << QPointF(quads[i].lr.x, quads[i].lr.y) << QPointF(quads[i].ll.x, quads[i].ll.y);
            m_selQuads << q;
        }
    }
    viewport()->update();
}

QString PageView::selectedText() const
{
    if (!m_doc || m_selPage < 0 || m_selQuads.isEmpty())
        return QString();
    fz_context *ctx = tctx();
    StextPtr st = m_doc->stext(ctx, m_selPage);
    if (!st)
        return QString();
    char *s = nullptr;
    fz_try(ctx)
        s = fz_copy_selection(ctx, st.get(), fz_make_point(float(m_selA.x()), float(m_selA.y())),
                              fz_make_point(float(m_selB.x()), float(m_selB.y())), 1);
    fz_catch(ctx)
        s = nullptr;
    const QString out = qs(s);
    fz_free(ctx, s);
    return out;
}

void PageView::copySelection()
{
    const QString t = selectedText();
    if (!t.isEmpty()) {
        QApplication::clipboard()->setText(t);
        emit statusMessage(tr("Copied %1 characters").arg(t.size()));
    }
}

void PageView::selectAllOnPage()
{
    if (!m_doc)
        return;
    m_selPage = m_currentPage;
    const QRectF b = m_doc->pageBounds(m_selPage);
    m_selA = b.topLeft();
    m_selB = b.bottomRight();
    updateSelection();
}

QImage PageView::renderRegion(int page, const QRectF &pageRect, double scale)
{
    if (!m_doc)
        return QImage();
    fz_context *ctx = tctx();
    DisplayListPtr dl = m_doc->displayList(ctx, page);
    if (!dl)
        return QImage();
    const QTransform t = toQt(PdfDocument::deviceMatrix(m_doc->pageBounds(page), scale, m_rotation));
    const QRect area = t.mapRect(pageRect).toAlignedRect();
    return PdfDocument::renderArea(ctx, dl.get(), m_doc->pageBounds(page), scale, m_rotation, area);
}

void PageView::finishSnapshot(const QRectF &vpRect)
{
    int page;
    QPointF pp;
    if (!viewportToPage(vpRect.center(), &page, &pp, true))
        return;
    bool inv = false;
    const QTransform t = pageToViewportTransform(page).inverted(&inv);
    if (!inv)
        return;
    QRectF pr = t.mapRect(vpRect).intersected(m_doc->pageBounds(page));
    if (pr.isEmpty())
        return;
    // Snapshot at 300 dpi or the current zoom, whichever is sharper, capped at 12000 px.
    double scale = qMax(300.0 / 72.0, pxPerPoint() * devicePixelRatioF());
    const double longest = qMax(pr.width(), pr.height()) * scale;
    if (longest > 12000)
        scale *= 12000 / longest;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QImage img = renderRegion(page, pr, scale);
    QApplication::restoreOverrideCursor();
    if (img.isNull())
        return;
    QApplication::clipboard()->setImage(img.convertToFormat(QImage::Format_RGB32));
    emit statusMessage(tr("Snapshot copied to clipboard (%1 x %2 px)").arg(img.width()).arg(img.height()));
}

void PageView::updateLoupe(QPointF vp)
{
    int page;
    QPointF pp;
    if (!m_doc || !viewportToPage(vp, &page, &pp, false)) {
        if (m_loupeVisible) {
            m_loupeVisible = false;
            viewport()->update();
        }
        return;
    }
    m_loupeVisible = true;
    m_loupeVp = vp;
    if (m_loupeBusy) { // one render in flight at a time; the latest position follows when it lands
        m_loupeDirty = true;
        viewport()->update();
        return;
    }
    m_loupeBusy = true;
    const double dpr = viewport()->devicePixelRatioF();
    const double scale = qMin(pxPerPoint() * kLoupeFactor, 64.0 * screenScale()) * dpr;
    const QTransform t = toQt(PdfDocument::deviceMatrix(m_doc->pageBounds(page), scale, m_rotation));
    const QPointF c = t.map(pp);
    const QRect area(qRound(c.x() - kLoupeW * dpr / 2), qRound(c.y() - kLoupeH * dpr / 2), qRound(kLoupeW * dpr),
                     qRound(kLoupeH * dpr));
    RenderRequest r;
    r.viewId = m_viewId;
    r.doc = m_doc;
    r.page = page;
    r.scale = scale;
    r.rotation = m_rotation;
    r.area = area;
    r.key = m_loupeKey = m_nextKey++;
    r.revision = m_doc->revision();
    r.priority = 100;
    RenderService::instance()->request(r);
    viewport()->update();
}

} // namespace era
