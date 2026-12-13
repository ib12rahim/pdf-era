#include "CommentPanes.h"
#include "PageView.h"
#include "Icons.h"
#include "Theme.h"

#include <cmath>
#include <algorithm>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileInfo>
#include <QMenu>
#include <QWidgetAction>
#include <QTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QTextStream>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QPdfWriter>
#include <QPageSize>
#include <QDateTime>
#include <QTextLayout>
#include <QTextOption>

namespace era {

namespace {

QIcon swatch(const QColor &c, int size = 14, bool none = false)
{
    QPixmap pm(size, size);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    if (none) {
        p.setPen(QPen(QColor(200, 60, 60), 1.5));
        p.setBrush(Qt::white);
        p.drawRect(QRectF(1, 1, size - 2, size - 2));
        p.drawLine(QPointF(2, size - 2), QPointF(size - 2, 2));
    } else {
        p.setPen(QPen(QColor(0, 0, 0, 90), 1));
        p.setBrush(c);
        p.drawRect(QRectF(0.5, 0.5, size - 1, size - 1));
    }
    return QIcon(pm);
}

const QStringList kEndNames = { QObject::tr("None"), QObject::tr("Square"), QObject::tr("Circle"), QObject::tr("Diamond"),
                                QObject::tr("Open arrow"), QObject::tr("Closed arrow"), QObject::tr("Butt"),
                                QObject::tr("Reverse open arrow"), QObject::tr("Reverse closed arrow"), QObject::tr("Slash") };

bool hasStroke(AnnotKind k)
{
    switch (k) {
    case AnnotKind::Line: case AnnotKind::Arrow: case AnnotKind::Polyline: case AnnotKind::Polygon: case AnnotKind::Cloud:
    case AnnotKind::Rectangle: case AnnotKind::Oval: case AnnotKind::Pencil: case AnnotKind::TextBox: case AnnotKind::Callout:
    case AnnotKind::Distance: case AnnotKind::Perimeter: case AnnotKind::Area:
        return true;
    default:
        return false;
    }
}
bool hasFill(AnnotKind k)
{
    return k == AnnotKind::Rectangle || k == AnnotKind::Oval || k == AnnotKind::Polygon || k == AnnotKind::Cloud
           || k == AnnotKind::TextBox || k == AnnotKind::Callout || k == AnnotKind::Typewriter || k == AnnotKind::AreaHighlight;
}
bool hasEnds(AnnotKind k)
{
    return k == AnnotKind::Line || k == AnnotKind::Arrow || k == AnnotKind::Polyline || k == AnnotKind::Distance;
}
bool hasCloud(AnnotKind k)
{
    return k == AnnotKind::Polygon || k == AnnotKind::Cloud || k == AnnotKind::Rectangle || k == AnnotKind::Oval;
}
bool hasFont(AnnotKind k) { return k == AnnotKind::TextBox || k == AnnotKind::Typewriter || k == AnnotKind::Callout; }

} // namespace

// ---------------------------------------------------------------------------- ColorRow

ColorRow::ColorRow(bool allowNone, QWidget *parent)
    : QWidget(parent)
{
    auto *g = new QGridLayout(this);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(3);
    // Foxit-like palette: primaries for marking up drawings first.
    const QList<QColor> colors = { QColor(255, 0, 0), QColor(255, 128, 0), QColor(255, 255, 0), QColor(0, 176, 80),
                                   QColor(0, 170, 255), QColor(0, 0, 255), QColor(160, 0, 255), QColor(255, 0, 255),
                                   QColor(128, 64, 0), QColor(0, 0, 0), QColor(128, 128, 128), QColor(255, 255, 255) };
    int col = 0, row = 0;
    if (allowNone) {
        m_none = new QToolButton(this);
        m_none->setIcon(swatch(QColor(), 16, true));
        m_none->setToolTip(tr("No fill"));
        m_none->setAutoRaise(true);
        m_none->setCheckable(true);
        connect(m_none, &QToolButton::clicked, this, [this] { setColor(QColor()); emit picked(QColor()); });
        g->addWidget(m_none, row, col++);
    }
    for (const QColor &c : colors) {
        auto *b = new QToolButton(this);
        b->setIcon(swatch(c, 16));
        b->setToolTip(c.name().toUpper());
        b->setAutoRaise(true);
        b->setCheckable(true);
        b->setProperty("color", c);
        connect(b, &QToolButton::clicked, this, [this, c] { setColor(c); emit picked(c); });
        g->addWidget(b, row, col++);
        if (col == 7) {
            col = 0;
            ++row;
        }
        m_buttons << b;
    }
    m_more = new QToolButton(this);
    m_more->setText(QStringLiteral("…"));
    m_more->setToolTip(tr("More colours"));
    m_more->setAutoRaise(true);
    connect(m_more, &QToolButton::clicked, this, [this] {
        const QColor c = QColorDialog::getColor(m_color.isValid() ? m_color : Qt::red, this, tr("Colour"));
        if (c.isValid()) {
            setColor(c);
            emit picked(c);
        }
    });
    g->addWidget(m_more, row, col);
}

void ColorRow::setColor(const QColor &c)
{
    m_color = c;
    updateMarks();
}

void ColorRow::updateMarks()
{
    for (QToolButton *b : m_buttons)
        b->setChecked(m_color.isValid() && b->property("color").value<QColor>().rgb() == m_color.rgb());
    if (m_none)
        m_none->setChecked(!m_color.isValid());
    m_more->setIcon(m_color.isValid() ? swatch(m_color, 16) : QIcon());
}

// ---------------------------------------------------------------------------- style changes

void applyCommentStyle(PageView *v, const AnnotStyle &s, int fields)
{
    if (!v)
        return;
    const QVector<int> objs = v->selectedAnnots();
    if (!objs.isEmpty()) {
        if (DocPtr d = v->document())
            d->setAnnotStyle(v->annotPage(), objs, s, fields);
        return;
    }
    // No selection: the change becomes the active tool's default (as in PDF-XChange).
    const AnnotKind k = v->commentKind();
    if (k == AnnotKind::None)
        return;
    AnnotStyle d = PageView::defaultStyle(k);
    if (fields & StyleColor) d.color = s.color;
    if (fields & StyleFill) d.fill = s.fill;
    if (fields & StyleOpacity) d.opacity = s.opacity;
    if (fields & StyleWidth) d.width = s.width;
    if (fields & StyleDash) d.dash = s.dash;
    if (fields & StyleEnds) { d.startEnd = s.startEnd; d.endEnd = s.endEnd; }
    if (fields & StyleCloud) d.cloud = s.cloud;
    if (fields & StyleFont) { d.fontSize = s.fontSize; d.align = s.align; }
    PageView::setDefaultStyle(k, d);
}

// The style shown for the current selection or tool. ok = false: nothing to show.
static AnnotStyle currentStyle(PageView *v, AnnotKind *kind, bool *ok)
{
    *ok = false;
    *kind = AnnotKind::None;
    if (!v)
        return AnnotStyle();
    const auto sel = v->selectedAnnotInfos();
    if (!sel.isEmpty()) {
        *ok = true;
        *kind = sel.first().kind;
        return sel.first().style;
    }
    if (v->commentKind() != AnnotKind::None) {
        *ok = true;
        *kind = v->commentKind();
        return PageView::defaultStyle(*kind);
    }
    return AnnotStyle();
}

// A colour button with a drop-down palette (PDF-XChange's Fill / Stroke colour pickers).
ColorButton::ColorButton(bool allowNone, const QString &text, QWidget *parent)
    : QToolButton(parent)
{
    setObjectName(QStringLiteral("RibbonButton"));
    setText(text);
    setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    setPopupMode(QToolButton::InstantPopup);
    setAutoRaise(true);
    auto *menu = new QMenu(this);
    auto *wa = new QWidgetAction(menu);
    m_row = new ColorRow(allowNone, menu);
    m_row->setContentsMargins(6, 6, 6, 6);
    wa->setDefaultWidget(m_row);
    menu->addAction(wa);
    setMenu(menu);
    connect(m_row, &ColorRow::picked, this, [this, menu](const QColor &c) {
        setColor(c);
        menu->close();
        emit picked(c);
    });
    setColor(QColor());
}

void ColorButton::setColor(const QColor &c)
{
    m_color = c;
    m_row->setColor(c);
    setIcon(swatch(c, 16, !c.isValid()));
}

// ---------------------------------------------------------------------------- Format tab controls

FormatControls::FormatControls(QObject *parent)
    : QObject(parent)
{
    stroke = new ColorButton(false, tr("Stroke Color"));
    fill = new ColorButton(true, tr("Fill Color"));
    opacity = new QSpinBox;
    opacity->setRange(0, 100);
    opacity->setSuffix(QStringLiteral(" %"));
    opacity->setPrefix(tr("Opacity  "));
    width = new QDoubleSpinBox;
    width->setRange(0, 72);
    width->setDecimals(1);
    width->setSingleStep(0.5);
    width->setSuffix(tr(" pt"));
    width->setPrefix(tr("Width  "));
    dash = new QComboBox;
    dash->addItems({ tr("Solid"), tr("Dashed"), tr("Dotted") });
    start = new QComboBox;
    end = new QComboBox;
    start->addItems(kEndNames);
    end->addItems(kEndNames);
    start->setToolTip(tr("Line start"));
    end->setToolTip(tr("Line end"));
    cloud = new QCheckBox(tr("Cloudy border"));
    fontSize = new QDoubleSpinBox;
    fontSize->setRange(4, 144);
    fontSize->setSuffix(tr(" pt"));
    fontSize->setPrefix(tr("Font  "));
    connect(stroke, &ColorButton::picked, this, [this](const QColor &c) { AnnotStyle s; s.color = c; apply(s, StyleColor); });
    connect(fill, &ColorButton::picked, this, [this](const QColor &c) { AnnotStyle s; s.fill = c; apply(s, StyleFill); });
    connect(opacity, &QSpinBox::editingFinished, this, [this] { AnnotStyle s; s.opacity = opacity->value() / 100.0; apply(s, StyleOpacity); });
    connect(width, &QDoubleSpinBox::editingFinished, this, [this] { AnnotStyle s; s.width = width->value(); apply(s, StyleWidth); });
    connect(dash, qOverload<int>(&QComboBox::activated), this, [this](int i) { AnnotStyle s; s.dash = i; s.width = width->value(); apply(s, StyleDash); });
    auto ends = [this] { AnnotStyle s; s.startEnd = start->currentIndex(); s.endEnd = end->currentIndex(); apply(s, StyleEnds); };
    connect(start, qOverload<int>(&QComboBox::activated), this, ends);
    connect(end, qOverload<int>(&QComboBox::activated), this, ends);
    connect(cloud, &QCheckBox::clicked, this, [this](bool on) { AnnotStyle s; s.cloud = on ? 1 : 0; apply(s, StyleCloud); });
    connect(fontSize, &QDoubleSpinBox::editingFinished, this, [this] {
        AnnotStyle s; s.fontSize = fontSize->value(); s.color = stroke->color(); apply(s, StyleFont);
    });
}

void FormatControls::setView(PageView *v)
{
    if (m_view)
        disconnect(m_view, nullptr, this, nullptr);
    m_view = v;
    if (v) {
        connect(v, &PageView::annotSelectionChanged, this, &FormatControls::refresh);
        connect(v, &PageView::toolChanged, this, &FormatControls::refresh);
        if (DocPtr d = v->document())
            connect(d.get(), &PdfDocument::annotationsChanged, this, &FormatControls::refresh);
    }
    refresh();
}

void FormatControls::apply(const AnnotStyle &s, int fields)
{
    if (!m_loading)
        applyCommentStyle(m_view, s, fields);
}

void FormatControls::refresh()
{
    m_loading = true;
    AnnotKind k;
    bool ok;
    const AnnotStyle s = currentStyle(m_view, &k, &ok);
    stroke->setColor(s.color);
    fill->setColor(s.fill);
    opacity->setValue(qRound(s.opacity * 100));
    width->setValue(s.width);
    dash->setCurrentIndex(qBound(0, s.dash, 2));
    start->setCurrentIndex(qBound(0, s.startEnd, 9));
    end->setCurrentIndex(qBound(0, s.endEnd, 9));
    cloud->setChecked(s.cloud > 0);
    fontSize->setValue(s.fontSize);
    stroke->setEnabled(ok);
    fill->setEnabled(ok && hasFill(k));
    opacity->setEnabled(ok);
    width->setEnabled(ok && hasStroke(k));
    dash->setEnabled(ok && hasStroke(k) && k != AnnotKind::Pencil);
    start->setEnabled(ok && hasEnds(k));
    end->setEnabled(ok && hasEnds(k));
    cloud->setEnabled(ok && hasCloud(k));
    fontSize->setEnabled(ok && hasFont(k));
    m_loading = false;
    emit activeChanged(ok);
}

// ---------------------------------------------------------------------------- PropertiesPane

PropertiesPane::PropertiesPane(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("PropertiesPane"));
    setAttribute(Qt::WA_StyledBackground);
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *head = new QWidget(this);
    head->setObjectName(QStringLiteral("PaneHeader"));
    head->setAttribute(Qt::WA_StyledBackground);
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(6, 2, 2, 2);
    m_title = new QLabel(tr("Properties"), head);
    hl->addWidget(m_title, 1);
    auto *close = new QToolButton(head);
    close->setText(QStringLiteral("✕"));
    close->setAutoRaise(true);
    close->setToolTip(tr("Close"));
    connect(close, &QToolButton::clicked, this, &PropertiesPane::closeRequested);
    hl->addWidget(close);
    outer->addWidget(head);
    m_grid = new QTreeWidget(this);
    m_grid->setObjectName(QStringLiteral("PropertyGrid"));
    m_grid->setColumnCount(2);
    m_grid->setHeaderHidden(true);
    m_grid->setIndentation(10);
    m_grid->setRootIsDecorated(true);
    m_grid->setUniformRowHeights(true);
    m_grid->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    m_grid->header()->resizeSection(0, 104);
    m_grid->header()->setStretchLastSection(true);
    outer->addWidget(m_grid, 1);
    m_textTimer.setSingleShot(true);
    m_textTimer.setInterval(700);
    connect(&m_textTimer, &QTimer::timeout, this, &PropertiesPane::applyMeta);
    rebuild();
}

