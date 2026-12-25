#include "MainWindow.h"
#include "Ribbon.h"
#include "DocTab.h"
#include "PageView.h"
#include "Panes.h"
#include "SearchPane.h"
#include "CommentPanes.h"
#include "OcrDialog.h"
#include "OcrReportDialog.h"
#include "Icons.h"
#include "Theme.h"
#include "../platform/Platform.h"

#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QSpinBox>
#include <QDoubleSpinBox>
#include <QCheckBox>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QIntValidator>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenu>
#include <QMessageBox>
#include <QMimeData>
#include <QPainter>
#include <QPrintDialog>
#include <QPrinter>
#include <QProgressBar>
#include <QProgressDialog>
#include <QPushButton>
#include <QSettings>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <QtConcurrent>
#include <QtMath>
#include <QDirIterator>

namespace era {

namespace {
const int kMaxRecent = 20;
} // namespace

MainWindow::MainWindow(QWidget *parent)
    : QMainWindow(parent)
{
    setWindowTitle(QStringLiteral("PDF ERA"));
    setWindowIcon(Icons::appIcon());
    setAcceptDrops(true);
    resize(1440, 900);
    buildActions();
    buildCommentActions();
    buildCentral();
    buildEditActions();
    buildPidActions();
    buildRibbon();
    buildStatusBar();
    buildStartPage();
    connect(&m_ocrWatcher, &QFutureWatcher<OcrReport>::finished, this, [this] {
        const OcrReport r = m_ocrWatcher.result();
        const bool batch = m_ocrBatch;
        m_ocrBatch = false;
        m_ocrProgress->hide();
        m_ocrCancel->hide();
        m_ocrLabel->hide();
        m_ocrCancelFlag.reset();
        aOcr->setEnabled(true);
        aBatchOcr->setEnabled(true);
        if (r.cancelled) {
            statusBar()->showMessage(tr("OCR cancelled. The file was not changed."), 8000);
            return;
        }
        if (batch) {
            const int bad = OcrReportDialog::attentionCount(r);
            QMessageBox::information(this, tr("Batch OCR"),
                                     tr("Recognised %1 page(s), skipped %2 page(s) that already had text.\n"
                                        "Results were saved next to the originals as *_OCR.pdf.\n%3")
                                         .arg(r.pagesDone).arg(r.pagesSkipped).arg(r.error)
                                         + (bad ? tr("%n page(s) were not read well; the list follows.", nullptr, bad) : QString()));
            showOcrReport(r, QString());
            return;
        }
        if (r.checkOnly) {
            if (!r.error.isEmpty())
                QMessageBox::warning(this, tr("OCR"), tr("The pages could not be checked:\n%1").arg(r.error));
            else
                showOcrReport(r, m_ocrInput);
            return;
        }
        if (!r.error.isEmpty()) {
            QMessageBox::warning(this, tr("OCR"), tr("OCR failed:\n%1").arg(r.error));
            return;
        }
        if (r.output.isEmpty() || r.pagesDone == 0) {
            QMessageBox::information(this, tr("OCR"),
                                     tr("Nothing to recognise: %n page(s) already contain text.", nullptr,
                                        r.pagesSkipped));
            return;
        }
        QString finalPath = r.output;
        if (!m_ocrNewFile) {
            // Replace the original: close it first so Windows releases the file.
            for (int i = 1; i < m_tabs->count(); ++i) {
                auto *t = qobject_cast<DocTab *>(m_tabs->widget(i));
                if (t && QFileInfo(t->document()->path()) == QFileInfo(m_ocrInput)) {
                    m_tabs->removeTab(i);
                    t->deleteLater();
                    break;
                }
            }
            QApplication::processEvents();
            const QString backup = m_ocrInput + QStringLiteral(".era-bak");
            QFile::remove(backup);
            if (QFile::rename(m_ocrInput, backup) && QFile::rename(r.output, m_ocrInput)) {
                QFile::remove(backup);
                finalPath = m_ocrInput;
            } else {
                QFile::rename(backup, m_ocrInput);
                QMessageBox::warning(this, tr("OCR"),
                                     tr("The original file is locked by another program. The OCR result was saved as:\n%1")
                                         .arg(QDir::toNativeSeparators(r.output)));
            }
            TextIndex::invalidate(finalPath);
        }
        openFile(finalPath, m_ocrReopenPage);
        QString msg = tr("OCR finished: %1 page(s) recognised, %2 skipped, %3 words added.")
                          .arg(r.pagesDone)
                          .arg(r.pagesSkipped)
                          .arg(r.wordsWritten);
        if (r.hiddenRemoved > 0)
            msg += QLatin1Char(' ') + tr("Hidden text of an earlier OCR was replaced.");
        if (const int bad = OcrReportDialog::attentionCount(r))
            msg += QLatin1Char(' ') + tr("%n page(s) were not read well.", nullptr, bad);
        statusBar()->showMessage(msg, 15000);
        showOcrReport(r, finalPath);
    });

    QSettings st;
    restoreGeometry(st.value(QStringLiteral("window/geometry")).toByteArray());
    const int side = st.value(QStringLiteral("window/sidePane"), 1).toInt();
    setSidePane(side);
    m_search->setVisible(st.value(QStringLiteral("window/searchPane"), false).toBool());
    aPaneSearch->setChecked(m_search->isVisible());
    m_ribbon->setCurrentTab(0);
    updateActions();
    QTimer::singleShot(1500, this, &MainWindow::checkRecovery);
}

MainWindow::~MainWindow()
{
    if (m_ocrCancelFlag)
        m_ocrCancelFlag->store(true);
    m_ocrWatcher.waitForFinished();
}

QAction *MainWindow::act(const QString &text, const QString &icon, const QKeySequence &ks, const QString &tip)
{
    auto *a = new QAction(icon.isEmpty() ? QIcon() : Icons::get(icon), text, this);
    a->setProperty("eraIcon", icon);
    if (!ks.isEmpty()) {
        a->setShortcut(ks);
        a->setShortcutContext(Qt::WindowShortcut);
    }
    QString t = tip.isEmpty() ? QString(text).replace(QLatin1Char('\n'), QLatin1Char(' ')) : tip;
    if (!ks.isEmpty())
        t += QStringLiteral(" (%1)").arg(ks.toString(QKeySequence::NativeText));
    a->setToolTip(t);
    addAction(a);
    return a;
}

void MainWindow::buildActions()
{
    aOpen = act(tr("Open"), QStringLiteral("open"), QKeySequence::Open, tr("Open a PDF"));
    aSaveAs = act(tr("Save As"), QStringLiteral("save-as"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_S), tr("Save a copy"));
    aPrint = act(tr("Print"), QStringLiteral("print"), QKeySequence::Print);
    aProps = act(tr("Properties"), QStringLiteral("properties"), QKeySequence(Qt::CTRL | Qt::Key_D), tr("Document properties"));
    aClose = act(tr("Close"), QStringLiteral("close"), QKeySequence(Qt::CTRL | Qt::Key_W), tr("Close document"));
    aExit = act(tr("Exit"), QStringLiteral("exit"), QKeySequence(Qt::CTRL | Qt::Key_Q));

    aHand = act(tr("Hand"), QStringLiteral("hand"), QKeySequence(Qt::Key_H), tr("Hand tool"));
    aSelect = act(tr("Select Text"), QStringLiteral("select"), QKeySequence(Qt::Key_V), tr("Select text"));
    aSnapshot = act(tr("SnapShot"), QStringLiteral("snapshot"), QKeySequence(Qt::Key_G), tr("Copy an area as an image"));
    aMarquee = act(tr("Marquee Zoom"), QStringLiteral("marquee"), QKeySequence(Qt::Key_Z), tr("Drag a box to zoom (click = 2x, Alt+click = 1/2x)"));
    aLoupe = act(tr("Loupe"), QStringLiteral("loupe"), QKeySequence(Qt::Key_L), tr("Magnifier for small text"));
    m_toolGroup = new QActionGroup(this);
    for (QAction *a : { aHand, aSelect, aSnapshot, aMarquee, aLoupe }) {
        a->setCheckable(true);
        m_toolGroup->addAction(a);
    }
    aHand->setChecked(true);

    aZoomIn = act(tr("Zoom In"), QStringLiteral("zoom-in"), QKeySequence(Qt::CTRL | Qt::Key_Equal));
    aZoomOut = act(tr("Zoom Out"), QStringLiteral("zoom-out"), QKeySequence(Qt::CTRL | Qt::Key_Minus));
    aFitPage = act(tr("Fit Page"), QStringLiteral("fit-page"), QKeySequence(Qt::CTRL | Qt::Key_0));
    aFitWidth = act(tr("Fit Width"), QStringLiteral("fit-width"), QKeySequence(Qt::CTRL | Qt::Key_2));
    aActual = act(tr("Actual Size"), QStringLiteral("actual-size"), QKeySequence(Qt::CTRL | Qt::Key_1));
    aRotL = act(tr("Rotate Left"), QStringLiteral("rotate-ccw"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Minus), tr("Rotate view left"));
    aRotR = act(tr("Rotate Right"), QStringLiteral("rotate-cw"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_Equal), tr("Rotate view right"));

    aSingle = act(tr("Single Page"), QStringLiteral("single"));
    aContinuous = act(tr("Continuous"), QStringLiteral("continuous"));
    aFacing = act(tr("Facing"), QStringLiteral("facing"));
    aContFacing = act(tr("Continuous Facing"), QStringLiteral("continuous-facing"));
    m_layoutGroup = new QActionGroup(this);
    for (QAction *a : { aSingle, aContinuous, aFacing, aContFacing }) {
        a->setCheckable(true);
        m_layoutGroup->addAction(a);
    }
    aContinuous->setChecked(true);

    aFind = act(tr("Find"), QStringLiteral("search"), QKeySequence::Find, tr("Find in this document"));
    aSearch = act(tr("Advanced Search"), QStringLiteral("search-folder"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_F),
                  tr("Search this document, all open documents or a folder"));
    aFolderSearch = act(tr("Search Folder"), QStringLiteral("search-folder"), QKeySequence(), tr("Search every PDF in a folder"));
    aOcr = act(tr("Recognize Text (OCR)"), QStringLiteral("ocr"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_O),
               tr("Make scanned pages searchable"));
    aBatchOcr = act(tr("Batch OCR Folder"), QStringLiteral("ocr-batch"), QKeySequence(), tr("OCR every PDF in a folder"));
    aOcrReport = act(tr("OCR Page Report"), QStringLiteral("ocr-report"), QKeySequence(),
                     tr("Pages the last OCR or page check could not read well, and why"));
    aOcrReport->setEnabled(false);

    aFirst = act(tr("First Page"), QStringLiteral("first"), QKeySequence(Qt::CTRL | Qt::Key_Home));
    aPrev = act(tr("Previous Page"), QStringLiteral("prev"), QKeySequence(Qt::Key_Left));
    aNext = act(tr("Next Page"), QStringLiteral("next"), QKeySequence(Qt::Key_Right));
    aLast = act(tr("Last Page"), QStringLiteral("last"), QKeySequence(Qt::CTRL | Qt::Key_End));
    aGoTo = act(tr("Go to Page"), QString(), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_N));

    aPaneBookmarks = act(tr("Bookmarks"), QStringLiteral("bookmark"));
    aPanePages = act(tr("Page Thumbnails"), QStringLiteral("pages"));
    aPaneLayers = act(tr("Layers"), QStringLiteral("layers"));
    aPaneAttach = act(tr("Attachments"), QStringLiteral("attachment"));
    aPaneSearch = act(tr("Search Pane"), QStringLiteral("search"));
    aPaneSearch->setCheckable(true);

