// PDF ERA - navigation panes: bookmarks, page thumbnails, layers, attachments.
#pragma once

#include "../core/PdfDocument.h"

#include <QWidget>
#include <QListView>
#include <QAbstractListModel>
#include <QStyledItemDelegate>
#include <QThreadPool>
#include <QCache>
#include <QSet>
#include <QPointer>

class QTreeWidget;
class QTreeWidgetItem;
class QLineEdit;
class QListWidget;
class QLabel;
class QSlider;

namespace era {

class PageView;

QWidget *makePaneTitle(const QString &title, QWidget *parent);

class BookmarksPane : public QWidget {
    Q_OBJECT
public:
    explicit BookmarksPane(QWidget *parent = nullptr);
    void setDocument(const DocPtr &doc);
signals:
    void pageRequested(int page);
private:
    void fill(QTreeWidgetItem *parent, const QVector<OutlineItem> &items);
    void applyFilter(const QString &text);
    QTreeWidget *m_tree;
    QLineEdit *m_filter;
    DocPtr m_doc;
};

// ---------------------------------------------------------------- thumbnails
class ThumbnailModel : public QAbstractListModel {
    Q_OBJECT
public:
    explicit ThumbnailModel(QObject *parent = nullptr);
    void setDocument(const DocPtr &doc);
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    void setThumbWidth(int w);
    int thumbWidth() const { return m_width; }
    QImage image(int page) const;
    void request(int first, int last);
    DocPtr document() const { return m_doc; }
private slots:
    void onReady(quint64 token, int page, int width, const QImage &img);
private:
    DocPtr m_doc;
    int m_width = 150;
    quint64 m_token = 0;
    QHash<int, QImage> m_images;
    QSet<int> m_pending;
    QThreadPool m_pool;
};

class ThumbnailDelegate : public QStyledItemDelegate {
    Q_OBJECT
public:
    ThumbnailDelegate(ThumbnailModel *m, QObject *parent);
    void paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const override;
    QSize sizeHint(const QStyleOptionViewItem &opt, const QModelIndex &idx) const override;
    void setCurrent(int page, const QRectF &visible) { m_current = page; m_visible = visible; }
private:
    ThumbnailModel *m_model;
    int m_current = -1;
    QRectF m_visible;
};

class ThumbnailsPane : public QWidget {
    Q_OBJECT
public:
    explicit ThumbnailsPane(QWidget *parent = nullptr);
    void setDocument(const DocPtr &doc);
    void setCurrent(int page, const QRectF &visibleArea);
signals:
    void pageRequested(int page);
private:
    void requestVisible();
    QListView *m_view;
    ThumbnailModel *m_model;
    ThumbnailDelegate *m_delegate;
    QSlider *m_size;
    int m_current = -1;
};

class LayersPane : public QWidget {
    Q_OBJECT
public:
    explicit LayersPane(QWidget *parent = nullptr);
    void setDocument(const DocPtr &doc);
private:
    void reload();
    QTreeWidget *m_tree;
    QLabel *m_empty;
    DocPtr m_doc;
    bool m_filling = false;
};

class AttachmentsPane : public QWidget {
    Q_OBJECT
public:
    explicit AttachmentsPane(QWidget *parent = nullptr);
    void setDocument(const DocPtr &doc);
private:
    void saveSelected(bool open);
    QListWidget *m_list;
    DocPtr m_doc;
};

} // namespace era
