// PDF ERA - main window: the P&ID tab. Highlight sets (test packs, systems) with their colours, line and
// area highlighting, system limit flags, legends, measurement with scale calibration, and the stamp library
// (standard, text stamps with date / name, image stamps such as signatures).
#include "MainWindow.h"
#include "DocTab.h"
#include "PageView.h"
#include "Ribbon.h"
#include "Icons.h"

#include <cmath>
#include <algorithm>
#include <QAction>
#include <QActionGroup>
#include <QApplication>
#include <QColorDialog>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDate>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTabWidget>
#include <QVBoxLayout>

namespace era {

namespace {

const QList<QColor> kSetPalette = { QColor(230, 30, 30), QColor(30, 90, 230), QColor(0, 160, 60), QColor(240, 140, 0),
                                    QColor(200, 0, 200), QColor(0, 170, 190), QColor(140, 80, 20), QColor(120, 60, 200),
                                    QColor(130, 150, 0), QColor(0, 60, 120), QColor(230, 80, 140), QColor(90, 90, 90) };

QIcon swatch(const QColor &c)
{
    QPixmap pm(16, 16);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(c.darker(150), 1));
    p.setBrush(c);
    p.drawRoundedRect(QRectF(1.5, 1.5, 13, 13), 2, 2);
    return QIcon(pm);
}

QString expandTemplate(QString t, const QString &file)
{
    const QString user = QSettings().value(QStringLiteral("comments/author"), qEnvironmentVariable("USERNAME", qEnvironmentVariable("USER"))).toString();
    t.replace(QStringLiteral("{date}"), QDate::currentDate().toString(QStringLiteral("dd/MM/yyyy")));
    t.replace(QStringLiteral("{time}"), QTime::currentTime().toString(QStringLiteral("HH:mm")));
    t.replace(QStringLiteral("{user}"), user);
    t.replace(QStringLiteral("{file}"), QFileInfo(file).completeBaseName());
    return t;
}

} // namespace

// ------------------------------------------------------------------------------------------ sets

QVector<LegendRow> MainWindow::knownSets() const
{
    QVector<LegendRow> out;
    for (const QString &e : QSettings().value(QStringLiteral("pid/sets")).toStringList()) {
        const int bar = e.lastIndexOf(QLatin1Char('|'));
        if (bar > 0)
            out.append({ e.left(bar), QColor(e.mid(bar + 1)), QString() });
    }
    return out;
}

void MainWindow::saveSets(const QVector<LegendRow> &sets)
{
    QStringList l;
    for (const LegendRow &r : sets)
        l << r.name + QLatin1Char('|') + r.color.name();
    QSettings().setValue(QStringLiteral("pid/sets"), l);
}

void MainWindow::refreshSetCombo()
{
    if (!m_setCombo)
        return;
    QVector<LegendRow> sets = knownSets();
    // Sets used in the open document join the list (with the colour they have there).
    if (DocTab *t = currentTab()) {
        DocPtr d = t->document();
        const int n = qMin(d->pageCount(), 50); // enough to pick up the sets of a drawing set
        bool added = false;
        for (int p = 0; p < n; ++p)
            for (const AnnotInfo &a : d->annotations(p)) {
                if (a.set.isEmpty())
                    continue;
                bool known = false;
                for (const LegendRow &r : sets)
                    known = known || r.name == a.set;
                if (!known) {
                    sets.append({ a.set, a.style.color, QString() });
                    added = true;
                }
            }
        if (added)
            saveSets(sets);
    }
    const QString cur = m_activeSetName;
    m_setCombo->blockSignals(true);
    m_setCombo->clear();
    m_setCombo->addItem(tr("(No set)"));
    for (const LegendRow &r : sets)
        m_setCombo->addItem(swatch(r.color), r.name, r.color);
    m_setCombo->insertSeparator(m_setCombo->count());
    m_setCombo->addItem(Icons::get(QStringLiteral("new-set")), tr("New set..."));
    const int i = m_setCombo->findText(cur);
    m_setCombo->setCurrentIndex(i > 0 ? i : 0);
    m_setCombo->blockSignals(false);
}

