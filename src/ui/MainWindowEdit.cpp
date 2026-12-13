// PDF ERA - main window: page organisation, page content editing, comment exchange (XFDF, summary,
// flatten) and the autosave / crash recovery of unsaved work.
#include "MainWindow.h"
#include "DocTab.h"
#include "PageView.h"
#include "Panes.h"
#include "CommentPanes.h"
#include "Icons.h"
#include "../core/TextIndex.h"

#include <cmath>
#include <algorithm>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGuiApplication>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace era {

namespace {

// "1-3, 7, 10-" -> zero-based pages (sorted, unique). Empty text -> empty.
QVector<int> parseRange(const QString &text, int count, bool *ok)
{
    QVector<int> out;
    *ok = true;
    const QString t = text.trimmed().toLower();
    if (t == QLatin1String("all")) {
        for (int i = 0; i < count; ++i)
            out << i;
        return out;
    }
    for (QString part : text.split(QRegularExpression(QStringLiteral("[,;]")), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        if (part.isEmpty())
            continue;
        const int dash = part.indexOf(QLatin1Char('-'));
        bool a = true, b = true;
        int from, to;
        if (dash < 0) {
            from = to = part.toInt(&a);
        } else {
            const QString l = part.left(dash).trimmed(), r = part.mid(dash + 1).trimmed();
            from = l.isEmpty() ? 1 : l.toInt(&a);
            to = r.isEmpty() ? count : r.toInt(&b);
        }
        if (!a || !b || from < 1 || to > count || from > to) {
            *ok = false;
            return {};
        }
        for (int i = from; i <= to; ++i)
            if (!out.contains(i - 1))
                out << i - 1;
    }
    std::sort(out.begin(), out.end());
    return out;
}

QString formatRange(const QVector<int> &pages)
{
    QStringList parts;
    for (int i = 0; i < pages.size();) {
        int j = i;
        while (j + 1 < pages.size() && pages[j + 1] == pages[j] + 1)
            ++j;
        parts << (i == j ? QString::number(pages[i] + 1) : QStringLiteral("%1-%2").arg(pages[i] + 1).arg(pages[j] + 1));
        i = j + 1;
    }
    return parts.join(QStringLiteral(", "));
}

struct TextSpec {
    QString text;
    double size = 10;
    QColor color = Qt::black;
    bool bold = false;
};

bool textDialog(QWidget *parent, const QString &title, const QString &hint, TextSpec *spec)
{
    QDialog d(parent);
    d.setWindowTitle(title);
    auto *v = new QVBoxLayout(&d);
    if (!hint.isEmpty()) {
        auto *l = new QLabel(hint, &d);
        l->setWordWrap(true);
        v->addWidget(l);
    }
    auto *edit = new QPlainTextEdit(spec->text, &d);
    edit->setMinimumSize(380, 120);
    v->addWidget(edit);
    auto *form = new QFormLayout;
    auto *size = new QDoubleSpinBox(&d);
    size->setRange(3, 200);
    size->setDecimals(1);
    size->setSuffix(QObject::tr(" pt"));
    size->setValue(spec->size);
    form->addRow(QObject::tr("Font size"), size);
    auto *color = new ColorButton(false, spec->color.name().toUpper(), &d);
    color->setColor(spec->color);
    QColor picked = spec->color;
    QObject::connect(color, &ColorButton::picked, &d, [&picked, color](const QColor &c) {
        picked = c;
        color->setColor(c);
        color->setText(c.name().toUpper());
    });
    form->addRow(QObject::tr("Colour"), color);
    auto *bold = new QCheckBox(QObject::tr("Bold"), &d);
    bold->setChecked(spec->bold);
    form->addRow(QString(), bold);
    v->addLayout(form);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    QObject::connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v->addWidget(bb);
    edit->setFocus();
    if (d.exec() != QDialog::Accepted || edit->toPlainText().trimmed().isEmpty())
        return false;
    spec->text = edit->toPlainText();
    spec->size = size->value();
    spec->color = picked;
    spec->bold = bold->isChecked();
    return true;
}

} // namespace

// ------------------------------------------------------------------------------------------ actions

void MainWindow::buildEditActions()
{
    // Comment exchange.
    aImportComments = act(tr("Import"), QStringLiteral("import-comments"), QKeySequence(),
                          tr("Import comments from an XFDF file (from Foxit, PDF-XChange, Adobe or PDF ERA)"));
    aExportComments = act(tr("Export"), QStringLiteral("export-comments"), QKeySequence(),
                          tr("Export all comments to an XFDF file"));
    aSummaryPdf = act(tr("Summary (PDF)"), QStringLiteral("summarize"), QKeySequence(),
                      tr("Printable summary: each page with numbered markers and a table of its comments"));
    aFlatten = act(tr("Flatten"), QStringLiteral("flatten"), QKeySequence(),
                   tr("Burn comments into the page content so they print everywhere and can no longer be edited"));
    connect(aImportComments, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        const QString f = QFileDialog::getOpenFileName(this, tr("Import comments"), QFileInfo(t->document()->path()).absolutePath(),
                                                       tr("XFDF comments (*.xfdf *.xml)"));
        if (f.isEmpty())
            return;
        QString err;
        const int n = t->document()->importXfdf(f, &err);
        if (n < 0)
            QMessageBox::warning(this, tr("Import comments"), tr("Could not import %1\n%2").arg(QDir::toNativeSeparators(f), err));
        else
            statusBar()->showMessage(n ? tr("%n comment(s) imported", nullptr, n)
                                       : tr("Nothing to import: every comment in the file is already here"), 6000);
    });
    connect(aExportComments, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        const QFileInfo fi(t->document()->path());
        const QString f = QFileDialog::getSaveFileName(this, tr("Export comments"),
                                                       fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".xfdf"),
                                                       tr("XFDF comments (*.xfdf)"));
        if (f.isEmpty())
            return;
        QString err;
        if (t->document()->exportXfdf(f, &err))
            statusBar()->showMessage(tr("Comments exported to %1").arg(QDir::toNativeSeparators(f)), 6000);
        else
            QMessageBox::warning(this, tr("Export comments"), err);
    });
    connect(aSummaryPdf, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        const QFileInfo fi(t->document()->path());
        const QString f = QFileDialog::getSaveFileName(this, tr("Comment summary"),
                                                       fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName()
                                                           + QStringLiteral(" - comment summary.pdf"),
                                                       tr("PDF (*.pdf)"));
        if (f.isEmpty())
            return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        m_comments->setView(t->view());
        QString err;
        const bool ok = m_comments->exportPdf(f, &err);
        QApplication::restoreOverrideCursor();
        if (!ok) {
            QMessageBox::warning(this, tr("Comment summary"), err);
            return;
        }
        if (QMessageBox::question(this, tr("Comment summary"), tr("Summary written to\n%1\n\nOpen it now?").arg(QDir::toNativeSeparators(f)))
            == QMessageBox::Yes)
            openFile(f);
    });
    connect(aFlatten, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        QMessageBox box(QMessageBox::Question, tr("Flatten comments"),
                        tr("Flattening draws the comments into the page itself. After saving they can no longer be "
                           "moved, edited or deleted as comments (Ctrl+Z works until then)."),
                        QMessageBox::Cancel, this);
        QPushButton *page = box.addButton(tr("This Page"), QMessageBox::AcceptRole);
        QPushButton *all = box.addButton(tr("All Pages"), QMessageBox::AcceptRole);
        box.exec();
        QVector<int> pages;
        if (box.clickedButton() == page)
            pages << t->view()->currentPage();
        else if (box.clickedButton() == all)
            for (int i = 0; i < t->document()->pageCount(); ++i)
                pages << i;
        if (pages.isEmpty())
            return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QString err;
        const int n = t->document()->flattenPages(pages, &err);
        QApplication::restoreOverrideCursor();
        statusBar()->showMessage(tr("%n comment(s) flattened", nullptr, n), 6000);
    });

    // Page content tools (Edit tab): area tools on the page.
    struct AreaDef { const char *text; const char *icon; PageView::AreaMode mode; const char *tip; };
    const AreaDef defs[] = {
        { QT_TR_NOOP("Add Text"), "add-text", PageView::AreaAddText, QT_TR_NOOP("Add text to the page content (click where it starts)") },
        { QT_TR_NOOP("Add Image"), "add-image", PageView::AreaAddImage, QT_TR_NOOP("Place an image on the page (drag its box)") },
        { QT_TR_NOOP("Edit Text"), "edit-text", PageView::AreaEditText, QT_TR_NOOP("Change printed text (drag a box around it)") },
        { QT_TR_NOOP("Delete Content"), "whiteout", PageView::AreaWhiteout, QT_TR_NOOP("Remove everything printed inside a box (text, lines, image pixels)") },
        { QT_TR_NOOP("Crop Pages"), "crop", PageView::AreaCrop, QT_TR_NOOP("Drag the area of the page to keep") },
    };
    for (const AreaDef &d : defs) {
        QAction *a = act(tr(d.text), QString::fromLatin1(d.icon), QKeySequence(), tr(d.tip));
        a->setCheckable(true);
        m_toolGroup->addAction(a);
        m_areaActs.insert(a, int(d.mode));
    }
    aAddText = m_areaActs.key(PageView::AreaAddText);
    aAddImage = m_areaActs.key(PageView::AreaAddImage);
    aEditText = m_areaActs.key(PageView::AreaEditText);
    aWhiteout = m_areaActs.key(PageView::AreaWhiteout);
    aCropTool = m_areaActs.key(PageView::AreaCrop);
    connect(m_toolGroup, &QActionGroup::triggered, this, [this](QAction *a) {
        if (!m_areaActs.contains(a))
            return;
        if (PageView *v = currentView()) {
            v->setKeepTool(aKeepTool->isChecked());
            v->setAreaTool(PageView::AreaMode(m_areaActs.value(a)));
        }
    });

    // Organize tab: pages.
    aInsertBlank = act(tr("Insert Blank"), QStringLiteral("insert-page"), QKeySequence(), tr("Insert blank pages"));
    aInsertFile = act(tr("Insert from File"), QStringLiteral("insert-file"), QKeySequence(), tr("Insert the pages of another PDF"));
    aDeletePages = act(tr("Delete Pages"), QStringLiteral("delete-page"), QKeySequence(), tr("Delete pages"));
    aExtractPages = act(tr("Extract Pages"), QStringLiteral("extract-page"), QKeySequence(), tr("Save pages as a new PDF"));
    aRotPagesL = act(tr("Rotate Left"), QStringLiteral("rotate-page-ccw"), QKeySequence(), tr("Rotate pages 90° anticlockwise (saved in the file)"));
    aRotPagesR = act(tr("Rotate Right"), QStringLiteral("rotate-page-cw"), QKeySequence(), tr("Rotate pages 90° clockwise (saved in the file)"));
    aMovePages = act(tr("Move Pages"), QStringLiteral("move-page"), QKeySequence(), tr("Move pages to another position (or drag thumbnails)"));
    connect(aInsertBlank, &QAction::triggered, this, &MainWindow::onInsertBlank);
    connect(aInsertFile, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        if (!t)
            return;
        const QString f = QFileDialog::getOpenFileName(this, tr("Insert pages from file"), QFileInfo(t->document()->path()).absolutePath(),
                                                       tr("PDF files (*.pdf)"));
        if (f.isEmpty())
            return;
        QMessageBox box(QMessageBox::Question, tr("Insert pages"), tr("Where should the pages of %1 go?").arg(QFileInfo(f).fileName()),
                        QMessageBox::Cancel, this);
        QPushButton *after = box.addButton(tr("After Current Page"), QMessageBox::AcceptRole);
        QPushButton *before = box.addButton(tr("Before Current Page"), QMessageBox::AcceptRole);
        QPushButton *end = box.addButton(tr("At the End"), QMessageBox::AcceptRole);
        box.exec();
        const int cur = t->view()->currentPage();
        int at = -1;
        if (box.clickedButton() == after) at = cur + 1;
        else if (box.clickedButton() == before) at = cur;
        else if (box.clickedButton() == end) at = t->document()->pageCount();
        if (at < 0)
            return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QString err;
        const int before0 = t->document()->pageCount();
        const bool ok = t->document()->insertPagesFromFile(at, f, &err);
        QApplication::restoreOverrideCursor();
        if (!ok)
            QMessageBox::warning(this, tr("Insert pages"), err);
        else {
            statusBar()->showMessage(tr("%n page(s) inserted", nullptr, t->document()->pageCount() - before0), 6000);
            t->view()->goToPage(at);
        }
    });
    connect(aDeletePages, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        bool ok = false;
        const QVector<int> pages = t ? askPages(tr("Delete pages"), &ok) : QVector<int>();
        if (!ok || pages.isEmpty())
            return;
        QString err;
        if (!t->document()->deletePages(pages, &err))
            QMessageBox::warning(this, tr("Delete pages"), err);
        else
            statusBar()->showMessage(tr("%n page(s) deleted - Ctrl+Z to undo", nullptr, pages.size()), 6000);
    });
    connect(aExtractPages, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        bool ok = false;
        const QVector<int> pages = t ? askPages(tr("Extract pages"), &ok) : QVector<int>();
        if (!ok || pages.isEmpty())
            return;
        const QFileInfo fi(t->document()->path());
        const QString f = QFileDialog::getSaveFileName(this, tr("Extract pages"),
                                                       fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName()
                                                           + QStringLiteral(" - pages %1.pdf").arg(formatRange(pages).replace(QStringLiteral(", "), QStringLiteral("_"))),
                                                       tr("PDF (*.pdf)"));
        if (f.isEmpty())
            return;
        QApplication::setOverrideCursor(Qt::WaitCursor);
        QString err;
        const bool done = t->document()->extractPages(pages, f, &err);
        QApplication::restoreOverrideCursor();
        if (!done) {
            QMessageBox::warning(this, tr("Extract pages"), err);
            return;
        }
        if (QMessageBox::question(this, tr("Extract pages"), tr("%n page(s) saved to\n%1\n\nOpen it now?", nullptr, pages.size())
                                                                 .arg(QDir::toNativeSeparators(f)))
            == QMessageBox::Yes)
            openFile(f);
    });
    auto rotate = [this](int delta) {
        DocTab *t = currentTab();
        if (!t)
            return;
        QVector<int> pages = m_thumbs->isVisible() ? m_thumbs->selectedPages() : QVector<int>();
        if (pages.isEmpty())
            pages << t->view()->currentPage();
        t->document()->rotatePages(pages, delta);
        statusBar()->showMessage(tr("Rotated page(s) %1").arg(formatRange(pages)), 4000);
    };
    connect(aRotPagesL, &QAction::triggered, this, [rotate] { rotate(-90); });
    connect(aRotPagesR, &QAction::triggered, this, [rotate] { rotate(90); });
    connect(aMovePages, &QAction::triggered, this, [this] {
        DocTab *t = currentTab();
        bool ok = false;
        const QVector<int> pages = t ? askPages(tr("Move pages"), &ok) : QVector<int>();
        if (!ok || pages.isEmpty())
            return;
        const int n = t->document()->pageCount();
        const int to = QInputDialog::getInt(this, tr("Move pages"),
                                            tr("Move page(s) %1 so they start at position (1 - %2):").arg(formatRange(pages)).arg(n - pages.size() + 1),
                                            1, 1, n - pages.size() + 1, 1, &ok);
        if (!ok)
            return;
        // Position among the pages that stay, then convert to "before page index" in the current order.
        QVector<int> rest;
        for (int i = 0; i < n; ++i)
            if (!pages.contains(i))
                rest << i;
        const int before = to - 1 < rest.size() ? rest[to - 1] : n;
        QString err;
        if (!t->document()->movePages(pages, before, &err))
            QMessageBox::warning(this, tr("Move pages"), err);
        else
            t->view()->goToPage(to - 1);
    });
    connect(m_thumbs, &ThumbnailsPane::pagesDropped, this, [this](const QVector<int> &pages, int before) {
        if (DocTab *t = currentTab()) {
            QString err;
            if (!t->document()->movePages(pages, before, &err))
                statusBar()->showMessage(err, 6000);
        }
    });
    connect(m_thumbs, &ThumbnailsPane::contextMenuRequested, this, [this](const QPoint &gp) {
        if (!currentTab())
            return;
        QMenu m(this);
        m.addAction(aInsertBlank);
        m.addAction(aInsertFile);
        m.addSeparator();
        m.addAction(aRotPagesL);
        m.addAction(aRotPagesR);
        m.addAction(aMovePages);
        m.addSeparator();
        m.addAction(aExtractPages);
        m.addAction(aDeletePages);
        m.exec(gp);
    });

    // Autosave: a recovery copy of each document with unsaved changes.
    m_autosave = new QTimer(this);
    const int minutes = QSettings().value(QStringLiteral("autosave/minutes"), 5).toInt();
    if (minutes > 0) {
        m_autosave->start(minutes * 60 * 1000);
        connect(m_autosave, &QTimer::timeout, this, &MainWindow::autosave);
    }
}