void PropertiesPane::setView(PageView *v)
{
    if (m_view)
        disconnect(m_view, nullptr, this, nullptr);
    if (m_doc)
        disconnect(m_doc.get(), nullptr, this, nullptr);
    m_view = v;
    m_doc = v ? v->document() : DocPtr();
    if (v) {
        connect(v, &PageView::annotSelectionChanged, this, &PropertiesPane::rebuild);
        connect(v, &PageView::toolChanged, this, &PropertiesPane::rebuild);
    }
    if (m_doc)
        connect(m_doc.get(), &PdfDocument::annotationsChanged, this, [this] {
            if (!m_editing)
                rebuild();
        });
    rebuild();
}

QTreeWidgetItem *PropertiesPane::group(const QString &name)
{
    auto *g = new QTreeWidgetItem(m_grid);
    g->setText(0, name);
    g->setFirstColumnSpanned(true);
    QFont f = g->font(0);
    f.setBold(true);
    g->setFont(0, f);
    g->setExpanded(true);
    return g;
}

QTreeWidgetItem *PropertiesPane::row(QTreeWidgetItem *g, const QString &name, const QString &value)
{
    auto *it = new QTreeWidgetItem(g);
    it->setText(0, name);
    it->setText(1, value);
    it->setForeground(0, Theme::textMuted());
    it->setToolTip(0, name);
    it->setSizeHint(0, QSize(0, 24));
    return it;
}

