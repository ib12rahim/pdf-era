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
#include <QApplication>
#include <QDialog>
#include <QMessageBox>
#include <QPushButton>
#include <QListView>
#include <QLineEdit>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QMenu>
#include <QTimer>
#include <QDate>
#include <functional>
#include "ui/Panes.h"
#include "ui/CommentPanes.h"
#include "ui/OcrDialog.h"
#include "ui/OcrReportDialog.h"
#include <QFileInfo>
#include <QLabel>
#include <QTreeWidget>
#include <cstdio>
#include <cstdlib>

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

    // Watchdog: a dialog nobody answers must fail the test, not hang the build.
    QTimer::singleShot(300000, [] {
        printf("FAIL watchdog: the GUI self-test did not finish in 5 minutes\n");
        if (QWidget *m = QApplication::activeModalWidget())
            printf("open dialog: %s '%s'\n", m->metaObject()->className(), qPrintable(m->windowTitle()));
        fflush(stdout);
        std::_Exit(3);
    });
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
    again.reset(); // on Windows an open handle locks the file and the next Save would ask where to write

    // ---------------------------------------------------------------- Phase 3: page content and pages
    auto action = [&](const char *text) -> QAction * {
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text() == QLatin1String(text))
                return a;
        return nullptr;
    };
    // Answer the next modal dialog (message box or form) from inside its own event loop.
    // Polls until the dialog is up (slow machines open it later than a fixed delay), then answers it once.
    auto whenModal = [](std::function<void(QWidget *)> fn) {
        auto *poll = new QTimer;
        auto *tries = new int(0);
        QObject::connect(poll, &QTimer::timeout, [poll, tries, fn] {
            QWidget *m = QApplication::activeModalWidget();
            if (!m && ++*tries < 200)
                return;
            poll->stop();
            poll->deleteLater();
            delete tries;
            if (m)
                fn(m);
        });
        poll->start(100);
    };
    auto clickButton = [](QWidget *m, const QString &text) {
        for (QPushButton *b : m->findChildren<QPushButton *>())
            if (b->text().remove(QLatin1Char('&')) == text) {
                b->click();
                return;
            }
    };
    auto textRect = [&](const QString &t) {
        const PageText pt = v->document()->contentText(tctx(), 0);
        const int i = pt.text.indexOf(t);
        QRectF r;
        for (int k = i; i >= 0 && k < i + t.size(); ++k)
            r |= pt.quads[k].boundingRect();
        return r;
    };
    auto dragBox = [&](QRectF pr) {
        v->goToPoint(0, pr.center(), true);
        QTest::qWait(150);
        const QPoint a = at(pr.left(), pr.top()), b = at(pr.right(), pr.bottom());
        QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, a);
        QTest::mouseMove(vp, (a + b) / 2);
        QTest::mouseMove(vp, b);
        QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, b);
        QTest::qWait(200);
    };
    if (rb)
        rb->setCurrentTab(3);
    QTest::qWait(200);
    w.grab().save(out + QStringLiteral("/07_edit_tab.png"));
    if (rb)
        rb->setCurrentTab(4);
    QTest::qWait(200);
    w.grab().save(out + QStringLiteral("/08_organize_tab.png"));

    // 10. Delete Content removes the printed tag inside the box; Ctrl+Z brings it back.
    const QRectF tag = textRect(QStringLiteral("200-HV-0100"));
    check(!tag.isEmpty(), "sample tag found in page text");
    if (QAction *a = action("Delete Content"))
        a->trigger();
    check(v->tool() == PageView::AreaTool, "Delete Content tool active");
    dragBox(tag.adjusted(-3, -3, 3, 3));
    check(!v->document()->contentText(tctx(), 0).text.contains(QStringLiteral("200-HV-0100")), "Delete Content removes the tag");
    QTest::keyClick(vp, Qt::Key_Z, Qt::ControlModifier);
    QTest::qWait(150);
    check(v->document()->contentText(tctx(), 0).text.contains(QStringLiteral("200-HV-0100")), "Ctrl+Z restores the tag");

    // 11. Edit Text: drag around the tag, change it in the dialog.
    const QRectF tag2 = textRect(QStringLiteral("PROCESS LINE, MAJOR"));
    check(!tag2.isEmpty(), "line label found in page text");
    if (QAction *a = action("Edit Text"))
        a->trigger();
    whenModal([](QWidget *m) {
        if (auto *e = m->findChild<QPlainTextEdit *>()) {
            check(e->toPlainText() == QLatin1String("PROCESS LINE, MAJOR"),
                  qPrintable(QStringLiteral("Edit Text dialog shows the old text '%1'").arg(e->toPlainText())));
            e->setPlainText(QStringLiteral("PROCESS LINE, MINOR"));
        }
        if (auto *d = qobject_cast<QDialog *>(m))
            d->accept();
    });
    dragBox(tag2.adjusted(-3, -3, 3, 3));
    QTest::qWait(200);
    const QString after = v->document()->contentText(tctx(), 0).text;
    check(after.contains(QStringLiteral("PROCESS LINE, MINOR")) && !after.contains(QStringLiteral("MAJOR")), "Edit Text replaces the label");
    printf("page text after edit: %s\n", qPrintable(QString(after).replace(QLatin1Char('\n'), QLatin1String(" | "))));
    v->goToPoint(0, tag2.center(), true);
    QTest::qWait(400);
    vp->grab().save(out + QStringLiteral("/09_edited_text.png"));

    // 12. Crop to a box on this page; Undo.
    const QSizeF before = v->document()->pageSize(0);
    if (QAction *a = action("Crop Pages"))
        a->trigger();
    whenModal([&](QWidget *m) { clickButton(m, QStringLiteral("This Page")); });
    dragBox(QRectF(300, 150, 500, 300));
    QTest::qWait(200);
    const QSizeF cropped = v->document()->pageSize(0);
    check(qAbs(cropped.width() - 500) < 2 && qAbs(cropped.height() - 300) < 2,
          qPrintable(QStringLiteral("crop to 500 x 300 (%1 x %2)").arg(cropped.width()).arg(cropped.height())));
    QTest::qWait(300);
    w.grab().save(out + QStringLiteral("/10_cropped.png"));
    w.activateWindow();
    QTest::qWait(50);
    QTest::keyClick(vp, Qt::Key_Z, Qt::ControlModifier);
    QTest::qWait(150);
    check(qAbs(v->document()->pageSize(0).width() - before.width()) < 1, "undo crop");

    // 13. Insert a blank page through the dialog; thumbnails follow; Undo.
    const int pages0 = v->document()->pageCount();
    if (QAction *a = action("Page Thumbnails"))
        a->trigger();
    QTest::qWait(200);
    whenModal([](QWidget *m) {
        if (auto *d = qobject_cast<QDialog *>(m))
            d->accept();
    });
    if (QAction *a = action("Insert Blank"))
        a->trigger();
    QTest::qWait(300);
    check(v->document()->pageCount() == pages0 + 1, "Insert Blank adds a page");
    auto *thumbs = w.findChild<ThumbnailsPane *>();
    auto *lv = thumbs ? thumbs->findChild<QListView *>() : nullptr;
    check(lv && lv->model()->rowCount() == pages0 + 1, "thumbnails show the new page");
    QTest::qWait(400);
    w.grab().save(out + QStringLiteral("/11_inserted_page.png"));
    w.activateWindow();
    QTest::qWait(50);
    QTest::keyClick(vp, Qt::Key_Z, Qt::ControlModifier);
    QTest::qWait(200);
    check(v->document()->pageCount() == pages0 && lv && lv->model()->rowCount() == pages0, "undo insert (view and thumbnails)");

    // 14. Save everything that is left and reopen.
    w.activateWindow();
    QTest::qWait(50);
    QTest::keyClick(&w, Qt::Key_S, Qt::ControlModifier);
    QTest::qWait(150);
    DocPtr last = PdfDocument::open(file, &err);
    check(last && last->contentText(tctx(), 0).text.contains(QStringLiteral("PROCESS LINE, MINOR")), "edited text saved");
    last.reset();

    // ---------------------------------------------------------------- Phase 4: P&ID tools
    auto annotsOf = [&](std::function<bool(const AnnotInfo &)> pred) {
        QVector<AnnotInfo> out;
        for (const auto &x : v->document()->annotations(0))
            if (pred(x))
                out << x;
        return out;
    };
    v->setZoom(1.0);
    v->goToPoint(0, QPointF(420, 260), true);
    QTest::qWait(200);
    w.activateWindow();
    // 16. A new set through the dialog becomes the active set.
    whenModal([](QWidget *m) {
        if (auto *e = m->findChild<QLineEdit *>())
            e->setText(QStringLiteral("TP-21-001"));
        if (auto *d = qobject_cast<QDialog *>(m))
            d->accept();
    });
    if (QAction *a = action("New Set"))
        a->trigger();
    QTest::qWait(200);
    // 17. Line highlight in the set colour.
    if (QAction *a = action("Line Highlight"))
        a->trigger();
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(120, 520));
    QTest::mouseMove(vp, at(300, 522));
    QTest::mouseClick(vp, Qt::LeftButton, Qt::ShiftModifier, at(300, 522));
    QTest::mouseMove(vp, at(302, 600));
    QTest::mouseDClick(vp, Qt::LeftButton, Qt::ShiftModifier, at(302, 600));
    QTest::qWait(200);
    const auto hl = annotsOf([](const AnnotInfo &x) { return x.set == QLatin1String("TP-21-001") && x.kind == AnnotKind::Polyline; });
    check(hl.size() == 1 && qAbs(hl.first().style.width - 8) < 0.1 && qAbs(hl.first().style.opacity - 0.45) < 0.01,
          "line highlight joins the active set with the highlighter style");
    // 18. Limit flag labelled with the set.
    if (QAction *a = action("Limit Flag"))
        a->trigger();
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(420, 470));
    QTest::qWait(200);
    const auto fl = annotsOf([](const AnnotInfo &x) { return x.icon == QLatin1String(kEraLimitFlag); });
    check(fl.size() == 1 && fl.first().contents == QLatin1String("TP-21-001") && fl.first().set == QLatin1String("TP-21-001"),
          "limit flag carries the set name");
    // 19. Legend.
    if (QAction *a = action("Insert Legend"))
        a->trigger();
    QTest::qWait(200);
    check(annotsOf([](const AnnotInfo &x) { return x.icon == QLatin1String(kEraLegend); }).size() == 1, "legend inserted");
    // 20. Scale 1:100 in metres, then a 100 mm (paper) distance reads 10.00 m.
    v->clearAnnotSelection();
    whenModal([](QWidget *m) {
        for (auto *sp : m->findChildren<QDoubleSpinBox *>())
            if (sp->prefix().startsWith(QLatin1String("1 :")))
                sp->setValue(100);
        for (auto *cb : m->findChildren<QComboBox *>())
            if (cb->findText(QStringLiteral("m")) >= 0)
                cb->setCurrentText(QStringLiteral("m"));
        if (auto *d = qobject_cast<QDialog *>(m))
            d->accept();
    });
    if (QAction *a = action("Scale"))
        a->trigger();
    QTest::qWait(200);
    if (QAction *a = action("Distance"))
        a->trigger();
    const double mm100 = 100 / 25.4 * 72;
    QTest::mousePress(vp, Qt::LeftButton, Qt::NoModifier, at(150, 650));
    QTest::mouseMove(vp, at(150 + mm100 / 2, 650));
    QTest::mouseMove(vp, at(150 + mm100, 650));
    QTest::mouseRelease(vp, Qt::LeftButton, Qt::NoModifier, at(150 + mm100, 650));
    QTest::qWait(200);
    const auto ds = annotsOf([](const AnnotInfo &x) { return x.kind == AnnotKind::Distance; });
    check(ds.size() == 1 && ds.first().contents.startsWith(QLatin1String("10.0")) && ds.first().contents.endsWith(QLatin1String(" m")),
          qPrintable(QStringLiteral("distance at 1:100 reads ~10 m ('%1')").arg(ds.isEmpty() ? QString() : ds.first().contents)));
    // 21. Text stamp from the library, with name and date filled in.
    QAction *stampAct = action("Stamp");
    QAction *tpa = nullptr;
    if (stampAct && stampAct->menu())
        for (QAction *a : stampAct->menu()->actions())
            if (a->text().startsWith(QLatin1String("TEST PACK APPROVED")))
                tpa = a;
    check(tpa != nullptr, "stamp library has TEST PACK APPROVED");
    if (tpa)
        tpa->trigger();
    QTest::mouseClick(vp, Qt::LeftButton, Qt::NoModifier, at(700, 560));
    QTest::qWait(200);
    const auto ts = annotsOf([](const AnnotInfo &x) { return x.icon == QLatin1String(kEraTextStamp); });
    check(ts.size() == 1 && ts.first().contents.startsWith(QLatin1String("TEST PACK APPROVED\n"))
              && ts.first().contents.contains(QDate::currentDate().toString(QStringLiteral("dd/MM/yyyy"))),
          qPrintable(QStringLiteral("text stamp placed with the date ('%1')").arg(ts.isEmpty() ? QString() : ts.first().contents)));
    v->clearAnnotSelection();
    v->goToPoint(0, QPointF(450, 400), true);
    QTest::qWait(500);
    if (rb)
        rb->setCurrentTab(5);
    QTest::qWait(300);
    w.grab().save(out + QStringLiteral("/13_pid_tab.png"));

    if (QAction *a = action("Save"))
        a->trigger();
    QTest::qWait(150);
    check(!v->document()->isModified(), "P&ID markups saved");

    // 15. Printable comment summary.
    if (auto *cp = w.findChild<CommentsPane *>()) {
        cp->setView(v);
        const QString sum = out + QStringLiteral("/summary.pdf");
        check(cp->exportPdf(sum, &err), "comment summary written");
        DocPtr sd = PdfDocument::open(sum, &err);
        const QString st = sd ? sd->contentText(tctx(), 0).text : QString();
        // Text is checked where the platform font embeds with its text; the drawing is checked everywhere.
        printf("summary text found: %s\n", st.contains(QStringLiteral("HOLD POINT")) ? "yes" : "no");
        int ink = 0;
        if (sd) {
            DisplayListPtr dl = sd->displayList(tctx(), 0);
            const QRectF b = sd->pageBounds(0);
            const QImage img = PdfDocument::renderArea(tctx(), dl.get(), b, 1.5, 0, QRect(0, 0, int(b.width() * 1.5), int(b.height() * 1.5)));
            img.save(out + QStringLiteral("/12_summary.png"));
            for (int y = 0; y < img.height(); y += 2)
                for (int x = 0; x < img.width(); x += 2)
                    ink += img.pixelColor(x, y).lightness() < 128 ? 1 : 0;
        }
        check(sd && sd->pageCount() >= 1 && ink > 300, qPrintable(QStringLiteral("summary drawn (%1 dark samples)").arg(ink)));
    }

    // 16. OCR page check: "Check Pages First" lists the bad pages of weak.pdf, a double click opens the page, and
    // "Recognize Pages" starts the OCR dialog with them.
    const QString weakSrc = QFileInfo(QString::fromLocal8Bit(argv[1])).absolutePath() + QStringLiteral("/weak.pdf");
    if (QFileInfo::exists(weakSrc) && !OcrEngine::availableLanguages(OcrEngine::defaultTessdata()).isEmpty()) {
        const QString weak = out + QStringLiteral("/weak.pdf");
        QFile::remove(weak);
        QFile::copy(weakSrc, weak);
        w.openFile(weak);
        QTest::qWait(400);
        // Press a button in the OCR dialog when it opens.
        QString pagesShown;
        auto answer = [&](const QString &button, const QString &shot) {
            auto *t = new QTimer(&w);
            QObject::connect(t, &QTimer::timeout, &w, [&, t, button, shot] {
                auto *d = qobject_cast<OcrDialog *>(QApplication::activeModalWidget());
                if (!d)
                    return;
                t->stop();
                t->deleteLater();
                d->grab().save(out + shot);
                for (QLineEdit *e : d->findChildren<QLineEdit *>())
                    pagesShown = e->text();
                for (QPushButton *b : d->findChildren<QPushButton *>())
                    if (b->text().remove(QLatin1Char('&')) == button) {
                        b->click();
                        return;
                    }
                printf("FAIL no button %s\n", qPrintable(button));
                ++g_fails;
                d->reject();
            });
            t->start(100);
        };
        answer(QStringLiteral("Check Pages First"), QStringLiteral("/14_ocr_dialog.png"));
        if (QAction *a = action("Recognize Text (OCR)"))
            a->trigger();
        OcrReportDialog *rep = nullptr;
        for (int i = 0; i < 1200 && !(rep && rep->isVisible()); ++i) {
            QTest::qWait(100);
            rep = w.findChild<OcrReportDialog *>();
        }
        check(rep && rep->isVisible(), "page check opens the report");
        if (rep) {
            auto *list = rep->findChild<QTreeWidget *>();
            QStringList bad;
            for (int i = 0; i < list->topLevelItemCount(); ++i)
                bad << list->topLevelItem(i)->text(1);
            check(bad == QStringList({ QStringLiteral("2"), QStringLiteral("5"), QStringLiteral("6"), QStringLiteral("7"),
                                       QStringLiteral("9"), QStringLiteral("10") }),
                  qPrintable(QStringLiteral("pages listed: %1").arg(bad.join(QLatin1Char(' ')))));
            QTest::qWait(200);
            rep->grab().save(out + QStringLiteral("/15_ocr_report.png"));
            emit list->itemActivated(list->topLevelItem(2), 0);
            QTest::qWait(1200);
            PageView *wv = nullptr;
            for (PageView *x : w.findChildren<PageView *>())
                if (x->isVisible())
                    wv = x;
            check(wv && wv->currentPage() == 5, "double click goes to the page");
            w.grab().save(out + QStringLiteral("/16_ocr_page.png"));
            QString cerr;
            check(rep->writeCsv(out + QStringLiteral("/pages.csv"), &cerr), "page list saved as CSV");
            answer(QStringLiteral("Cancel"), QStringLiteral("/17_ocr_again.png"));
            for (QPushButton *b : rep->findChildren<QPushButton *>())
                if (b->text() == QLatin1String("Recognize Pages..."))
                    b->click();
            check(pagesShown == QLatin1String("2, 5-7, 9-10"), qPrintable(QStringLiteral("pages to read again: %1").arg(pagesShown)));
            rep->close();
        }
        check(QFileInfo(weak).size() == QFileInfo(weakSrc).size(), "the check does not change the file");
        // A real run on one bad page: the result opens as a new file and the report says how it went.
        for (int i = 0; i < 100 && !w.openFile(weak, 1); ++i)
            QTest::qWait(50);
        auto *pick = new QTimer(&w);
        QObject::connect(pick, &QTimer::timeout, &w, [&w, pick] {
            auto *d = qobject_cast<OcrDialog *>(QApplication::activeModalWidget());
            if (!d)
                return;
            pick->stop();
            pick->deleteLater();
            d->setPages({ 1 });
            for (QPushButton *b : d->findChildren<QPushButton *>())
                if (b->text().remove(QLatin1Char('&')) == QLatin1String("Recognize")) {
                    b->click();
                    return;
                }
        });
        pick->start(100);
        if (QAction *a = action("Recognize Text (OCR)"))
            a->trigger();
        for (int i = 0; i < 1200 && !(rep && rep->isVisible()); ++i)
            QTest::qWait(100);
        QTreeWidget *list = rep ? rep->findChild<QTreeWidget *>() : nullptr;
        check(rep && rep->isVisible() && rep->windowTitle() == QLatin1String("OCR Page Report") && list
                  && list->topLevelItemCount() == 1 && (list->topLevelItem(0)->text(2) == QLatin1String("Partly read")
                      || list->topLevelItem(0)->text(2) == QLatin1String("Read poorly")),
              "the report opens after OCR");
        check(QFileInfo::exists(out + QStringLiteral("/weak_OCR.pdf")), "OCR result saved as a new file");
        if (rep) {
            rep->grab().save(out + QStringLiteral("/18_ocr_result.png"));
            rep->close();
        }
    } else {
        printf("SKIP OCR page check (no language data next to the program)\n");
    }

    printf("FAILS %d\n", g_fails);
    w.close();
    return g_fails ? 1 : 0;
}
