#include "Panes.h"
#include "Icons.h"
#include "Theme.h"

#include <cmath>
#include <algorithm>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTreeWidget>
#include <QHeaderView>
#include <QLineEdit>
#include <QListWidget>
#include <QLabel>
#include <QSlider>
#include <QPushButton>
#include <QToolButton>
#include <QPainter>
#include <QScrollBar>
#include <QTimer>
#include <QFileDialog>
#include <QMessageBox>
#include <QDesktopServices>
#include <QStandardPaths>
#include <QUrl>
#include <QDir>
#include <QMetaObject>
#include <QMimeData>
#include <QDataStream>
#include <QItemSelectionModel>

namespace era {

QWidget *makePaneTitle(const QString &title, QWidget *parent)
{
    auto *l = new QLabel(title, parent);
    l->setObjectName(QStringLiteral("PaneTitle"));
    return l;
}

// ---------------------------------------------------------------- bookmarks

BookmarksPane::BookmarksPane(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(makePaneTitle(tr("Bookmarks"), this));
    m_filter = new QLineEdit(this);
    m_filter->setPlaceholderText(tr("Find in bookmarks"));
    m_filter->setClearButtonEnabled(true);
    auto *fw = new QWidget(this);
    auto *fl = new QHBoxLayout(fw);
    fl->setContentsMargins(6, 6, 6, 6);
    fl->addWidget(m_filter);
    v->addWidget(fw);
    m_tree = new QTreeWidget(this);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    m_tree->setExpandsOnDoubleClick(false);
    v->addWidget(m_tree, 1);
    connect(m_tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        const int p = it->data(0, Qt::UserRole).toInt();
        if (p >= 0)
            emit pageRequested(p);
    });
    connect(m_tree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) {
        const int p = it->data(0, Qt::UserRole).toInt();
        if (p >= 0)
            emit pageRequested(p);
    });
    connect(m_filter, &QLineEdit::textChanged, this, &BookmarksPane::applyFilter);
}

void BookmarksPane::setDocument(const DocPtr &doc)
{
    m_doc = doc;
    m_tree->clear();
    m_filter->clear();
    if (!doc)
        return;
    m_tree->setUpdatesEnabled(false);
    fill(nullptr, doc->outline());
    m_tree->setUpdatesEnabled(true);
}

void BookmarksPane::fill(QTreeWidgetItem *parent, const QVector<OutlineItem> &items)
{
    for (const OutlineItem &o : items) {
        auto *it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
        it->setText(0, o.title);
        it->setToolTip(0, o.page >= 0 ? tr("%1 (page %2)").arg(o.title).arg(o.page + 1) : o.title);
        it->setData(0, Qt::UserRole, o.page);
        if (!o.children.isEmpty())
            fill(it, o.children);
    }
}

void BookmarksPane::applyFilter(const QString &text)
{
    std::function<bool(QTreeWidgetItem *)> visit = [&](QTreeWidgetItem *it) -> bool {
        bool any = text.isEmpty() || it->text(0).contains(text, Qt::CaseInsensitive);
        for (int i = 0; i < it->childCount(); ++i)
            any |= visit(it->child(i));
        it->setHidden(!any);
        if (!text.isEmpty() && any)
            it->setExpanded(true);
        return any;
    };
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i)
        visit(m_tree->topLevelItem(i));
}

// ---------------------------------------------------------------- thumbnails

ThumbnailModel::ThumbnailModel(QObject *parent)
    : QAbstractListModel(parent)
{
    m_pool.setMaxThreadCount(2);
    m_refresh = new QTimer(this);
    m_refresh->setSingleShot(true);
    m_refresh->setInterval(350);
    connect(m_refresh, &QTimer::timeout, this, [this] {
        // Keep the old image until the new one arrives (no flashing); only re-request.
        ++m_token;
        m_pending.clear();
        if (m_dirtyAll) {
            for (auto it = m_images.cbegin(); it != m_images.cend(); ++it)
                m_stale.insert(it.key());
        } else {
            m_stale.unite(m_dirty);
        }
        m_dirty.clear();
        m_dirtyAll = false;
        emit refreshed();
    });
}