void PropertiesPane::rowWidget(QTreeWidgetItem *g, const QString &name, QWidget *w)
{
    auto *it = row(g, name, QString());
    w->setFixedHeight(22);
    m_grid->setItemWidget(it, 1, w);
}

void PropertiesPane::rebuild()
{
    m_grid->clear();
    if (!m_view) {
        m_title->setText(tr("Properties"));
        return;
    }
    const auto sel = m_view->selectedAnnotInfos();
    AnnotKind k;
    bool ok;
    const AnnotStyle s = currentStyle(m_view, &k, &ok);

    if (!ok) {
        // Nothing selected, no comment tool: the document, as PDF-XChange shows the active tool's properties.
        m_title->setText(tr("Properties"));
        QTreeWidgetItem *g = group(tr("Document"));
        if (DocPtr d = m_view->document()) {
            row(g, tr("File"), QFileInfo(d->path()).fileName())->setToolTip(1, d->path());
            row(g, tr("Pages"), QString::number(d->pageCount()));
            const QSizeF ps = d->pageSize(m_view->currentPage());
            row(g, tr("Page size"), QStringLiteral("%1 x %2 mm").arg(ps.width() * 25.4 / 72, 0, 'f', 0).arg(ps.height() * 25.4 / 72, 0, 'f', 0));
            row(g, tr("File size"), QStringLiteral("%1 MB").arg(QFileInfo(d->path()).size() / 1048576.0, 0, 'f', 1));
            row(g, tr("Comments"), QString::number(d->annotations(m_view->currentPage()).size()) + tr(" on this page"));
        }
        return;
    }
    m_title->setText(sel.isEmpty() ? tr("%1 Tool Properties").arg(annotKindName(k)) : tr("%1 Properties").arg(annotKindName(k)));

    // General
    QTreeWidgetItem *g = group(tr("General"));
    if (sel.size() == 1) {
        const AnnotInfo &a = sel.first();
        auto *subject = new QLineEdit(a.subject);
        auto *author = new QLineEdit(a.author);
        connect(subject, &QLineEdit::editingFinished, this, [this, subject] { m_subject = subject->text(); applyMeta(); });
        connect(author, &QLineEdit::editingFinished, this, [this, author] { m_author = author->text(); applyMeta(); });
        m_subject = a.subject;
        m_author = a.author;
        m_text = a.contents;
        m_status = a.status;
        rowWidget(g, tr("Subject"), subject);
        rowWidget(g, tr("Author"), author);
        row(g, tr("Created"), a.created.isValid() ? a.created.toString(QStringLiteral("dd/MM/yyyy HH:mm")) : tr("<Not set>"));
        row(g, tr("Modified"), a.modified.isValid() ? a.modified.toString(QStringLiteral("dd/MM/yyyy HH:mm")) : tr("<Not set>"));
        if (!a.set.isEmpty())
            row(g, tr("Set"), a.set);
        if (a.measureScale > 0) {
            QTreeWidgetItem *mg = group(tr("Measurement"));
            row(mg, tr("Value"), a.contents);
            row(mg, tr("Scale"), tr("1 pt = %1 %2  (1 in = %3 %2)").arg(a.measureScale, 0, 'g', 5).arg(a.measureUnit)
                                     .arg(a.measureScale * 72, 0, 'g', 5));
        }
        auto *locked = new QComboBox;
        locked->addItems({ tr("No"), tr("Yes") });
        locked->setCurrentIndex(a.locked ? 1 : 0);
        connect(locked, qOverload<int>(&QComboBox::activated), this, [this](int i) { m_view->lockSelectedAnnots(i == 1); });
        rowWidget(g, tr("Locked"), locked);
        auto *status = new QComboBox;
        status->addItems({ tr("None"), tr("Accepted"), tr("Rejected"), tr("Cancelled"), tr("Completed") });
        const int si = status->findText(a.status, Qt::MatchFixedString);
        status->setCurrentIndex(si < 0 ? 0 : si);
        connect(status, qOverload<int>(&QComboBox::activated), this, [this, status](int i) {
            m_status = i == 0 ? QStringLiteral("None") : status->currentText();
            applyMeta();
        });
        rowWidget(g, tr("Review status"), status);
        if (a.kind == AnnotKind::Note || a.kind == AnnotKind::TextBox || a.kind == AnnotKind::Typewriter
            || a.kind == AnnotKind::Callout || !a.contents.isEmpty()) {
            auto *text = new QLineEdit(a.contents);
            connect(text, &QLineEdit::textEdited, this, [this](const QString &t) { m_text = t; m_textTimer.start(); });
            rowWidget(g, tr("Contents"), text);
        }
    } else if (sel.size() > 1) {
        row(g, tr("Selected"), tr("%1 comments").arg(sel.size()));
    } else {
        row(g, tr("Tool"), annotKindName(k));
        row(g, tr("Keep selected"), m_view->keepTool() ? tr("Yes") : tr("No"));
    }

    // Style
    QTreeWidgetItem *st = group(tr("Style"));
    auto *strokeBtn = new ColorButton(false, s.color.isValid() ? s.color.name().toUpper() : QString());
    strokeBtn->setColor(s.color);
    connect(strokeBtn, &ColorButton::picked, this, [this](const QColor &c) { AnnotStyle x; x.color = c; edit(x, StyleColor); });
    rowWidget(st, hasFont(k) ? tr("Text Color") : tr("Stroke Color"), strokeBtn);
    if (hasFill(k)) {
        auto *fillBtn = new ColorButton(true, s.fill.isValid() ? s.fill.name().toUpper() : tr("None"));
        fillBtn->setColor(s.fill);
        connect(fillBtn, &ColorButton::picked, this, [this](const QColor &c) { AnnotStyle x; x.fill = c; edit(x, StyleFill); });
        rowWidget(st, tr("Fill Color"), fillBtn);
    }
    if (hasStroke(k)) {
        auto *style = new QComboBox;
        style->addItems({ tr("Solid"), tr("Dashed"), tr("Dotted") });
        style->setCurrentIndex(qBound(0, s.dash, 2));
        const double wv = s.width;
        connect(style, qOverload<int>(&QComboBox::activated), this, [this, wv](int i) { AnnotStyle x; x.dash = i; x.width = wv; edit(x, StyleDash); });
        rowWidget(st, tr("Border Style"), style);
        auto *w = new QDoubleSpinBox;
        w->setRange(0, 72);
        w->setDecimals(1);
        w->setSingleStep(0.5);
        w->setSuffix(tr(" pt"));
        w->setValue(s.width);
        connect(w, &QDoubleSpinBox::editingFinished, this, [this, w] { AnnotStyle x; x.width = w->value(); edit(x, StyleWidth); });
        rowWidget(st, tr("Border Width"), w);
    }
    auto *op = new QSpinBox;
    op->setRange(0, 100);
    op->setSuffix(QStringLiteral(" %"));
    op->setValue(qRound(s.opacity * 100));
    connect(op, &QSpinBox::editingFinished, this, [this, op] { AnnotStyle x; x.opacity = op->value() / 100.0; edit(x, StyleOpacity); });
    rowWidget(st, tr("Opacity"), op);
    if (hasCloud(k)) {
        auto *c = new QComboBox;
        c->addItems({ tr("None"), tr("Cloudy") });
        c->setCurrentIndex(s.cloud > 0 ? 1 : 0);
        connect(c, qOverload<int>(&QComboBox::activated), this, [this](int i) { AnnotStyle x; x.cloud = i ? 1 : 0; edit(x, StyleCloud); });
        rowWidget(st, tr("Border Effect"), c);
    }
    if (hasEnds(k)) {
        QTreeWidgetItem *le = group(tr("Line Endings"));
        auto *a = new QComboBox;
        auto *b = new QComboBox;
        a->addItems(kEndNames);
        b->addItems(kEndNames);
        a->setCurrentIndex(qBound(0, s.startEnd, 9));
        b->setCurrentIndex(qBound(0, s.endEnd, 9));
        auto ends = [this, a, b] { AnnotStyle x; x.startEnd = a->currentIndex(); x.endEnd = b->currentIndex(); edit(x, StyleEnds); };
        connect(a, qOverload<int>(&QComboBox::activated), this, ends);
        connect(b, qOverload<int>(&QComboBox::activated), this, ends);
        rowWidget(le, tr("Start"), a);
        rowWidget(le, tr("End"), b);
    }
    if (hasFont(k)) {
        QTreeWidgetItem *tx = group(tr("Text"));
        auto *fs = new QDoubleSpinBox;
        fs->setRange(4, 144);
        fs->setSuffix(tr(" pt"));
        fs->setValue(s.fontSize);
        const QColor col = s.color;
        connect(fs, &QDoubleSpinBox::editingFinished, this, [this, fs, col] { AnnotStyle x; x.fontSize = fs->value(); x.color = col; edit(x, StyleFont); });
        rowWidget(tx, tr("Font Size"), fs);
        auto *al = new QComboBox;
        al->addItems({ tr("Left"), tr("Centre"), tr("Right") });
        al->setCurrentIndex(qBound(0, s.align, 2));
        const double fsv = s.fontSize;
        connect(al, qOverload<int>(&QComboBox::activated), this, [this, fsv, col](int i) { AnnotStyle x; x.align = i; x.fontSize = fsv; x.color = col; edit(x, StyleFont); });
        rowWidget(tx, tr("Alignment"), al);
        if (sel.size() == 1 && (k == AnnotKind::TextBox || k == AnnotKind::Typewriter)) {
            auto *rot = new QComboBox;
            rot->addItems({ QStringLiteral("0°"), QStringLiteral("90°"), QStringLiteral("180°"), QStringLiteral("270°") });
            const int cur = ((qRound(sel.first().rotation) % 360) + 360) % 360;
            rot->setCurrentIndex(cur / 90);
            const int page = sel.first().page, obj = sel.first().obj;
            connect(rot, qOverload<int>(&QComboBox::activated), this, [this, page, obj](int i) {
                if (DocPtr d = m_view ? m_view->document() : DocPtr())
                    d->setAnnotRotation(page, obj, i * 90);
                QTimer::singleShot(0, this, &PropertiesPane::rebuild);
            });
            rowWidget(tx, tr("Rotation"), rot);
        }
    }
    if (sel.size() == 1) {
        auto *def = new QPushButton(tr("Set as Default"));
        connect(def, &QPushButton::clicked, this, [this] {
            const auto sl = m_view->selectedAnnotInfos();
            if (!sl.isEmpty())
                PageView::setDefaultStyle(sl.first().kind, sl.first().style);
        });
        rowWidget(st, tr("Tool default"), def);
    }
}