void MainWindow::applyActiveSet()
{
    for (int i = 1; i < m_tabs->count(); ++i)
        if (auto *t = qobject_cast<DocTab *>(m_tabs->widget(i)))
            t->view()->setActiveSet(m_activeSetName, m_activeSetColor);
}

bool MainWindow::newSet()
{
    QDialog d(this);
    d.setWindowTitle(tr("New set"));
    auto *form = new QFormLayout(&d);
    auto *name = new QLineEdit(&d);
    const QVector<LegendRow> sets = knownSets();
    name->setText(QStringLiteral("TP-%1").arg(sets.size() + 1, 2, 10, QLatin1Char('0')));
    name->selectAll();
    form->addRow(tr("Name (test pack, system or subsystem)"), name);
    QColor color = kSetPalette.value(sets.size() % kSetPalette.size());
    auto *colorBtn = new QPushButton(&d);
    auto paint = [&] { colorBtn->setIcon(swatch(color)); colorBtn->setText(color.name().toUpper()); };
    paint();
    connect(colorBtn, &QPushButton::clicked, &d, [&] {
        const QColor c = QColorDialog::getColor(color, &d, tr("Set colour"));
        if (c.isValid()) {
            color = c;
            paint();
        }
    });
    form->addRow(tr("Colour"), colorBtn);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    form->addRow(bb);
    if (d.exec() != QDialog::Accepted || name->text().trimmed().isEmpty())
        return false;
    QVector<LegendRow> all = sets;
    const QString n = name->text().trimmed();
    bool replaced = false;
    for (LegendRow &r : all)
        if (r.name == n) {
            r.color = color;
            replaced = true;
        }
    if (!replaced)
        all.append({ n, color, QString() });
    saveSets(all);
    m_activeSetName = n;
    m_activeSetColor = color;
    refreshSetCombo();
    applyActiveSet();
    return true;
}

// ------------------------------------------------------------------------------------------ stamps

