#include "Ribbon.h"
#include "Icons.h"

#include <QAction>
#include <QButtonGroup>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

namespace era {

namespace {
constexpr int kPanelHeight = 92;   // ribbon body incl. group captions
constexpr int kSmallHeight = 22;
}

RibbonPage::RibbonPage(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("RibbonPanel"));
    setAttribute(Qt::WA_StyledBackground);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(2, 2, 2, 0);
    m_layout->setSpacing(0);
}

void RibbonPage::beginGroup(const QString &caption)
{
    endGroup();
    m_groupWidget = new QWidget(this);
    auto *v = new QVBoxLayout(m_groupWidget);
    v->setContentsMargins(3, 1, 3, 1);
    v->setSpacing(0);
    m_group = new QHBoxLayout;
    m_group->setSpacing(1);
    v->addLayout(m_group, 1);
    m_caption = new QLabel(caption, m_groupWidget);
    m_caption->setObjectName(QStringLiteral("RibbonGroupCaption"));
    m_caption->setAlignment(Qt::AlignHCenter | Qt::AlignBottom);
    v->addWidget(m_caption);
    m_layout->addWidget(m_groupWidget);
}

void RibbonPage::endGroup()
{
    if (!m_groupWidget)
        return;
    auto *f = new QFrame(this);
    f->setObjectName(QStringLiteral("RibbonGroupSep"));
    f->setFixedWidth(1);
    m_layout->addWidget(f);
    m_groupWidget = nullptr;
    m_group = nullptr;
    m_caption = nullptr;
}

QHBoxLayout *RibbonPage::target()
{
    return m_group ? m_group : m_layout;
}

QToolButton *RibbonPage::addLarge(QAction *a)
{
    auto *b = new QToolButton(this);
    b->setObjectName(QStringLiteral("RibbonButton"));
    b->setDefaultAction(a);
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setIconSize(QSize(32, 32));
    // Two-line caption under a large icon: break at the space nearest the middle.
    QString t = a->text();
    if (t.size() > 9 && t.contains(QLatin1Char(' ')) && !t.contains(QLatin1Char('\n'))) {
        int best = -1;
        for (int i = 0; i < t.size(); ++i)
            if (t[i] == QLatin1Char(' ') && (best < 0 || qAbs(i - t.size() / 2) < qAbs(best - t.size() / 2)))
                best = i;
        t[best] = QLatin1Char('\n');
        b->setText(t);
        // The button re-reads the action's text whenever the action changes (enabled, checked...).
        QObject::connect(a, &QAction::changed, b, [b, t] { b->setText(t); });
    }
    b->setAutoRaise(true);
    b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
    if (a->menu())
        b->setPopupMode(QToolButton::InstantPopup);
    b->setMinimumWidth(qMax(44, b->sizeHint().width()));
    target()->addWidget(b);
    return b;
}

void RibbonPage::addSmallColumn(const QVector<QAction *> &actions)
{
    auto *col = new QWidget(this);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(1);
    for (QAction *a : actions) {
        auto *b = new QToolButton(col);
        b->setObjectName(QStringLiteral("RibbonButton"));
        b->setDefaultAction(a);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(16, 16));
        b->setAutoRaise(true);
        b->setFixedHeight(kSmallHeight);
        b->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        if (a->menu())
            b->setPopupMode(QToolButton::MenuButtonPopup);
        v->addWidget(b, 0, Qt::AlignLeft);
    }
    v->addStretch();
    target()->addWidget(col);
}

void RibbonPage::addIconGrid(const QVector<QAction *> &actions, int rows)
{
    auto *w = new QWidget(this);
    auto *g = new QGridLayout(w);
    g->setContentsMargins(0, 0, 0, 0);
    g->setSpacing(1);
    for (int i = 0; i < actions.size(); ++i) {
        auto *b = new QToolButton(w);
        b->setObjectName(QStringLiteral("RibbonButton"));
        b->setDefaultAction(actions[i]);
        b->setToolButtonStyle(Qt::ToolButtonIconOnly);
        b->setIconSize(QSize(16, 16));
        b->setAutoRaise(true);
        b->setFixedSize(kSmallHeight + 4, kSmallHeight);
        g->addWidget(b, i % rows, i / rows);
    }
    g->setRowStretch(rows, 1);
    target()->addWidget(w);
}

void RibbonPage::addWidget(QWidget *w)
{
    addWidgetColumn({ w });
}

void RibbonPage::addWidgetColumn(const QVector<QWidget *> &widgets)
{
    auto *col = new QWidget(this);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(2, 1, 2, 0);
    v->setSpacing(2);
    for (QWidget *w : widgets) {
        w->setParent(col);
        w->setFixedHeight(kSmallHeight);
        v->addWidget(w);
    }
    v->addStretch();
    target()->addWidget(col);
}

void RibbonPage::finish()
{
    endGroup();
    m_layout->addStretch();
}

// ------------------------------------------------------------------------------------------------