void PropertiesPane::edit(const AnnotStyle &s, int fields)
{
    m_editing = true;
    applyCommentStyle(m_view, s, fields);
    m_editing = false;
    QTimer::singleShot(0, this, &PropertiesPane::rebuild);
}

void PropertiesPane::applyMeta()
{
    if (!m_view)
        return;
    const auto sel = m_view->selectedAnnotInfos();
    if (sel.size() != 1)
        return;
    const AnnotInfo &a = sel.first();
    if (m_text == a.contents && m_author == a.author && m_subject == a.subject
        && (m_status.isEmpty() || m_status.compare(a.status, Qt::CaseInsensitive) == 0))
        return;
    m_editing = true;
    if (DocPtr d = m_view->document())
        d->setAnnotText(a.page, a.obj, m_text, m_author, m_subject,
                        m_status.isEmpty() || m_status.compare(a.status, Qt::CaseInsensitive) == 0 ? QString() : m_status);
    m_editing = false;
}

// ---------------------------------------------------------------------------- CommentsPane

CommentsPane::CommentsPane(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(4);
    auto *title = new QLabel(tr("Comments"), this);
    title->setObjectName(QStringLiteral("PaneTitle"));
    title->setContentsMargins(10, 6, 6, 6);
    v->addWidget(title);
    auto *row = new QHBoxLayout;
    row->setContentsMargins(6, 0, 6, 0);
    m_type = new QComboBox(this);
    m_type->addItem(tr("All types"), -1);
    for (int k = int(AnnotKind::Note); k <= int(AnnotKind::FileAttachment); ++k)
        m_type->addItem(annotKindName(AnnotKind(k)), k);
    m_authorFilter = new QComboBox(this);
    m_authorFilter->addItem(tr("All authors"));
    row->addWidget(m_type, 1);
    row->addWidget(m_authorFilter, 1);
    v->addLayout(row);
    auto *row2 = new QHBoxLayout;
    row2->setContentsMargins(6, 0, 6, 0);
    m_colorFilter = new QComboBox(this);
    m_colorFilter->addItem(tr("All colours"));
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Filter text"));
    m_filter->setClearButtonEnabled(true);
    row2->addWidget(m_colorFilter, 1);
    row2->addWidget(m_filter, 1);
    v->addLayout(row2);
    m_tree = new QTreeWidget(this);
    m_tree->setHeaderHidden(true);
    m_tree->setRootIsDecorated(true);
    m_tree->setUniformRowHeights(false);
    m_tree->setIndentation(14);
    v->addWidget(m_tree, 1);
    m_count = new QLabel(this);
    m_count->setContentsMargins(8, 2, 8, 4);
    v->addWidget(m_count);

    connect(m_type, qOverload<int>(&QComboBox::currentIndexChanged), this, &CommentsPane::rebuild);
    connect(m_authorFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, &CommentsPane::rebuild);
    connect(m_colorFilter, qOverload<int>(&QComboBox::currentIndexChanged), this, &CommentsPane::rebuild);
    connect(m_filter, &QLineEdit::textChanged, this, &CommentsPane::rebuild);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        const int page = it->data(0, Qt::UserRole).toInt();
        const int obj = it->data(0, Qt::UserRole + 1).toInt();
        if (!m_view || obj <= 0)
            return;
        m_syncing = true;
        m_view->selectAnnots(page, { obj }, true);
        m_syncing = false;
    });
    m_reloadTimer.setSingleShot(true);
    m_reloadTimer.setInterval(250);
    connect(&m_reloadTimer, &QTimer::timeout, this, [this] {
        if (!m_doc)
            return;
        if (m_dirtyPages.contains(-1)) {
            reload();
        } else {
            for (int p : m_dirtyPages)
                m_all[p] = m_doc->annotations(p);
            rebuild();
        }
        m_dirtyPages.clear();
    });
}

