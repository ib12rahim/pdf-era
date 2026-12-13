#include "CommentPanes.h"
#include "PageView.h"
#include "Icons.h"
#include "Theme.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFile>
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
bool hasEnds(AnnotKind k) { return k == AnnotKind::Line || k == AnnotKind::Arrow || k == AnnotKind::Polyline; }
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

// ---------------------------------------------------------------------------- FormatPane

FormatPane::FormatPane(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("FormatPane"));
    auto *outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    outer->setSpacing(0);
    auto *head = new QWidget(this);
    head->setObjectName(QStringLiteral("PaneTitle"));
    auto *hl = new QHBoxLayout(head);
    hl->setContentsMargins(10, 6, 4, 6);
    m_title = new QLabel(tr("Format"), head);
    hl->addWidget(m_title, 1);
    auto *close = new QToolButton(head);
    close->setIcon(Icons::get(QStringLiteral("close")));
    close->setAutoRaise(true);
    connect(close, &QToolButton::clicked, this, &FormatPane::closeRequested);
    hl->addWidget(close);
    outer->addWidget(head);

    auto *scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *body = new QWidget(scroll);
    auto *f = new QFormLayout(body);
    f->setContentsMargins(10, 8, 10, 8);
    f->setVerticalSpacing(8);
    f->setLabelAlignment(Qt::AlignLeft);
    m_hint = new QLabel(body);
    m_hint->setWordWrap(true);
    f->addRow(m_hint);

    m_color = new ColorRow(false, body);
    f->addRow(tr("Colour"), m_color);
    connect(m_color, &ColorRow::picked, this, [this](const QColor &c) {
        AnnotStyle s;
        s.color = c;
        apply(s, StyleColor);
    });
    m_fill = new ColorRow(true, body);
    f->addRow(tr("Fill"), m_fill);
    connect(m_fill, &ColorRow::picked, this, [this](const QColor &c) {
        AnnotStyle s;
        s.fill = c;
        apply(s, StyleFill);
    });

    auto *op = new QWidget(body);
    auto *ol = new QHBoxLayout(op);
    ol->setContentsMargins(0, 0, 0, 0);
    m_opacity = new QSlider(Qt::Horizontal, op);
    m_opacity->setRange(0, 100);
    m_opacitySpin = new QSpinBox(op);
    m_opacitySpin->setRange(0, 100);
    m_opacitySpin->setSuffix(QStringLiteral(" %"));
    ol->addWidget(m_opacity, 1);
    ol->addWidget(m_opacitySpin);
    f->addRow(tr("Opacity"), op);
    connect(m_opacity, &QSlider::valueChanged, m_opacitySpin, &QSpinBox::setValue);
    connect(m_opacitySpin, qOverload<int>(&QSpinBox::valueChanged), m_opacity, &QSlider::setValue);
    connect(m_opacity, &QSlider::sliderReleased, this, [this] {
        AnnotStyle s;
        s.opacity = m_opacity->value() / 100.0;
        apply(s, StyleOpacity);
    });
    connect(m_opacitySpin, &QSpinBox::editingFinished, this, [this] {
        AnnotStyle s;
        s.opacity = m_opacitySpin->value() / 100.0;
        apply(s, StyleOpacity);
    });

    m_width = new QDoubleSpinBox(body);
    m_width->setRange(0, 72);
    m_width->setDecimals(1);
    m_width->setSingleStep(0.5);
    m_width->setSuffix(tr(" pt"));
    f->addRow(tr("Thickness"), m_width);
    connect(m_width, &QDoubleSpinBox::editingFinished, this, [this] {
        AnnotStyle s;
        s.width = m_width->value();
        apply(s, StyleWidth);
    });
    m_dash = new QComboBox(body);
    m_dash->addItems({ tr("Solid"), tr("Dashed"), tr("Dotted") });
    f->addRow(tr("Line style"), m_dash);
    connect(m_dash, qOverload<int>(&QComboBox::activated), this, [this](int i) {
        AnnotStyle s;
        s.dash = i;
        s.width = m_width->value();
        apply(s, StyleDash);
    });
    m_start = new QComboBox(body);
    m_end = new QComboBox(body);
    m_start->addItems(kEndNames);
    m_end->addItems(kEndNames);
    f->addRow(tr("Line start"), m_start);
    f->addRow(tr("Line end"), m_end);
    auto ends = [this] {
        AnnotStyle s;
        s.startEnd = m_start->currentIndex();
        s.endEnd = m_end->currentIndex();
        apply(s, StyleEnds);
    };
    connect(m_start, qOverload<int>(&QComboBox::activated), this, ends);
    connect(m_end, qOverload<int>(&QComboBox::activated), this, ends);

    auto *cl = new QWidget(body);
    auto *cll = new QHBoxLayout(cl);
    cll->setContentsMargins(0, 0, 0, 0);
    m_cloud = new QCheckBox(tr("Cloudy"), cl);
    m_cloudI = new QDoubleSpinBox(cl);
    m_cloudI->setRange(0.5, 2.0);
    m_cloudI->setSingleStep(0.5);
    m_cloudI->setValue(1);
    cll->addWidget(m_cloud);
    cll->addWidget(m_cloudI);
    cll->addStretch();
    f->addRow(tr("Border"), cl);
    auto cloud = [this] {
        AnnotStyle s;
        s.cloud = m_cloud->isChecked() ? m_cloudI->value() : 0;
        apply(s, StyleCloud);
    };
    connect(m_cloud, &QCheckBox::clicked, this, cloud);
    connect(m_cloudI, &QDoubleSpinBox::editingFinished, this, cloud);

    m_fontSize = new QDoubleSpinBox(body);
    m_fontSize->setRange(4, 144);
    m_fontSize->setSuffix(tr(" pt"));
    m_align = new QComboBox(body);
    m_align->addItems({ tr("Left"), tr("Centre"), tr("Right") });
    f->addRow(tr("Font size"), m_fontSize);
    f->addRow(tr("Align"), m_align);
    auto font = [this] {
        AnnotStyle s;
        s.fontSize = m_fontSize->value();
        s.align = m_align->currentIndex();
        s.color = m_color->color();
        apply(s, StyleFont);
    };
    connect(m_fontSize, &QDoubleSpinBox::editingFinished, this, font);
    connect(m_align, qOverload<int>(&QComboBox::activated), this, font);

    m_text = new QPlainTextEdit(body);
    m_text->setFixedHeight(70);
    m_text->setPlaceholderText(tr("Comment text"));
    f->addRow(tr("Text"), m_text);
    m_author = new QLineEdit(body);
    f->addRow(tr("Author"), m_author);
    m_subject = new QLineEdit(body);
    f->addRow(tr("Subject"), m_subject);
    m_status = new QComboBox(body);
    m_status->addItems({ tr("None"), tr("Accepted"), tr("Rejected"), tr("Cancelled"), tr("Completed") });
    f->addRow(tr("Status"), m_status);
    connect(m_author, &QLineEdit::editingFinished, this, &FormatPane::applyMeta);
    connect(m_subject, &QLineEdit::editingFinished, this, &FormatPane::applyMeta);
    connect(m_status, qOverload<int>(&QComboBox::activated), this, &FormatPane::applyMeta);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this] {
        if (!m_loading)
            m_text->setProperty("dirty", true);
    });

    m_default = new QPushButton(tr("Set as default for this tool"), body);
    f->addRow(m_default);
    connect(m_default, &QPushButton::clicked, this, [this] {
        if (!m_view)
            return;
        const auto sel = m_view->selectedAnnotInfos();
        if (sel.isEmpty())
            return;
        PageView::setDefaultStyle(sel.first().kind, sel.first().style);
        m_hint->setText(tr("Saved as the default for %1.").arg(annotKindName(sel.first().kind)));
    });
    scroll->setWidget(body);
    outer->addWidget(scroll, 1);
    // Text: written shortly after typing stops.
    auto *commitText = new QTimer(this);
    commitText->setInterval(800);
    commitText->setSingleShot(true);
    connect(m_text, &QPlainTextEdit::textChanged, commitText, [commitText, this] {
        if (!m_loading)
            commitText->start();
    });
    connect(commitText, &QTimer::timeout, this, &FormatPane::applyMeta);
    refresh();
}