    aTheme = act(tr("Dark / Light"), QStringLiteral("theme"), QKeySequence(), tr("Switch between dark and light theme"));
    aFullScreen = act(tr("Full Screen"), QStringLiteral("new-window"), QKeySequence(Qt::Key_F11));
    aAbout = act(tr("About PDF ERA"), QStringLiteral("info"));
    aOpenWith = act(tr("Add to \"Open with\""), QStringLiteral("open"), QKeySequence(),
                    tr("List PDF ERA in the Windows \"Open with\" menu for PDF files"));
    aOpenWith->setCheckable(true);
    aOpenWith->setChecked(platform::isOpenWithRegistered());
#ifndef _WIN32
    aOpenWith->setVisible(false);
#endif
    aShortcuts = act(tr("Keyboard Shortcuts"), QStringLiteral("help"), QKeySequence(Qt::Key_F1));
    aCopy = act(tr("Copy"), QStringLiteral("copy"), QKeySequence(), tr("Copy selected text"));
    aSelectAll = act(tr("Select All"), QString(), QKeySequence::SelectAll, tr("Select all text on the page"));

    connect(aOpen, &QAction::triggered, this, &MainWindow::onOpen);
    connect(aSaveAs, &QAction::triggered, this, &MainWindow::onSaveAs);
    connect(aPrint, &QAction::triggered, this, &MainWindow::onPrint);
    connect(aProps, &QAction::triggered, this, &MainWindow::onProperties);
    connect(aClose, &QAction::triggered, this, [this] {
        if (m_tabs->currentIndex() > 0)
            onTabClose(m_tabs->currentIndex());
    });
    connect(aExit, &QAction::triggered, this, &QWidget::close);
    connect(m_toolGroup, &QActionGroup::triggered, this, [this](QAction *a) {
        PageView *v = currentView();
        if (!v)
            return;
        if (m_commentActs.contains(a)) {
            v->setKeepTool(aKeepTool->isChecked());
            v->setCommentTool(m_commentActs.value(a));
            return;
        }
        if (a == aHand) v->setTool(PageView::HandTool);
        else if (a == aSelect) v->setTool(PageView::SelectTextTool);
        else if (a == aSnapshot) v->setTool(PageView::SnapshotTool);
        else if (a == aMarquee) v->setTool(PageView::MarqueeZoomTool);
        else if (a == aLoupe) v->setTool(PageView::LoupeTool);
    });
    connect(aZoomIn, &QAction::triggered, this, [this] { if (auto v = currentView()) v->zoomIn(); });
    connect(aZoomOut, &QAction::triggered, this, [this] { if (auto v = currentView()) v->zoomOut(); });
    connect(aFitPage, &QAction::triggered, this, [this] { if (auto v = currentView()) v->setFitMode(PageView::FitPage); });
    connect(aFitWidth, &QAction::triggered, this, [this] { if (auto v = currentView()) v->setFitMode(PageView::FitWidth); });
    connect(aActual, &QAction::triggered, this, [this] { if (auto v = currentView()) v->setZoom(1.0); });
    connect(aRotL, &QAction::triggered, this, [this] { if (auto v = currentView()) v->rotateView(-90); });
    connect(aRotR, &QAction::triggered, this, [this] { if (auto v = currentView()) v->rotateView(90); });
    connect(m_layoutGroup, &QActionGroup::triggered, this, [this](QAction *a) {
        PageView *v = currentView();
        if (!v)
            return;
        v->setLayoutMode(a == aSingle ? PageView::SinglePage : a == aFacing ? PageView::Facing
                         : a == aContFacing ? PageView::ContinuousFacing : PageView::Continuous);
    });
    connect(aFind, &QAction::triggered, this, [this] { if (auto t = currentTab()) t->showFind(); });
    connect(aSearch, &QAction::triggered, this, [this] {
        m_search->show();
        aPaneSearch->setChecked(true);
        m_search->focusQuery();
    });
    connect(aFolderSearch, &QAction::triggered, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder to search"),
                                                            QSettings().value(QStringLiteral("search/folder")).toString());
        if (d.isEmpty())
            return;
        m_search->setFolder(d);
        m_search->show();
        aPaneSearch->setChecked(true);
        m_search->focusQuery();
    });
    connect(aOcr, &QAction::triggered, this, &MainWindow::onOcr);
    connect(aBatchOcr, &QAction::triggered, this, &MainWindow::onBatchOcr);
    connect(aOcrReport, &QAction::triggered, this, &MainWindow::onOcrReport);
    connect(aFirst, &QAction::triggered, this, [this] { if (auto v = currentView()) v->goToPage(0); });
    connect(aPrev, &QAction::triggered, this, [this] { if (auto v = currentView()) v->prevPage(); });
    connect(aNext, &QAction::triggered, this, [this] { if (auto v = currentView()) v->nextPage(); });
    connect(aLast, &QAction::triggered, this, [this] {
        if (auto v = currentView())
            v->goToPage(v->document()->pageCount() - 1);
    });
    connect(aGoTo, &QAction::triggered, this, [this] {
        if (m_pageEdit) {
            m_pageEdit->setFocus();
            m_pageEdit->selectAll();
        }
    });
    connect(aPaneBookmarks, &QAction::triggered, this, [this] { setSidePane(m_sideStack->currentIndex() == 0 && m_sideContainer->isVisible() ? -1 : 0); });
    connect(aPanePages, &QAction::triggered, this, [this] { setSidePane(m_sideStack->currentIndex() == 1 && m_sideContainer->isVisible() ? -1 : 1); });
    connect(aPaneLayers, &QAction::triggered, this, [this] { setSidePane(m_sideStack->currentIndex() == 2 && m_sideContainer->isVisible() ? -1 : 2); });
    connect(aPaneAttach, &QAction::triggered, this, [this] { setSidePane(m_sideStack->currentIndex() == 3 && m_sideContainer->isVisible() ? -1 : 3); });
    connect(aPaneSearch, &QAction::toggled, this, [this](bool on) { m_search->setVisible(on); });
    connect(aTheme, &QAction::triggered, this, &MainWindow::toggleTheme);
    connect(aFullScreen, &QAction::triggered, this, [this] {
        if (isFullScreen()) {
            showNormal();
            m_ribbon->show();
        } else {
            showFullScreen();
        }
    });
    connect(aAbout, &QAction::triggered, this, &MainWindow::showAbout);
    connect(aOpenWith, &QAction::triggered, this, &MainWindow::toggleOpenWith);
    connect(aShortcuts, &QAction::triggered, this, &MainWindow::showShortcuts);
    connect(aCopy, &QAction::triggered, this, [this] { if (auto v = currentView()) v->copySelection(); });
    connect(aSelectAll, &QAction::triggered, this, [this] {
        if (auto v = currentView()) {
            aSelect->setChecked(true);
            v->setTool(PageView::SelectTextTool);
            v->selectAllOnPage();
        }
    });
    auto *f3 = new QAction(this);
    f3->setShortcut(QKeySequence(Qt::Key_F3));
    addAction(f3);
    connect(f3, &QAction::triggered, this, [this] { if (auto t = currentTab()) emit t->findBar()->next(); });
    auto *sf3 = new QAction(this);
    sf3->setShortcut(QKeySequence(Qt::SHIFT | Qt::Key_F3));
    addAction(sf3);
    connect(sf3, &QAction::triggered, this, [this] { if (auto t = currentTab()) emit t->findBar()->prev(); });
    auto *nextTab = new QAction(this);
    nextTab->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Tab));
    addAction(nextTab);
    connect(nextTab, &QAction::triggered, this, [this] {
        if (m_tabs->count() > 1)
            m_tabs->setCurrentIndex((m_tabs->currentIndex() + 1) % m_tabs->count());
    });
    auto *ribbonToggle = new QAction(this);
    ribbonToggle->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_F1));
    addAction(ribbonToggle);
    connect(ribbonToggle, &QAction::triggered, this, [this] { m_ribbon->setCollapsed(!m_ribbon->isCollapsed()); });
}