void ThumbnailModel::setDocument(const DocPtr &doc)
{
    if (m_doc)
        disconnect(m_doc.get(), nullptr, this, nullptr);
    beginResetModel();
    m_doc = doc;
    m_images.clear();
    m_stale.clear();
    m_pending.clear();
    ++m_token;
    endResetModel();
    if (m_doc) {
        connect(m_doc.get(), &PdfDocument::annotationsChanged, this, &ThumbnailModel::invalidate);
        connect(m_doc.get(), &PdfDocument::structureChanged, this, [this] {
            beginResetModel();
            m_images.clear();
            m_stale.clear();
            m_pending.clear();
            ++m_token;
            endResetModel();
        });
        connect(m_doc.get(), &PdfDocument::saved, this, [this] { invalidate(-1); });
    }
}

void ThumbnailModel::invalidate(int page)
{
    if (page < 0)
        m_dirtyAll = true;
    else
        m_dirty.insert(page);
    m_refresh->start();
}

Qt::ItemFlags ThumbnailModel::flags(const QModelIndex &index) const
{
    Qt::ItemFlags f = QAbstractListModel::flags(index);
    if (m_doc && m_doc->canEditComments())
        f |= index.isValid() ? (Qt::ItemIsDragEnabled | Qt::ItemIsDropEnabled) : Qt::ItemIsDropEnabled;
    return f;
}

QStringList ThumbnailModel::mimeTypes() const
{
    return { QStringLiteral("application/x-pdfera-pages") };
}

QMimeData *ThumbnailModel::mimeData(const QModelIndexList &indexes) const
{
    auto *md = new QMimeData;
    QByteArray b;
    QDataStream ds(&b, QIODevice::WriteOnly);
    QVector<int> rows;
    for (const QModelIndex &i : indexes)
        rows << i.row();
    std::sort(rows.begin(), rows.end());
    ds << rows;
    md->setData(QStringLiteral("application/x-pdfera-pages"), b);
    return md;
}

bool ThumbnailModel::dropMimeData(const QMimeData *data, Qt::DropAction, int row, int, const QModelIndex &parent)
{
    if (!data->hasFormat(QStringLiteral("application/x-pdfera-pages")) || !m_doc)
        return false;
    QVector<int> rows;
    QDataStream ds(data->data(QStringLiteral("application/x-pdfera-pages")));
    ds >> rows;
    int before = parent.isValid() ? parent.row() : (row >= 0 ? row : m_doc->pageCount());
    if (rows.isEmpty() || (rows.size() == 1 && (rows.first() == before || rows.first() + 1 == before)))
        return false;
    // Emitted after the drag finishes: the document change resets this model.
    QMetaObject::invokeMethod(this, [this, rows, before] { emit pagesDropped(rows, before); }, Qt::QueuedConnection);
    return false; // the model itself does not remove anything
}

int ThumbnailModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() || !m_doc ? 0 : m_doc->pageCount();
}

QVariant ThumbnailModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || !m_doc)
        return QVariant();
    if (role == Qt::DisplayRole)
        return m_doc->pageLabel(index.row());
    if (role == Qt::ToolTipRole)
        return tr("Page %1").arg(index.row() + 1);
    return QVariant();
}

void ThumbnailModel::setThumbWidth(int w)
{
    if (w == m_width)
        return;
    beginResetModel();
    m_width = w;
    m_images.clear();
    m_pending.clear();
    ++m_token;
    endResetModel();
}

QImage ThumbnailModel::image(int page) const
{
    return m_images.value(page);
}

