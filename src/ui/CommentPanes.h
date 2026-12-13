// PDF ERA - Format pane (style of the selected comments or of the active comment tool) and Comments pane
// (every comment of the document, filtered, with replies; summary export).
#pragma once

#include "../core/PdfDocument.h"

#include <QPointer>
#include <QTimer>
#include <QWidget>

class QComboBox;
class QDoubleSpinBox;
class QSpinBox;
class QSlider;
class QCheckBox;
class QLineEdit;
class QLabel;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class QPushButton;
class QGridLayout;
class QPlainTextEdit;

namespace era {

class PageView;

class ColorRow : public QWidget {
    Q_OBJECT
public:
    explicit ColorRow(bool allowNone, QWidget *parent = nullptr);
    void setColor(const QColor &c);
    QColor color() const { return m_color; }
signals:
    void picked(const QColor &c);
private:
    void updateMarks();
    QColor m_color;
    QVector<QToolButton *> m_buttons;
    QToolButton *m_more = nullptr;
    QToolButton *m_none = nullptr;
};

class FormatPane : public QWidget {
    Q_OBJECT
public:
    explicit FormatPane(QWidget *parent = nullptr);
    void setView(PageView *v);
    void refresh();
signals:
    void closeRequested();
private:
    void apply(const AnnotStyle &s, int fields);
    void applyMeta();
    void enableFor(AnnotKind k, bool any);
    QPointer<PageView> m_view;
    bool m_loading = false;
    AnnotKind m_kind = AnnotKind::None;
    QLabel *m_title = nullptr;
    QLabel *m_hint = nullptr;
    ColorRow *m_color = nullptr;
    ColorRow *m_fill = nullptr;
    QSlider *m_opacity = nullptr;
    QSpinBox *m_opacitySpin = nullptr;
    QDoubleSpinBox *m_width = nullptr;
    QComboBox *m_dash = nullptr;
    QComboBox *m_start = nullptr;
    QComboBox *m_end = nullptr;
    QCheckBox *m_cloud = nullptr;
    QDoubleSpinBox *m_cloudI = nullptr;
    QDoubleSpinBox *m_fontSize = nullptr;
    QComboBox *m_align = nullptr;
    QLineEdit *m_author = nullptr;
    QLineEdit *m_subject = nullptr;
    QComboBox *m_status = nullptr;
    QPlainTextEdit *m_text = nullptr;
    QPushButton *m_default = nullptr;
};

class CommentsPane : public QWidget {
    Q_OBJECT
public:
    explicit CommentsPane(QWidget *parent = nullptr);
    void setView(PageView *v);
    void reload();
    void selectFromView();
    // Writes a CSV summary (one row per comment) of the current document.
    bool exportCsv(const QString &path, QString *error);
signals:
    void statusMessage(const QString &m);
private:
    void rebuild();
    void onAnnotationsChanged(int page);
    QPointer<PageView> m_view;
    DocPtr m_doc;
    QHash<int, QVector<AnnotInfo>> m_all;
    QComboBox *m_type = nullptr;
    QComboBox *m_authorFilter = nullptr;
    QComboBox *m_colorFilter = nullptr;
    QLineEdit *m_filter = nullptr;
    QTreeWidget *m_tree = nullptr;
    QLabel *m_count = nullptr;
    QTimer m_reloadTimer;
    QSet<int> m_dirtyPages;
    bool m_syncing = false;
};

} // namespace era