void MainWindow::buildCommentActions()
{
    aFindTop = act(tr("Find..."), QStringLiteral("search"), QKeySequence(), tr("Find in this document (Ctrl+F)"));
    aSearchTop = act(tr("Search..."), QStringLiteral("search-folder"), QKeySequence(), tr("Search pane: this document, open documents or a folder"));
    connect(aFindTop, &QAction::triggered, aFind, &QAction::trigger);
    connect(aSearchTop, &QAction::triggered, aSearch, &QAction::trigger);
    aSave = act(tr("Save"), QStringLiteral("save"), QKeySequence::Save, tr("Save comments into the PDF (only the changes are appended)"));
    aUndo = act(tr("Undo"), QStringLiteral("undo"), QKeySequence::Undo);
    aRedo = act(tr("Redo"), QStringLiteral("redo"), QKeySequence(Qt::CTRL | Qt::Key_Y));
    connect(aSave, &QAction::triggered, this, &MainWindow::onSave);
    connect(aUndo, &QAction::triggered, this, [this] { if (auto t = currentTab()) t->document()->undo(); });
    connect(aRedo, &QAction::triggered, this, [this] { if (auto t = currentTab()) t->document()->redo(); });

    struct Def { const char *text; const char *icon; AnnotKind kind; const char *tip; };
    const Def defs[] = {
        { QT_TR_NOOP("Note"), "note", AnnotKind::Note, QT_TR_NOOP("Sticky note") },
        { QT_TR_NOOP("Highlight"), "highlight", AnnotKind::Highlight, QT_TR_NOOP("Highlight text (on a drawing without text: an area)") },
        { QT_TR_NOOP("Underline"), "underline", AnnotKind::Underline, nullptr },
        { QT_TR_NOOP("Strikeout"), "strikeout", AnnotKind::StrikeOut, nullptr },
        { QT_TR_NOOP("Squiggly"), "squiggly", AnnotKind::Squiggly, nullptr },
        { QT_TR_NOOP("Replace Text"), "replace-text", AnnotKind::ReplaceText, nullptr },
        { QT_TR_NOOP("Insert Text"), "insert-text", AnnotKind::InsertText, nullptr },
        { QT_TR_NOOP("Typewriter"), "typewriter", AnnotKind::Typewriter, QT_TR_NOOP("Text without a border") },
        { QT_TR_NOOP("Text Box"), "textbox", AnnotKind::TextBox, nullptr },
        { QT_TR_NOOP("Callout"), "callout", AnnotKind::Callout, QT_TR_NOOP("Press where the callout points, release where the text goes") },
        { QT_TR_NOOP("Line"), "line", AnnotKind::Line, QT_TR_NOOP("Shift: 0 / 45 / 90 degrees") },
        { QT_TR_NOOP("Arrow"), "arrow", AnnotKind::Arrow, QT_TR_NOOP("Shift: 0 / 45 / 90 degrees") },
        { QT_TR_NOOP("Polyline"), "polyline", AnnotKind::Polyline, QT_TR_NOOP("Click each vertex, double-click or Enter to finish; Shift: 0 / 45 / 90 degrees; Backspace: undo vertex") },
        { QT_TR_NOOP("Polygon"), "polygon", AnnotKind::Polygon, QT_TR_NOOP("Click each vertex, double-click or Enter to finish") },
        { QT_TR_NOOP("Rectangle"), "rectangle", AnnotKind::Rectangle, nullptr },
        { QT_TR_NOOP("Oval"), "oval", AnnotKind::Oval, nullptr },
        { QT_TR_NOOP("Cloud"), "cloud", AnnotKind::Cloud, QT_TR_NOOP("Revision cloud: click each corner, double-click to finish") },
        { QT_TR_NOOP("Pencil"), "pencil", AnnotKind::Pencil, nullptr },
        { QT_TR_NOOP("Highlight Area"), "area-highlight", AnnotKind::AreaHighlight, QT_TR_NOOP("Mark an area of the drawing") },
        { QT_TR_NOOP("Stamp"), "stamp", AnnotKind::Stamp, QT_TR_NOOP("Click or drag to place the stamp") },
    };
    for (const Def &d : defs) {
        QAction *a = act(tr(d.text), QString::fromLatin1(d.icon), QKeySequence(), d.tip ? tr(d.tip) : QString());
        a->setCheckable(true);
        m_toolGroup->addAction(a);
        m_commentActs.insert(a, d.kind);
        if (d.kind == AnnotKind::Stamp)
            aStamp = a;
    }
    // Stamp menu: the standard review stamps.
    auto *stampMenu = new QMenu(this);
    for (const QString &n : { QStringLiteral("Approved"), QStringLiteral("Experimental"), QStringLiteral("NotApproved"),
                              QStringLiteral("AsIs"), QStringLiteral("Expired"), QStringLiteral("NotForPublicRelease"),
                              QStringLiteral("Confidential"), QStringLiteral("Final"), QStringLiteral("Sold"),
                              QStringLiteral("Departmental"), QStringLiteral("ForComment"), QStringLiteral("TopSecret"),
                              QStringLiteral("Draft"), QStringLiteral("ForPublicRelease") }) {
        QAction *sa = stampMenu->addAction(n);
        connect(sa, &QAction::triggered, this, [this, n] {
            if (auto v = currentView()) {
                v->setStampName(n);
                aStamp->setChecked(true);
                v->setCommentTool(AnnotKind::Stamp);
            }
        });
    }
    aStamp->setMenu(stampMenu);

    aKeepTool = act(tr("Keep Tool Selected"), QStringLiteral("keep-tool"), QKeySequence(), tr("Stay on the comment tool after each comment"));
    aKeepTool->setCheckable(true);
    aKeepTool->setChecked(QSettings().value(QStringLiteral("comments/keepTool"), false).toBool());
    connect(aKeepTool, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("comments/keepTool"), on);
        for (int i = 1; i < m_tabs->count(); ++i)
            if (auto *t = qobject_cast<DocTab *>(m_tabs->widget(i)))
                t->view()->setKeepTool(on);
    });
    aPaneComments = act(tr("Comments Pane"), QStringLiteral("comments"), QKeySequence(), tr("List of all comments"));
    connect(aPaneComments, &QAction::triggered, this, [this] {
        setSidePane(m_sideStack->currentIndex() == 4 && m_sideContainer->isVisible() ? -1 : 4);
    });
    aPaneFormat = act(tr("Properties"), QStringLiteral("properties"), QKeySequence(Qt::CTRL | Qt::Key_J), tr("Properties pane"));
    aPaneFormat->setCheckable(true);
    connect(aPaneFormat, &QAction::toggled, this, [this](bool on) { showFormatPane(on); });
    aSummarize = act(tr("Summarize Comments"), QStringLiteral("summarize"), QKeySequence(), tr("Export all comments to a CSV table"));
    connect(aSummarize, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        const QString def = QFileInfo(t->document()->path()).absolutePath() + QLatin1Char('/')
                            + QFileInfo(t->document()->path()).completeBaseName() + QStringLiteral(" - comments.csv");
        const QString f = QFileDialog::getSaveFileName(this, tr("Summarize comments"), def, tr("CSV (*.csv)"));
        if (f.isEmpty())
            return;
        m_comments->setView(t->view());
        QString err;
        if (m_comments->exportCsv(f, &err))
            statusBar()->showMessage(tr("Comment summary written to %1").arg(QDir::toNativeSeparators(f)), 6000);
        else
            QMessageBox::warning(this, tr("Summarize comments"), err);
    });
    aDeleteComment = act(tr("Delete"), QStringLiteral("delete"), QKeySequence(), tr("Delete the selected comments (Del)"));
    connect(aDeleteComment, &QAction::triggered, this, [this] { if (auto v = currentView()) v->deleteSelectedAnnots(); });
    aGroup = act(tr("Group"), QStringLiteral("group"), QKeySequence(Qt::CTRL | Qt::Key_G), tr("Group the selected comments"));
    aUngroup = act(tr("Ungroup"), QStringLiteral("ungroup"), QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_G));
    connect(aGroup, &QAction::triggered, this, [this] { if (auto v = currentView()) v->groupSelectedAnnots(true); });
    connect(aUngroup, &QAction::triggered, this, [this] { if (auto v = currentView()) v->groupSelectedAnnots(false); });
    aCopyComments = new QAction(this);
    aCopyComments->setShortcut(QKeySequence(Qt::CTRL | Qt::ALT | Qt::Key_C));
    aPasteComments = new QAction(tr("Paste comments"), this);
    aPasteComments->setShortcut(QKeySequence::Paste);
    addAction(aPasteComments);
    connect(aPasteComments, &QAction::triggered, this, [this] { if (auto v = currentView()) v->pasteAnnots(); });
}

void MainWindow::showFormatPane(bool on)
{
    m_format->setVisible(on);
    if (aPaneFormat->isChecked() != on) {
        aPaneFormat->blockSignals(true);
        aPaneFormat->setChecked(on);
        aPaneFormat->blockSignals(false);
    }
    QSettings().setValue(QStringLiteral("window/formatPane"), on);
}

void MainWindow::updateTabTitle(DocTab *t)
{
    const int i = m_tabs->indexOf(t);
    if (i < 0)
        return;
    const QString name = QFileInfo(t->document()->path()).fileName();
    const bool dirty = t->document()->isModified();
    m_tabs->setTabText(i, dirty ? name + QStringLiteral(" *") : name);
    m_tabs->setTabToolTip(i, QDir::toNativeSeparators(t->document()->path()));
    if (t == currentTab()) {
        m_titleLabel->setText(dirty ? name + QStringLiteral(" *") : name);
        setWindowTitle(QStringLiteral("%1%2 - PDF ERA").arg(name, dirty ? QStringLiteral(" *") : QString()));
    }
}