void ThumbnailModel::request(int first, int last)
{
    if (!m_doc)
        return;
    QVector<int> pages;
    for (int p = qMax(0, first); p <= qMin(last, m_doc->pageCount() - 1); ++p)
        if ((!m_images.contains(p) || m_stale.contains(p)) && !m_pending.contains(p)) {
            pages << p;
            m_pending.insert(p);
        }
    if (pages.isEmpty())
        return;
    const QString path = m_doc->path();
    const quint64 token = m_token;
    const int width = m_width;
    const qreal dpr = 2.0; // render sharp enough for high-DPI screens
    QPointer<ThumbnailModel> self(this);
    // Unsaved edits live only in the open document: render from it. Otherwise each job opens its own
    // instance of the file so thumbnails never wait for the main view.
    std::weak_ptr<PdfDocument> live;
    if (m_doc->isModified())
        live = m_doc;
    for (int i = 0; i < pages.size(); i += 6) {
        const QVector<int> batch = pages.mid(i, 6);
        m_pool.start([self, path, token, width, dpr, batch, live]() {
            fz_context *ctx = tctx();
            if (DocPtr d = live.lock()) {
                for (int page : batch) {
                    if (!self)
                        break;
                    QImage img;
                    try {
                        DisplayListPtr dl = d->displayList(ctx, page);
                        const QRectF b = d->pageBounds(page);
                        const double z = width * dpr / qMax(1.0, b.width());
                        if (dl)
                            img = PdfDocument::renderArea(ctx, dl.get(), b, z, 0,
                                                          QRect(0, 0, int(b.width() * z), int(b.height() * z)));
                    } catch (...) {
                    }
                    if (self)
                        QMetaObject::invokeMethod(self, "onReady", Qt::QueuedConnection, Q_ARG(quint64, token),
                                                  Q_ARG(int, page), Q_ARG(int, width), Q_ARG(QImage, img));
                }
                return;
            }
            fz_document *doc = nullptr;
            const QByteArray p = fzPath(path);
            fz_var(doc);
            fz_try(ctx)
                doc = fz_open_document(ctx, p.constData());
            fz_catch(ctx)
                doc = nullptr;
            for (int page : batch) {
                if (!self)
                    break;
                QImage img;
                if (doc) {
                    fz_page *pg = nullptr;
                    fz_pixmap *pix = nullptr;
                    fz_var(pg);
                    fz_var(pix);
                    fz_try(ctx)
                    {
                        pg = fz_load_page(ctx, doc, page);
                        const fz_rect b = fz_bound_page(ctx, pg);
                        const float s = float(width * dpr / qMax(1.0f, b.x1 - b.x0));
                        pix = fz_new_pixmap_from_page(ctx, pg, fz_scale(s, s), fz_device_rgb(ctx), 0);
                        img = QImage(pix->samples, pix->w, pix->h, int(pix->stride), QImage::Format_RGB888).copy();
                    }
                    fz_always(ctx)
                    {
                        fz_drop_pixmap(ctx, pix);
                        fz_drop_page(ctx, pg);
                    }
                    fz_catch(ctx) {}
                }
                if (self)
                    QMetaObject::invokeMethod(self, "onReady", Qt::QueuedConnection, Q_ARG(quint64, token),
                                              Q_ARG(int, page), Q_ARG(int, width), Q_ARG(QImage, img));
            }
            fz_drop_document(ctx, doc);
        });
    }
}

void ThumbnailModel::onReady(quint64 token, int page, int width, const QImage &img)
{
    if (token != m_token || width != m_width)
        return;
    m_pending.remove(page);
    m_stale.remove(page);
    if (!img.isNull()) {
        QImage i = img;
        i.setDevicePixelRatio(2.0);
        m_images.insert(page, i);
    }
    const QModelIndex idx = index(page);
    emit dataChanged(idx, idx);
}

ThumbnailDelegate::ThumbnailDelegate(ThumbnailModel *m, QObject *parent)
    : QStyledItemDelegate(parent)
    , m_model(m)
{
}

QSize ThumbnailDelegate::sizeHint(const QStyleOptionViewItem &, const QModelIndex &idx) const
{
    const int w = m_model->thumbWidth();
    double ratio = 1.4142;
    if (DocPtr d = m_model->document()) {
        const QSizeF s = d->pageSize(idx.row());
        if (s.width() > 0)
            ratio = s.height() / s.width();
    }
    return QSize(w + 24, int(w * ratio) + 34);
}