void CommentsPane::setView(PageView *v)
{
    if (m_view)
        disconnect(m_view, nullptr, this, nullptr);
    if (m_doc)
        disconnect(m_doc.get(), nullptr, this, nullptr);
    m_view = v;
    m_doc = v ? v->document() : DocPtr();
    if (v)
        connect(v, &PageView::annotSelectionChanged, this, &CommentsPane::selectFromView);
    if (m_doc)
        connect(m_doc.get(), &PdfDocument::annotationsChanged, this, &CommentsPane::onAnnotationsChanged);
    if (isVisible())
        reload();
    else
        m_all.clear();
}

void CommentsPane::onAnnotationsChanged(int page)
{
    if (!isVisible()) {
        m_all.clear();
        return;
    }
    m_dirtyPages.insert(page);
    m_reloadTimer.start();
}

void CommentsPane::reload()
{
    m_all.clear();
    if (m_doc)
        for (int p = 0; p < m_doc->pageCount(); ++p) {
            const auto list = m_doc->annotations(p);
            if (!list.isEmpty())
                m_all.insert(p, list);
        }
    // Author and colour filters from what the document holds.
    QSet<QString> authors;
    QSet<QRgb> colors;
    for (const auto &l : std::as_const(m_all))
        for (const AnnotInfo &a : l) {
            if (!a.author.isEmpty())
                authors.insert(a.author);
            if (a.style.color.isValid())
                colors.insert(a.style.color.rgb());
        }
    const QString curA = m_authorFilter->currentText();
    m_authorFilter->blockSignals(true);
    m_authorFilter->clear();
    m_authorFilter->addItem(tr("All authors"));
    QStringList al(authors.begin(), authors.end());
    al.sort(Qt::CaseInsensitive);
    m_authorFilter->addItems(al);
    m_authorFilter->setCurrentIndex(qMax(0, m_authorFilter->findText(curA)));
    m_authorFilter->blockSignals(false);
    const QVariant curC = m_colorFilter->currentData();
    m_colorFilter->blockSignals(true);
    m_colorFilter->clear();
    m_colorFilter->addItem(tr("All colours"));
    for (QRgb c : colors)
        m_colorFilter->addItem(swatch(QColor(c)), QColor(c).name().toUpper(), QVariant::fromValue(uint(c)));
    const int ci = curC.isValid() ? m_colorFilter->findData(curC) : 0;
    m_colorFilter->setCurrentIndex(qMax(0, ci));
    m_colorFilter->blockSignals(false);
    rebuild();
}

