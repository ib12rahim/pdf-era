// PDF ERA - PageView: comment tools (drawing, selecting, moving, resizing, vertex editing, text editing).
#include "PageView.h"
#include "Theme.h"

#include <cmath>
#include <algorithm>
#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSettings>
#include <QtMath>

namespace era {

namespace {

bool isPolyKind(AnnotKind k)
{
    return k == AnnotKind::Polyline || k == AnnotKind::Polygon || k == AnnotKind::Cloud || k == AnnotKind::Perimeter
           || k == AnnotKind::Area;
}
bool isOpenPath(AnnotKind k) { return k == AnnotKind::Polyline || k == AnnotKind::Perimeter; }
bool isClosedPoly(AnnotKind k) { return k == AnnotKind::Polygon || k == AnnotKind::Cloud || k == AnnotKind::Area; }
bool isLineKind(AnnotKind k) { return k == AnnotKind::Line || k == AnnotKind::Arrow || k == AnnotKind::Distance; }
bool isMeasureKind(AnnotKind k) { return k == AnnotKind::Distance || k == AnnotKind::Perimeter || k == AnnotKind::Area; }
bool isMarkupKind(AnnotKind k)
{
    return k == AnnotKind::Highlight || k == AnnotKind::Underline || k == AnnotKind::Squiggly || k == AnnotKind::StrikeOut
           || k == AnnotKind::ReplaceText;
}
bool isTextKind(AnnotKind k) { return k == AnnotKind::TextBox || k == AnnotKind::Typewriter || k == AnnotKind::Callout; }
bool isClickKind(AnnotKind k) { return k == AnnotKind::Note || k == AnnotKind::InsertText || k == AnnotKind::Typewriter; }
// Comments edited through their vertices rather than a box.
bool hasVertices(const AnnotInfo &a)
{
    return isLineKind(a.kind) || isPolyKind(a.kind);
}
bool resizable(const AnnotInfo &a)
{
    switch (a.kind) {
    case AnnotKind::Rectangle: case AnnotKind::Oval: case AnnotKind::AreaHighlight: case AnnotKind::TextBox:
    case AnnotKind::Typewriter: case AnnotKind::Callout: case AnnotKind::Stamp:
        return true;
    default:
        return false;
    }
}
bool movable(const AnnotInfo &a) { return !a.locked && !isMarkupKind(a.kind) && a.kind != AnnotKind::Other; }

double distToSegment(QPointF p, QPointF a, QPointF b)
{
    const QPointF ab = b - a;
    const double l2 = QPointF::dotProduct(ab, ab);
    if (l2 <= 1e-9)
        return QLineF(p, a).length();
    const double t = qBound(0.0, QPointF::dotProduct(p - a, ab) / l2, 1.0);
    return QLineF(p, a + t * ab).length();
}

QColor withAlpha(QColor c, double opacity)
{
    c.setAlphaF(qBound(0.05, opacity, 1.0));
    return c;
}

QRectF boxOf(const QVector<QPointF> &pts)
{
    if (pts.isEmpty())
        return QRectF();
    double x0 = pts[0].x(), x1 = x0, y0 = pts[0].y(), y1 = y0;
    for (const QPointF &p : pts) {
        x0 = qMin(x0, p.x()); x1 = qMax(x1, p.x());
        y0 = qMin(y0, p.y()); y1 = qMax(y1, p.y());
    }
    return QRectF(QPointF(x0, y0), QPointF(x1, y1));
}

} // namespace

// ---------------------------------------------------------------------------- P&ID tools

QPair<double, QString> PageView::measureScale(int page) const
{
    if (m_scales.contains(page))
        return m_scales.value(page);
    if (m_scales.contains(-1))
        return m_scales.value(-1);
    return { 25.4 / 72.0, QStringLiteral("mm") }; // 1:1 paper millimetres
}

void PageView::setMeasureScale(int page, double scale, const QString &unit)
{
    m_scales.insert(page, { scale, unit });
}

QString PageView::measureText(int page, const QVector<QPointF> &pts, AnnotKind k) const
{
    const auto sc = measureScale(page);
    double len = 0, twice = 0;
    for (int i = 0; i + 1 < pts.size(); ++i)
        len += QLineF(pts[i], pts[i + 1]).length();
    if (k == AnnotKind::Area && pts.size() > 2) {
        for (int i = 0; i < pts.size(); ++i) {
            const QPointF p = pts[i], q = pts[(i + 1) % pts.size()];
            twice += p.x() * q.y() - q.x() * p.y();
        }
        return tr("Area %1 %2\u00B2").arg(std::abs(twice) / 2 * sc.first * sc.first, 0, 'f', 2).arg(sc.second);
    }
    return tr("%1 %2 %3").arg(k == AnnotKind::Distance ? tr("Distance") : tr("Length")).arg(len * sc.first, 0, 'f', 2).arg(sc.second);
}

// ---------------------------------------------------------------------------- defaults

AnnotStyle PageView::defaultStyle(AnnotKind k)
{
    AnnotStyle s;
    s.width = 2;
    switch (k) {
    case AnnotKind::Highlight: s.color = QColor(255, 255, 0); break;
    case AnnotKind::Underline: s.color = QColor(0, 128, 0); break;
    case AnnotKind::Squiggly: s.color = QColor(0, 0, 255); break;
    case AnnotKind::StrikeOut: case AnnotKind::ReplaceText: s.color = QColor(255, 0, 0); break;
    case AnnotKind::AreaHighlight: s.color = QColor(255, 255, 0); s.opacity = 0.4; break;
    case AnnotKind::Note: s.color = QColor(255, 210, 0); break;
    case AnnotKind::Typewriter: s.color = QColor(0, 0, 0); s.width = 0; s.fontSize = 10; break;
    case AnnotKind::TextBox: case AnnotKind::Callout: s.color = QColor(255, 0, 0); s.width = 1; s.fontSize = 10; break;
    case AnnotKind::Arrow: s.endEnd = 4; break; // open arrow
    case AnnotKind::Cloud: s.cloud = 1; break;
    case AnnotKind::Distance: s.color = QColor(0, 70, 220); s.width = 1; s.startEnd = s.endEnd = 4; break;
    case AnnotKind::Perimeter: case AnnotKind::Area: s.color = QColor(0, 70, 220); s.width = 1; break;
    default: break;
    }
    QSettings st;
    st.beginGroup(QStringLiteral("comment-style/%1").arg(int(k)));
    if (st.contains(QStringLiteral("color"))) {
        s.color = QColor(st.value(QStringLiteral("color")).toString());
        const QString fill = st.value(QStringLiteral("fill")).toString();
        s.fill = fill.isEmpty() ? QColor() : QColor(fill);
        s.opacity = st.value(QStringLiteral("opacity"), s.opacity).toDouble();
        s.width = st.value(QStringLiteral("width"), s.width).toDouble();
        s.dash = st.value(QStringLiteral("dash"), s.dash).toInt();
        s.startEnd = st.value(QStringLiteral("start"), s.startEnd).toInt();
        s.endEnd = st.value(QStringLiteral("end"), s.endEnd).toInt();
        s.cloud = st.value(QStringLiteral("cloud"), s.cloud).toDouble();
        s.fontSize = st.value(QStringLiteral("fontSize"), s.fontSize).toDouble();
        s.align = st.value(QStringLiteral("align"), s.align).toInt();
    }
    return s;
}

void PageView::setDefaultStyle(AnnotKind k, const AnnotStyle &s)
{
    QSettings st;
    st.beginGroup(QStringLiteral("comment-style/%1").arg(int(k)));
    st.setValue(QStringLiteral("color"), s.color.name());
    st.setValue(QStringLiteral("fill"), s.fill.isValid() ? s.fill.name() : QString());
    st.setValue(QStringLiteral("opacity"), s.opacity);
    st.setValue(QStringLiteral("width"), s.width);
    st.setValue(QStringLiteral("dash"), s.dash);
    st.setValue(QStringLiteral("start"), s.startEnd);
    st.setValue(QStringLiteral("end"), s.endEnd);
    st.setValue(QStringLiteral("cloud"), s.cloud);
    st.setValue(QStringLiteral("fontSize"), s.fontSize);
    st.setValue(QStringLiteral("align"), s.align);
}

// ---------------------------------------------------------------------------- state

void PageView::setCommentTool(AnnotKind k)
{
    cancelCommentDrawing();
    m_commentKind = k;
    setTool(k == AnnotKind::None ? HandTool : CommentTool);
}

void PageView::cancelCommentDrawing()
{
    if (m_ad == AdDraw || m_ad == AdPoly || m_ad == AdMarkup) {
        m_ad = AdNone;
        m_drawPts.clear();
        m_drawPage = -1;
        m_selQuads.clear();
        m_selPage = -1;
        viewport()->update();
    }
}

void PageView::onAnnotationsChanged(int page)
{
    if (page < 0)
        m_annotCache.clear();
    else
        m_annotCache.remove(page);
    // Drop selected ids that no longer exist (undo, delete).
    if (m_annPage >= 0 && !m_annSel.isEmpty()) {
        const auto &list = pageAnnots(m_annPage);
        QVector<int> keep;
        for (int o : m_annSel)
            for (const AnnotInfo &a : list)
                if (a.obj == o) {
                    keep << o;
                    break;
                }
        if (keep != m_annSel) {
            m_annSel = keep;
            if (m_annSel.isEmpty())
                m_annPage = -1;
        }
    }
    emit annotSelectionChanged();
    viewport()->update();
}

const QVector<AnnotInfo> &PageView::pageAnnots(int page)
{
    auto it = m_annotCache.find(page);
    if (it == m_annotCache.end())
        it = m_annotCache.insert(page, m_doc ? m_doc->annotations(page) : QVector<AnnotInfo>());
    return *it;
}

AnnotInfo PageView::annotById(int page, int obj)
{
    for (const AnnotInfo &a : pageAnnots(page))
        if (a.obj == obj)
            return a;
    return AnnotInfo();
}

QVector<AnnotInfo> PageView::selectedAnnotInfos()
{
    QVector<AnnotInfo> out;
    if (m_annPage < 0)
        return out;
    for (const AnnotInfo &a : pageAnnots(m_annPage))
        if (m_annSel.contains(a.obj))
            out << a;
    return out;
}

QVector<int> PageView::withGroup(int page, const QVector<int> &objs)
{
    QVector<int> out = objs;
    const auto &list = pageAnnots(page);
    // Primary of each selected member, then every member of those groups.
    QVector<int> primaries;
    for (const AnnotInfo &a : list)
        if (objs.contains(a.obj))
            primaries << (a.groupChild ? a.inReplyTo : a.obj);
    for (const AnnotInfo &a : list) {
        const int prim = a.groupChild ? a.inReplyTo : a.obj;
        if (primaries.contains(prim) && !out.contains(a.obj))
            out << a.obj;
    }
    return out;
}

void PageView::selectAnnots(int page, const QVector<int> &objs, bool reveal)
{
    m_annPage = objs.isEmpty() ? -1 : page;
    m_annSel = objs.isEmpty() ? QVector<int>() : withGroup(page, objs);
    if (reveal && !objs.isEmpty()) {
        const AnnotInfo a = annotById(page, objs.first());
        if (a.obj)
            goToPoint(page, a.rect.center(), true);
    }
    emit annotSelectionChanged();
    viewport()->update();
}

void PageView::clearAnnotSelection()
{
    if (m_annSel.isEmpty())
        return;
    m_annSel.clear();
    m_annPage = -1;
    emit annotSelectionChanged();
    viewport()->update();
}

void PageView::selectAllAnnotsOnPage()
{
    QVector<int> all;
    for (const AnnotInfo &a : pageAnnots(m_currentPage))
        if (!a.reply)
            all << a.obj;
    selectAnnots(m_currentPage, all);
}

void PageView::deleteSelectedAnnots()
{
    if (!m_doc || m_annSel.isEmpty())
        return;
    const int page = m_annPage;
    const QVector<int> objs = m_annSel;
    clearAnnotSelection();
    m_doc->deleteAnnots(page, objs);
}

void PageView::copySelectedAnnots()
{
    m_annotClipboard = selectedAnnotInfos();
    m_clipPage = m_annPage;
}

void PageView::pasteAnnots()
{
    if (!m_doc || m_annotClipboard.isEmpty())
        return;
    // Paste on the current page, offset when pasting onto the same page.
    const int target = m_currentPage;
    const QPointF off = target == m_clipPage ? QPointF(12, 12) : QPointF(0, 0);
    QVector<int> objs;
    for (const AnnotInfo &a : m_annotClipboard)
        objs << a.obj;
    const QVector<int> made = m_doc->duplicateAnnots(m_clipPage, objs, off, target);
    if (!made.isEmpty())
        selectAnnots(target, made);
}

void PageView::duplicateSelectedAnnots()
{
    if (!m_doc || m_annSel.isEmpty())
        return;
    const QVector<int> made = m_doc->duplicateAnnots(m_annPage, m_annSel, QPointF(12, 12));
    if (!made.isEmpty())
        selectAnnots(m_annPage, made);
}

void PageView::groupSelectedAnnots(bool group)
{
    if (!m_doc || m_annSel.isEmpty())
        return;
    const int page = m_annPage;
    QVector<int> objs = m_annSel;
    if (group && objs.size() < 2)
        return;
    m_doc->groupAnnots(page, objs, group);
    selectAnnots(page, group ? objs : QVector<int>{ objs.first() });
}

void PageView::lockSelectedAnnots(bool lock)
{
    if (!m_doc || m_annSel.isEmpty())
        return;
    m_doc->setAnnotLocked(m_annPage, m_annSel, lock);
}

// ---------------------------------------------------------------------------- hit testing

int PageView::hitAnnot(int page, QPointF pp)
{
    const double tol = 5.0 / pxPerPoint();
    const auto &list = pageAnnots(page);
    for (int i = list.size() - 1; i >= 0; --i) {
        const AnnotInfo &a = list[i];
        if (a.reply)
            continue;
        const double t = tol + a.style.width / 2;
        auto nearPath = [&](const QVector<QPointF> &pts, bool closed) {
            for (int k = 0; k + 1 < pts.size(); ++k)
                if (distToSegment(pp, pts[k], pts[k + 1]) <= t)
                    return true;
            return closed && pts.size() > 2 && distToSegment(pp, pts.last(), pts.first()) <= t;
        };
        bool hit = false;
        switch (a.kind) {
        case AnnotKind::Line: case AnnotKind::Arrow: case AnnotKind::Polyline: case AnnotKind::Distance:
        case AnnotKind::Perimeter:
            hit = nearPath(a.points, false);
            break;
        case AnnotKind::Polygon: case AnnotKind::Cloud: case AnnotKind::Area:
            hit = nearPath(a.points, true) || (a.style.fill.isValid() && QPolygonF(a.points).containsPoint(pp, Qt::OddEvenFill));
            if (!hit && a.style.cloud > 0) // the cloud's scallops stand off the path
                hit = nearPath(a.points, true) || distToSegment(pp, a.points.value(0), a.points.value(0)) < 0;
            break;
        case AnnotKind::Pencil:
            for (const auto &s : a.ink)
                hit = hit || nearPath(s, false);
            break;
        case AnnotKind::Rectangle: case AnnotKind::Oval:
            if (a.style.fill.isValid())
                hit = a.rect.adjusted(-t, -t, t, t).contains(pp);
            else
                hit = a.rect.adjusted(-t, -t, t, t).contains(pp) && !a.rect.adjusted(t, t, -t, -t).contains(pp);
            break;
        case AnnotKind::Highlight: case AnnotKind::Underline: case AnnotKind::Squiggly: case AnnotKind::StrikeOut:
        case AnnotKind::ReplaceText:
            for (const QPolygonF &q : a.quads)
                hit = hit || q.boundingRect().adjusted(-tol, -tol, tol, tol).contains(pp);
            break;
        case AnnotKind::Callout:
            hit = a.rect.contains(pp) || nearPath(a.points, false);
            break;
        default:
            hit = a.rect.adjusted(-tol, -tol, tol, tol).contains(pp);
            break;
        }
        if (hit)
            return a.obj;
    }
    return 0;
}

QVector<QPointF> PageView::handlePoints(const AnnotInfo &a) const
{
    QVector<QPointF> h;
    if (hasVertices(a))
        return a.points;
    if (resizable(a)) {
        const QRectF r = a.rect;
        h << r.topLeft() << QPointF(r.center().x(), r.top()) << r.topRight() << QPointF(r.right(), r.center().y())
          << r.bottomRight() << QPointF(r.center().x(), r.bottom()) << r.bottomLeft() << QPointF(r.left(), r.center().y());
    }
    return h;
}

int PageView::hitHandle(QPointF vp) const
{
    if (m_annSel.size() != 1 || m_annPage < 0)
        return -1;
    const AnnotInfo a = const_cast<PageView *>(this)->annotById(m_annPage, m_annSel.first());
    if (!a.obj || a.locked)
        return -1;
    const QTransform t = pageToViewportTransform(m_annPage);
    const QVector<QPointF> h = handlePoints(a);
    for (int i = 0; i < h.size(); ++i)
        if (QLineF(t.map(h[i]), vp).length() <= 6)
            return hasVertices(a) ? 100 + i : i;
    if (a.kind == AnnotKind::Callout && !a.points.isEmpty() && QLineF(t.map(a.points.first()), vp).length() <= 6)
        return 100;
    return -1;
}

QPointF PageView::snapPoint(QPointF from, QPointF to, Qt::KeyboardModifiers m) const
{
    if (!(m & Qt::ShiftModifier))
        return to;
    // Shift: 0 / 45 / 90 degrees, as pipe runs on a P&ID.
    const QPointF d = to - from;
    const double len = std::hypot(d.x(), d.y());
    if (len < 1e-6)
        return to;
    const double ang = std::atan2(d.y(), d.x());
    const double step = M_PI / 4;
    const double sa = std::round(ang / step) * step;
    return from + QPointF(std::cos(sa), std::sin(sa)) * QPointF::dotProduct(d, QPointF(std::cos(sa), std::sin(sa)));
}

// ---------------------------------------------------------------------------- mouse

bool PageView::annotMousePress(QMouseEvent *e)
{
    if (!m_doc || !m_doc->canEditComments())
        return false;
    int page;
    QPointF pp;
    const bool onPage = viewportToPage(e->position(), &page, &pp, false);
    if (m_textEdit)
        commitTextEdit();

    if (e->button() == Qt::RightButton) {
        if (onPage) {
            const int hit = hitAnnot(page, pp);
            if (hit) {
                if (!(m_annPage == page && m_annSel.contains(hit)))
                    selectAnnots(page, { hit });
                emit annotContextMenu(e->globalPosition().toPoint());
                return true;
            }
        }
        if (m_ad == AdPoly) {
            finishDrawing(false);
            return true;
        }
        return false;
    }
    if (e->button() != Qt::LeftButton)
        return false;
    if (m_tool == AreaTool)
        return false;

    // Polyline in progress: each click adds a vertex.
    if (m_ad == AdPoly) {
        if (onPage && page == m_drawPage) {
            m_drawPts << snapPoint(m_drawPts.last(), pp, e->modifiers());
            viewport()->update();
        }
        return true;
    }

    // Handles of the selection first.
    const int h = hitHandle(e->position());
    if (h >= 100 && (e->modifiers() & Qt::AltModifier)) {
        // Alt+click on a vertex removes it.
        AnnotInfo g = annotById(m_annPage, m_annSel.first());
        const int i = h - 100;
        const int minPts = isOpenPath(g.kind) ? 2 : 3;
        if (isPolyKind(g.kind) && g.points.size() > minPts && i < g.points.size()) {
            g.points.remove(i);
            m_doc->setAnnotGeometry(g);
        }
        return true;
    }
    if (h >= 0) {
        m_ad = AdHandle;
        m_handle = h;
        m_editGeom = annotById(m_annPage, m_annSel.first());
        m_dragMoved = false;
        bool inv = false;
        m_movePress = pageToViewportTransform(m_annPage).inverted(&inv).map(e->position());
        return true;
    }

    if (m_tool == CommentTool && m_commentKind != AnnotKind::None) {
        if (!onPage)
            return true;
        clearAnnotSelection();
        m_drawPage = page;
        if (isMarkupKind(m_commentKind)) {
            m_ad = AdMarkup;
            m_selPage = page;
            m_selA = m_selB = pp;
            m_selQuads.clear();
            m_drawPts = { pp, pp };
        } else if (isPolyKind(m_commentKind)) {
            m_ad = AdPoly;
            m_drawPts = { pp, pp };
            m_hoverPt = pp;
        } else {
            m_ad = AdDraw;
            m_drawPts = { pp, pp };
        }
        viewport()->update();
        return true;
    }

    // Hand / select tools: clicking a comment selects it; dragging moves it.
    if (onPage && (m_tool == HandTool || m_tool == SelectTextTool || m_tool == CommentTool)) {
        const int hit = hitAnnot(page, pp);
        if (hit) {
            if (e->modifiers() & Qt::ControlModifier) {
                QVector<int> sel = (m_annPage == page) ? m_annSel : QVector<int>();
                if (sel.contains(hit))
                    sel.removeAll(hit);
                else
                    sel << hit;
                selectAnnots(page, sel);
            } else if (!(m_annPage == page && m_annSel.contains(hit))) {
                selectAnnots(page, { hit });
            }
            m_ad = AdMove;
            m_movePress = pp;
            m_moveDelta = QPointF();
            m_dragMoved = false;
            return true;
        }
        if (!m_annSel.isEmpty() && !(e->modifiers() & Qt::ControlModifier))
            clearAnnotSelection();
    }
    return false;
}

bool PageView::annotMouseMove(QMouseEvent *e)
{
    if (m_ad == AdNone)
        return false;
    const int page = (m_ad == AdMove || m_ad == AdHandle) ? m_annPage : m_drawPage;
    if (page < 0)
        return false;
    bool inv = false;
    const QPointF pp = pageToViewportTransform(page).inverted(&inv).map(e->position());
    if (!inv)
        return false;
    switch (m_ad) {
    case AdDraw:
        if (m_commentKind == AnnotKind::Pencil) {
            if (QLineF(m_drawPts.last(), pp).length() * pxPerPoint() >= 2)
                m_drawPts << pp;
        } else if (isLineKind(m_commentKind)) {
            m_drawPts[1] = snapPoint(m_drawPts[0], pp, e->modifiers());
            if (isMeasureKind(m_commentKind))
                emit statusMessage(measureText(page, m_drawPts, m_commentKind));
        } else {
            m_drawPts[1] = pp;
        }
        break;
    case AdPoly:
        m_hoverPt = snapPoint(m_drawPts.last(), pp, e->modifiers());
        if (isMeasureKind(m_commentKind))
            emit statusMessage(measureText(page, m_drawPts + QVector<QPointF>{ m_hoverPt }, m_commentKind));
        break;
    case AdMarkup:
        m_selB = pp;
        m_drawPts[1] = pp;
        updateSelection();
        break;
    case AdMove: {
        const QVector<AnnotInfo> sel = selectedAnnotInfos();
        bool canMove = !sel.isEmpty();
        for (const AnnotInfo &a : sel)
            canMove = canMove && movable(a);
        if (!canMove)
            return true;
        m_moveDelta = pp - m_movePress;
        if (!m_dragMoved && QLineF(QPointF(0, 0), m_moveDelta).length() * pxPerPoint() < 3)
            return true;
        m_dragMoved = true;
        break;
    }
    case AdHandle: {
        m_dragMoved = true;
        AnnotInfo g = annotById(m_annPage, m_annSel.first());
        if (m_handle >= 100) {
            const int i = m_handle - 100;
            if (i < g.points.size()) {
                const QPointF anchor = g.points.size() > 1 ? g.points[i == 0 ? 1 : i - 1] : pp;
                g.points[i] = snapPoint(anchor, pp, e->modifiers());
            }
        } else {
            QRectF r = g.rect;
            switch (m_handle) {
            case 0: r.setTopLeft(pp); break;
            case 1: r.setTop(pp.y()); break;
            case 2: r.setTopRight(pp); break;
            case 3: r.setRight(pp.x()); break;
            case 4: r.setBottomRight(pp); break;
            case 5: r.setBottom(pp.y()); break;
            case 6: r.setBottomLeft(pp); break;
            case 7: r.setLeft(pp.x()); break;
            }
            g.rect = r.normalized();
        }
        m_editGeom = g;
        break;
    }
    default:
        break;
    }
    viewport()->update();
    return true;
}

bool PageView::annotMouseRelease(QMouseEvent *e)
{
    Q_UNUSED(e);
    switch (m_ad) {
    case AdNone:
    case AdPoly:
        return m_ad == AdPoly;
    case AdMove: {
        m_ad = AdNone;
        if (m_dragMoved && !m_annSel.isEmpty() && !m_moveDelta.isNull())
            m_doc->translateAnnots(m_annPage, m_annSel, m_moveDelta);
        m_moveDelta = QPointF();
        viewport()->update();
        return true;
    }
    case AdHandle: {
        m_ad = AdNone;
        if (m_dragMoved && m_editGeom.obj)
            m_doc->setAnnotGeometry(m_editGeom);
        m_editGeom = AnnotInfo();
        viewport()->update();
        return true;
    }
    case AdDraw:
        finishDrawing(false);
        return true;
    case AdMarkup:
        finishDrawing(false);
        return true;
    }
    return false;
}

bool PageView::annotDoubleClick(QMouseEvent *e)
{
    if (m_ad == AdPoly) {
        // The double click's first press already added a vertex at the same spot: drop it.
        if (m_drawPts.size() > 2 && QLineF(m_drawPts.last(), m_drawPts[m_drawPts.size() - 2]).length() * pxPerPoint() < 4)
            m_drawPts.removeLast();
        finishDrawing(true);
        return true;
    }
    int page;
    QPointF pp;
    if (!viewportToPage(e->position(), &page, &pp, false))
        return false;
    const int hit = hitAnnot(page, pp);
    if (!hit)
        return false;
    const AnnotInfo a = annotById(page, hit);
    if (isTextKind(a.kind) || a.kind == AnnotKind::Note) {
        editAnnotText(page, hit);
        return true;
    }
    if (hasVertices(a) && isPolyKind(a.kind) && !a.locked) {
        // Double-click on a segment of a polyline adds a vertex there.
        AnnotInfo g = a;
        const double tol = 5.0 / pxPerPoint() + a.style.width / 2;
        for (int k = 0; k + 1 < g.points.size(); ++k)
            if (distToSegment(pp, g.points[k], g.points[k + 1]) <= tol) {
                g.points.insert(k + 1, pp);
                m_doc->setAnnotGeometry(g);
                return true;
            }
    }
    return false;
}

bool PageView::annotKeyPress(QKeyEvent *e)
{
    if (m_ad == AdPoly) {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
            finishDrawing(true);
            return true;
        }
        if (e->key() == Qt::Key_Escape) {
            cancelCommentDrawing();
            return true;
        }
        if (e->key() == Qt::Key_Backspace && m_drawPts.size() > 1) {
            m_drawPts.removeLast();
            viewport()->update();
            return true;
        }
    }
    if (e->key() == Qt::Key_Escape && m_tool == CommentTool) {
        cancelCommentDrawing();
        setCommentTool(AnnotKind::None);
        emit commentToolDone();
        return true;
    }
    if (m_annSel.isEmpty())
        return false;
    if (e->key() == Qt::Key_Delete) {
        // Alt+Delete on a selected vertex is handled by the handle; plain Delete removes the comments.
        deleteSelectedAnnots();
        return true;
    }
    if (e->key() == Qt::Key_Escape) {
        clearAnnotSelection();
        return true;
    }
    if (e->key() == Qt::Key_Tab) {
        const auto &list = pageAnnots(m_annPage);
        int idx = -1;
        for (int i = 0; i < list.size(); ++i)
            if (list[i].obj == m_annSel.first())
                idx = i;
        for (int k = 1; k <= list.size(); ++k) {
            const AnnotInfo &a = list[(idx + k) % list.size()];
            if (!a.reply && !a.groupChild) {
                selectAnnots(m_annPage, { a.obj }, true);
                break;
            }
        }
        return true;
    }
    const double step = (e->modifiers() & Qt::ShiftModifier) ? 10.0 : 1.0;
    QPointF d;
    switch (e->key()) {
    case Qt::Key_Left: d = QPointF(-step, 0); break;
    case Qt::Key_Right: d = QPointF(step, 0); break;
    case Qt::Key_Up: d = QPointF(0, -step); break;
    case Qt::Key_Down: d = QPointF(0, step); break;
    default: break;
    }
    if (!d.isNull()) {
        m_doc->translateAnnots(m_annPage, m_annSel, d);
        return true;
    }
    if (e->matches(QKeySequence::Copy)) {
        copySelectedAnnots();
        return true;
    }
    return false;
}