void MainWindow::rebuildStampMenu()
{
    QMenu *menu = aStamp->menu();
    if (!menu) {
        menu = new QMenu(this);
        aStamp->setMenu(menu);
    }
    menu->clear();
    auto choose = [this](const QString &name, const QString &text, const QColor &color, const QString &image) {
        m_stampName = name;
        m_stampTemplate = text;
        m_stampColor = color;
        m_stampImage = image;
        if (PageView *v = currentView()) {
            applyStampChoice(v);
            aStamp->setChecked(true);
            v->setStylePreset(PageView::PresetNone);
            v->setCommentTool(AnnotKind::Stamp);
        }
    };
    // PDF ERA stamps: text with name and date, images (signatures, company stamps).
    QStringList custom = QSettings().value(QStringLiteral("stamps/custom")).toStringList();
    if (!QSettings().contains(QStringLiteral("stamps/custom"))) {
        custom = { QStringLiteral("text|TEST PACK APPROVED\n{user}\n{date}|#c81e1e"),
                   QStringLiteral("text|MC ACCEPTED\n{user}\n{date}|#14781e"),
                   QStringLiteral("text|PUNCH A\n{user} {date}|#c81e1e"),
                   QStringLiteral("text|PUNCH B\n{user} {date}|#d87a00"),
                   QStringLiteral("text|RELEASED FOR COMMISSIONING\n{user}\n{date}|#1e50c8") };
        QSettings().setValue(QStringLiteral("stamps/custom"), custom);
    }
    menu->addSection(tr("My stamps"));
    for (const QString &e : custom) {
        const QStringList parts = e.split(QLatin1Char('|'));
        if (parts.size() < 2)
            continue;
        if (parts[0] == QLatin1String("text")) {
            const QColor c(parts.value(2, QStringLiteral("#c81e1e")));
            QAction *a = menu->addAction(swatch(c), QString(parts[1]).replace(QLatin1Char('\n'), QStringLiteral("  /  ")));
            connect(a, &QAction::triggered, this, [choose, t = parts[1], c] { choose(QString::fromLatin1(kEraTextStamp), t, c, QString()); });
        } else if (parts[0] == QLatin1String("image") && QFileInfo::exists(parts[1])) {
            QAction *a = menu->addAction(QIcon(parts[1]), parts.value(2, QFileInfo(parts[1]).completeBaseName()));
            connect(a, &QAction::triggered, this, [choose, f = parts[1]] { choose(QString::fromLatin1(kEraImageStamp), QString(), QColor(), f); });
        }
    }
    menu->addSeparator();
    menu->addAction(Icons::get(QStringLiteral("add-text")), tr("New Text Stamp..."), this, [this] {
        QDialog d(this);
        d.setWindowTitle(tr("New text stamp"));
        auto *v = new QVBoxLayout(&d);
        auto *hint = new QLabel(tr("One line per row; the first row is large and bold.\n"
                                   "{user}, {date}, {time} and {file} are filled in when the stamp is placed."), &d);
        v->addWidget(hint);
        auto *edit = new QPlainTextEdit(QStringLiteral("APPROVED\n{user}\n{date}"), &d);
        edit->setMinimumSize(340, 110);
        v->addWidget(edit);
        QColor color(200, 30, 30);
        auto *colorBtn = new QPushButton(swatch(color), color.name().toUpper(), &d);
        connect(colorBtn, &QPushButton::clicked, &d, [&] {
            const QColor c = QColorDialog::getColor(color, &d);
            if (c.isValid()) {
                color = c;
                colorBtn->setIcon(swatch(c));
                colorBtn->setText(c.name().toUpper());
            }
        });
        v->addWidget(colorBtn);
        auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
        connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
        connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        v->addWidget(bb);
        if (d.exec() != QDialog::Accepted || edit->toPlainText().trimmed().isEmpty())
            return;
        QStringList l = QSettings().value(QStringLiteral("stamps/custom")).toStringList();
        l << QStringLiteral("text|%1|%2").arg(edit->toPlainText().trimmed().remove(QLatin1Char('|')), color.name());
        QSettings().setValue(QStringLiteral("stamps/custom"), l);
        rebuildStampMenu();
    });
    menu->addAction(Icons::get(QStringLiteral("add-image")), tr("New Image Stamp..."), this, [this] {
        const QString f = QFileDialog::getOpenFileName(this, tr("Image stamp (signature, company stamp)"), QString(),
                                                       tr("Images (*.png *.jpg *.jpeg *.bmp)"));
        if (f.isEmpty())
            return;
        // Keep a copy: the stamp must still work when the original file moves.
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + QStringLiteral("/stamps");
        QDir().mkpath(dir);
        QString target = dir + QLatin1Char('/') + QFileInfo(f).fileName();
        for (int n = 2; QFileInfo::exists(target); ++n)
            target = dir + QLatin1Char('/') + QFileInfo(f).completeBaseName() + QStringLiteral("-%1.").arg(n) + QFileInfo(f).suffix();
        QFile::copy(f, target);
        bool ok = false;
        const QString name = QInputDialog::getText(this, tr("Image stamp"), tr("Name"), QLineEdit::Normal, QFileInfo(f).completeBaseName(), &ok);
        QStringList l = QSettings().value(QStringLiteral("stamps/custom")).toStringList();
        l << QStringLiteral("image|%1|%2").arg(target, ok && !name.isEmpty() ? name : QFileInfo(f).completeBaseName());
        QSettings().setValue(QStringLiteral("stamps/custom"), l);
        rebuildStampMenu();
    });
    menu->addAction(Icons::get(QStringLiteral("delete")), tr("Remove a Stamp..."), this, [this] {
        QStringList l = QSettings().value(QStringLiteral("stamps/custom")).toStringList();
        QStringList names;
        for (const QString &e : l)
            names << e.section(QLatin1Char('|'), 1, 1).replace(QLatin1Char('\n'), QStringLiteral(" / "));
        bool ok = false;
        const QString pick = QInputDialog::getItem(this, tr("Remove a stamp"), tr("Stamp"), names, 0, false, &ok);
        if (!ok)
            return;
        l.removeAt(names.indexOf(pick));
        QSettings().setValue(QStringLiteral("stamps/custom"), l);
        rebuildStampMenu();
    });
    menu->addSection(tr("Standard"));
    for (const QString &n : { QStringLiteral("Approved"), QStringLiteral("NotApproved"), QStringLiteral("Draft"),
                              QStringLiteral("Final"), QStringLiteral("Confidential"), QStringLiteral("ForComment"),
                              QStringLiteral("Experimental"), QStringLiteral("Expired"), QStringLiteral("AsIs"),
                              QStringLiteral("Departmental"), QStringLiteral("NotForPublicRelease"),
                              QStringLiteral("ForPublicRelease"), QStringLiteral("Sold"), QStringLiteral("TopSecret") }) {
        QAction *a = menu->addAction(n);
        connect(a, &QAction::triggered, this, [choose, n] { choose(n, QString(), QColor(), QString()); });
    }
}

