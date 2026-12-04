// PDF ERA - Foxit-style ribbon (tab row + one panel per tab).
#pragma once

#include <QWidget>
#include <QVector>

class QAction;
class QHBoxLayout;
class QVBoxLayout;
class QStackedWidget;
class QButtonGroup;
class QToolButton;

namespace era {

class RibbonPage : public QWidget {
    Q_OBJECT
public:
    explicit RibbonPage(QWidget *parent = nullptr);
    // Large button: icon above text.
    QToolButton *addLarge(QAction *a);
    // Column of up to three small buttons (icon beside text).
    void addSmallColumn(const QVector<QAction *> &actions);
    // Arbitrary widget (e.g. a zoom combo) in its own column.
    void addWidget(QWidget *w);
    void addSeparator();
    void finish();

private:
    QHBoxLayout *m_layout;
};

class Ribbon : public QWidget {
    Q_OBJECT
public:
    explicit Ribbon(QWidget *parent = nullptr);
    RibbonPage *addTab(const QString &title);
    void setFileMenuAction(QAction *a); // the "File" tab opens a menu / backstage
    void setCurrentTab(int index);
    int currentTab() const;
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
    bool m_collapsed = false;
};

} // namespace era