void PageView::finishDrawing(bool closeShape)
{
    Q_UNUSED(closeShape);
    const AnnDrag mode = m_ad;
    m_ad = AdNone;
    const int page = m_drawPage;
    QVector<QPointF> pts = m_drawPts;
    m_drawPts.clear();
    m_drawPage = -1;
    if (!m_doc || page < 0 || pts.isEmpty()) {
        viewport()->update();
        return;
    }
    const AnnotKind kind = m_commentKind;
    AnnotInfo a;
    a.page = page;
    a.kind = kind;
    a.style = defaultStyle(kind);
    const double minPt = 4.0 / pxPerPoint();
    const QRectF dragRect = QRectF(pts.first(), pts.last()).normalized();
    const bool clicked = dragRect.width() < minPt && dragRect.height() < minPt;

    // Highlight set (test pack / system): the markup joins it and takes its colour.
    if (!m_activeSet.isEmpty() && !isMeasureKind(kind) && kind != AnnotKind::Note
        && (kind != AnnotKind::Stamp || m_stampName == QLatin1String(kEraLimitFlag))) {
        a.set = m_activeSet;
        if (m_activeSetColor.isValid()) {
            a.style.color = m_activeSetColor;
            if (a.style.fill.isValid())
                a.style.fill = m_activeSetColor;
        }
    }
    if (m_stylePreset == PresetLineHighlight && kind == AnnotKind::Polyline) {
        a.style.width = 8;
        a.style.opacity = 0.45;
        a.style.startEnd = a.style.endEnd = 0;
        a.style.dash = 0;
    }
    if (isMeasureKind(kind)) {
        const auto sc = measureScale(page);
        a.measureScale = sc.first;
        a.measureUnit = sc.second;
    }

    switch (kind) {
    case AnnotKind::Line: case AnnotKind::Arrow: case AnnotKind::Distance:
        if (clicked)
            break;
        a.points = { pts.first(), pts.last() };
        break;
    case AnnotKind::Polyline: case AnnotKind::Polygon: case AnnotKind::Cloud: case AnnotKind::Perimeter: case AnnotKind::Area: {
        // drop duplicate consecutive points
        QVector<QPointF> v;
        for (const QPointF &p : pts)
            if (v.isEmpty() || QLineF(v.last(), p).length() > minPt / 2)
                v << p;
        if (v.size() >= 2 && !(!isOpenPath(kind) && v.size() < 3))
            a.points = v;
        break;
    }
    case AnnotKind::Pencil:
        if (pts.size() >= 2)
            a.ink = { pts };
        break;
    case AnnotKind::Rectangle: case AnnotKind::Oval: case AnnotKind::AreaHighlight: case AnnotKind::TextBox:
        if (clicked) {
            if (kind != AnnotKind::TextBox)
                break;
            a.rect = QRectF(pts.first(), QSizeF(160, a.style.fontSize * 2.6));
        } else {
            a.rect = dragRect;
        }
        break;
    case AnnotKind::Stamp: {
        a.icon = m_stampName;
        QSizeF def(120, 40);
        if (m_stampName == QLatin1String(kEraLimitFlag)) {
            def = QSizeF(54, 46);
            a.contents = a.set.isEmpty() ? m_stampText : a.set;
            if (a.set.isEmpty())
                a.style.color = m_stampColor.isValid() ? m_stampColor : QColor(220, 30, 30);
        } else if (m_stampName == QLatin1String(kEraTextStamp)) {
            a.contents = m_stampText;
            a.style.color = m_stampColor.isValid() ? m_stampColor : QColor(200, 30, 30);
            const int lines = qMax(1, int(m_stampText.count(QLatin1Char('\n'))) + 1);
            def = QSizeF(190, 34 + 15 * (lines - 1));
        } else if (m_stampName == QLatin1String(kEraImageStamp)) {
            a.stampImage = m_stampImage;
            const QImage probe(m_stampImage);
            def = probe.isNull() || probe.width() == 0 ? QSizeF(150, 60) : QSizeF(150, 150.0 * probe.height() / probe.width());
        }
        if (clicked)
            a.rect = m_stampName == QLatin1String(kEraLimitFlag) ? QRectF(pts.first() - QPointF(0, def.height()), def)
                                                                  : QRectF(pts.first() - QPointF(def.width() / 2, def.height() / 2), def);
        else
            a.rect = dragRect;
        break;
    }
    case AnnotKind::Typewriter:
        a.rect = QRectF(pts.first() - QPointF(0, a.style.fontSize), QSizeF(160, a.style.fontSize * 1.6));
        break;
    case AnnotKind::Note:
        a.rect = QRectF(pts.first(), QSizeF(20, 20));
        a.icon = QStringLiteral("Comment");
        break;
    case AnnotKind::InsertText:
        a.rect = QRectF(pts.first() - QPointF(5, 10), QSizeF(10, 10));
        break;
    case AnnotKind::Callout: {
        // Press = the point the callout aims at; release = where the text box goes.
        const QPointF tip = pts.first();
        QPointF at = clicked ? tip + QPointF(60, -40) : pts.last();
        a.rect = QRectF(at - QPointF(0, a.style.fontSize * 1.3), QSizeF(160, a.style.fontSize * 2.6));
        const bool right = a.rect.left() >= tip.x();
        if (!right)
            a.rect.moveRight(at.x());
        const QPointF attach(right ? a.rect.left() : a.rect.right(), a.rect.center().y());
        const QPointF knee(attach.x() + (right ? -20 : 20), attach.y());
        a.points = { tip, knee, attach };
        break;
    }
    case AnnotKind::Highlight: case AnnotKind::Underline: case AnnotKind::Squiggly: case AnnotKind::StrikeOut:
    case AnnotKind::ReplaceText:
        a.quads = m_selQuads;
        m_selQuads.clear();
        m_selPage = -1;
        if (a.quads.isEmpty() && kind == AnnotKind::Highlight && !clicked) {
            // No text under the drag (a drawing without text): highlight the area instead.
            a.kind = AnnotKind::AreaHighlight;
            a.style = defaultStyle(AnnotKind::AreaHighlight);
            a.rect = dragRect;
        }
        break;
    default:
        break;
    }
    const bool valid = !a.points.isEmpty() || !a.ink.isEmpty() || !a.quads.isEmpty() || !a.rect.isNull();
    int made = 0;
    if (valid && mode != AdNone) {
        QString err;
        made = m_doc->createAnnot(a, &err);
        if (!made)
            emit statusMessage(tr("Could not add the comment: %1").arg(err));
    }
    viewport()->update();
    if (made) {
        selectAnnots(page, { made });
        if (isTextKind(a.kind) || a.kind == AnnotKind::Note)
            editAnnotText(page, made);
    }
    if (!m_keepTool && made) {
        setCommentTool(AnnotKind::None);
        emit commentToolDone();
    }
}