void ThumbnailDelegate::paint(QPainter *p, const QStyleOptionViewItem &opt, const QModelIndex &idx) const
{
    p->save();
    const QRect r = opt.rect;
    const int w = m_model->thumbWidth();
    const QSize hint = sizeHint(opt, idx);
    const int h = hint.height() - 34;
    const QRect page(r.x() + (r.width() - w) / 2, r.y() + 6, w, h);
    const bool current = idx.row() == m_current;
    if (opt.state & QStyle::State_MouseOver)
        p->fillRect(r.adjusted(2, 1, -2, -1), Theme::chromeHover());
    p->fillRect(page.translated(2, 2), QColor(0, 0, 0, 60));
    const QImage img = m_model->image(idx.row());
    if (!img.isNull())
        p->drawImage(page, img);
    else
        p->fillRect(page, Qt::white);
    if (current) {
        p->setPen(QPen(Theme::accent(), 2));
        p->drawRect(page.adjusted(-2, -2, 1, 1));
        if (m_visible.isValid() && !m_visible.isEmpty()
            && (m_visible.width() < 0.999 || m_visible.height() < 0.999)) {
            QRectF vr(page.x() + m_visible.x() * page.width(), page.y() + m_visible.y() * page.height(),
                      m_visible.width() * page.width(), m_visible.height() * page.height());
            QColor fill = QColor(255, 80, 80, 40);
            p->setBrush(fill);
            p->setPen(QPen(QColor(230, 60, 60), 1.5));
            p->drawRect(vr);
        }
    }
    p->setPen(current ? Theme::accent() : Theme::text());
    p->drawText(QRect(r.x(), page.bottom() + 4, r.width(), 20), Qt::AlignHCenter | Qt::AlignTop,
                idx.data(Qt::DisplayRole).toString());
    p->restore();
}

ThumbnailsPane::ThumbnailsPane(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    auto *title = new QWidget(this);
    title->setObjectName(QStringLiteral("PaneTitle"));
    title->setAttribute(Qt::WA_StyledBackground);
    auto *th = new QHBoxLayout(title);
    th->setContentsMargins(8, 4, 8, 4);
    auto *lbl = new QLabel(tr("Pages"), title);
    lbl->setStyleSheet(QStringLiteral("font-weight:600"));
    th->addWidget(lbl);
    th->addStretch();
    m_size = new QSlider(Qt::Horizontal, title);
    m_size->setRange(80, 320);
    m_size->setValue(150);
    m_size->setFixedWidth(90);
    m_size->setToolTip(tr("Thumbnail size"));
    th->addWidget(m_size);
    v->addWidget(title);

    m_model = new ThumbnailModel(this);
    m_view = new QListView(this);
    m_view->setModel(m_model);
    m_delegate = new ThumbnailDelegate(m_model, m_view);
    m_view->setItemDelegate(m_delegate);
    m_view->setMouseTracking(true);
    m_view->setUniformItemSizes(false);
    m_view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_view->setViewMode(QListView::IconMode);
    m_view->setFlow(QListView::LeftToRight);
    m_view->setWrapping(true);
    m_view->setResizeMode(QListView::Adjust);
    m_view->setMovement(QListView::Static);
    m_view->setSpacing(2);
    m_view->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_view->setDragEnabled(true);
    m_view->setAcceptDrops(true);
    m_view->setDropIndicatorShown(true);
    m_view->setDragDropMode(QAbstractItemView::DragDrop);
    m_view->setDefaultDropAction(Qt::MoveAction);
    m_view->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_view, &QWidget::customContextMenuRequested, this, [this](const QPoint &p) {
        const QModelIndex i = m_view->indexAt(p);
        if (i.isValid() && !m_view->selectionModel()->isSelected(i))
            m_view->selectionModel()->select(i, QItemSelectionModel::ClearAndSelect);
        emit contextMenuRequested(m_view->viewport()->mapToGlobal(p));
    });
    v->addWidget(m_view, 1);

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(60);
    connect(timer, &QTimer::timeout, this, &ThumbnailsPane::requestVisible);
    connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, timer, qOverload<>(&QTimer::start));
    connect(m_model, &QAbstractItemModel::modelReset, timer, qOverload<>(&QTimer::start));
    connect(m_model, &ThumbnailModel::refreshed, timer, qOverload<>(&QTimer::start));
    connect(m_model, &ThumbnailModel::pagesDropped, this, &ThumbnailsPane::pagesDropped);
    connect(m_view, &QListView::clicked, this, [this](const QModelIndex &i) { emit pageRequested(i.row()); });
    connect(m_size, &QSlider::valueChanged, this, [this, timer](int v) {
        m_model->setThumbWidth(v);
        timer->start();
    });
}