bool MainWindow::confirmClose(int index)
{
    auto *t = qobject_cast<DocTab *>(m_tabs->widget(index));
    if (!t || !t->document()->isModified())
        return true;
    m_tabs->setCurrentIndex(index);
    const auto r = QMessageBox::question(this, tr("Unsaved comments"),
                                         tr("Save the changes to %1?").arg(QFileInfo(t->document()->path()).fileName()),
                                         QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (r == QMessageBox::Cancel)
        return false;
    if (r == QMessageBox::Save) {
        QString err;
        if (!t->document()->save(QString(), true, &err)) {
            QMessageBox::warning(this, tr("Save"), tr("Could not save: %1").arg(err));
            return false;
        }
    }
    return true;
}

void MainWindow::onSave()
{
    DocTab *t = currentTab();
    if (!t || !t->document()->canEditComments())
        return;
    if (!t->document()->isModified()) {
        statusBar()->showMessage(tr("No changes to save"), 3000);
        return;
    }
    QElapsedTimer tm;
    tm.start();
    QString err;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = t->document()->save(QString(), true, &err);
    QApplication::restoreOverrideCursor();
    if (!ok)
        QMessageBox::warning(this, tr("Save"), tr("Could not save %1\n%2").arg(QDir::toNativeSeparators(t->document()->path()), err));
    else if (!err.isEmpty())
        QMessageBox::information(this, tr("Save"), err);
    else
        statusBar()->showMessage(tr("Saved in %1 s").arg(tm.elapsed() / 1000.0, 0, 'f', 1), 4000);
    if (ok)
        dropRecovery(t->document()->path());
    updateTabTitle(t);
    // The search index must see the saved comments.
    TextIndex::invalidate(t->document()->path());
}

void MainWindow::buildRibbon()
{
    auto *top = new QWidget(this);
    auto *tv = new QVBoxLayout(top);
    tv->setContentsMargins(0, 0, 0, 0);
    tv->setSpacing(0);

    // Quick access row: app mark, quick buttons, document title, search box.
    auto *quick = new QWidget(top);
    quick->setObjectName(QStringLiteral("QuickBar"));
    quick->setAttribute(Qt::WA_StyledBackground);
    auto *qh = new QHBoxLayout(quick);
    qh->setContentsMargins(6, 2, 6, 1);
    qh->setSpacing(1);
    auto *logo = new QLabel(quick);
    logo->setPixmap(Icons::appIcon().pixmap(20, 20));
    qh->addWidget(logo);
    qh->addSpacing(6);
    for (QAction *a : { aOpen, aSave, aPrint, aUndo, aRedo }) {
        auto *b = new QToolButton(quick);
        b->setDefaultAction(a);
        b->setIconSize(QSize(18, 18));
        qh->addWidget(b);
    }
    qh->addStretch(1);
    // Document title centred in the title row, as in PDF-XChange.
    m_titleLabel = new QLabel(QStringLiteral("PDF ERA"), quick);
    m_titleLabel->setObjectName(QStringLiteral("QuickTitle"));
    qh->addWidget(m_titleLabel);
    qh->addStretch(1);
    m_topSearch = new QLineEdit(quick);
    m_topSearch->setObjectName(QStringLiteral("TopSearch"));
    m_topSearch->setPlaceholderText(tr("Quick search (Ctrl+Enter: all files)"));
    m_topSearch->setClearButtonEnabled(true);
    m_topSearch->addAction(Icons::get(QStringLiteral("search")), QLineEdit::LeadingPosition);
    qh->addWidget(m_topSearch);
    qh->addSpacing(6);
    auto *themeBtn = new QToolButton(quick);
    themeBtn->setDefaultAction(aTheme);
    themeBtn->setIconSize(QSize(18, 18));
    qh->addWidget(themeBtn);
    connect(m_topSearch, &QLineEdit::returnPressed, this, [this] {
        const QString t = m_topSearch->text();
        if (QApplication::keyboardModifiers() & Qt::ControlModifier || !currentTab()) {
            m_search->show();
            aPaneSearch->setChecked(true);
            m_search->focusQuery(t);
            QMetaObject::invokeMethod(m_search, "start", Qt::QueuedConnection);
        } else {
            currentTab()->showFind(t);
        }
    });
    tv->addWidget(quick);

    m_ribbon = new Ribbon(top);
    auto *fileAct = new QAction(tr("File"), this);
    auto *fileMenu = new QMenu(this);
    fileMenu->addAction(aOpen);
    auto *recentMenu = fileMenu->addMenu(Icons::get(QStringLiteral("recent")), tr("Recent Files"));
    connect(recentMenu, &QMenu::aboutToShow, this, [this, recentMenu] {
        recentMenu->clear();
        const QStringList r = recentFiles();
        for (const QString &f : r) {
            QAction *a = recentMenu->addAction(QDir::toNativeSeparators(f));
            connect(a, &QAction::triggered, this, [this, f] { openFile(f); });
        }
        if (r.isEmpty())
            recentMenu->addAction(tr("(none)"))->setEnabled(false);
    });
    fileMenu->addAction(aSave);
    fileMenu->addAction(aSaveAs);
    fileMenu->addAction(aPrint);
    fileMenu->addSeparator();
    fileMenu->addAction(aProps);
    fileMenu->addAction(aClose);
    fileMenu->addSeparator();
    fileMenu->addAction(aExit);
    fileAct->setMenu(fileMenu);
    m_ribbon->setFileMenuAction(fileAct);

    QHash<AnnotKind, QAction *> by;
    for (auto it = m_commentActs.cbegin(); it != m_commentActs.cend(); ++it)
        if (it.key() != aLineHighlight && it.key() != aLimitFlag) // P&ID variants of Polyline / Stamp
            by.insert(it.value(), it.key());

    // Home: the everyday tools, as in PDF-XChange.
    RibbonPage *home = m_ribbon->addTab(tr("Home"));
    home->beginGroup(tr("Tools"));
    home->addSmallColumn({ aHand, aSelect, aSnapshot });
    home->beginGroup(tr("Comment"));
    home->addSmallColumn({ by[AnnotKind::Typewriter], by[AnnotKind::Note], by[AnnotKind::Highlight] });
    home->addSmallColumn({ by[AnnotKind::Polyline], by[AnnotKind::Cloud], by[AnnotKind::Stamp] });
    home->beginGroup(tr("Zoom"));
    home->addLarge(aZoomIn);
    home->addLarge(aZoomOut);
    home->addSmallColumn({ aActual, aFitPage, aFitWidth });
    home->beginGroup(tr("View"));
    home->addSmallColumn({ aMarquee, aLoupe, aRotR });
    home->beginGroup(tr("Find"));
    home->addLarge(aFind);
    home->addLarge(aSearch);
    home->beginGroup(tr("Convert"));
    home->addLarge(aOcr);
    home->finish();

    // View.
    RibbonPage *view = m_ribbon->addTab(tr("View"));
    view->beginGroup(tr("Tools"));
    view->addSmallColumn({ aHand, aSelect, aSnapshot });
    view->beginGroup(tr("Page Display"));
    view->addIconGrid({ aSingle, aContinuous, aFacing, aContFacing }, 2);
    view->beginGroup(tr("Zoom"));
    view->addLarge(aZoomIn);
    view->addLarge(aZoomOut);
    view->addSmallColumn({ aActual, aFitPage, aFitWidth });
    view->addSmallColumn({ aMarquee, aLoupe });
    view->beginGroup(tr("Rotate View"));
    view->addSmallColumn({ aRotL, aRotR });
    view->beginGroup(tr("Panes"));
    view->addSmallColumn({ aPaneBookmarks, aPanePages, aPaneLayers });
    view->addSmallColumn({ aPaneAttach, aPaneComments, aPaneSearch });
    view->addSmallColumn({ aPaneFormat });
    view->beginGroup(tr("Window"));
    view->addLarge(aTheme);
    view->addLarge(aFullScreen);
    view->finish();

    // Comment: PDF-XChange's groups (Tools, Text, Note, Text Markup, Drawing, Manage Comments).
    RibbonPage *comment = m_ribbon->addTab(tr("Comment"));
    comment->beginGroup(tr("Tools"));
    comment->addSmallColumn({ aHand, aSelect, aKeepTool });
    comment->beginGroup(tr("Text"));
    comment->addSmallColumn({ by[AnnotKind::Typewriter], by[AnnotKind::TextBox], by[AnnotKind::Callout] });
    comment->beginGroup(tr("Note"));
    comment->addSmallColumn({ by[AnnotKind::Note] });
    comment->beginGroup(tr("Text Markup"));
    comment->addSmallColumn({ by[AnnotKind::Highlight], by[AnnotKind::AreaHighlight] });
    comment->addSmallColumn({ by[AnnotKind::Underline], by[AnnotKind::StrikeOut], by[AnnotKind::Squiggly] });
    comment->addSmallColumn({ by[AnnotKind::ReplaceText], by[AnnotKind::InsertText] });
    comment->beginGroup(tr("Drawing"));
    comment->addIconGrid({ by[AnnotKind::Line], by[AnnotKind::Arrow], by[AnnotKind::Rectangle], by[AnnotKind::Oval],
                           by[AnnotKind::Polygon], by[AnnotKind::Cloud] });
    comment->addSmallColumn({ by[AnnotKind::Polyline], by[AnnotKind::Pencil] });
    comment->addLarge(aStamp);
    comment->beginGroup(tr("Edit"));
    comment->addSmallColumn({ aUndo, aRedo, aDeleteComment });
    comment->addSmallColumn({ aGroup, aUngroup });
    comment->beginGroup(tr("Manage Comments"));
    comment->addLarge(aSummarize);
    comment->addSmallColumn({ aImportComments, aExportComments, aSummaryPdf });
    comment->addSmallColumn({ aFlatten, aPaneComments, aPaneFormat });
    comment->finish();

    // Edit: page content, as PDF-XChange's Edit tab.
    RibbonPage *edit = m_ribbon->addTab(tr("Edit"));
    edit->beginGroup(tr("Tools"));
    edit->addSmallColumn({ aHand, aSelect, aKeepTool });
    edit->beginGroup(tr("Content"));
    edit->addLarge(aEditText);
    edit->addLarge(aAddText);
    edit->addLarge(aAddImage);
    edit->beginGroup(tr("Remove"));
    edit->addLarge(aWhiteout);
    edit->beginGroup(tr("Comments"));
    edit->addSmallColumn({ aFlatten, aUndo, aRedo });
    edit->finish();

    // Organize: pages, as PDF-XChange's Organize tab.
    RibbonPage *organize = m_ribbon->addTab(tr("Organize"));
    organize->beginGroup(tr("Insert"));
    organize->addLarge(aInsertBlank);
    organize->addLarge(aInsertFile);
    organize->beginGroup(tr("Pages"));
    organize->addLarge(aDeletePages);
    organize->addLarge(aExtractPages);
    organize->addSmallColumn({ aRotPagesL, aRotPagesR, aMovePages });
    organize->beginGroup(tr("Page Size"));
    organize->addLarge(aCropTool);
    organize->beginGroup(tr("View"));
    organize->addLarge(aPanePages);
    organize->addSmallColumn({ aUndo, aRedo, aSave });
    organize->finish();

    buildPidTab();

    // Convert.
    RibbonPage *convert = m_ribbon->addTab(tr("Convert"));
    convert->beginGroup(tr("OCR"));
    convert->addLarge(aOcr);
    convert->addLarge(aBatchOcr);
    convert->addLarge(aOcrReport);
    convert->finish();

    // Bookmarks.
    RibbonPage *bookmarks = m_ribbon->addTab(tr("Bookmarks"));
    bookmarks->beginGroup(tr("Panes"));
    bookmarks->addLarge(aPaneBookmarks);
    bookmarks->addLarge(aPaneLayers);
    bookmarks->finish();

    // Help.
    RibbonPage *help = m_ribbon->addTab(tr("Help"));
    help->beginGroup(tr("Help"));
    help->addLarge(aShortcuts);
    help->addLarge(aAbout);
    help->beginGroup(tr("Windows"));
    help->addLarge(aOpenWith);
    help->finish();

    // Format: contextual, shown while a comment is selected or a comment tool is active.
    RibbonPage *format = m_ribbon->addContextTab(tr("Format"));
    m_formatCtl = new FormatControls(this);
    format->beginGroup(tr("Style"));
    m_formatCtl->stroke->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_formatCtl->fill->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    format->addWidgetColumn({ m_formatCtl->stroke, m_formatCtl->fill, m_formatCtl->opacity });
    format->beginGroup(tr("Line"));
    format->addWidgetColumn({ m_formatCtl->width, m_formatCtl->dash, m_formatCtl->cloud });
    format->beginGroup(tr("Line Endings"));
    format->addWidgetColumn({ m_formatCtl->start, m_formatCtl->end });
    format->beginGroup(tr("Text"));
    format->addWidgetColumn({ m_formatCtl->fontSize });
    format->beginGroup(tr("Arrange"));
    format->addSmallColumn({ aGroup, aUngroup, aDeleteComment });
    format->beginGroup(tr("Properties"));
    format->addLarge(aPaneFormat);
    format->finish();
    connect(m_formatCtl, &FormatControls::activeChanged, this, [this](bool on) {
        const bool was = m_ribbon->contextTabVisible();
        m_ribbon->setContextTabVisible(on, on && !was && m_ribbon->currentTab() == 2);
    });

    // Right end of the tab row, as PDF-XChange's Find... / Search...
    m_ribbon->addTrailingAction(aFindTop);
    m_ribbon->addTrailingAction(aSearchTop);

    tv->addWidget(m_ribbon);
    setMenuWidget(top);
}

void MainWindow::buildCentral()
{
    auto *central = new QWidget(this);
    auto *h = new QHBoxLayout(central);
    h->setContentsMargins(0, 0, 0, 0);
    h->setSpacing(0);

    m_sideBar = new QWidget(central);
    m_sideBar->setObjectName(QStringLiteral("SideBar"));
    m_sideBar->setAttribute(Qt::WA_StyledBackground);
    m_sideBar->setFixedWidth(40);
    auto *sv = new QVBoxLayout(m_sideBar);
    sv->setContentsMargins(3, 6, 3, 6);
    sv->setSpacing(4);
    const QVector<QPair<QAction *, int>> sideActs = { { aPaneBookmarks, 0 }, { aPanePages, 1 }, { aPaneLayers, 2 },
                                                      { aPaneAttach, 3 }, { aPaneComments, 4 } };
    for (const auto &p : sideActs) {
        auto *b = new QToolButton(m_sideBar);
        b->setIcon(p.first->icon());
        b->setToolTip(p.first->toolTip());
        b->setIconSize(QSize(22, 22));
        b->setCheckable(true);
        const int idx = p.second;
        connect(b, &QToolButton::clicked, this, [this, idx] {
            setSidePane(m_sideStack->currentIndex() == idx && m_sideContainer->isVisible() ? -1 : idx);
        });
        sv->addWidget(b);
        m_sideButtons << b;
    }
    sv->addStretch();
    h->addWidget(m_sideBar);

    m_splitter = new QSplitter(Qt::Horizontal, central);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->setHandleWidth(3);

    m_sideContainer = new QWidget(m_splitter);
    auto *sc = new QVBoxLayout(m_sideContainer);
    sc->setContentsMargins(0, 0, 0, 0);
    m_sideStack = new QStackedWidget(m_sideContainer);
    m_bookmarks = new BookmarksPane(m_sideStack);
    m_thumbs = new ThumbnailsPane(m_sideStack);
    m_layers = new LayersPane(m_sideStack);
    m_attachments = new AttachmentsPane(m_sideStack);
    m_sideStack->addWidget(m_bookmarks);
    m_sideStack->addWidget(m_thumbs);
    m_sideStack->addWidget(m_layers);
    m_sideStack->addWidget(m_attachments);
    m_comments = new CommentsPane(m_sideStack);
    m_sideStack->addWidget(m_comments);
    sc->addWidget(m_sideStack);
    // Tabs of the opened panes along the bottom, as in PDF-XChange.
    m_paneTabs = new QTabBar(m_sideContainer);
    m_paneTabs->setObjectName(QStringLiteral("PaneTabs"));
    m_paneTabs->setTabsClosable(true);
    m_paneTabs->setDrawBase(false);
    m_paneTabs->setExpanding(false);
    m_paneTabs->setElideMode(Qt::ElideRight);
    m_paneTabs->setMinimumHeight(24);
    sc->addWidget(m_paneTabs);
    connect(m_paneTabs, &QTabBar::tabBarClicked, this, [this](int i) {
        if (i >= 0)
            setSidePane(m_paneTabs->tabData(i).toInt());
    });
    connect(m_paneTabs, &QTabBar::tabCloseRequested, this, [this](int i) {
        const int pane = m_paneTabs->tabData(i).toInt();
        m_paneTabs->removeTab(i);
        if (pane == m_sideStack->currentIndex())
            setSidePane(m_paneTabs->count() ? m_paneTabs->tabData(qMax(0, i - 1)).toInt() : -1);
    });
    m_sideContainer->setMinimumWidth(180);

    m_tabs = new QTabWidget(m_splitter);
    m_tabs->setObjectName(QStringLiteral("DocTabs"));
    m_tabs->setDocumentMode(true);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setElideMode(Qt::ElideMiddle);
    m_tabs->tabBar()->setExpanding(false);
    {
        auto *corner = new QWidget(m_tabs);
        corner->setObjectName(QStringLiteral("DocTabCorner"));
        corner->setAttribute(Qt::WA_StyledBackground);
        auto *ch = new QHBoxLayout(corner);
        ch->setContentsMargins(0, 0, 2, 0);
        ch->setSpacing(0);
        auto *plus = new QToolButton(corner);
        plus->setText(QStringLiteral("+"));
        plus->setToolTip(tr("Open a document"));
        connect(plus, &QToolButton::clicked, aOpen, &QAction::trigger);
        auto *closeDoc = new QToolButton(corner);
        closeDoc->setText(QStringLiteral("✕"));
        closeDoc->setToolTip(tr("Close the document (Ctrl+W)"));
        connect(closeDoc, &QToolButton::clicked, aClose, &QAction::trigger);
        ch->addWidget(plus);
        ch->addStretch();
        ch->addWidget(closeDoc);
        m_tabs->setCornerWidget(corner, Qt::TopRightCorner);
    }
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onTabChanged);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::onTabClose);
    connect(m_tabs->tabBar(), &QTabBar::tabBarClicked, this, [this](int i) {
        if (QApplication::mouseButtons() & Qt::MiddleButton && i > 0)
            onTabClose(i);
    });

    m_search = new SearchPane(m_splitter);
    m_search->setMinimumWidth(260);
    m_search->hide();

    m_format = new PropertiesPane(m_splitter);
    m_format->setMinimumWidth(240);
    m_format->hide();
    connect(m_format, &PropertiesPane::closeRequested, this, [this] { showFormatPane(false); });

    m_splitter->addWidget(m_sideContainer);
    m_splitter->addWidget(m_tabs);
    m_splitter->addWidget(m_search);
    m_splitter->addWidget(m_format);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setStretchFactor(2, 0);
    m_splitter->setStretchFactor(3, 0);
    m_splitter->setSizes({ 240, 1000, 340, 280 });
    const QByteArray state = QSettings().value(QStringLiteral("window/splitter")).toByteArray();
    if (!state.isEmpty())
        m_splitter->restoreState(state);
    h->addWidget(m_splitter, 1);
    setCentralWidget(central);

    connect(m_bookmarks, &BookmarksPane::pageRequested, this, [this](int p) { if (auto v = currentView()) v->goToPage(p); });
    connect(m_thumbs, &ThumbnailsPane::pageRequested, this, [this](int p) { if (auto v = currentView()) v->goToPage(p); });
    connect(m_search, &SearchPane::hitActivated, this, &MainWindow::onSearchHit);
}