// ---------------------------------------------------------------------------- text editing

void PageView::editAnnotText(int page, int obj)
{
    commitTextEdit();
    const AnnotInfo a = annotById(page, obj);
    if (!a.obj)
        return;
    const QTransform t = pageToViewportTransform(page);
    QRectF r;
    double fontPx = 10 * pxPerPoint();
    if (a.kind == AnnotKind::Note) {
        const QRectF icon = t.mapRect(a.rect);
        r = QRectF(icon.bottomLeft() + QPointF(0, 4), QSizeF(260, 130));
        fontPx = 13;
    } else {
        r = t.mapRect(a.rect);
        fontPx = qMax(8.0, a.style.fontSize * pxPerPoint());
        r.setWidth(qMax(r.width(), 120.0));
        r.setHeight(qMax(r.height(), fontPx * 2.2));
    }
    auto *ed = new QPlainTextEdit(viewport());
    ed->setObjectName(QStringLiteral("CommentEditor"));
    ed->setPlainText(a.contents);
    QFont f = ed->font();
    f.setPixelSize(qRound(fontPx));
    ed->setFont(f);
    ed->setGeometry(r.toAlignedRect());
    ed->setStyleSheet(QStringLiteral("QPlainTextEdit#CommentEditor { background: rgba(255,255,255,235); color: #111;"
                                     " border: 1px solid %1; }").arg(Theme::accent().name()));
    ed->installEventFilter(this);
    ed->show();
    ed->setFocus();
    ed->moveCursor(QTextCursor::End);
    m_textEdit = ed;
    m_textPage = page;
    m_textObj = obj;
    emit statusMessage(tr("Type the comment text - Ctrl+Enter or click outside to finish"));
}

