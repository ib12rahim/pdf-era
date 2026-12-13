#include "SearchPane.h"
#include "Icons.h"
#include "Theme.h"
#include "Panes.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QLineEdit>
#include <QComboBox>
#include <QTreeWidget>
#include <QHeaderView>
#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QToolButton>
#include <QMenu>
#include <QAction>
#include <QFileDialog>
#include <QFileInfo>
#include <QDirIterator>
#include <QDateTime>
#include <QMessageBox>
#include <QSaveFile>
#include <QTextStream>
#include <QStyledItemDelegate>
#include <QTextDocument>
#include <QAbstractTextDocumentLayout>
#include <QPainter>
#include <QSettings>
#include <QPointer>
#include <QApplication>
#include <QThread>

namespace era {

namespace {
enum Roles { HitRole = Qt::UserRole + 1, HtmlRole };

// Renders the result line with the match in bold accent colour.
class HitDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const QString html = index.data(HtmlRole).toString();
        if (html.isEmpty()) {
            QStyledItemDelegate::paint(p, option, index);
            return;
        }
        QStyleOptionViewItem opt = option;
        initStyleOption(&opt, index);
        opt.text.clear();
        opt.widget->style()->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);
        QTextDocument doc;
        doc.setDefaultFont(opt.font);
        doc.setDocumentMargin(1);
        doc.setHtml(html);
        p->save();
        p->translate(opt.rect.topLeft() + QPoint(2, 1));
        QAbstractTextDocumentLayout::PaintContext ctx;
        ctx.palette.setColor(QPalette::Text, Theme::text());
        ctx.clip = QRectF(0, 0, opt.rect.width() - 4, opt.rect.height());
        p->setClipRect(ctx.clip);
        doc.documentLayout()->draw(p, ctx);
        p->restore();
    }
};

QString esc(const QString &s) { return s.toHtmlEscaped(); }
} // namespace