void CommentsPane::rebuild()
{
    m_tree->clear();
    if (!m_doc)
        return;
    const int typeFilter = m_type->currentData().toInt();
    const QString author = m_authorFilter->currentIndex() > 0 ? m_authorFilter->currentText() : QString();
    const bool colorOn = m_colorFilter->currentIndex() > 0;
    const QRgb color = colorOn ? QRgb(m_colorFilter->currentData().toUInt()) : 0;
    const QString text = m_filter->text().trimmed();
    int shown = 0;
    QList<int> pages = m_all.keys();
    std::sort(pages.begin(), pages.end());
    for (int p : pages) {
        QTreeWidgetItem *pageItem = nullptr;
        const auto &list = m_all[p];
        for (const AnnotInfo &a : list) {
            if (a.reply || a.groupChild)
                continue;
            if (typeFilter >= 0 && int(a.kind) != typeFilter)
                continue;
            if (!author.isEmpty() && a.author != author)
                continue;
            if (colorOn && a.style.color.rgb() != color)
                continue;
            if (!text.isEmpty() && !a.contents.contains(text, Qt::CaseInsensitive) && !a.subject.contains(text, Qt::CaseInsensitive)
                && !a.author.contains(text, Qt::CaseInsensitive))
                continue;
            if (!pageItem) {
                pageItem = new QTreeWidgetItem(m_tree);
                pageItem->setData(0, Qt::UserRole, p);
                pageItem->setFirstColumnSpanned(true);
                pageItem->setExpanded(true);
            }
            auto *it = new QTreeWidgetItem(pageItem);
            QString line = annotKindName(a.kind);
            if (!a.author.isEmpty())
                line += QStringLiteral("  ·  ") + a.author;
            if (a.modified.isValid())
                line += QStringLiteral("  ·  ") + a.modified.toString(QStringLiteral("dd-MMM-yyyy HH:mm"));
            if (!a.contents.isEmpty())
                line += QLatin1Char('\n') + a.contents.left(160);
            if (!a.status.isEmpty() && a.status != QLatin1String("None"))
                line += QStringLiteral("\n[%1]").arg(a.status);
            it->setText(0, line);
            it->setIcon(0, swatch(a.style.color.isValid() ? a.style.color : QColor(Qt::gray)));
            it->setData(0, Qt::UserRole, p);
            it->setData(0, Qt::UserRole + 1, a.obj);
            it->setToolTip(0, line);
            for (const AnnotInfo &r : list)
                if (r.reply && r.inReplyTo == a.obj) {
                    auto *ri = new QTreeWidgetItem(it);
                    ri->setText(0, QStringLiteral("%1: %2").arg(r.author, r.contents));
                    ri->setData(0, Qt::UserRole, p);
                    ri->setData(0, Qt::UserRole + 1, a.obj);
                }
            ++shown;
            pageItem->setText(0, tr("Page %1 (%2)").arg(p + 1).arg(pageItem->childCount()));
        }
    }
    m_tree->expandAll();
    m_count->setText(tr("%n comment(s)", nullptr, shown));
    selectFromView();
}