void PageView::commitTextEdit()
{
    if (!m_textEdit)
        return;
    QPlainTextEdit *ed = m_textEdit;
    m_textEdit = nullptr;
    const QString text = ed->toPlainText();
    ed->removeEventFilter(this);
    ed->hide();
    ed->deleteLater();
    const AnnotInfo a = annotById(m_textPage, m_textObj);
    if (a.obj && text != a.contents && m_doc) {
        m_doc->setAnnotText(m_textPage, m_textObj, text);
        // Grow a text box to fit its lines.
        if (isTextKind(a.kind)) {
            const int lines = qMax(1, int(text.count(QLatin1Char('\n'))) + 1);
            const double need = lines * a.style.fontSize * 1.25 + 4;
            if (need > a.rect.height()) {
                AnnotInfo g = annotById(m_textPage, m_textObj);
                g.rect.setHeight(need);
                m_doc->setAnnotGeometry(g);
            }
        }
    }
    setFocus();
}

bool PageView::eventFilter(QObject *o, QEvent *e)
{
    if (o == m_textEdit) {
        if (e->type() == QEvent::FocusOut) {
            QMetaObject::invokeMethod(this, [this]() { commitTextEdit(); }, Qt::QueuedConnection);
        } else if (e->type() == QEvent::KeyPress) {
            auto *k = static_cast<QKeyEvent *>(e);
            if (k->key() == Qt::Key_Escape
                || ((k->key() == Qt::Key_Return || k->key() == Qt::Key_Enter) && (k->modifiers() & Qt::ControlModifier))) {
                commitTextEdit();
                return true;
            }
        }
    }
    return QAbstractScrollArea::eventFilter(o, e);
}