SearchPane::SearchPane(QWidget *parent)
    : QWidget(parent)
{
    qRegisterMetaType<era::SearchHit>();
    m_pool.setMaxThreadCount(qBound(1, QThread::idealThreadCount() - 1, 6));
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    v->addWidget(makePaneTitle(tr("Search"), this));

    auto *form = new QWidget(this);
    auto *g = new QGridLayout(form);
    g->setContentsMargins(8, 8, 8, 4);
    g->setVerticalSpacing(6);
    g->addWidget(new QLabel(tr("What"), form), 0, 0);
    m_query = new QLineEdit(form);
    m_query->setPlaceholderText(tr("Text, tag or pattern, e.g. 200-PR-022 or *-UT-00?"));
    m_query->setClearButtonEnabled(true);
    g->addWidget(m_query, 0, 1, 1, 2);
    g->addWidget(new QLabel(tr("Where"), form), 1, 0);
    m_where = new QComboBox(form);
    m_where->addItems({ tr("Current document"), tr("All open documents"), tr("Folder") });
    g->addWidget(m_where, 1, 1, 1, 2);
    m_folder = new QLineEdit(form);
    m_folder->setPlaceholderText(tr("Folder to search"));
    g->addWidget(m_folder, 2, 1);
    m_browse = new QToolButton(form);
    m_browse->setIcon(Icons::get(QStringLiteral("open")));
    m_browse->setToolTip(tr("Choose folder"));
    g->addWidget(m_browse, 2, 2);

    auto *btns = new QHBoxLayout;
    m_go = new QPushButton(Icons::get(QStringLiteral("search")), tr("Search"), form);
    m_go->setDefault(true);
    m_options = new QToolButton(form);
    m_options->setText(tr("Options"));
    m_options->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(m_options);
    auto mk = [menu](const QString &t, bool on) {
        QAction *a = menu->addAction(t);
        a->setCheckable(true);
        a->setChecked(on);
        return a;
    };
    m_case = mk(tr("Case sensitive"), false);
    m_whole = mk(tr("Whole words"), false);
    m_regex = mk(tr("Regular expression"), false);
    m_diacritics = mk(tr("Ignore diacritics"), true);
    menu->addSeparator();
    m_pageText = mk(tr("Include page text"), true);
    m_comments = mk(tr("Include comments (incl. AutoCAD SHX text)"), true);
    m_bookmarks = mk(tr("Include bookmarks"), false);
    m_docInfo = mk(tr("Include document properties"), false);
    menu->addSeparator();
    m_subfolders = mk(tr("Look in subfolders"), true);
    menu->addSeparator();
    QAction *exp = menu->addAction(Icons::get(QStringLiteral("export")), tr("Export results to CSV..."));
    QAction *clr = menu->addAction(tr("Clear results"));
    m_options->setMenu(menu);
    btns->addWidget(m_go);
    btns->addWidget(m_options);
    btns->addStretch();
    g->addLayout(btns, 3, 1, 1, 2);
    v->addWidget(form);

    m_progress = new QProgressBar(this);
    m_progress->setTextVisible(false);
    m_progress->setFixedHeight(4);
    m_progress->hide();
    v->addWidget(m_progress);
    m_status = new QLabel(this);
    m_status->setContentsMargins(8, 4, 8, 4);
    m_status->setStyleSheet(QStringLiteral("color: gray"));
    v->addWidget(m_status);

    m_results = new QTreeWidget(this);
    m_results->setHeaderHidden(true);
    m_results->setItemDelegate(new HitDelegate(m_results));
    m_results->setUniformRowHeights(true);
    v->addWidget(m_results, 1);

    auto updateWhere = [this] {
        const bool folder = m_where->currentIndex() == 2;
        m_folder->setVisible(folder);
        m_browse->setVisible(folder);
    };
    updateWhere();
    connect(m_where, &QComboBox::currentIndexChanged, this, updateWhere);
    connect(m_browse, &QToolButton::clicked, this, [this] {
        const QString d = QFileDialog::getExistingDirectory(this, tr("Folder to search"), m_folder->text());
        if (!d.isEmpty())
            m_folder->setText(QDir::toNativeSeparators(d));
    });
    connect(m_go, &QPushButton::clicked, this, [this] {
        if (m_cancel)
            stop();
        else
            start();
    });
    connect(m_query, &QLineEdit::returnPressed, this, &SearchPane::start);
    connect(exp, &QAction::triggered, this, &SearchPane::exportCsv);
    connect(clr, &QAction::triggered, this, [this] {
        m_results->clear();
        m_status->clear();
    });
    connect(m_results, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *it) {
        const QVariant v = it->data(0, HitRole);
        if (v.isValid())
            emit hitActivated(v.value<SearchHit>(), m_running);
    });
    connect(m_results, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *it) {
        const QVariant v = it->data(0, HitRole);
        if (v.isValid())
            emit hitActivated(v.value<SearchHit>(), m_running);
    });

    QSettings st;
    m_folder->setText(st.value(QStringLiteral("search/folder")).toString());
}

SearchPane::~SearchPane()
{
    if (m_cancel)
        m_cancel->store(true);
    m_pool.waitForDone();
}

SearchOptions SearchPane::options() const
{
    SearchOptions o;
    o.text = m_query->text();
    o.caseSensitive = m_case->isChecked();
    o.wholeWords = m_whole->isChecked();
    o.regex = m_regex->isChecked();
    o.ignoreDiacritics = m_diacritics->isChecked();
    o.pageText = m_pageText->isChecked();
    o.comments = m_comments->isChecked();
    o.bookmarks = m_bookmarks->isChecked();
    o.docInfo = m_docInfo->isChecked();
    return o;
}

void SearchPane::focusQuery(const QString &text)
{
    if (!text.isEmpty())
        m_query->setText(text);
    m_query->setFocus();
    m_query->selectAll();
}