QVector<int> MainWindow::askPages(const QString &title, bool *ok)
{
    *ok = false;
    DocTab *t = currentTab();
    if (!t)
        return {};
    const int n = t->document()->pageCount();
    QVector<int> sel = m_thumbs->isVisible() ? m_thumbs->selectedPages() : QVector<int>();
    if (sel.isEmpty())
        sel << t->view()->currentPage();
    QString text = formatRange(sel);
    for (;;) {
        bool accepted = false;
        text = QInputDialog::getText(this, title, tr("Pages (e.g. 1-3, 7, or all) of %1:").arg(n), QLineEdit::Normal, text, &accepted);
        if (!accepted)
            return {};
        bool valid = false;
        const QVector<int> pages = parseRange(text, n, &valid);
        if (valid && !pages.isEmpty()) {
            *ok = true;
            return pages;
        }
        QMessageBox::warning(this, title, tr("\"%1\" is not a page range of this document (1 - %2).").arg(text).arg(n));
    }
}

void MainWindow::onInsertBlank()
{
    DocTab *t = currentTab();
    if (!t)
        return;
    QDialog d(this);
    d.setWindowTitle(tr("Insert blank pages"));
    auto *form = new QFormLayout(&d);
    auto *count = new QSpinBox(&d);
    count->setRange(1, 500);
    form->addRow(tr("Number of pages"), count);
    auto *size = new QComboBox(&d);
    const QSizeF cur = t->document()->pageSize(t->view()->currentPage());
    struct Size { QString name; QSizeF pt; };
    const QVector<Size> sizes = {
        { tr("Same as current page (%1 x %2 mm)").arg(qRound(cur.width() * 25.4 / 72)).arg(qRound(cur.height() * 25.4 / 72)), cur },
        { tr("A4 portrait"), QSizeF(595.28, 841.89) }, { tr("A4 landscape"), QSizeF(841.89, 595.28) },
        { tr("A3 landscape"), QSizeF(1190.55, 841.89) }, { tr("A1 landscape"), QSizeF(2383.94, 1683.78) },
        { tr("A0 landscape"), QSizeF(3370.39, 2383.94) }, { tr("Letter portrait"), QSizeF(612, 792) },
    };
    for (const Size &s : sizes)
        size->addItem(s.name);
    form->addRow(tr("Page size"), size);
    auto *where = new QComboBox(&d);
    where->addItems({ tr("After current page"), tr("Before current page"), tr("At the end") });
    form->addRow(tr("Position"), where);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(bb);
    if (d.exec() != QDialog::Accepted)
        return;
    const int c = t->view()->currentPage();
    const int at = where->currentIndex() == 0 ? c + 1 : where->currentIndex() == 1 ? c : t->document()->pageCount();
    QString err;
    if (!t->document()->insertBlankPages(at, count->value(), sizes[size->currentIndex()].pt, &err))
        QMessageBox::warning(this, tr("Insert blank pages"), err);
    else
        t->view()->goToPage(at);
}