void MainWindow::setSidePane(int index)
{
    if (index < 0) {
        m_sideContainer->hide();
    } else {
        m_sideStack->setCurrentIndex(index);
        m_sideContainer->show();
        static const char *names[] = { QT_TR_NOOP("Bookmarks"), QT_TR_NOOP("Thumbnails"), QT_TR_NOOP("Layers"),
                                       QT_TR_NOOP("Attachments"), QT_TR_NOOP("Comments") };
        int tab = -1;
        for (int i = 0; i < m_paneTabs->count(); ++i)
            if (m_paneTabs->tabData(i).toInt() == index)
                tab = i;
        if (tab < 0 && index < 5) {
            tab = m_paneTabs->addTab(tr(names[index]));
            m_paneTabs->setTabData(tab, index);
        }
        if (tab >= 0)
            m_paneTabs->setCurrentIndex(tab);
        if (index == 1)
            if (auto v = currentView())
                m_thumbs->setCurrent(v->currentPage(), v->visibleAreaOnPage(v->currentPage()));
        if (index == 4)
            m_comments->reload();
    }
    for (int i = 0; i < m_sideButtons.size(); ++i)
        m_sideButtons[i]->setChecked(index == i && m_sideContainer->isVisible());
    QSettings().setValue(QStringLiteral("window/sidePane"), index);
}

void MainWindow::buildStatusBar()
{
    QStatusBar *sb = statusBar();
    sb->setSizeGripEnabled(true);
    m_ocrLabel = new QLabel(sb);
    m_ocrProgress = new QProgressBar(sb);
    m_ocrProgress->setFixedWidth(160);
    m_ocrCancel = new QToolButton(sb);
    m_ocrCancel->setText(tr("Cancel OCR"));
    m_ocrCancel->setIcon(Icons::get(QStringLiteral("close")));
    m_ocrCancel->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connect(m_ocrCancel, &QToolButton::clicked, this, [this] {
        if (m_ocrCancelFlag)
            m_ocrCancelFlag->store(true);
        m_ocrLabel->setText(tr("Cancelling..."));
    });
    // PDF-XChange layout: Options at the left, page navigation in the middle, view modes and zoom at the right.
    auto *bar = new QWidget(sb);
    auto *h = new QHBoxLayout(bar);
    h->setContentsMargins(2, 0, 4, 0);
    h->setSpacing(2);
    auto *options = new QToolButton(bar);
    options->setText(tr("Options..."));
    options->setIcon(Icons::get(QStringLiteral("properties")));
    options->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    options->setPopupMode(QToolButton::InstantPopup);
    auto *optMenu = new QMenu(options);
    optMenu->addActions({ aSingle, aContinuous, aFacing, aContFacing });
    optMenu->addSeparator();
    optMenu->addActions({ aRotL, aRotR });
    optMenu->addSeparator();
    optMenu->addAction(aTheme);
    optMenu->addAction(aOpenWith);
    options->setMenu(optMenu);
    h->addWidget(options);
    m_msgLabel = new QLabel(bar);
    m_msgLabel->setMinimumWidth(40);
    h->addWidget(m_msgLabel, 0);
    connect(sb, &QStatusBar::messageChanged, m_msgLabel, &QLabel::setText);
    h->addWidget(m_ocrLabel);
    h->addWidget(m_ocrProgress);
    h->addWidget(m_ocrCancel);
    h->addStretch(1);
    auto btn = [bar, h](QAction *a) {
        auto *b = new QToolButton(bar);
        b->setDefaultAction(a);
        b->setIconSize(QSize(16, 16));
        h->addWidget(b);
        return b;
    };
    btn(aFirst);
    btn(aPrev);
    m_pageEdit = new QLineEdit(bar);
    m_pageEdit->setFixedWidth(80);
    m_pageEdit->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    m_pageEdit->setToolTip(tr("Page number (Ctrl+Shift+N)"));
    h->addWidget(m_pageEdit);
    m_pageCount = new QLabel(QStringLiteral("/ 0"), bar);
    h->addWidget(m_pageCount);
    btn(aNext);
    btn(aLast);
    h->addStretch(1);
    for (QAction *a : { aSingle, aContinuous, aFacing, aContFacing })
        btn(a);
    h->addSpacing(8);
    m_zoomCombo = new QComboBox(bar);
    m_zoomCombo->setEditable(true);
    m_zoomCombo->setFixedWidth(86);
    m_zoomCombo->addItems({ QStringLiteral("10%"), QStringLiteral("25%"), QStringLiteral("50%"), QStringLiteral("75%"),
                            QStringLiteral("100%"), QStringLiteral("125%"), QStringLiteral("150%"), QStringLiteral("200%"),
                            QStringLiteral("400%"), QStringLiteral("800%"), QStringLiteral("1600%"),
                            QStringLiteral("3200%"), QStringLiteral("6400%"), tr("Fit Page"), tr("Fit Width") });
    h->addWidget(m_zoomCombo);
    auto roundBtn = [bar, h](const QString &icon, QAction *a) {
        auto *b = new QToolButton(bar);
        b->setIcon(Icons::get(icon));
        b->setToolTip(a->toolTip().isEmpty() ? a->text() : a->toolTip());
        b->setIconSize(QSize(16, 16));
        QObject::connect(b, &QToolButton::clicked, a, &QAction::trigger);
        h->addWidget(b);
    };
    roundBtn(QStringLiteral("zoom-minus"), aZoomOut);
    m_zoomSlider = new QSlider(Qt::Horizontal, bar);
    m_zoomSlider->setRange(0, 1000);
    m_zoomSlider->setFixedWidth(120);
    h->addWidget(m_zoomSlider);
    roundBtn(QStringLiteral("zoom-plus"), aZoomIn);
    m_ocrLabel->hide();
    m_ocrProgress->hide();
    m_ocrCancel->hide();
    sb->addPermanentWidget(bar, 1);

    connect(m_pageEdit, &QLineEdit::returnPressed, this, [this] {
        PageView *v = currentView();
        if (!v)
            return;
        bool ok = false;
        const int p = m_pageEdit->text().trimmed().toInt(&ok);
        if (ok)
            v->goToPage(p - 1);
        v->setFocus();
    });
    // Slider: logarithmic 1% .. 6400%
    connect(m_zoomSlider, &QSlider::valueChanged, this, [this](int val) {
        if (m_updatingZoom)
            return;
        if (auto v = currentView())
            v->setZoom(qPow(10.0, -2.0 + val / 1000.0 * (std::log10(64.0) + 2.0)));
    });
    auto applyCombo = [this](const QString &t) {
        PageView *v = currentView();
        if (!v || m_updatingZoom)
            return;
        if (t == tr("Fit Page"))
            v->setFitMode(PageView::FitPage);
        else if (t == tr("Fit Width"))
            v->setFitMode(PageView::FitWidth);
        else {
            QString s = t;
            s.remove(QLatin1Char('%'));
            bool ok = false;
            const double z = s.trimmed().toDouble(&ok);
            if (ok && z > 0)
                v->setZoom(z / 100.0);
        }
    };
    connect(m_zoomCombo, &QComboBox::textActivated, this, applyCombo);
    connect(m_zoomCombo->lineEdit(), &QLineEdit::returnPressed, this,
            [this, applyCombo] { applyCombo(m_zoomCombo->currentText()); });
}

void MainWindow::buildStartPage()
{
    m_startPage = new QWidget;
    m_startPage->setObjectName(QStringLiteral("StartPage"));
    m_startPage->setAttribute(Qt::WA_StyledBackground);
    auto *outer = new QVBoxLayout(m_startPage);
    outer->setContentsMargins(60, 40, 60, 40);
    auto *head = new QHBoxLayout;
    auto *logo = new QLabel(m_startPage);
    logo->setPixmap(Icons::appIcon().pixmap(64, 64));
    head->addWidget(logo);
    head->addSpacing(12);
    auto *title = new QLabel(tr("PDF ERA"), m_startPage);
    title->setObjectName(QStringLiteral("StartTitle"));
    head->addWidget(title);
    head->addStretch();
    outer->addLayout(head);
    auto *sub = new QLabel(tr("PDF reader and editor for engineering drawings - viewer, search, OCR, comments, editing and P&ID tools"), m_startPage);
    sub->setStyleSheet(QStringLiteral("color: gray"));
    outer->addWidget(sub);
    outer->addSpacing(20);
    auto *row = new QHBoxLayout;
    auto *openBtn = new QPushButton(Icons::get(QStringLiteral("open")), tr("Open File..."), m_startPage);
    openBtn->setIconSize(QSize(20, 20));
    auto *searchBtn = new QPushButton(Icons::get(QStringLiteral("search-folder")), tr("Search a Folder..."), m_startPage);
    searchBtn->setIconSize(QSize(20, 20));
    auto *ocrBtn = new QPushButton(Icons::get(QStringLiteral("ocr-batch")), tr("Batch OCR a Folder..."), m_startPage);
    ocrBtn->setIconSize(QSize(20, 20));
    row->addWidget(openBtn);
    row->addWidget(searchBtn);
    row->addWidget(ocrBtn);
    row->addStretch();
    outer->addLayout(row);
    outer->addSpacing(20);
    auto *rl = new QLabel(tr("Recent files"), m_startPage);
    rl->setStyleSheet(QStringLiteral("font-weight:600; font-size: 11pt"));
    outer->addWidget(rl);
    m_recentList = new QListWidget(m_startPage);
    m_recentList->setObjectName(QStringLiteral("RecentList"));
    outer->addWidget(m_recentList, 1);
    connect(openBtn, &QPushButton::clicked, this, &MainWindow::onOpen);
    connect(searchBtn, &QPushButton::clicked, aFolderSearch, &QAction::trigger);
    connect(ocrBtn, &QPushButton::clicked, aBatchOcr, &QAction::trigger);
    connect(m_recentList, &QListWidget::itemActivated, this, [this](QListWidgetItem *it) {
        openFile(it->data(Qt::UserRole).toString());
    });
    connect(m_recentList, &QListWidget::itemClicked, this, [this](QListWidgetItem *it) {
        openFile(it->data(Qt::UserRole).toString());
    });
    m_tabs->addTab(m_startPage, Icons::get(QStringLiteral("recent")), tr("Start"));
    m_tabs->tabBar()->setTabButton(0, QTabBar::RightSide, nullptr);
    m_tabs->tabBar()->setTabButton(0, QTabBar::LeftSide, nullptr);
    refreshStartPage();
}