void MainWindow::applyStampChoice(PageView *v)
{
    v->setStampName(m_stampName);
    v->setStampText(expandTemplate(m_stampTemplate, v->document() ? v->document()->path() : QString()), m_stampColor);
    v->setStampImage(m_stampImage);
}

// ------------------------------------------------------------------------------------------ measurement

QString MainWindow::scaleKey(const QString &docPath) const
{
    return QStringLiteral("measure/") + QString::fromLatin1(QCryptographicHash::hash(QFileInfo(docPath).absoluteFilePath().toLower().toUtf8(),
                                                                                     QCryptographicHash::Sha1).toHex().left(16));
}

void MainWindow::loadScales(PageView *v)
{
    v->clearMeasureScales();
    for (const QString &e : QSettings().value(scaleKey(v->document()->path())).toStringList()) {
        const QStringList p = e.split(QLatin1Char('|'));
        if (p.size() == 3)
            v->setMeasureScale(p[0].toInt(), p[1].toDouble(), p[2]);
    }
}

void MainWindow::updateScaleLabel()
{
    PageView *v = currentView();
    if (!v || !m_scaleLabel) {
        if (m_scaleLabel)
            m_scaleLabel->setText(tr("Scale: -"));
        return;
    }
    const auto sc = v->measureScale(v->currentPage());
    // As a drawing scale on paper (1 : N with paper in mm) when the unit allows it.
    double toMm = 0;
    if (sc.second == QLatin1String("mm")) toMm = 1;
    else if (sc.second == QLatin1String("m")) toMm = 1000;
    else if (sc.second == QLatin1String("cm")) toMm = 10;
    else if (sc.second == QLatin1String("in")) toMm = 25.4;
    else if (sc.second == QLatin1String("ft")) toMm = 304.8;
    QString text;
    if (toMm > 0) {
        const double ratio = sc.first * toMm / (25.4 / 72.0);
        text = tr("Scale 1:%1 (%2)").arg(ratio, 0, 'g', 5).arg(sc.second);
    } else {
        text = tr("1 in = %1 %2").arg(sc.first * 72, 0, 'g', 5).arg(sc.second);
    }
    m_scaleLabel->setText(text);
}