// ---------------------------------------------------------------------------- painting

void PageView::paintAnnotOverlay(QPainter &p, int page, const QTransform &t)
{
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    const double s = pxPerPoint();
    const QColor ref(0, 170, 255, 170); // see-through, so a thin stroke under it stays visible

    // Drawing in progress (preview in the tool's style).
    if (page == m_drawPage && (m_ad == AdDraw || m_ad == AdPoly) && !m_drawPts.isEmpty()) {
        const AnnotStyle st = defaultStyle(m_commentKind);
        QPen pen(withAlpha(st.color, st.opacity), qMax(1.0, st.width * s), st.dash ? Qt::DashLine : Qt::SolidLine,
                 Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
        p.setBrush(st.fill.isValid() ? QBrush(withAlpha(st.fill, st.opacity)) : Qt::NoBrush);
        QVector<QPointF> v = m_drawPts;
        if (m_ad == AdPoly)
            v << m_hoverPt;
        QPolygonF poly;
        for (const QPointF &q : v)
            poly << t.map(q);
        switch (m_commentKind) {
        case AnnotKind::Rectangle: case AnnotKind::TextBox: case AnnotKind::Stamp:
            p.drawRect(QRectF(poly.first(), poly.last()).normalized());
            break;
        case AnnotKind::AreaHighlight:
            p.setPen(Qt::NoPen);
            p.setBrush(withAlpha(st.color, st.opacity));
            p.drawRect(QRectF(poly.first(), poly.last()).normalized());
            break;
        case AnnotKind::Oval:
            p.drawEllipse(QRectF(poly.first(), poly.last()).normalized());
            break;
        case AnnotKind::Line: case AnnotKind::Arrow: case AnnotKind::Callout: case AnnotKind::Distance:
            p.drawLine(poly.first(), poly.last());
            break;
        case AnnotKind::Polygon: case AnnotKind::Cloud: case AnnotKind::Area:
            p.drawPolygon(poly);
            break;
        default:
            p.drawPolyline(poly);
            break;
        }
        // The reference line along the path, as on a selected comment.
        if (isPolyKind(m_commentKind) || isLineKind(m_commentKind)) {
            p.setPen(QPen(ref, 1));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(poly);
        }
    }

    // Selection.
    if (page == m_annPage && !m_annSel.isEmpty()) {
        const QPointF moveDev = t.map(m_moveDelta) - t.map(QPointF(0, 0));
        for (AnnotInfo a : selectedAnnotInfos()) {
            if (m_ad == AdHandle && a.obj == m_editGeom.obj)
                a = m_editGeom;
            const bool moving = m_ad == AdMove && m_dragMoved;
            QTransform tt = t;
            if (moving)
                tt = t * QTransform::fromTranslate(moveDev.x(), moveDev.y());
            if (moving || m_ad == AdHandle) {
                // Live outline of the new geometry.
                QPen ghost(withAlpha(a.style.color.isValid() ? a.style.color : ref, 0.8), qMax(1.0, a.style.width * s));
                p.setPen(ghost);
                p.setBrush(Qt::NoBrush);
                if (!a.points.isEmpty()) {
                    QPolygonF poly = tt.map(QPolygonF(a.points));
                    if (isClosedPoly(a.kind))
                        p.drawPolygon(poly);
                    else
                        p.drawPolyline(poly);
                } else if (!a.ink.isEmpty()) {
                    for (const auto &st : a.ink)
                        p.drawPolyline(tt.map(QPolygonF(st)));
                } else if (a.kind == AnnotKind::Oval) {
                    p.drawEllipse(tt.mapRect(a.rect));
                } else {
                    p.drawPolygon(tt.map(QPolygonF(a.rect)));
                }
            }
            if (hasVertices(a)) {
                // Foxit-style reference line: 1 px along the true path, with round vertex handles.
                QPolygonF poly = tt.map(QPolygonF(a.points));
                p.setPen(QPen(ref, 1));
                p.setBrush(Qt::NoBrush);
                if (isClosedPoly(a.kind))
                    p.drawPolygon(poly);
                else
                    p.drawPolyline(poly);
                if (m_annSel.size() == 1 && !a.locked) {
                    p.setBrush(Qt::white);
                    p.setPen(QPen(ref, 1.2));
                    for (const QPointF &q : poly)
                        p.drawEllipse(q, 4, 4);
                }
            } else {
                QRectF r = a.rect;
                if (a.kind == AnnotKind::Pencil && !a.ink.isEmpty()) {
                    QVector<QPointF> all;
                    for (const auto &st : a.ink)
                        all += st;
                    r = boxOf(all);
                }
                if (!a.quads.isEmpty()) {
                    QVector<QPointF> all;
                    for (const QPolygonF &q : a.quads)
                        all += q;
                    r = boxOf(all);
                }
                const QPolygonF box = tt.map(QPolygonF(r.adjusted(-1.5, -1.5, 1.5, 1.5)));
                p.setPen(QPen(ref, 1, Qt::DashLine));
                p.setBrush(Qt::NoBrush);
                p.drawPolygon(box);
                if (m_annSel.size() == 1 && resizable(a) && !a.locked) {
                    p.setPen(QPen(ref, 1.2));
                    p.setBrush(Qt::white);
                    for (const QPointF &h : handlePoints(a)) {
                        const QPointF c = tt.map(h);
                        p.drawRect(QRectF(c - QPointF(3.5, 3.5), QSizeF(7, 7)));
                    }
                }
                if (a.kind == AnnotKind::Callout && !a.points.isEmpty() && m_annSel.size() == 1) {
                    p.setPen(QPen(ref, 1.2));
                    p.setBrush(Qt::white);
                    p.drawEllipse(tt.map(a.points.first()), 4, 4);
                }
            }
            if (a.locked) {
                p.setPen(QPen(QColor(220, 60, 60), 1));
                p.drawText(tt.map(a.rect.topLeft()) + QPointF(2, -4), tr("Locked"));
            }
        }
    }
    p.restore();
}

} // namespace era