void MainWindow::refreshStartPage()
{
    if (!m_recentList)
        return;
    m_recentList->clear();
    for (const QString &f : recentFiles()) {
        const QFileInfo fi(f);
        auto *it = new QListWidgetItem(Icons::get(QStringLiteral("properties")),
                                       fi.fileName() + QStringLiteral("\n") + QDir::toNativeSeparators(fi.absolutePath()),
                                       m_recentList);
        it->setData(Qt::UserRole, f);
        if (!fi.exists())
            it->setForeground(Qt::gray);
    }
}

QStringList MainWindow::recentFiles() const
{
    return QSettings().value(QStringLiteral("recent/files")).toStringList();
}

void MainWindow::addRecent(const QString &path)
{
    QStringList r = recentFiles();
    const QString abs = QFileInfo(path).absoluteFilePath();
    r.removeAll(abs);
    r.prepend(abs);
    while (r.size() > kMaxRecent)
        r.removeLast();
    QSettings().setValue(QStringLiteral("recent/files"), r);
    refreshStartPage();
}

DocTab *MainWindow::currentTab() const
{
    return qobject_cast<DocTab *>(m_tabs->currentWidget());
}

PageView *MainWindow::currentView() const
{
    DocTab *t = currentTab();
    return t ? t->view() : nullptr;
}