void FormatPane::setView(PageView *v)
{
    if (m_view)
        disconnect(m_view, nullptr, this, nullptr);
    m_view = v;
    if (v) {
        connect(v, &PageView::annotSelectionChanged, this, &FormatPane::refresh);
        connect(v, &PageView::toolChanged, this, &FormatPane::refresh);
    }
    refresh();
}

void FormatPane::enableFor(AnnotKind k, bool any)
{
    m_color->setEnabled(any);
    m_fill->setEnabled(any && hasFill(k));
    m_opacity->setEnabled(any);
    m_opacitySpin->setEnabled(any);
    m_width->setEnabled(any && hasStroke(k));
    m_dash->setEnabled(any && hasStroke(k) && k != AnnotKind::Pencil);
    m_start->setEnabled(any && hasEnds(k));
    m_end->setEnabled(any && hasEnds(k));
    m_cloud->setEnabled(any && hasCloud(k));
    m_cloudI->setEnabled(any && hasCloud(k));
    m_fontSize->setEnabled(any && hasFont(k));
    m_align->setEnabled(any && hasFont(k));
}

void FormatPane::refresh()
{
    m_loading = true;
    QVector<AnnotInfo> sel = m_view ? m_view->selectedAnnotInfos() : QVector<AnnotInfo>();
    const bool editMeta = sel.size() == 1;
    AnnotStyle s;
    if (!sel.isEmpty()) {
        m_kind = sel.first().kind;
        s = sel.first().style;
        m_title->setText(sel.size() == 1 ? tr("Format - %1").arg(annotKindName(m_kind))
                                         : tr("Format - %1 comments").arg(sel.size()));
        m_hint->setText(sel.first().locked ? tr("This comment is locked.") : QString());
        m_hint->setVisible(sel.first().locked);
        m_default->setEnabled(true);
    } else if (m_view && m_view->commentKind() != AnnotKind::None) {
        m_kind = m_view->commentKind();
        s = PageView::defaultStyle(m_kind);
        m_title->setText(tr("Format - %1 tool").arg(annotKindName(m_kind)));
        m_hint->setText(tr("Settings for new %1 comments.").arg(annotKindName(m_kind).toLower()));
        m_hint->setVisible(true);
        m_default->setEnabled(false);
    } else {
        m_kind = AnnotKind::None;
        m_title->setText(tr("Format"));
        m_hint->setText(tr("Select a comment or a comment tool."));
        m_hint->setVisible(true);
        m_default->setEnabled(false);
    }
    const bool any = m_kind != AnnotKind::None;
    enableFor(m_kind, any);
    m_color->setColor(s.color);
    m_fill->setColor(s.fill);
    m_opacity->setValue(qRound(s.opacity * 100));
    m_width->setValue(s.width);
    m_dash->setCurrentIndex(s.dash);
    m_start->setCurrentIndex(qBound(0, s.startEnd, 9));
    m_end->setCurrentIndex(qBound(0, s.endEnd, 9));
    m_cloud->setChecked(s.cloud > 0);
    if (s.cloud > 0)
        m_cloudI->setValue(s.cloud);
    m_fontSize->setValue(s.fontSize);
    m_align->setCurrentIndex(qBound(0, s.align, 2));
    for (QWidget *w : std::initializer_list<QWidget *>{ m_text, m_author, m_subject, m_status })
        w->setEnabled(editMeta);
    if (editMeta) {
        m_text->setPlainText(sel.first().contents);
        m_author->setText(sel.first().author);
        m_subject->setText(sel.first().subject);
        const int si = m_status->findText(sel.first().status, Qt::MatchFixedString);
        m_status->setCurrentIndex(si < 0 ? 0 : si);
    } else {
        m_text->clear();
        m_author->clear();
        m_subject->clear();
        m_status->setCurrentIndex(0);
    }
    m_text->setProperty("dirty", false);
    m_loading = false;
}