void MainWindow::onCalibrate()
{
    PageView *v = currentView();
    if (!v)
        return;
    DocPtr doc = v->document();
    const auto sel = v->selectedAnnotInfos();
    AnnotInfo ref;
    for (const AnnotInfo &a : sel)
        if (a.kind == AnnotKind::Distance)
            ref = a;
    const double refPt = ref.points.size() == 2 ? QLineF(ref.points[0], ref.points[1]).length() : 0;

    QDialog d(this);
    d.setWindowTitle(tr("Measurement scale"));
    auto *v1 = new QVBoxLayout(&d);
    auto *byRatio = new QRadioButton(tr("Drawing scale"), &d);
    auto *byRef = new QRadioButton(refPt > 0 ? tr("The selected distance is") : tr("The selected distance is (select a distance first)"), &d);
    byRef->setEnabled(refPt > 0);
    auto *ratio = new QDoubleSpinBox(&d);
    ratio->setRange(0.001, 1e6);
    ratio->setDecimals(3);
    ratio->setPrefix(QStringLiteral("1 : "));
    ratio->setValue(QSettings().value(QStringLiteral("measure/lastRatio"), 50).toDouble());
    auto *real = new QDoubleSpinBox(&d);
    real->setRange(0.000001, 1e9);
    real->setDecimals(3);
    real->setValue(1.0);
    auto *unit = new QComboBox(&d);
    unit->addItems({ QStringLiteral("mm"), QStringLiteral("cm"), QStringLiteral("m"), QStringLiteral("in"), QStringLiteral("ft") });
    unit->setCurrentText(QSettings().value(QStringLiteral("measure/lastUnit"), QStringLiteral("m")).toString());
    auto *row1 = new QHBoxLayout;
    row1->addWidget(byRatio);
    row1->addWidget(ratio);
    row1->addWidget(new QLabel(tr("(paper in mm)"), &d));
    v1->addLayout(row1);
    auto *row2 = new QHBoxLayout;
    row2->addWidget(byRef);
    row2->addWidget(real);
    v1->addLayout(row2);
    auto *form = new QFormLayout;
    form->addRow(tr("Show results in"), unit);
    auto *scope = new QComboBox(&d);
    scope->addItems({ tr("This page"), tr("All pages") });
    form->addRow(tr("Apply to"), scope);
    v1->addLayout(form);
    auto *note = new QLabel(tr("Measurements already on the page are recalculated with the new scale."), &d);
    note->setWordWrap(true);
    v1->addWidget(note);
    (refPt > 0 ? byRef : byRatio)->setChecked(true);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &d);
    connect(bb, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    v1->addWidget(bb);
    if (d.exec() != QDialog::Accepted)
        return;
    const QString u = unit->currentText();
    const double unitMm = u == QLatin1String("mm") ? 1 : u == QLatin1String("cm") ? 10 : u == QLatin1String("m") ? 1000
                          : u == QLatin1String("in") ? 25.4 : 304.8;
    double scale;
    if (byRef->isChecked() && refPt > 0)
        scale = real->value() / refPt;
    else
        scale = (25.4 / 72.0) * ratio->value() / unitMm; // one point of paper, in real units
    QSettings().setValue(QStringLiteral("measure/lastRatio"), ratio->value());
    QSettings().setValue(QStringLiteral("measure/lastUnit"), u);
    const bool all = scope->currentIndex() == 1;
    const int page = v->currentPage();
    // Persist per document.
    QStringList stored = QSettings().value(scaleKey(doc->path())).toStringList();
    const QString key = QString::number(all ? -1 : page) + QLatin1Char('|');
    if (all)
        stored.clear(); // one scale for the whole document
    else
        for (int i = stored.size() - 1; i >= 0; --i)
            if (stored[i].startsWith(key))
                stored.removeAt(i);
    stored << key + QString::number(scale, 'g', 12) + QLatin1Char('|') + u;
    QSettings().setValue(scaleKey(doc->path()), stored);
    loadScales(v);
    // Recalculate the measurements already drawn.
    const int first = all ? 0 : page, last = all ? doc->pageCount() - 1 : page;
    int changed = 0;
    for (int p = first; p <= last; ++p) {
        QVector<int> objs;
        for (const AnnotInfo &a : doc->annotations(p))
            if (a.measureScale > 0)
                objs << a.obj;
        if (!objs.isEmpty() && doc->setMeasureScale(p, objs, scale, u))
            changed += objs.size();
    }
    updateScaleLabel();
    statusBar()->showMessage(tr("Scale set; %n measurement(s) recalculated", nullptr, changed), 6000);
}

// ------------------------------------------------------------------------------------------ actions and tab