void SearchPane::setFolder(const QString &folder)
{
    m_folder->setText(QDir::toNativeSeparators(folder));
    m_where->setCurrentIndex(2);
}

void SearchPane::start()
{
    if (m_cancel)
        stop();
    const SearchOptions o = options();
    Matcher test(o);
    if (o.text.trimmed().isEmpty())
        return;
    if (!test.isValid()) {
        m_status->setText(tr("Invalid pattern: %1").arg(test.errorString()));
        return;
    }
    QStringList files;
    switch (m_where->currentIndex()) {
    case 0:
        if (!m_currentPath.isEmpty())
            files << m_currentPath;
        break;
    case 1:
        files = m_openPaths;
        break;
    case 2: {
        const QString dir = QDir::fromNativeSeparators(m_folder->text().trimmed());
        if (dir.isEmpty() || !QFileInfo(dir).isDir()) {
            m_status->setText(tr("Choose a folder to search."));
            return;
        }
        QSettings().setValue(QStringLiteral("search/folder"), m_folder->text());
        QDirIterator it(dir, { QStringLiteral("*.pdf"), QStringLiteral("*.PDF") }, QDir::Files,
                        m_subfolders->isChecked() ? QDirIterator::Subdirectories : QDirIterator::NoIteratorFlags);
        while (it.hasNext())
            files << it.next();
        files.removeDuplicates();
        files.sort(Qt::CaseInsensitive);
        break;
    }
    }
    if (files.isEmpty()) {
        m_status->setText(tr("No PDF files to search."));
        return;
    }
    m_results->clear();
    m_running = o;
    m_cancel = std::make_shared<std::atomic<bool>>(false);
    m_filesTotal = files.size();
    m_filesDone = 0;
    m_hitsTotal = 0;
    m_started = QDateTime::currentMSecsSinceEpoch();
    m_progress->setRange(0, files.size());
    m_progress->setValue(0);
    m_progress->show();
    m_go->setText(tr("Stop"));
    m_status->setText(tr("Searching %n file(s)...", nullptr, files.size()));

    QPointer<SearchPane> self(this);
    auto cancel = m_cancel;
    for (const QString &f : files) {
        m_pool.start([self, cancel, f, o]() {
            if (cancel->load())
                return;
            const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
            IndexedFilePtr idx = TextIndex::get(f, cancel.get());
            QVector<SearchHit> hits;
            if (idx->ok && !cancel->load()) {
                Matcher m(o);
                hits = searchIndexed(*idx, m, 20000);
            }
            const int ms = int(QDateTime::currentMSecsSinceEpoch() - t0);
            if (cancel->load())
                return;
            QMetaObject::invokeMethod(qApp, [self, cancel, f, hits, ms]() {
                if (self && self->m_cancel == cancel)
                    self->addHits(f, hits, ms);
            }, Qt::QueuedConnection);
        });
    }
}

void SearchPane::stop()
{
    if (m_cancel)
        m_cancel->store(true);
    m_cancel.reset();
    m_progress->hide();
    m_go->setText(tr("Search"));
    m_status->setText(tr("Stopped. %n hit(s) so far.", nullptr, m_hitsTotal));
}