void ThumbnailsPane::setDocument(const DocPtr &doc)
{
    m_model->setDocument(doc);
    m_current = -1;
    QTimer::singleShot(0, this, &ThumbnailsPane::requestVisible);
}

QVector<int> ThumbnailsPane::selectedPages() const
{
    QVector<int> out;
    for (const QModelIndex &i : m_view->selectionModel()->selectedIndexes())
        out << i.row();
    std::sort(out.begin(), out.end());
    if (out.isEmpty() && m_current >= 0)
        out << m_current;
    return out;
}

void ThumbnailsPane::requestVisible()
{
    if (!isVisible() || m_model->rowCount() == 0)
        return;
    const QModelIndex first = m_view->indexAt(QPoint(10, 10));
    const QModelIndex last = m_view->indexAt(QPoint(m_view->viewport()->width() - 10, m_view->viewport()->height() - 10));
    int a = first.isValid() ? first.row() : 0;
    int b = last.isValid() ? last.row() : qMin(m_model->rowCount() - 1, a + 12);
    m_model->request(qMax(0, a - 4), b + 8);
}

void ThumbnailsPane::setCurrent(int page, const QRectF &visibleArea)
{
    m_delegate->setCurrent(page, visibleArea);
    if (page != m_current && page >= 0 && page < m_model->rowCount()) {
        m_current = page;
        m_view->scrollTo(m_model->index(page), QAbstractItemView::EnsureVisible);
    }
    m_view->viewport()->update();
    if (isVisible())
        requestVisible();
}

// ---------------------------------------------------------------- layers

LayersPane::LayersPane(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(makePaneTitle(tr("Layers"), this));
    auto *row = new QWidget(this);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(6, 6, 6, 6);
    auto *showAll = new QPushButton(Icons::get(QStringLiteral("eye")), tr("Show all"), row);
    auto *hideAll = new QPushButton(Icons::get(QStringLiteral("eye-off")), tr("Hide all"), row);
    h->addWidget(showAll);
    h->addWidget(hideAll);
    h->addStretch();
    v->addWidget(row);
    m_tree = new QTreeWidget(this);
    m_tree->setHeaderHidden(true);
    m_tree->setUniformRowHeights(true);
    v->addWidget(m_tree, 1);
    m_empty = new QLabel(tr("This document has no layers."), this);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setStyleSheet(QStringLiteral("color: gray; padding: 20px"));
    v->addWidget(m_empty);
    connect(showAll, &QPushButton::clicked, this, [this] {
        if (m_doc) {
            m_doc->setAllLayers(true);
            reload();
        }
    });
    connect(hideAll, &QPushButton::clicked, this, [this] {
        if (m_doc) {
            m_doc->setAllLayers(false);
            reload();
        }
    });
    connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int) {
        if (m_filling || !m_doc)
            return;
        const int ui = it->data(0, Qt::UserRole).toInt();
        m_doc->toggleLayer(ui);
        reload();
    });
}

void LayersPane::setDocument(const DocPtr &doc)
{
    m_doc = doc;
    reload();
}

