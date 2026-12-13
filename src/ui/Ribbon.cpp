#include "Ribbon.h"
#include "Icons.h"

#include <QAction>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QStackedWidget>
#include <QButtonGroup>
#include <QToolButton>
#include <QFrame>
#include <QMenu>

namespace era {

RibbonPage::RibbonPage(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("RibbonPanel"));
    setAttribute(Qt::WA_StyledBackground);
    m_layout = new QHBoxLayout(this);
    m_layout->setContentsMargins(6, 4, 6, 4);
    m_layout->setSpacing(2);
}

QToolButton *RibbonPage::addLarge(QAction *a)
{
    auto *b = new QToolButton(this);
    b->setObjectName(QStringLiteral("RibbonButton"));
    b->setDefaultAction(a);
    b->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
    b->setIconSize(QSize(28, 28));
    b->setMinimumWidth(48);
    b->setMinimumHeight(66);
    b->setAutoRaise(true);
    if (a->menu())
        b->setPopupMode(QToolButton::InstantPopup);
    // Never elide a large button's label.
    b->setMinimumWidth(qMax(48, b->sizeHint().width()));
    m_layout->addWidget(b);
    return b;
}

void RibbonPage::addSmallColumn(const QVector<QAction *> &actions)
{
    auto *col = new QWidget(this);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    for (QAction *a : actions) {
        auto *b = new QToolButton(col);
        b->setObjectName(QStringLiteral("RibbonButton"));
        b->setDefaultAction(a);
        b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
        b->setIconSize(QSize(18, 18));
        b->setAutoRaise(true);
        b->setFixedHeight(24);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        if (a->menu())
            b->setPopupMode(QToolButton::InstantPopup);
        v->addWidget(b);
    }
    v->addStretch();
    m_layout->addWidget(col);
}

void RibbonPage::addWidget(QWidget *w)
{
    auto *col = new QWidget(this);
    auto *v = new QVBoxLayout(col);
    v->setContentsMargins(2, 6, 2, 0);
    v->addWidget(w);
    v->addStretch();
    m_layout->addWidget(col);
}

void RibbonPage::addSeparator()
{
    auto *f = new QFrame(this);
    f->setObjectName(QStringLiteral("RibbonGroupSep"));
    f->setFixedWidth(1);
    f->setFixedHeight(58);
    m_layout->addSpacing(4);
    m_layout->addWidget(f, 0, Qt::AlignVCenter);
    m_layout->addSpacing(4);
}

void RibbonPage::finish()
{
    m_layout->addStretch();
}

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
    m_tabRow->setContentsMargins(6, 2, 6, 0);
    m_tabRow->setSpacing(2);
    m_trailing = new QHBoxLayout;
    m_trailing->setSpacing(4);

    m_group = new QButtonGroup(this);
    m_group->setExclusive(true);

    m_stack = new QStackedWidget(this);
    m_stack->setFixedHeight(84);

    m_collapseButton = new QToolButton(row);
    m_collapseButton->setObjectName(QStringLiteral("RibbonButton"));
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
    // Insert before the stretch (keep File first).
    m_tabRow->insertWidget(m_tabRow->count() - 3, b);
    if (id == 0) {
        b->setChecked(true);
        m_stack->setCurrentIndex(0);
    }
    return page;
}

void Ribbon::setFileMenuAction(QAction *a)
{
    if (!m_fileButton) {
        m_fileButton = new QToolButton;
        m_fileButton->setObjectName(QStringLiteral("RibbonTabButton"));
        m_fileButton->setAutoRaise(true);
        m_fileButton->setPopupMode(QToolButton::InstantPopup);
        m_tabRow->insertWidget(0, m_fileButton);
    }
    m_fileButton->setDefaultAction(a);
    m_fileButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
}

void Ribbon::setCurrentTab(int index)
{
    if (QAbstractButton *b = m_group->button(index)) {
        b->setChecked(true);
        m_stack->setCurrentIndex(index);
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
