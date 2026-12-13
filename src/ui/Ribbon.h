// PDF ERA - ribbon in the PDF-XChange style: red File button, tab row, groups with captions,
// a contextual "Format" tab that appears while a comment or comment tool is active.
#pragma once

#include <QWidget>
#include <QVector>

class QAction;
class QHBoxLayout;
class QVBoxLayout;
class QStackedWidget;
class QButtonGroup;
class QToolButton;
class QLabel;

namespace era {

class RibbonPage : public QWidget {
    Q_OBJECT
public:
    explicit RibbonPage(QWidget *parent = nullptr);
    // Groups: everything added between beginGroup and endGroup sits above the caption.
    void beginGroup(const QString &caption);
    void endGroup();
    // Large button: 32 px icon above text.
    QToolButton *addLarge(QAction *a);
    // Column of up to three small buttons (16 px icon beside text).
    void addSmallColumn(const QVector<QAction *> &actions);
    // Column of icon-only small buttons, in rows of up to three.
    void addIconGrid(const QVector<QAction *> &actions, int rows = 3);
    // Arbitrary widget in its own column (label optional, shown before it).
    void addWidget(QWidget *w);
    void addWidgetColumn(const QVector<QWidget *> &widgets);
    void addSeparator() { endGroup(); }
    void finish();

private:
    QHBoxLayout *target();
    QHBoxLayout *m_layout;
    QHBoxLayout *m_group = nullptr;
    QWidget *m_groupWidget = nullptr;
    QLabel *m_caption = nullptr;
};

class Ribbon : public QWidget {
    Q_OBJECT
public:
    explicit Ribbon(QWidget *parent = nullptr);
    RibbonPage *addTab(const QString &title);
    // A contextual tab (e.g. Format): hidden until setContextTabVisible.
    RibbonPage *addContextTab(const QString &title);
    void setContextTabVisible(bool visible, bool activate);
    bool contextTabVisible() const;
    void setFileMenuAction(QAction *a); // the "File" button opens a menu
    void addTrailingAction(QAction *a); // right end of the tab row (Find..., Search...)
    void setCurrentTab(int index);
    int currentTab() const;
    int contextTabIndex() const { return m_contextIndex; }
    void setCollapsed(bool c);
    bool isCollapsed() const { return m_collapsed; }
    QHBoxLayout *tabRowTrailing() const { return m_trailing; }

signals:
    void currentTabChanged(int index);

private:
    QHBoxLayout *m_tabRow;
    QHBoxLayout *m_trailing;
    QStackedWidget *m_stack;
    QButtonGroup *m_group;
    QToolButton *m_fileButton = nullptr;
    QToolButton *m_collapseButton = nullptr;
    QToolButton *m_contextButton = nullptr;
    int m_contextIndex = -1;
    int m_lastNormalTab = 0;
    bool m_collapsed = false;
};

} // namespace era