void LayersPane::reload()
{
    m_filling = true;
    const int scroll = m_tree->verticalScrollBar()->value();
    QSet<QString> expanded;
    for (QTreeWidgetItemIterator it(m_tree); *it; ++it)
        if ((*it)->isExpanded())
            expanded.insert((*it)->text(0) + QString::number((*it)->data(0, Qt::UserRole).toInt()));
    m_tree->clear();
    const QVector<LayerUi> layers = m_doc ? m_doc->layers() : QVector<LayerUi>();
    QVector<QTreeWidgetItem *> stack;
    for (int i = 0; i < layers.size(); ++i) {
        const LayerUi &l = layers[i];
        while (stack.size() > l.depth)
            stack.removeLast();
        QTreeWidgetItem *parent = stack.isEmpty() ? nullptr : stack.last();
        auto *it = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(m_tree);
        it->setText(0, l.text.isEmpty() ? tr("(unnamed)") : l.text);
        it->setData(0, Qt::UserRole, i);
        if (l.type != 0) {
            it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
            it->setCheckState(0, l.selected ? Qt::Checked : Qt::Unchecked);
            if (l.locked)
                it->setDisabled(true);
        } else {
            QFont f = it->font(0);
            f.setBold(true);
            it->setFont(0, f);
        }
        if (expanded.contains(it->text(0) + QString::number(i)))
            it->setExpanded(true);
        while (stack.size() <= l.depth)
            stack.append(it);
        stack[l.depth] = it;
    }
    m_tree->verticalScrollBar()->setValue(scroll);
    m_empty->setVisible(layers.isEmpty());
    m_tree->setVisible(!layers.isEmpty());
    m_filling = false;
}

// ---------------------------------------------------------------- attachments

AttachmentsPane::AttachmentsPane(QWidget *parent)
    : QWidget(parent)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(makePaneTitle(tr("Attachments"), this));
    m_list = new QListWidget(this);
    v->addWidget(m_list, 1);
    auto *row = new QWidget(this);
    auto *h = new QHBoxLayout(row);
    h->setContentsMargins(6, 6, 6, 6);
    auto *open = new QPushButton(tr("Open"), row);
    auto *save = new QPushButton(tr("Save as..."), row);
    h->addWidget(open);
    h->addWidget(save);
    h->addStretch();
    v->addWidget(row);
    connect(save, &QPushButton::clicked, this, [this] { saveSelected(false); });
    connect(open, &QPushButton::clicked, this, [this] { saveSelected(true); });
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this] { saveSelected(true); });
}

void AttachmentsPane::setDocument(const DocPtr &doc)
{
    m_doc = doc;
    m_list->clear();
    if (!doc)
        return;
    const QVector<Attachment> a = doc->attachments();
    for (const Attachment &x : a) {
        auto *it = new QListWidgetItem(Icons::get(QStringLiteral("attachment")),
                                       x.size >= 0 ? tr("%1  (%2 KB)").arg(x.name).arg((x.size + 1023) / 1024) : x.name,
                                       m_list);
        it->setData(Qt::UserRole, x.name);
    }
    if (a.isEmpty())
        new QListWidgetItem(tr("No attachments"), m_list);
}

void AttachmentsPane::saveSelected(bool open)
{
    if (!m_doc || !m_list->currentItem())
        return;
    const int row = m_list->currentRow();
    const QString name = m_list->currentItem()->data(Qt::UserRole).toString();
    if (name.isEmpty())
        return;
    static const QStringList risky = { QStringLiteral("exe"), QStringLiteral("com"), QStringLiteral("bat"),
                                       QStringLiteral("cmd"), QStringLiteral("ps1"), QStringLiteral("vbs"),
                                       QStringLiteral("js"), QStringLiteral("jse"), QStringLiteral("wsf"),
                                       QStringLiteral("msi"), QStringLiteral("scr"), QStringLiteral("lnk"),
                                       QStringLiteral("hta"), QStringLiteral("dll"), QStringLiteral("reg") };
    if (open && risky.contains(QFileInfo(name).suffix().toLower())) {
        QMessageBox::warning(this, tr("Attachment"),
                             tr("PDF ERA does not open program files attached to PDFs. Use Save as... if you trust it."));
        return;
    }
    QString target;
    if (open) {
        const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/PDF ERA");
        QDir().mkpath(dir);
        target = dir + QLatin1Char('/') + QFileInfo(name).fileName();
    } else {
        target = QFileDialog::getSaveFileName(this, tr("Save attachment"), name);
        if (target.isEmpty())
            return;
    }
    QString err;
    if (!m_doc->saveAttachment(row, target, &err)) {
        QMessageBox::warning(this, tr("Attachment"), tr("Could not save the attachment.\n%1").arg(err));
        return;
    }
    if (open)
        QDesktopServices::openUrl(QUrl::fromLocalFile(target));
}

} // namespace era