void MainWindow::buildPidActions()
{
    aLineHighlight = act(tr("Line Highlight"), QStringLiteral("line-highlight"), QKeySequence(),
                         tr("Highlight a line run in the colour of the active set (click each bend, double-click to finish; Shift: 0 / 45 / 90)"));
    aLineHighlight->setCheckable(true);
    m_toolGroup->addAction(aLineHighlight);
    m_commentActs.insert(aLineHighlight, AnnotKind::Polyline);
    aLimitFlag = act(tr("Limit Flag"), QStringLiteral("limit-flag"), QKeySequence(), tr("System / test pack limit flag (click where the limit is)"));
    aLimitFlag->setCheckable(true);
    m_toolGroup->addAction(aLimitFlag);
    m_commentActs.insert(aLimitFlag, AnnotKind::Stamp);
    struct Def { const char *text; const char *icon; AnnotKind kind; const char *tip; };
    const Def defs[] = {
        { QT_TR_NOOP("Distance"), "distance", AnnotKind::Distance, QT_TR_NOOP("Measure a distance (Shift: 0 / 45 / 90)") },
        { QT_TR_NOOP("Perimeter"), "perimeter", AnnotKind::Perimeter, QT_TR_NOOP("Measure a length along a route: click each point, double-click to finish") },
        { QT_TR_NOOP("Area"), "area-measure", AnnotKind::Area, QT_TR_NOOP("Measure an area: click each corner, double-click to finish") },
    };
    for (const Def &d : defs) {
        QAction *a = act(tr(d.text), QString::fromLatin1(d.icon), QKeySequence(), tr(d.tip));
        a->setCheckable(true);
        m_toolGroup->addAction(a);
        m_commentActs.insert(a, d.kind);
        if (d.kind == AnnotKind::Distance) aDistance = a;
        if (d.kind == AnnotKind::Perimeter) aPerimeter = a;
        if (d.kind == AnnotKind::Area) aAreaMeasure = a;
    }
    aCalibrate = act(tr("Scale"), QStringLiteral("calibrate"), QKeySequence(), tr("Set the drawing scale, or calibrate from a selected distance"));
    connect(aCalibrate, &QAction::triggered, this, &MainWindow::onCalibrate);
    aNewSet = act(tr("New Set"), QStringLiteral("new-set"), QKeySequence(), tr("New highlight set (test pack, system) with its colour"));
    connect(aNewSet, &QAction::triggered, this, [this] { newSet(); });
    aAssignSet = act(tr("Assign to Set"), QStringLiteral("assign-set"), QKeySequence(), tr("Put the selected comments in the active set (and its colour)"));
    connect(aAssignSet, &QAction::triggered, this, [this] {
        PageView *v = currentView();
        if (!v || v->selectedAnnots().isEmpty())
            return;
        if (m_activeSetName.isEmpty()) {
            statusBar()->showMessage(tr("Choose a set first"), 4000);
            return;
        }
        v->document()->assignSet(v->annotPage(), v->selectedAnnots(), m_activeSetName, m_activeSetColor);
    });
    aInsertLegend = act(tr("Insert Legend"), QStringLiteral("legend"), QKeySequence(), tr("Legend of the sets used on this page (top right; move it like any comment)"));
    connect(aInsertLegend, &QAction::triggered, this, [this] {
        PageView *v = currentView();
        if (!v)
            return;
        DocPtr d = v->document();
        const int page = v->currentPage();
        const QVector<LegendRow> rows = d->setsOnPage(page);
        if (rows.isEmpty()) {
            QMessageBox::information(this, tr("Legend"), tr("No comments on this page belong to a set yet. Choose a set in the P&ID tab, then highlight."));
            return;
        }
        const QSizeF ps = d->pageSize(page);
        const double rowH = qBound(12.0, ps.height() / 50, 40.0);
        const double w = rowH * 14;
        const QRectF box(ps.width() - w - rowH * 2, rowH * 2, w, rowH * (rows.size() + 1.4));
        QString err;
        const int obj = d->createLegend(page, box, QSettings().value(QStringLiteral("pid/legendTitle"), tr("LEGEND")).toString(), rows, &err);
        if (!obj)
            QMessageBox::warning(this, tr("Legend"), err);
        else
            v->selectAnnots(page, { obj }, true);
    });
    aUpdateLegend = act(tr("Update Legend"), QStringLiteral("legend-update"), QKeySequence(), tr("Bring the legends on this page up to date with its sets"));
    connect(aUpdateLegend, &QAction::triggered, this, [this] {
        PageView *v = currentView();
        if (!v)
            return;
        DocPtr d = v->document();
        const int page = v->currentPage();
        const QVector<LegendRow> rows = d->setsOnPage(page);
        int n = 0;
        for (const AnnotInfo &a : d->annotations(page))
            if (a.icon == QLatin1String(kEraLegend)) {
                d->updateLegend(page, a.obj, QSettings().value(QStringLiteral("pid/legendTitle"), tr("LEGEND")).toString(), rows);
                ++n;
            }
        statusBar()->showMessage(n ? tr("%n legend(s) updated", nullptr, n) : tr("No legend on this page"), 4000);
    });

    m_setCombo = new QComboBox(this);
    m_setCombo->setMinimumWidth(170);
    m_setCombo->setToolTip(tr("Active set: what you highlight joins it and takes its colour"));
    connect(m_setCombo, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        if (i == m_setCombo->count() - 1) {
            if (!newSet())
                refreshSetCombo();
            return;
        }
        m_activeSetName = i == 0 ? QString() : m_setCombo->itemText(i);
        m_activeSetColor = i == 0 ? QColor() : m_setCombo->itemData(i).value<QColor>();
        applyActiveSet();
        statusBar()->showMessage(m_activeSetName.isEmpty() ? tr("No active set") : tr("Active set: %1").arg(m_activeSetName), 4000);
    });
    m_scaleLabel = new QLabel(tr("Scale: -"), this);
    m_scaleLabel->setObjectName(QStringLiteral("RibbonGroupCaption"));
    m_scaleLabel->setMinimumWidth(130);

    // The tools set their style preset and stamp before PageView switches to the tool.
    connect(m_toolGroup, &QActionGroup::triggered, this, [this](QAction *a) {
        PageView *v = currentView();
        if (!v || !m_commentActs.contains(a))
            return;
        v->setStylePreset(a == aLineHighlight ? PageView::PresetLineHighlight : PageView::PresetNone);
        if (a == aLimitFlag) {
            v->setStampName(QString::fromLatin1(kEraLimitFlag));
            v->setStampText(m_activeSetName.isEmpty() ? tr("LIMIT") : m_activeSetName, m_activeSetColor);
        } else if (a == aStamp) {
            applyStampChoice(v);
        }
        // setCommentTool ran first (connected earlier); run again so the preset applies to this tool.
        v->setCommentTool(m_commentActs.value(a));
    });
    rebuildStampMenu();
}