Ribbon::Ribbon(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    auto *row = new QWidget(this);
    row->setObjectName(QStringLiteral("RibbonTabBar"));
    row->setAttribute(Qt::WA_StyledBackground);
    m_tabRow = new QHBoxLayout(row);
    m_tabRow->setContentsMargins(0, 2, 4, 0);
    m_tabRow->setSpacing(1);
    m_trailing = new QHBoxLayout;
    m_trailing->setSpacing(2);

    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);

    m_stack = new QStackedWidget(this);
    m_stack->setFixedHeight(kPanelHeight);

    m_collapseButton = new QToolButton(row);
    m_collapseButton->setObjectName(QStringLiteral("RibbonFindButton"));
    m_collapseButton->setIcon(Icons::get(QStringLiteral("collapse")));
    m_collapseButton->setToolTip(tr("Collapse the ribbon (Ctrl+F1)"));
    m_collapseButton->setAutoRaise(true);
    connect(m_collapseButton, &QToolButton::clicked, this, [this] { setCollapsed(!m_collapsed); });

    m_tabRow->addStretch();
    m_tabRow->addLayout(m_trailing);
    m_tabRow->addWidget(m_collapseButton);

    v->addWidget(row);
    v->addWidget(m_stack);

    connect(m_group, &QButtonGroup::idClicked, this, [this](int id) {
        if (m_collapsed)
            setCollapsed(false);
        m_stack->setCurrentIndex(id);
        if (id != m_contextIndex)
            m_lastNormalTab = id;
        emit currentTabChanged(id);
    });
}

RibbonPage *Ribbon::addTab(const QString &title)
{
    auto *page = new RibbonPage(m_stack);
    const int id = m_stack->addWidget(page);
    auto *b = new QToolButton;
    b->setObjectName(QStringLiteral("RibbonTabButton"));
    b->setText(title);
    b->setCheckable(true);
    b->setAutoRaise(true);
    m_group->addButton(b, id);
    // Insert before the stretch, trailing layout and collapse button; after the context tab if any.
    int pos = m_tabRow->count() - 3;
    if (m_contextButton)
        pos = m_tabRow->indexOf(m_contextButton);
    m_tabRow->insertWidget(pos, b);
    if (id == 0) {
        b->setChecked(true);
        m_stack->setCurrentIndex(0);
    }
    return page;
}

RibbonPage *Ribbon::addContextTab(const QString &title)
{
    auto *page = new RibbonPage(m_stack);
    m_contextIndex = m_stack->addWidget(page);
    m_contextButton = new QToolButton;
    m_contextButton->setObjectName(QStringLiteral("RibbonContextTab"));
    m_contextButton->setText(title);
    m_contextButton->setCheckable(true);
    m_contextButton->setAutoRaise(true);
    m_group->addButton(m_contextButton, m_contextIndex);
    m_tabRow->insertWidget(m_tabRow->count() - 3, m_contextButton);
    m_contextButton->hide();
    return page;
}

bool Ribbon::contextTabVisible() const
{
    return m_contextButton && m_contextButton->isVisible();
}

void Ribbon::setContextTabVisible(bool visible, bool activate)
{
    if (!m_contextButton)
        return;
    if (visible == m_contextButton->isVisible() && !(visible && activate))
        return;
    m_contextButton->setVisible(visible);
    if (visible && activate) {
        m_contextButton->setChecked(true);
        m_stack->setCurrentIndex(m_contextIndex);
    } else if (!visible && m_stack->currentIndex() == m_contextIndex) {
        setCurrentTab(m_lastNormalTab);
    }
}

void Ribbon::setFileMenuAction(QAction *a)
{
    if (!m_fileButton) {
        m_fileButton = new QToolButton;
        m_fileButton->setObjectName(QStringLiteral("RibbonFileButton"));
        m_fileButton->setAutoRaise(true);
        m_fileButton->setPopupMode(QToolButton::InstantPopup);
        m_tabRow->insertWidget(0, m_fileButton);
        m_tabRow->insertSpacing(1, 4);
    }
    m_fileButton->setDefaultAction(a);
    m_fileButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_fileButton->setPopupMode(QToolButton::InstantPopup);
}

void Ribbon::addTrailingAction(QAction *a)
{
    auto *b = new QToolButton(this);
    b->setObjectName(QStringLiteral("RibbonFindButton"));
    b->setDefaultAction(a);
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setIconSize(QSize(16, 16));
    b->setAutoRaise(true);
    m_trailing->addWidget(b);
}

void Ribbon::setCurrentTab(int index)
{
    if (QAbstractButton *b = m_group->button(index)) {
        b->setChecked(true);
        m_stack->setCurrentIndex(index);
        if (index != m_contextIndex)
            m_lastNormalTab = index;
        emit currentTabChanged(index);
    }
}

int Ribbon::currentTab() const
{
    return m_stack->currentIndex();
}

void Ribbon::setCollapsed(bool c)
{
    m_collapsed = c;
    m_stack->setVisible(!c);
    m_collapseButton->setIcon(Icons::get(c ? QStringLiteral("expand") : QStringLiteral("collapse")));
}

} // namespace era