void FormatPane::apply(const AnnotStyle &s, int fields)
{
    if (m_loading || !m_view)
        return;
    const QVector<int> objs = m_view->selectedAnnots();
    if (!objs.isEmpty()) {
        DocPtr d = m_view->document();
        if (d)
            d->setAnnotStyle(m_view->annotPage(), objs, s, fields);
        return;
    }
    // No selection: the change becomes the tool's default (as in Foxit).
    const AnnotKind k = m_view->commentKind();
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

void FormatPane::applyMeta()
{
    if (m_loading || !m_view)
        return;
    const auto sel = m_view->selectedAnnotInfos();
    if (sel.size() != 1)
        return;
    const AnnotInfo &a = sel.first();
    const QString text = m_text->toPlainText();
    const QString status = m_status->currentIndex() == 0 ? QString() : m_status->currentText();
    if (text == a.contents && m_author->text() == a.author && m_subject->text() == a.subject
        && status.compare(a.status, Qt::CaseInsensitive) == 0)
        return;
    DocPtr d = m_view->document();
    if (d)
        d->setAnnotText(a.page, a.obj, text, m_author->text(), m_subject->text(),
                        status.isEmpty() && a.status.isEmpty() ? QString() : (status.isEmpty() ? QStringLiteral("None") : status));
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

} // namespace era