// ------------------------------------------------------------------------------------------ area tools

void MainWindow::onAreaPicked(PageView *v, int mode, int page, const QRectF &r)
{
    DocPtr doc = v->document();
    if (!doc || !doc->canEditComments())
        return;
    QString err;
    bool ok = true;
    switch (PageView::AreaMode(mode)) {
    case PageView::AreaAddText: {
        static TextSpec last;
        TextSpec spec = last;
        spec.text.clear();
        if (!textDialog(this, tr("Add text"), tr("The text becomes part of the page (not a comment)."), &spec))
            return;
        last = spec;
        ok = doc->addTextToPage(page, r.topLeft() + QPointF(0, spec.size * 0.8), spec.text, spec.size, spec.color, spec.bold, &err);
        break;
    }
    case PageView::AreaAddImage: {
        const QString f = QFileDialog::getOpenFileName(this, tr("Add image"), QSettings().value(QStringLiteral("edit/imageDir")).toString(),
                                                       tr("Images (*.png *.jpg *.jpeg *.bmp *.tif *.tiff *.gif)"));
        if (f.isEmpty())
            return;
        QSettings().setValue(QStringLiteral("edit/imageDir"), QFileInfo(f).absolutePath());
        // Keep the image's proportions inside the dragged box.
        QRectF box = r;
        const QImage probe(f);
        if (!probe.isNull() && probe.height() > 0) {
            const double ar = double(probe.width()) / probe.height();
            if (box.width() / box.height() > ar)
                box.setWidth(box.height() * ar);
            else
                box.setHeight(box.width() / ar);
        }
        ok = doc->addImageToPage(page, box, f, &err);
        break;
    }
    case PageView::AreaWhiteout:
        ok = doc->whiteoutArea(page, r, &err);
        if (ok)
            statusBar()->showMessage(tr("Content removed - Ctrl+Z to undo"), 5000);
        break;
    case PageView::AreaEditText: {
        // The printed characters inside the box, grouped into lines.
        const PageText pt = doc->contentText(tctx(), page);
        struct Line { QRectF box; QString text; };
        QVector<Line> lines;
        for (int i = 0; i < pt.text.size(); ++i) {
            const QChar ch = pt.text[i];
            if (ch == QLatin1Char('\n') || pt.quads.value(i).isEmpty())
                continue;
            const QRectF q = pt.quads[i].boundingRect();
            if (!r.contains(q.center()))
                continue;
            Line *ln = nullptr;
            for (Line &l : lines)
                if (qAbs(l.box.center().y() - q.center().y()) < qMax(l.box.height(), q.height()) * 0.5) {
                    ln = &l;
                    break;
                }
            if (!ln) {
                lines.append({ q, QString() });
                ln = &lines.last();
            }
            // A gap wider than half a character height is a space the text layer did not carry.
            if (!ln->text.isEmpty() && q.left() - ln->box.right() > q.height() * 0.3 && !ln->text.endsWith(QLatin1Char(' ')))
                ln->text += QLatin1Char(' ');
            ln->text += ch;
            ln->box |= q;
        }
        if (lines.isEmpty()) {
            QMessageBox::information(this, tr("Edit text"),
                                     tr("There is no text inside the box. Scanned pages need OCR first; on drawings made "
                                        "of lines, use Delete Content and Add Text."));
            return;
        }
        std::sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.box.top() < b.box.top(); });
        TextSpec spec;
        QStringList texts;
        QVector<QRectF> boxes;
        QVector<double> heights;
        for (const Line &l : lines) {
            texts << l.text.trimmed();
            boxes << l.box;
            heights << l.box.height();
        }
        std::sort(heights.begin(), heights.end());
        spec.text = texts.join(QLatin1Char('\n'));
        spec.size = qMax(3.0, std::round(heights[heights.size() / 2] / 1.15 * 2) / 2);
        if (!textDialog(this, tr("Edit text"),
                        tr("The old text is removed and the new text is written in its place (Helvetica)."), &spec))
            return;
        ok = doc->replaceText(page, boxes, spec.text, spec.size, spec.color, &err);
        break;
    }
    case PageView::AreaCrop: {
        QMessageBox box(QMessageBox::Question, tr("Crop pages"),
                        tr("Keep only the area you marked (%1 x %2 mm)? The cut-off part stays in the file and Undo restores it.")
                            .arg(qRound(r.width() * 25.4 / 72))
                            .arg(qRound(r.height() * 25.4 / 72)),
                        QMessageBox::Cancel, this);
        QPushButton *one = box.addButton(tr("This Page"), QMessageBox::AcceptRole);
        QPushButton *all = box.addButton(tr("All Pages"), QMessageBox::AcceptRole);
        box.exec();
        QVector<int> pages;
        if (box.clickedButton() == one)
            pages << page;
        else if (box.clickedButton() == all)
            for (int i = 0; i < doc->pageCount(); ++i)
                pages << i;
        if (pages.isEmpty())
            return;
        ok = doc->cropPages(pages, r, &err);
        break;
    }
    }
    if (!ok)
        QMessageBox::warning(this, tr("Edit"), tr("The change could not be made:\n%1").arg(err));
}

