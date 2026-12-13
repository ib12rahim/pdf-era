// PDF ERA - GUI self-test of the comment tools: drives the real main window with synthetic mouse and
// keyboard input (offscreen), then checks what was written into the PDF. Screenshots go to argv[2].
#include "core/MuCore.h"
#include "core/PdfDocument.h"
#include "ui/MainWindow.h"
#include "ui/PageView.h"
#include "ui/Theme.h"
#include "ui/Ribbon.h"

#include <QApplication>
#include <QDir>
#include <QFile>
#include <QPlainTextEdit>
#include <QSettings>
#include <QTest>
#include <QTabBar>
#include <QAction>
#include <cstdio>

using namespace era;

static int g_fails = 0;
static void check(bool ok, const char *what)
{
    printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    fflush(stdout);
    if (!ok)
        ++g_fails;
}

static int count(PageView *v, AnnotKind k)
{
    int n = 0;
    for (const auto &a : v->document()->annotations(0))
        n += a.kind == k ? 1 : 0;
    return n;
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QApplication::setOrganizationName(QStringLiteral("PDF ERA test"));
    QApplication::setApplicationName(QStringLiteral("gui-selftest"));
    QSettings().clear();
    initMuPdf();
    if (argc < 3) {
        printf("usage: era-guitest <sample.pdf> <outdir>\n");
        return 2;
    }
    const QString out = QString::fromLocal8Bit(argv[2]);
    QDir().mkpath(out);
    const QString file = out + QStringLiteral("/gui_test.pdf");
    QFile::remove(file);
    QFile::copy(QString::fromLocal8Bit(argv[1]), file);
    QFile(file).setPermissions(QFile::ReadOwner | QFile::WriteOwner);

    Theme::apply(Theme::Dark);
    MainWindow w;
    w.resize(1500, 950);
    w.show();
    check(w.openFile(file), "open");
    QTest::qWait(300);
    PageView *v = w.findChild<PageView *>();
    check(v != nullptr, "page view");
    if (!v)
        return 1;
    v->setZoom(1.0);
    v->goToPoint(0, QPointF(420, 260), true);
    QTest::qWait(300);
    QWidget *vp = v->viewport();
    auto at = [&](double x, double y) { return v->pageToViewport(0, QPointF(x, y)).toPoint(); };

    // 1. Polyline with Shift (0/90 degrees), double-click to finish.
    v->setCommentTool(AnnotKind::Polyline);
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(100, 200));
    QTest::mouseMove(vp, at(220, 206));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::ShiftModifier, at(220, 206));
    QTest::mouseMove(vp, at(226, 320));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::ShiftModifier, at(226, 320));
    QTest::mouseDClick(vp, Qt::LeftButton, Qt::ShiftModifier, at(226, 320));
    QTest::qWait(100);
    check(count(v, AnnotKind::Polyline) == 1, "polyline drawn");
    AnnotInfo poly;
    for (const auto &a : v->document()->annotations(0))
        if (a.kind == AnnotKind::Polyline)
            poly = a;
    check(poly.points.size() == 3, qPrintable(QStringLiteral("polyline has 3 vertices (%1)").arg(poly.points.size())));
    if (poly.points.size() == 3)
        check(qAbs(poly.points[1].y() - poly.points[0].y()) < 0.5 && qAbs(poly.points[2].x() - poly.points[1].x()) < 0.5,
              "Shift snaps segments to 0 / 90 degrees");
    check(v->selectedAnnots().contains(poly.obj), "new comment is selected");
    QTest::qWait(400);
    vp->grab().save(out + QStringLiteral("/01_polyline_selected.png"));

    // 2. Move it by dragging (Hand tool).
    v->setTool(PageView::HandTool);
    const QPoint grabPt = at(160, 200);
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, grabPt);
    QTest::mouseMove(vp, grabPt + QPoint(20, 10));
    QTest::mouseMove(vp, grabPt + QPoint(40, 30));
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, grabPt + QPoint(40, 30));
    QTest::qWait(50);
    AnnotInfo moved;
    for (const auto &a : v->document()->annotations(0))
        if (a.obj == poly.obj)
            moved = a;
    const double dx = moved.points.value(0).x() - poly.points.value(0).x();
    check(dx > 20 && dx < 50, qPrintable(QStringLiteral("drag moves the polyline (dx %1 pt)").arg(dx)));

    // 3. Drag a vertex handle.
    const QPoint vtx = v->pageToViewport(0, moved.points[2]).toPoint();
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, vtx);
    QTest::mouseMove(vp, vtx + QPoint(30, 0));
    QTest::mouseMove(vp, vtx + QPoint(60, 0));
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, vtx + QPoint(60, 0));
    AnnotInfo edited;
    for (const auto &a : v->document()->annotations(0))
        if (a.obj == poly.obj)
            edited = a;
    check(edited.points.value(2).x() - moved.points.value(2).x() > 30, "vertex handle drag");

    // 4. Undo twice returns to the original place.
    QTest::keyClick(&w, Qt::Key_Z, Qt::ControlModifier);
    QTest::keyClick(&w, Qt::Key_Z, Qt::ControlModifier);
    AnnotInfo undone;
    for (const auto &a : v->document()->annotations(0))
        if (a.obj == poly.obj)
            undone = a;
    check(QLineF(undone.points.value(0), poly.points.value(0)).length() < 0.01, "Ctrl+Z twice restores the original");

    // 5. Rectangle and oval by dragging.
    v->setCommentTool(AnnotKind::Rectangle);
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, at(400, 150));
    QTest::mouseMove(vp, at(450, 200));
    QTest::mouseMove(vp, at(520, 230));
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, at(520, 230));
    check(count(v, AnnotKind::Rectangle) == 1, "rectangle drawn");
    v->setCommentTool(AnnotKind::Cloud);
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(560, 150));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(700, 150));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(700, 240));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(560, 240));
    QTest::keyClick(vp, Qt::Key_Return);
    check(count(v, AnnotKind::Cloud) == 1, "revision cloud drawn");

    // 6. Text box: drag, type, click outside.
    v->setCommentTool(AnnotKind::TextBox);
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, at(400, 300));
    QTest::mouseMove(vp, at(500, 320));
    QTest::mouseMove(vp, at(600, 340));
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, at(600, 340));
    QTest::qWait(50);
    auto *ed = vp->findChild<QPlainTextEdit *>(QStringLiteral("CommentEditor"));
    check(ed != nullptr, "text box opens the editor");
    if (ed) {
        QTest::keyClicks(ed, QStringLiteral("HOLD POINT - witness"));
        QTest::keyClick(ed, Qt::Key_Return, Qt::ControlModifier);
    }
    QTest::qWait(50);
    QString text;
    for (const auto &a : v->document()->annotations(0))
        if (a.kind == AnnotKind::TextBox)
            text = a.contents;
    check(text == QLatin1String("HOLD POINT - witness"), qPrintable(QStringLiteral("text box text '%1'").arg(text)));

    // 7. Style from the Format pane path: change the selected rectangle's colour through the document API.
    int rectObj = 0;
    for (const auto &a : v->document()->annotations(0))
        if (a.kind == AnnotKind::Rectangle)
            rectObj = a.obj;
    v->selectAnnots(0, { rectObj });
    AnnotStyle st;
    st.color = QColor(0, 170, 255);
    st.opacity = 0.72;
    v->document()->setAnnotStyle(0, { rectObj }, st, StyleColor | StyleOpacity);
    for (const auto &a : v->document()->annotations(0))
        if (a.obj == rectObj)
            check(a.style.color == QColor(0, 170, 255) && qAbs(a.style.opacity - 0.72) < 0.01, "style change");

    // 8. Delete key removes the selection.
    v->setFocus();
    QTest::keyClick(vp, Qt::Key_Delete);
    check(count(v, AnnotKind::Rectangle) == 0, "Delete key removes the selected comment");
    QTest::keyClick(&w, Qt::Key_Z, Qt::ControlModifier);
    check(count(v, AnnotKind::Rectangle) == 1, "undo delete");

    // 9. Save (Ctrl+S) and reopen.
    QTest::qWait(400);
    vp->grab().save(out + QStringLiteral("/02_comments.png"));
    auto *rb = w.findChild<Ribbon *>();
    if (rb)
        rb->setCurrentTab(2);
    for (const auto &a : v->document()->annotations(0))
        if (a.kind == AnnotKind::Cloud)
            v->selectAnnots(0, { a.obj });
    QTest::qWait(300);
    w.grab().save(out + QStringLiteral("/03_window.png"));
    check(rb && rb->contextTabVisible(), "Format tab shows while a comment is selected");
    if (rb)
        rb->setCurrentTab(rb->contextTabIndex());
    QTest::qWait(200);
    w.grab().save(out + QStringLiteral("/04_format_tab.png"));
    v->clearAnnotSelection();
    QTest::qWait(100);
    check(rb && !rb->contextTabVisible(), "Format tab hides when nothing is selected");
    if (rb)
        rb->setCurrentTab(0);
    QTest::qWait(200);
    w.grab().save(out + QStringLiteral("/05_home.png"));
    for (QAction *a : w.findChildren<QAction *>())
        if (a->text() == QLatin1String("Dark / Light")) {
            a->trigger();
            QTest::qWait(300);
            w.grab().save(out + QStringLiteral("/06_light.png"));
            a->trigger();
            break;
        }
    if (auto *pt = w.findChild<QTabBar *>(QStringLiteral("PaneTabs")))
        printf("pane tabs: %d visible=%d geom=%d,%d %dx%d\n", pt->count(), pt->isVisible(), pt->x(), pt->y(), pt->width(), pt->height());
    QTest::keyClick(&w, Qt::Key_S, Qt::ControlModifier);
    QTest::qWait(100);
    check(!v->document()->isModified(), "Ctrl+S saves");
    QString err;
    DocPtr again = PdfDocument::open(file, &err);
    int n = again ? again->annotations(0).size() : -1;
    printf("comments after reopen: %d\n", n);
    check(n >= 4, "comments saved into the file");
    printf("FAILS %d\n", g_fails);
    w.close();
    return g_fails ? 1 : 0;
}
