// PDF ERA - Format pane (style of the selected comments or of the active comment tool) and Comments pane
// (every comment of the document, filtered, with replies; summary export).
#pragma once

#include "../core/PdfDocument.h"

#include <QPointer>
#include <QTimer>
#include <QWidget>
#include <QToolButton>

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

// Applies a style change to the selected comments, or to the active comment tool's defaults.
void applyCommentStyle(PageView *v, const AnnotStyle &s, int fields);

// Colour picker button with a drop-down palette.
class ColorButton : public QToolButton {
    Q_OBJECT
public:
    explicit ColorButton(bool allowNone, const QString &text = QString(), QWidget *parent = nullptr);
    void setColor(const QColor &c);
    QColor color() const { return m_color; }
signals:
    void picked(const QColor &c);
private:
    ColorRow *m_row = nullptr;
    QColor m_color;
};

// The controls of the contextual Format ribbon tab, kept in step with the selection / active tool.
class FormatControls : public QObject {
    Q_OBJECT
public:
    explicit FormatControls(QObject *parent = nullptr);
    void setView(PageView *v);
    void refresh();
    ColorButton *stroke, *fill;
    QSpinBox *opacity;
    QDoubleSpinBox *width;
    QComboBox *dash, *start, *end;
    QCheckBox *cloud;
    QDoubleSpinBox *fontSize;
signals:
    void activeChanged(bool active); // a comment is selected or a comment tool is active
private:
    void apply(const AnnotStyle &s, int fields);
    QPointer<PageView> m_view;
    bool m_loading = false;
};

// PDF-XChange-style Properties pane: a property grid for the selected comment, the active comment
// tool, or (with neither) the document.
class PropertiesPane : public QWidget {
    Q_OBJECT
public:
    explicit PropertiesPane(QWidget *parent = nullptr);
    void setView(PageView *v);
    void rebuild();
signals:
    void closeRequested();
private:
    QTreeWidgetItem *group(const QString &name);
    QTreeWidgetItem *row(QTreeWidgetItem *g, const QString &name, const QString &value);
    void rowWidget(QTreeWidgetItem *g, const QString &name, QWidget *w);
    void edit(const AnnotStyle &s, int fields);
    void applyMeta();
    QPointer<PageView> m_view;
    DocPtr m_doc;
    QLabel *m_title = nullptr;
    QTreeWidget *m_grid = nullptr;
    QTimer m_textTimer;
    QString m_subject, m_author, m_text, m_status;
    bool m_editing = false;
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
    // Writes a printable PDF summary: each page with numbered markers and a table of its comments.
    bool exportPdf(const QString &path, QString *error);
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