// ------------------------------------------------------------------------------------------ recovery

QString MainWindow::recoveryDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/recovery");
}

QString MainWindow::recoveryPathFor(const QString &docPath) const
{
    const QByteArray h = QCryptographicHash::hash(QFileInfo(docPath).absoluteFilePath().toLower().toUtf8(), QCryptographicHash::Sha1).toHex().left(16);
    return recoveryDir() + QLatin1Char('/') + QString::fromLatin1(h) + QStringLiteral(".pdf");
}

void MainWindow::dropRecovery(const QString &docPath)
{
    const QString p = recoveryPathFor(docPath);
    QFile::remove(p);
    QFile::remove(p + QStringLiteral(".txt"));
}

void MainWindow::autosave()
{
    QDir().mkpath(recoveryDir());
    for (int i = 1; i < m_tabs->count(); ++i) {
        auto *t = qobject_cast<DocTab *>(m_tabs->widget(i));
        if (!t || !t->document()->canEditComments())
            continue;
        DocPtr d = t->document();
        if (!d->isModified()) {
            m_autosavedRev.remove(d.get());
            continue;
        }
        if (m_autosavedRev.value(d.get(), -1) == d->revision())
            continue;
        const QString p = recoveryPathFor(d->path());
        QString err;
        if (d->saveRecovery(p, &err)) {
            QFile meta(p + QStringLiteral(".txt"));
            if (meta.open(QIODevice::WriteOnly | QIODevice::Truncate))
                meta.write(d->path().toUtf8());
            m_autosavedRev.insert(d.get(), d->revision());
        }
    }
}