bool MainWindow::openFile(const QString &pathIn, int page, double zoom)
{
    const QString path = QFileInfo(pathIn).absoluteFilePath();
    // Already open? Switch to it.
    for (int i = 1; i < m_tabs->count(); ++i) {
        auto *t = qobject_cast<DocTab *>(m_tabs->widget(i));
        if (t && QFileInfo(t->document()->path()) == QFileInfo(path)) {
            m_tabs->setCurrentIndex(i);
            if (page >= 0)
                t->view()->goToPage(page);
            return true;
        }
    }
    if (!QFileInfo::exists(path)) {
        QMessageBox::warning(this, tr("Open"), tr("File not found:\n%1").arg(QDir::toNativeSeparators(path)));
        return false;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    QString err;
    DocPtr doc = PdfDocument::open(path, &err);
    QApplication::restoreOverrideCursor();
    if (doc && doc->needsPassword()) {
        bool ok = false;
        const QString pw = QInputDialog::getText(this, tr("Password"),
                                                 tr("%1 is protected. Enter the password:").arg(QFileInfo(path).fileName()),
                                                 QLineEdit::Password, QString(), &ok);
        if (!ok)
            return false;
        doc = PdfDocument::open(path, &err, pw);
        if (!doc || doc->needsPassword()) {
            QMessageBox::warning(this, tr("Open"), tr("Wrong password."));
            return false;
        }
    }
    if (!doc) {
        QMessageBox::warning(this, tr("Open"), tr("Cannot open %1\n%2").arg(QDir::toNativeSeparators(path), err));
        return false;
    }
    auto *tab = new DocTab(doc, m_tabs);
    PageView *v = tab->view();
    connect(v, &PageView::zoomChanged, this, &MainWindow::onZoomChanged);
    connect(v, &PageView::currentPageChanged, this, &MainWindow::onPageChanged);
    connect(v, &PageView::viewChanged, this, &MainWindow::onViewChanged);
    connect(tab, &DocTab::statusMessage, this, [this](const QString &m) { statusBar()->showMessage(m, 6000); });
    connect(v, &PageView::statusMessage, this, [this](const QString &m) { statusBar()->showMessage(m, 6000); });
    v->setKeepTool(aKeepTool->isChecked());
    v->document()->setAuthor(QSettings().value(QStringLiteral("comments/author"), qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"))).toString());
    loadScales(v);
    v->setActiveSet(m_activeSetName, m_activeSetColor);
    applyStampChoice(v);
    connect(v, &PageView::areaPicked, this, [this, v](int mode, int page, const QRectF &r) { onAreaPicked(v, mode, page, r); });
    connect(v, &PageView::commentToolDone, this, [this, v] {
        if (v == currentView())
            aHand->setChecked(true);
    });
    connect(v, &PageView::annotSelectionChanged, this, [this, v] {
        if (v != currentView())
            return;
        // The Format pane opens with the first selected comment, as in Foxit.
        if (!v->selectedAnnots().isEmpty() && !m_format->isVisible() && QSettings().value(QStringLiteral("comments/autoFormat"), true).toBool())
            showFormatPane(true);
        updateActions();
    });
    connect(v, &PageView::annotContextMenu, this, [this, v](QPoint gp) {
        QMenu m(this);
        const auto sel = v->selectedAnnotInfos();
        if (sel.size() == 1 && (sel.first().kind == AnnotKind::Note || sel.first().kind == AnnotKind::TextBox
                                || sel.first().kind == AnnotKind::Typewriter || sel.first().kind == AnnotKind::Callout))
            m.addAction(tr("Edit Text"), [v, a = sel.first()] { v->editAnnotText(a.page, a.obj); });
        if (sel.size() == 1)
            m.addAction(Icons::get(QStringLiteral("comments")), tr("Reply..."), [this, v, a = sel.first()] {
                bool ok = false;
                const QString r = QInputDialog::getMultiLineText(this, tr("Reply"), tr("Reply to %1").arg(annotKindName(a.kind)), QString(), &ok);
                if (ok && !r.trimmed().isEmpty())
                    v->document()->addReply(a.page, a.obj, r.trimmed());
            });
        m.addAction(Icons::get(QStringLiteral("format")), tr("Properties"), [this] { showFormatPane(true); });
        m.addSeparator();
        m.addAction(Icons::get(QStringLiteral("copy")), tr("Copy"), QKeySequence::Copy, [v] { v->copySelectedAnnots(); });
        m.addAction(tr("Duplicate"), [v] { v->duplicateSelectedAnnots(); });
        m.addAction(Icons::get(QStringLiteral("delete")), tr("Delete"), QKeySequence::Delete, [v] { v->deleteSelectedAnnots(); });
        m.addSeparator();
        if (sel.size() > 1)
            m.addAction(Icons::get(QStringLiteral("group")), tr("Group"), [v] { v->groupSelectedAnnots(true); });
        bool grouped = false, locked = false;
        for (const auto &a : sel) {
            grouped = grouped || a.groupChild;
            locked = locked || a.locked;
        }
        if (grouped || sel.size() > 1)
            m.addAction(Icons::get(QStringLiteral("ungroup")), tr("Ungroup"), [v] { v->groupSelectedAnnots(false); });
        m.addAction(Icons::get(QStringLiteral("lock")), locked ? tr("Unlock") : tr("Lock"), [v, locked] { v->lockSelectedAnnots(!locked); });
        if (sel.size() == 1)
            m.addAction(tr("Set Current Properties as Default"), [a = sel.first(), this] {
                PageView::setDefaultStyle(a.kind, a.style);
                statusBar()->showMessage(tr("Default for %1 updated").arg(annotKindName(a.kind)), 4000);
            });
        m.exec(gp);
    });
    connect(doc.get(), &PdfDocument::annotationsChanged, this, [this, tab](int) {
        updateTabTitle(tab);
        updateActions();
    });
    connect(doc.get(), &PdfDocument::saved, this, [this, tab] { updateTabTitle(tab); });
    const int idx = m_tabs->addTab(tab, Icons::get(QStringLiteral("properties")), QFileInfo(path).fileName());
    m_tabs->setTabToolTip(idx, QDir::toNativeSeparators(path));
    m_tabs->setCurrentIndex(idx);
    // Apply the current tool / layout to the new view.
    if (aSelect->isChecked()) v->setTool(PageView::SelectTextTool);
    else if (aSnapshot->isChecked()) v->setTool(PageView::SnapshotTool);
    else if (aMarquee->isChecked()) v->setTool(PageView::MarqueeZoomTool);
    else if (aLoupe->isChecked()) v->setTool(PageView::LoupeTool);
    if (zoom > 0)
        v->setZoom(zoom);
    if (page > 0)
        QTimer::singleShot(0, v, [v, page] { v->goToPage(page); });
    addRecent(path);
    // Pre-index text in the background so search is instant.
    QThreadPool::globalInstance()->start([path] { TextIndex::get(path); });
    return true;
}

void MainWindow::openFiles(const QStringList &paths)
{
    for (const QString &p : paths)
        if (!p.isEmpty())
            openFile(p);
    raise();
    activateWindow();
}

void MainWindow::restoreSession()
{
    QSettings st;
    if (!st.value(QStringLiteral("session/restore"), true).toBool())
        return;
    const QStringList items = st.value(QStringLiteral("session/files")).toStringList();
    const int current = st.value(QStringLiteral("session/current"), -1).toInt();
    for (const QString &it : items) {
        const QStringList parts = it.split(QLatin1Char('|'));
        if (parts.size() >= 3 && QFileInfo::exists(parts[0]))
            openFile(parts[0], parts[1].toInt(), parts[2].toDouble());
    }
    if (current >= 0 && current < m_tabs->count())
        m_tabs->setCurrentIndex(current);
}

void MainWindow::closeEvent(QCloseEvent *e)
{
    for (int i = 1; i < m_tabs->count(); ++i)
        if (!confirmClose(i)) {
            e->ignore();
            return;
        }
    if (m_ocrCancelFlag) {
        if (QMessageBox::question(this, tr("OCR running"), tr("OCR is still running. Cancel it and exit?"))
            != QMessageBox::Yes) {
            e->ignore();
            return;
        }
        m_ocrCancelFlag->store(true);
        m_ocrWatcher.waitForFinished();
    }
    QSettings st;
    QStringList items;
    for (int i = 1; i < m_tabs->count(); ++i) {
        auto *t = qobject_cast<DocTab *>(m_tabs->widget(i));
        if (t)
            items << QStringLiteral("%1|%2|%3")
                         .arg(t->document()->path())
                         .arg(t->view()->currentPage())
                         .arg(t->view()->fitMode() == PageView::FitNone ? t->view()->zoom() : 0.0);
    }
    for (int i = 1; i < m_tabs->count(); ++i)
        if (auto *t = qobject_cast<DocTab *>(m_tabs->widget(i)))
            dropRecovery(t->document()->path());
    st.setValue(QStringLiteral("session/files"), items);
    st.setValue(QStringLiteral("session/current"), m_tabs->currentIndex());
    st.setValue(QStringLiteral("window/geometry"), saveGeometry());
    st.setValue(QStringLiteral("window/splitter"), m_splitter->saveState());
    st.setValue(QStringLiteral("window/searchPane"), m_search->isVisible());
    e->accept();
}

void MainWindow::dragEnterEvent(QDragEnterEvent *e)
{
    if (e->mimeData()->hasUrls())
        e->acceptProposedAction();
}

void MainWindow::dropEvent(QDropEvent *e)
{
    QStringList files;
    for (const QUrl &u : e->mimeData()->urls())
        if (u.isLocalFile())
            files << u.toLocalFile();
    openFiles(files);
}

void MainWindow::changeEvent(QEvent *e)
{
    if (e->type() == QEvent::WindowStateChange) {
        // Hide the ribbon in full screen like Foxit's reading mode.
        m_ribbon->setVisible(!isFullScreen());
    }
    QMainWindow::changeEvent(e);
}

void MainWindow::onOpen()
{
    QSettings st;
    const QStringList files = QFileDialog::getOpenFileNames(this, tr("Open PDF"), st.value(QStringLiteral("dirs/open")).toString(),
                                                            tr("PDF files (*.pdf);;All files (*)"));
    if (files.isEmpty())
        return;
    st.setValue(QStringLiteral("dirs/open"), QFileInfo(files.first()).absolutePath());
    openFiles(files);
}

void MainWindow::onSaveAs()
{
    DocTab *t = currentTab();
    if (!t)
        return;
    const QString src = t->document()->path();
    const QString dst = QFileDialog::getSaveFileName(this, tr("Save As"), src, tr("PDF files (*.pdf)"));
    if (dst.isEmpty())
        return;
    if (QFileInfo(dst) == QFileInfo(src)) {
        onSave();
        return;
    }
    if (!t->document()->canEditComments()) {
        QFile::remove(dst);
        if (!QFile::copy(src, dst))
            QMessageBox::warning(this, tr("Save As"), tr("Could not write %1").arg(QDir::toNativeSeparators(dst)));
        return;
    }
    QString err;
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const bool ok = t->document()->save(dst, false, &err); // full rewrite
    QApplication::restoreOverrideCursor();
    if (!ok)
        QMessageBox::warning(this, tr("Save As"), tr("Could not write %1\n%2").arg(QDir::toNativeSeparators(dst), err));
    else
        statusBar()->showMessage(tr("Saved as %1").arg(QDir::toNativeSeparators(dst)), 6000);
    updateTabTitle(t);
    addRecent(t->document()->path());
}

void MainWindow::onPrint()
{
    DocTab *t = currentTab();
    if (!t)
        return;
    DocPtr doc = t->document();
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(doc->title());
    printer.setFromTo(1, doc->pageCount());
    QPrintDialog dlg(&printer, this);
    dlg.setOptions(QAbstractPrintDialog::PrintPageRange | QAbstractPrintDialog::PrintCurrentPage
                   | QAbstractPrintDialog::PrintToFile);
    if (dlg.exec() != QDialog::Accepted)
        return;
    int from = 1, to = doc->pageCount();
    if (printer.printRange() == QPrinter::PageRange) {
        from = printer.fromPage();
        to = printer.toPage();
    } else if (printer.printRange() == QPrinter::CurrentPage) {
        from = to = t->view()->currentPage() + 1;
    }
    QPainter p;
    if (!p.begin(&printer))
        return;
    QProgressDialog prog(tr("Printing..."), tr("Cancel"), from, to + 1, this);
    prog.setWindowModality(Qt::WindowModal);
    fz_context *ctx = tctx();
    for (int pg = from; pg <= to; ++pg) {
        prog.setValue(pg);
        if (prog.wasCanceled())
            break;
        if (pg > from)
            printer.newPage();
        const QRectF target = printer.pageLayout().paintRectPixels(printer.resolution());
        QSizeF ps = doc->pageSize(pg - 1);
        // Auto-rotate landscape pages onto portrait paper and vice versa.
        const bool rotate = (ps.width() > ps.height()) != (target.width() > target.height());
        int rot = rotate ? 90 : 0;
        if (rotate)
            ps.transpose();
        const double scaleFit = qMin(target.width() / ps.width(), target.height() / ps.height());
        // Render at up to 300 dpi to keep memory bounded on A0 sheets.
        const double renderScale = qMin(scaleFit, 300.0 / 72.0 * qMin(1.0, 14000.0 / (qMax(ps.width(), ps.height()) * 300.0 / 72.0)));
        DisplayListPtr dl = doc->displayList(ctx, pg - 1);
        if (!dl)
            continue;
        const QRect area(0, 0, qCeil(ps.width() * renderScale), qCeil(ps.height() * renderScale));
        const QImage img = PdfDocument::renderArea(ctx, dl.get(), doc->pageBounds(pg - 1), renderScale, rot, area);
        const QSizeF out(ps.width() * scaleFit, ps.height() * scaleFit);
        const QRectF dst(QPointF((target.width() - out.width()) / 2, (target.height() - out.height()) / 2), out);
        p.drawImage(dst, img);
    }
    p.end();
}

void MainWindow::onProperties()
{
    DocTab *t = currentTab();
    if (!t)
        return;
    DocPtr d = t->document();
    QStringList lines;
    lines << tr("File: %1").arg(QDir::toNativeSeparators(d->path()));
    lines << tr("Size: %1 MB").arg(QFileInfo(d->path()).size() / 1048576.0, 0, 'f', 1);
    lines << tr("Pages: %1").arg(d->pageCount());
    const QSizeF s = d->pageSize(t->view()->currentPage());
    lines << tr("Current page size: %1 x %2 mm").arg(s.width() * 25.4 / 72, 0, 'f', 0).arg(s.height() * 25.4 / 72, 0, 'f', 0);
    lines += d->metadata();
    QMessageBox box(this);
    box.setWindowTitle(tr("Document Properties"));
    box.setText(lines.join(QLatin1Char('\n')));
    box.setTextInteractionFlags(Qt::TextSelectableByMouse);
    box.exec();
}

void MainWindow::onTabChanged(int)
{
    DocTab *t = currentTab();
    DocPtr doc = t ? t->document() : DocPtr();
    m_bookmarks->setDocument(doc);
    m_thumbs->setDocument(doc);
    m_layers->setDocument(doc);
    m_attachments->setDocument(doc);
    m_format->setView(t ? t->view() : nullptr);
    m_formatCtl->setView(t ? t->view() : nullptr);
    m_comments->setView(t ? t->view() : nullptr);
    m_search->setCurrentDocumentPath(doc ? doc->path() : QString());
    QStringList open;
    for (int i = 1; i < m_tabs->count(); ++i)
        if (auto *x = qobject_cast<DocTab *>(m_tabs->widget(i)))
            open << x->document()->path();
    m_search->setOpenDocumentPaths(open);
    refreshSetCombo();
    updateScaleLabel();
    if (t) {
        PageView *v = t->view();
        // Sync tool and layout buttons with this view.
        switch (v->tool()) {
        case PageView::HandTool: aHand->setChecked(true); break;
        case PageView::SelectTextTool: aSelect->setChecked(true); break;
        case PageView::SnapshotTool: aSnapshot->setChecked(true); break;
        case PageView::MarqueeZoomTool: aMarquee->setChecked(true); break;
        case PageView::LoupeTool: aLoupe->setChecked(true); break;
        case PageView::CommentTool:
            for (auto it = m_commentActs.cbegin(); it != m_commentActs.cend(); ++it)
                if (it.value() == v->commentKind())
                    it.key()->setChecked(true);
            break;
        case PageView::AreaTool:
            if (QAction *a = m_areaActs.key(int(v->areaMode())))
                a->setChecked(true);
            break;
        }
        switch (v->layoutMode()) {
        case PageView::SinglePage: aSingle->setChecked(true); break;
        case PageView::Continuous: aContinuous->setChecked(true); break;
        case PageView::Facing: aFacing->setChecked(true); break;
        case PageView::ContinuousFacing: aContFacing->setChecked(true); break;
        }
        onZoomChanged(v->zoom());
        onPageChanged(v->currentPage());
        updateTabTitle(t);
        v->setFocus();
    } else {
        m_titleLabel->setText(QStringLiteral("PDF ERA"));
        setWindowTitle(QStringLiteral("PDF ERA"));
        m_pageEdit->clear();
        m_pageCount->setText(QStringLiteral("/ 0"));
    }
    updateActions();
}

void MainWindow::onTabClose(int index)
{
    if (index <= 0)
        return;
    if (!confirmClose(index))
        return;
    if (auto *t = qobject_cast<DocTab *>(m_tabs->widget(index)))
        dropRecovery(t->document()->path());
    QWidget *w = m_tabs->widget(index);
    m_tabs->removeTab(index);
    w->deleteLater();
}

void MainWindow::updateActions()
{
    const bool has = currentTab() != nullptr;
    for (QAction *a : { aSaveAs, aPrint, aProps, aClose, aHand, aSelect, aSnapshot, aMarquee, aLoupe, aZoomIn, aZoomOut,
                        aFitPage, aFitWidth, aActual, aRotL, aRotR, aSingle, aContinuous, aFacing, aContFacing, aFind,
                        aFirst, aPrev, aNext, aLast, aGoTo, aCopy, aSelectAll })
        a->setEnabled(has);
    aOcr->setEnabled(has && !m_ocrCancelFlag);
    DocTab *ct = currentTab();
    const bool editable = ct && ct->document()->canEditComments();
    for (auto it = m_commentActs.cbegin(); it != m_commentActs.cend(); ++it)
        it.key()->setEnabled(editable);
    const bool sel = editable && !ct->view()->selectedAnnots().isEmpty();
    aSave->setEnabled(editable && ct->document()->isModified());
    aUndo->setEnabled(editable && ct->document()->canUndo());
    aRedo->setEnabled(editable && ct->document()->canRedo());
    aDeleteComment->setEnabled(sel);
    aGroup->setEnabled(sel && ct->view()->selectedAnnots().size() > 1);
    aUngroup->setEnabled(sel);
    aSummarize->setEnabled(editable);
    for (QAction *a : { aImportComments, aExportComments, aSummaryPdf, aFlatten, aInsertBlank, aInsertFile, aDeletePages,
                        aExtractPages, aRotPagesL, aRotPagesR, aMovePages })
        if (a)
            a->setEnabled(editable);
    for (auto it = m_areaActs.cbegin(); it != m_areaActs.cend(); ++it)
        it.key()->setEnabled(editable);
    for (QAction *a : { aCalibrate, aNewSet, aInsertLegend, aUpdateLegend })
        if (a)
            a->setEnabled(editable);
    if (aAssignSet)
        aAssignSet->setEnabled(sel && !m_activeSetName.isEmpty());
    aPaneComments->setEnabled(has);
    m_pageEdit->setEnabled(has);
    m_zoomCombo->setEnabled(has);
    m_zoomSlider->setEnabled(has);
}

void MainWindow::onZoomChanged(double z)
{
    m_updatingZoom = true;
    m_zoomCombo->setEditText(QStringLiteral("%1%").arg(z * 100.0, 0, 'f', z < 0.1 ? 1 : 0));
    const double t = (std::log10(qBound(0.01, z, 64.0)) + 2.0) / (std::log10(64.0) + 2.0);
    m_zoomSlider->setValue(qRound(t * 1000));
    m_updatingZoom = false;
}

void MainWindow::onPageChanged(int page)
{
    PageView *v = currentView();
    if (!v)
        return;
    m_pageEdit->setText(v->document()->pageLabel(page));
    m_pageCount->setText(QStringLiteral("/ %1").arg(v->document()->pageCount()));
    updateScaleLabel();
}

void MainWindow::onViewChanged()
{
    PageView *v = currentView();
    if (!v || !m_thumbs->isVisible())
        return;
    m_thumbs->setCurrent(v->currentPage(), v->visibleAreaOnPage(v->currentPage()));
}

void MainWindow::onSearchHit(const SearchHit &hit, const SearchOptions &opts)
{
    if (!openFile(hit.path))
        return;
    DocTab *t = currentTab();
    if (!t)
        return;
    QTimer::singleShot(0, t, [t, hit, opts] { t->showHit(hit, opts); });
}

void MainWindow::onOcr()
{
    askOcr({});
}

void MainWindow::askOcr(const QVector<int> &pages)
{
    DocTab *t = currentTab();
    if (!t || m_ocrCancelFlag)
        return;
    if (!t->document()->isPdf()) {
        QMessageBox::information(this, tr("OCR"), tr("OCR can only be saved into PDF files."));
        return;
    }
    const QString tessdata = OcrEngine::defaultTessdata();
    if (OcrEngine::availableLanguages(tessdata).isEmpty()) {
        QMessageBox::warning(this, tr("OCR"), tr("OCR language data was not found in:\n%1").arg(QDir::toNativeSeparators(tessdata)));
        return;
    }
    OcrDialog dlg(t->document()->pageCount(), t->view()->currentPage(), tessdata, this);
    if (!pages.isEmpty())
        dlg.setPages(pages);
    if (dlg.exec() != QDialog::Accepted)
        return;
    if (dlg.checkOnly()) {
        startOcrCheck(t->document()->path(), dlg.options());
        return;
    }
    startOcrJob(t->document()->path(), dlg.options(), dlg.saveAsNewFile(), t->view()->currentPage());
}

void MainWindow::startOcrJob(const QString &input, const OcrOptions &o, bool newFile, int reopenPage)
{
    m_ocrInput = input;
    m_ocrNewFile = newFile;
    m_ocrReopenPage = reopenPage;
    const QFileInfo fi(input);
    const QString output = newFile ? fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral("_OCR.pdf")
                                   : fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".ocr-result.pdf");
    m_ocrCancelFlag = std::make_shared<std::atomic<bool>>(false);
    auto cancel = m_ocrCancelFlag;
    beginOcrProgress(tr("OCR: starting..."), 1000);
    QPointer<MainWindow> self(this);
    m_ocrWatcher.setFuture(QtConcurrent::run([input, output, o, cancel, self]() {
        return OcrEngine::ocrFile(input, output, o, cancel.get(), [self](int i, int n, int pct, const QString &) {
            QMetaObject::invokeMethod(qApp, [self, i, n, pct] {
                if (!self)
                    return;
                const int total = qMax(1, n);
                self->m_ocrProgress->setValue(int(1000.0 * (i + pct / 100.0) / total));
                self->m_ocrLabel->setText(tr("OCR: page %1 of %2 (%3%)").arg(qMin(i + 1, total)).arg(total).arg(pct));
            }, Qt::QueuedConnection);
        });
    }));
}

void MainWindow::beginOcrProgress(const QString &label, int range)
{
    m_ocrLabel->setText(label);
    m_ocrLabel->show();
    m_ocrProgress->setRange(0, range);
    m_ocrProgress->setValue(0);
    m_ocrProgress->show();
    m_ocrCancel->show();
    aOcr->setEnabled(false);
    aBatchOcr->setEnabled(false);
}

// Look for pages that may fail, without changing the file.
void MainWindow::startOcrCheck(const QString &input, const OcrOptions &o)
{
    m_ocrInput = input;
    m_ocrCancelFlag = std::make_shared<std::atomic<bool>>(false);
    auto cancel = m_ocrCancelFlag;
    beginOcrProgress(tr("Checking pages..."), 1000);
    QPointer<MainWindow> self(this);
    m_ocrWatcher.setFuture(QtConcurrent::run([input, o, cancel, self]() {
        return OcrEngine::checkFile(input, o, cancel.get(), [self](int i, int n, int, const QString &) {
            QMetaObject::invokeMethod(qApp, [self, i, n] {
                if (!self)
                    return;
                const int total = qMax(1, n);
                self->m_ocrProgress->setValue(1000 * i / total);
                self->m_ocrLabel->setText(tr("Checking page %1 of %2").arg(qMin(i + 1, total)).arg(total));
            }, Qt::QueuedConnection);
        });
    }));
}

// Keep the page report; it opens by itself when a page needs attention, or when only a check was asked for.
void MainWindow::showOcrReport(const OcrReport &r, const QString &file)
{
    if (r.pages.isEmpty())
        return;
    if (!m_ocrReport) {
        m_ocrReport = new OcrReportDialog(this);
        connect(m_ocrReport, &OcrReportDialog::pageActivated, this,
                [this](const QString &path, int page, const QVector<QPolygonF> &areas) {
                    if (!openFile(path, page))
                        return;
                    PageView *v = currentView();
                    if (!v)
                        return;
                    QTimer::singleShot(0, v, [v, page, areas] { // a file just opened is laid out first
                        v->setFitMode(PageView::FitPage);
                        v->goToPage(page);
                        v->setActiveHighlight(page, areas);
                    });
                });
        connect(m_ocrReport, &OcrReportDialog::recognizeRequested, this,
                [this](const QString &path, const QVector<int> &pages) {
                    if (m_ocrCancelFlag) {
                        QMessageBox::information(this, tr("OCR"), tr("OCR is still running."));
                        return;
                    }
                    if (openFile(path))
                        askOcr(pages);
                });
    }
    m_ocrReport->setReport(r, file);
    aOcrReport->setEnabled(true);
    if (r.checkOnly || OcrReportDialog::attentionCount(r) > 0)
        onOcrReport();
}

void MainWindow::onOcrReport()
{
    if (!m_ocrReport || !m_ocrReport->hasReport())
        return;
    m_ocrReport->show();
    m_ocrReport->raise();
    m_ocrReport->activateWindow();
}

void MainWindow::onBatchOcr()
{
    if (m_ocrCancelFlag)
        return;
    const QString dir = QFileDialog::getExistingDirectory(this, tr("Folder to OCR"));
    if (dir.isEmpty())
        return;
    QStringList files;
    QDirIterator it(dir, { QStringLiteral("*.pdf"), QStringLiteral("*.PDF") }, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString f = it.next();
        if (!f.endsWith(QStringLiteral("_OCR.pdf"), Qt::CaseInsensitive))
            files << f;
    }
    if (files.isEmpty()) {
        QMessageBox::information(this, tr("Batch OCR"), tr("No PDF files in this folder."));
        return;
    }
    const QString tessdata = OcrEngine::defaultTessdata();
    OcrDialog dlg(1, 0, tessdata, this);
    dlg.setWindowTitle(tr("Batch OCR - %n file(s)", nullptr, files.size()));
    dlg.hideCheck();
    if (dlg.exec() != QDialog::Accepted)
        return;
    OcrOptions o = dlg.options();
    o.pages.clear(); // whole files
    m_ocrCancelFlag = std::make_shared<std::atomic<bool>>(false);
    auto cancel = m_ocrCancelFlag;
    beginOcrProgress(tr("Batch OCR..."), int(files.size()) * 100);
    m_ocrNewFile = true;
    m_ocrBatch = true;
    QPointer<MainWindow> self(this);
    m_ocrWatcher.setFuture(QtConcurrent::run([files, o, cancel, self]() {
        OcrReport total;
        for (int k = 0; k < files.size() && !cancel->load(); ++k) {
            const QFileInfo fi(files[k]);
            const QString out = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral("_OCR.pdf");
            OcrReport r = OcrEngine::ocrFile(files[k], out, o, cancel.get(), [self, k, files](int i, int n, int pct, const QString &) {
                QMetaObject::invokeMethod(qApp, [self, k, i, n, pct, files] {
                    if (!self)
                        return;
                    self->m_ocrProgress->setValue(k * 100 + int(100.0 * (i + pct / 100.0) / qMax(1, n)));
                    self->m_ocrLabel->setText(tr("Batch OCR: file %1 of %2, page %3 of %4")
                                                  .arg(k + 1).arg(files.size()).arg(qMin(i + 1, qMax(1, n))).arg(n));
                }, Qt::QueuedConnection);
            });
            for (OcrPageResult p : std::as_const(r.pages)) {
                p.file = r.output.isEmpty() ? files[k] : r.output;
                total.pages << p;
            }
            total.pagesDone += r.pagesDone;
            total.pagesSkipped += r.pagesSkipped;
            total.wordsWritten += r.wordsWritten;
            total.hiddenRemoved += r.hiddenRemoved;
            if (!r.error.isEmpty())
                total.error += fi.fileName() + QStringLiteral(": ") + r.error + QLatin1Char('\n');
            total.cancelled = r.cancelled;
        }
        total.output = QString(); // nothing to open automatically
        return total;
    }));
}

void MainWindow::toggleTheme()
{
    applyTheme(Theme::mode() != Theme::Dark);
}

void MainWindow::applyTheme(bool dark)
{
    Theme::apply(dark ? Theme::Dark : Theme::Light);
    Icons::clearCache();
    QSettings().setValue(QStringLiteral("ui/theme"), dark ? QStringLiteral("dark") : QStringLiteral("light"));
    // Re-assign icons drawn in the new palette.
    for (QAction *a : findChildren<QAction *>()) {
        const QString name = a->property("eraIcon").toString();
        if (!name.isEmpty())
            a->setIcon(Icons::get(name));
    }
    const QVector<QString> side = { QStringLiteral("bookmark"), QStringLiteral("pages"), QStringLiteral("layers"),
                                    QStringLiteral("attachment") };
    for (int i = 0; i < m_sideButtons.size() && i < side.size(); ++i)
        m_sideButtons[i]->setIcon(Icons::get(side[i]));
    platform::setDarkTitleBar(this, dark);
    for (QWidget *w : findChildren<QWidget *>())
        w->update();
}

void MainWindow::showAbout()
{
    QMessageBox box(this);
    box.setWindowTitle(tr("About PDF ERA"));
    box.setIconPixmap(QPixmap(QStringLiteral(":/icons/app-logo-full.png")).scaledToHeight(150, Qt::SmoothTransformation));
    box.setText(tr("<h3>PDF ERA %1</h3>"
                          "<p>PDF reader and editor for engineering drawings: viewer, search, OCR, comments, "
                          "page and content editing, P&amp;ID tools.</p>"
                          "<p>Built on MuPDF (Artifex, AGPL-3.0), Tesseract OCR (Apache-2.0) and Qt (LGPL-3.0). "
                          "PDF ERA is licensed under AGPL-3.0; source: github.com/ib12rahim/pdf-era</p>")
                           .arg(QStringLiteral(ERA_VERSION)));
    box.exec();
}

void MainWindow::toggleOpenWith()
{
    const bool on = !platform::isOpenWithRegistered();
    const bool ok = platform::registerOpenWith(on);
    aOpenWith->setChecked(platform::isOpenWithRegistered());
    if (!ok) {
        QMessageBox::warning(this, tr("PDF ERA"), tr("Windows did not accept the \"Open with\" entries."));
        return;
    }
    QMessageBox::information(this, tr("PDF ERA"),
                             on ? tr("PDF ERA now appears under right-click > Open with for PDF files.\n\n"
                                     "To make it the default, choose Open with > Choose another app > PDF ERA "
                                     "and tick \"Always\". If you move the portable folder, run PDF ERA once "
                                     "from its new place and the entries follow it.")
                                : tr("PDF ERA has been removed from the \"Open with\" menu."));
}

void MainWindow::showShortcuts()
{
    QMessageBox::information(this, tr("Keyboard Shortcuts"),
                             tr("Open: Ctrl+O\nFind in document: Ctrl+F, next F3, previous Shift+F3\n"
                                "Advanced / folder search: Ctrl+Shift+F\nOCR: Ctrl+Shift+O\n"
                                "Zoom: Ctrl+wheel, Ctrl+= / Ctrl+-\nFit page: Ctrl+0   Actual size: Ctrl+1   Fit width: Ctrl+2\n"
                                "Rotate view: Ctrl+Shift+= / Ctrl+Shift+-\nHand: H   Select text: V   Snapshot: G   Marquee zoom: Z   Loupe: L\n"
                                "Pan: Space+drag or middle mouse button\nGo to page: Ctrl+Shift+N\n"
                                "Next / previous page: Right / Left, Page Down / Page Up\nClose tab: Ctrl+W   Next tab: Ctrl+Tab\n"
                                "Full screen: F11   Collapse ribbon: Ctrl+F1"));
}

} // namespace era