void SearchPane::addHits(const QString &path, const QVector<SearchHit> &hits, int)
{
    ++m_filesDone;
    m_progress->setValue(m_filesDone);
    if (!hits.isEmpty()) {
        m_hitsTotal += hits.size();
        const QString name = QFileInfo(path).fileName();
        int pos = 0;
        while (pos < m_results->topLevelItemCount()
               && m_results->topLevelItem(pos)->data(0, Qt::UserRole).toString().compare(name, Qt::CaseInsensitive) < 0)
            ++pos;
        auto *fileItem = new QTreeWidgetItem;
        fileItem->setData(0, Qt::UserRole, name);
        m_results->insertTopLevelItem(pos, fileItem);
        fileItem->setIcon(0, Icons::get(QStringLiteral("properties")));
        fileItem->setData(0, HtmlRole,
                          QStringLiteral("<b>%1</b> &nbsp;<span style='color:gray'>(%2)</span>")
                              .arg(esc(QFileInfo(path).fileName()))
                              .arg(hits.size()));
        fileItem->setToolTip(0, QDir::toNativeSeparators(path));
        int shown = 0;
        for (const SearchHit &h : hits) {
            if (shown++ >= 5000)
                break;
            auto *it = new QTreeWidgetItem(fileItem);
            const QString before = h.context.left(h.ctxStart);
            const QString match = h.context.mid(h.ctxStart, h.ctxLength);
            const QString after = h.context.mid(h.ctxStart + h.ctxLength);
            QString src;
            switch (h.source) {
            case SearchHit::Comment: src = tr("comment"); break;
            case SearchHit::Bookmark: src = tr("bookmark"); break;
            case SearchHit::DocInfo: src = tr("properties"); break;
            case SearchHit::Tag: src = tr("instrument tag"); break;
            default: break;
            }
            it->setData(0, HtmlRole,
                        QStringLiteral("<span style='color:gray'>p.%1%2</span> &nbsp;%3<b style='color:%4'>%5</b>%6")
                            .arg(h.page + 1)
                            .arg(src.isEmpty() ? QString() : QStringLiteral(" [") + src + QStringLiteral("]"))
                            .arg(esc(before.right(50)))
                            .arg(Theme::accent().name())
                            .arg(esc(match))
                            .arg(esc(after.left(70))));
            it->setData(0, HitRole, QVariant::fromValue(h));
            if (!h.detail.isEmpty())
                it->setToolTip(0, h.detail);
        }
        if (m_results->topLevelItemCount() <= 3)
            fileItem->setExpanded(true);
    }
    const qint64 ms = QDateTime::currentMSecsSinceEpoch() - m_started;
    m_status->setText(tr("%1 hit(s) in %2 of %3 file(s) - %4 s")
                          .arg(m_hitsTotal)
                          .arg(m_filesDone)
                          .arg(m_filesTotal)
                          .arg(ms / 1000.0, 0, 'f', 1));
    if (m_filesDone >= m_filesTotal)
        finished();
}

void SearchPane::finished()
{
    m_cancel.reset();
    m_progress->hide();
    m_go->setText(tr("Search"));
    if (m_results->topLevelItemCount() == 1)
        m_results->topLevelItem(0)->setExpanded(true);
}

void SearchPane::exportCsv()
{
    if (m_results->topLevelItemCount() == 0)
        return;
    const QString fn = QFileDialog::getSaveFileName(this, tr("Export results"), QStringLiteral("search-results.csv"),
                                                    tr("CSV files (*.csv)"));
    if (fn.isEmpty())
        return;
    QSaveFile f(fn);
    if (!f.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, tr("Export"), f.errorString());
        return;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    out << QChar(0xFEFF) << "File,Page,Source,Match,Context\n";
    auto q = [](QString s) {
        s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + s + QLatin1Char('"');
    };
    for (int i = 0; i < m_results->topLevelItemCount(); ++i) {
        QTreeWidgetItem *fi = m_results->topLevelItem(i);
        for (int k = 0; k < fi->childCount(); ++k) {
            const SearchHit h = fi->child(k)->data(0, HitRole).value<SearchHit>();
            const char *src = h.source == SearchHit::Comment ? "comment" : h.source == SearchHit::Bookmark ? "bookmark"
                              : h.source == SearchHit::DocInfo ? "properties" : h.source == SearchHit::Tag ? "instrument tag" : "text";
            out << q(QDir::toNativeSeparators(h.path)) << ',' << (h.page + 1) << ',' << src << ','
                << q(h.context.mid(h.ctxStart, h.ctxLength)) << ',' << q(h.context) << '\n';
        }
    }
    out.flush();
    f.commit();
}

} // namespace era