void MainWindow::buildPidTab()
{
    RibbonPage *pid = m_ribbon->addTab(tr("P&&ID"));
    pid->beginGroup(tr("Tools"));
    pid->addSmallColumn({ aHand, aSelect, aKeepTool });
    pid->beginGroup(tr("Sets"));
    pid->addWidgetColumn({ m_setCombo });
    pid->addSmallColumn({ aNewSet, aAssignSet });
    pid->beginGroup(tr("Highlight"));
    pid->addLarge(aLineHighlight);
    QHash<AnnotKind, QAction *> by;
    for (auto it = m_commentActs.cbegin(); it != m_commentActs.cend(); ++it)
        if (it.key() != aLineHighlight && it.key() != aLimitFlag)
            by.insert(it.value(), it.key());
    pid->addSmallColumn({ by.value(AnnotKind::AreaHighlight), by.value(AnnotKind::Cloud), aLimitFlag });
    pid->beginGroup(tr("Legend"));
    pid->addLarge(aInsertLegend);
    pid->addSmallColumn({ aUpdateLegend });
    pid->beginGroup(tr("Measure"));
    pid->addLarge(aDistance);
    pid->addSmallColumn({ aPerimeter, aAreaMeasure, aCalibrate });
    pid->addWidgetColumn({ m_scaleLabel });
    pid->beginGroup(tr("Stamps"));
    pid->addLarge(aStamp);
    pid->finish();
}

} // namespace era