void MainWindow::checkRecovery()
{
    if (QGuiApplication::platformName() == QLatin1String("offscreen"))
        return; // automated tests
    QDir dir(recoveryDir());
    const QStringList metas = dir.entryList({ QStringLiteral("*.pdf.txt") }, QDir::Files);
    for (const QString &m : metas) {
        QFile f(dir.filePath(m));
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QString original = QString::fromUtf8(f.readAll());
        f.close();
        const QString copy = dir.filePath(m.left(m.size() - 4));
        if (!QFileInfo::exists(copy)) {
            QFile::remove(dir.filePath(m));
            continue;
        }
        QMessageBox box(QMessageBox::Warning, tr("Recover unsaved changes"),
                        tr("PDF ERA closed before the changes to\n%1\nwere saved.\n\nA copy with those changes was kept "
                           "(autosaved %2). Open the recovered copy?")
                            .arg(QDir::toNativeSeparators(original),
                                 QFileInfo(copy).lastModified().toString(QStringLiteral("dd/MM/yyyy HH:mm"))),
                        QMessageBox::NoButton, this);
        QPushButton *rec = box.addButton(tr("Open Recovered Copy"), QMessageBox::AcceptRole);
        QPushButton *discard = box.addButton(tr("Discard"), QMessageBox::DestructiveRole);
        box.addButton(tr("Ask Later"), QMessageBox::RejectRole);
        box.exec();
        if (box.clickedButton() == discard) {
            QFile::remove(copy);
            QFile::remove(dir.filePath(m));
        } else if (box.clickedButton() == rec) {
            // Next to the original, so it is easy to compare and to Save As over the original.
            const QFileInfo fi(original);
            QString target = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(" (recovered).pdf");
            for (int n = 2; QFileInfo::exists(target); ++n)
                target = fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(" (recovered %1).pdf").arg(n);
            if (!QFileInfo(fi.absolutePath()).isWritable() || !QFile::copy(copy, target)) {
                target = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/') + fi.completeBaseName()
                         + QStringLiteral(" (recovered).pdf");
                QFile::remove(target);
                QFile::copy(copy, target);
            }
            QFile::remove(copy);
            QFile::remove(dir.filePath(m));
            openFile(target);
            statusBar()->showMessage(tr("Recovered copy opened: %1").arg(QDir::toNativeSeparators(target)), 10000);
        }
    }
}

} // namespace era