void CommentsPane::selectFromView()
{
    if (m_syncing || !m_view)
        return;
    const QVector<int> sel = m_view->selectedAnnots();
    m_tree->blockSignals(true);
    m_tree->clearSelection();
    if (!sel.isEmpty()) {
        for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
            QTreeWidgetItem *pi = m_tree->topLevelItem(i);
            for (int k = 0; k < pi->childCount(); ++k) {
                QTreeWidgetItem *it = pi->child(k);
                if (it->data(0, Qt::UserRole).toInt() == m_view->annotPage() && sel.contains(it->data(0, Qt::UserRole + 1).toInt())) {
                    it->setSelected(true);
                    m_tree->scrollToItem(it);
                }
            }
        }
    }
    m_tree->blockSignals(false);
}

bool CommentsPane::exportCsv(const QString &path, QString *error)
{
    if (!m_doc)
        return false;
    if (m_all.isEmpty())
        reload();
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QTextStream ts(&f);
    ts.setEncoding(QStringConverter::Utf8);
    ts << QChar(0xFEFF);
    auto q = [](QString s) {
        s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + s + QLatin1Char('"');
    };
    ts << "Page,Type,Author,Modified,Subject,Text,Status,Colour,Replies\r\n";
    QList<int> pages = m_all.keys();
    std::sort(pages.begin(), pages.end());
    for (int p : pages)
        for (const AnnotInfo &a : m_all[p]) {
            if (a.reply)
                continue;
            QStringList reps;
            for (const AnnotInfo &r : m_all[p])
                if (r.reply && r.inReplyTo == a.obj)
                    reps << r.author + QStringLiteral(": ") + r.contents;
            ts << (p + 1) << ',' << q(annotKindName(a.kind)) << ',' << q(a.author) << ','
               << q(a.modified.toString(QStringLiteral("yyyy-MM-dd HH:mm"))) << ',' << q(a.subject) << ',' << q(a.contents)
               << ',' << q(a.status) << ',' << q(a.style.color.isValid() ? a.style.color.name().toUpper() : QString()) << ','
               << q(reps.join(QStringLiteral(" | "))) << "\r\n";
        }
    return true;
}

// PDF summary: for each page with comments, a picture of the page with numbered markers and a table of
// the comments (number, type, author, date, status, text, replies). For handing a markup review to people
// who only have a printer.
bool CommentsPane::exportPdf(const QString &path, QString *error)
{
    if (!m_doc)
        return false;
    reload();
    QPdfWriter w(path);
    w.setPageSize(QPageSize(QPageSize::A4));
    w.setResolution(72);
    w.setPageMargins(QMarginsF(36, 36, 36, 36), QPageLayout::Point);
    w.setTitle(tr("Comment summary - %1").arg(QFileInfo(m_doc->path()).fileName()));
    w.setCreator(QStringLiteral("PDF ERA"));
    QPainter p;
    if (!p.begin(&w)) {
        if (error)
            *error = tr("Cannot write %1").arg(path);
        return false;
    }
    const QRectF area(0, 0, w.width(), w.height());
    const QColor ink(0x20, 0x26, 0x2e), muted(0x6a, 0x72, 0x7c), rule(0xc8, 0xcd, 0xd3), band(0xee, 0xf1, 0xf4);
    QFont base(QStringLiteral("Arial")); // embedded as a TrueType subset, so the summary stays searchable
    base.setStyleHint(QFont::SansSerif);
    auto font = [&](double pt, bool bold = false) {
        QFont f = base;
        f.setPointSizeF(pt);
        f.setBold(bold);
        return f;
    };
    double y = 0;
    int sheet = 1;
    auto footer = [&] {
        p.setFont(font(7.5));
        p.setPen(muted);
        p.drawText(QRectF(0, area.bottom() - 12, area.width(), 12), Qt::AlignLeft | Qt::AlignVCenter,
                   QFileInfo(m_doc->path()).fileName());
        p.drawText(QRectF(0, area.bottom() - 12, area.width(), 12), Qt::AlignRight | Qt::AlignVCenter,
                   tr("Sheet %1").arg(sheet));
    };
    auto newSheet = [&] {
        footer();
        w.newPage();
        ++sheet;
        y = 0;
    };
    auto ensure = [&](double h) {
        if (y + h > area.bottom() - 18)
            newSheet();
    };
    auto textHeight = [&](const QFont &f, const QString &t, double width) {
        QFontMetricsF fm(f);
        return fm.boundingRect(QRectF(0, 0, width, 1e6), Qt::TextWordWrap, t).height();
    };

    // Title block.
    int total = 0;
    for (const auto &l : std::as_const(m_all))
        for (const AnnotInfo &a : l)
            total += a.reply ? 0 : 1;
    p.setPen(ink);
    p.setFont(font(16, true));
    p.drawText(QRectF(0, y, area.width(), 24), Qt::AlignLeft | Qt::AlignVCenter, tr("Comment Summary"));
    y += 26;
    p.setFont(font(9));
    p.setPen(muted);
    p.drawText(QRectF(0, y, area.width(), 14), Qt::AlignLeft | Qt::AlignVCenter,
               tr("%1  |  %2 comment(s) on %3 page(s)  |  %4")
                   .arg(QFileInfo(m_doc->path()).fileName())
                   .arg(total)
                   .arg(m_all.size())
                   .arg(QDateTime::currentDateTime().toString(QStringLiteral("dd/MM/yyyy HH:mm"))));
    y += 18;
    p.setPen(QPen(ink, 1.2));
    p.drawLine(QPointF(0, y), QPointF(area.width(), y));
    y += 10;

    // Column layout of the table.
    const double cNo = 22, cType = 78, cAuthor = 80, cDate = 66, cStatus = 58;
    const double cText = area.width() - cNo - cType - cAuthor - cDate - cStatus;
    const double xs[] = { 0, cNo, cNo + cType, cNo + cType + cAuthor, cNo + cType + cAuthor + cDate,
                          cNo + cType + cAuthor + cDate + cStatus };
    auto header = [&] {
        p.fillRect(QRectF(0, y, area.width(), 16), band);
        p.setFont(font(8, true));
        p.setPen(ink);
        const QStringList h = { tr("No."), tr("Type"), tr("Author"), tr("Date"), tr("Status"), tr("Comment") };
        for (int i = 0; i < 6; ++i)
            p.drawText(QRectF(xs[i] + 3, y, 200, 16), Qt::AlignLeft | Qt::AlignVCenter, h[i]);
        y += 17;
    };

    QList<int> pages = m_all.keys();
    std::sort(pages.begin(), pages.end());
    int number = 0;
    for (int pg : pages) {
        QVector<AnnotInfo> list;
        for (const AnnotInfo &a : m_all[pg])
            if (!a.reply)
                list << a;
        if (list.isEmpty())
            continue;
        // Page picture with numbered markers.
        const QRectF b = m_doc->pageBounds(pg);
        const double maxW = area.width(), maxH = 300;
        const double scale = qMin(maxW / b.width(), maxH / b.height());
        const QSizeF pic(b.width() * scale, b.height() * scale);
        ensure(22 + pic.height() + 40);
        p.setFont(font(11, true));
        p.setPen(ink);
        const QString label = m_doc->pageLabel(pg);
        p.drawText(QRectF(0, y, area.width(), 18), Qt::AlignLeft | Qt::AlignVCenter,
                   label.isEmpty() || label == QString::number(pg + 1) ? tr("Page %1").arg(pg + 1)
                                                                       : tr("Page %1 (%2)").arg(pg + 1).arg(label));
        y += 22;
        const QRectF picRect((area.width() - pic.width()) / 2, y, pic.width(), pic.height());
        try {
            DisplayListPtr dl = m_doc->displayList(tctx(), pg);
            const double z = scale * 3; // ~216 dpi
            if (dl) {
                const QImage img = PdfDocument::renderArea(tctx(), dl.get(), b, z, 0,
                                                           QRect(0, 0, int(b.width() * z), int(b.height() * z)));
                p.drawImage(picRect, img);
            }
        } catch (...) {
        }
        p.setPen(QPen(rule, 0.8));
        p.setBrush(Qt::NoBrush);
        p.drawRect(picRect);
        int n = number;
        p.setFont(font(7, true));
        for (const AnnotInfo &a : list) {
            ++n;
            const QPointF c = picRect.topLeft() + (a.rect.topLeft() - b.topLeft()) * scale - QPointF(6, 6);
            const QRectF dot(c.x() - 7, c.y() - 7, 14, 14);
            p.setPen(QPen(Qt::white, 1));
            p.setBrush(QColor(0xd0, 0x30, 0x30));
            p.drawEllipse(dot);
            p.setPen(Qt::white);
            p.drawText(dot, Qt::AlignCenter, QString::number(n));
        }
        p.setBrush(Qt::NoBrush);
        y += pic.height() + 10;
        header();
        for (const AnnotInfo &a : list) {
            ++number;
            QString text = a.contents.trimmed();
            for (const AnnotInfo &r : m_all[pg])
                if (r.reply && r.inReplyTo == a.obj)
                    text += QStringLiteral("\n  ↳ %1: %2").arg(r.author, r.contents.trimmed());
            const QFont f = font(8);
            const double h = qMax(16.0, textHeight(f, text, cText - 6) + 6);
            if (y + h > area.bottom() - 18) {
                newSheet();
                header();
            }
            p.setFont(f);
            p.setPen(ink);
            const QStringList cells = { QString::number(number), annotKindName(a.kind), a.author,
                                        a.modified.toString(QStringLiteral("dd/MM/yy HH:mm")),
                                        a.status.isEmpty() || a.status == QLatin1String("None") ? QString() : a.status };
            for (int i = 0; i < 5; ++i)
                p.drawText(QRectF(xs[i] + 3, y + 3, (i < 4 ? xs[i + 1] - xs[i] : cStatus) - 6, h - 6),
                           Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, cells[i]);
            if (a.style.color.isValid()) {
                p.fillRect(QRectF(xs[1] - 6, y + 4, 3, h - 8), a.style.color);
            }
            p.drawText(QRectF(xs[5] + 3, y + 3, cText - 6, h - 6), Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, text);
            y += h;
            p.setPen(QPen(rule, 0.5));
            p.drawLine(QPointF(0, y), QPointF(area.width(), y));
        }
        y += 14;
    }
    if (pages.isEmpty()) {
        p.setFont(font(10));
        p.setPen(muted);
        p.drawText(QRectF(0, y, area.width(), 20), Qt::AlignLeft, tr("This document has no comments."));
    }
    footer();
    p.end();
    return true;
}

} // namespace era
