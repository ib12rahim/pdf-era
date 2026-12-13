#include "DocTab.h"
#include "PageView.h"
#include "Icons.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QLabel>
#include <QToolButton>
#include <QtConcurrent>
#include <QKeyEvent>
#include <QShortcut>
#include <QApplication>

namespace era {

FindBar::FindBar(QWidget *parent)
    : QWidget(parent)
{
    setObjectName(QStringLiteral("FindBar"));
    setAttribute(Qt::WA_StyledBackground);
    auto *h = new QHBoxLayout(this);
    h->setContentsMargins(8, 4, 8, 4);
    h->setSpacing(4);
    auto *icon = new QLabel(this);
    icon->setPixmap(Icons::get(QStringLiteral("search")).pixmap(18, 18));
    h->addWidget(icon);
    m_edit = new QLineEdit(this);
    m_edit->setPlaceholderText(tr("Find in document (Enter = next, Shift+Enter = previous)"));
    m_edit->setClearButtonEnabled(true);
    m_edit->setMinimumWidth(280);
    h->addWidget(m_edit);
    auto mkBtn = [this, h](const QString &icon, const QString &tip) {
        auto *b = new QToolButton(this);
        b->setIcon(Icons::get(icon));
        b->setToolTip(tip);
        b->setAutoRaise(true);
        h->addWidget(b);
        return b;
    };
    QToolButton *prevBtn = mkBtn(QStringLiteral("prev"), tr("Previous (Shift+F3)"));
    QToolButton *nextBtn = mkBtn(QStringLiteral("next"), tr("Next (F3)"));
    auto mkToggle = [this, h](const QString &text, const QString &tip, bool on) {
        auto *b = new QToolButton(this);
        b->setText(text);
        b->setToolTip(tip);
        b->setCheckable(true);
        b->setChecked(on);
        b->setAutoRaise(true);
        h->addWidget(b);
        return b;
    };
    m_case = mkToggle(QStringLiteral("Aa"), tr("Case sensitive"), false);
    m_whole = mkToggle(QStringLiteral("\"ab\""), tr("Whole words"), false);
    m_comments = mkToggle(tr("Comments"), tr("Also search comments (AutoCAD SHX text)"), true);
    m_status = new QLabel(this);
    m_status->setMinimumWidth(120);
    h->addWidget(m_status);
    h->addStretch();
    QToolButton *close = mkBtn(QStringLiteral("close"), tr("Close (Esc)"));
    connect(m_edit, &QLineEdit::returnPressed, this, [this] {
        if (QApplication::keyboardModifiers() & Qt::ShiftModifier)
            emit prev();
        else
            emit next();
    });
    connect(m_edit, &QLineEdit::textChanged, this, &FindBar::search);
    connect(prevBtn, &QToolButton::clicked, this, &FindBar::prev);
    connect(nextBtn, &QToolButton::clicked, this, &FindBar::next);
    connect(close, &QToolButton::clicked, this, &FindBar::closed);
    for (QToolButton *b : { m_case, m_whole, m_comments })
        connect(b, &QToolButton::toggled, this, [this] { emit search(m_edit->text()); });
    auto *esc = new QShortcut(QKeySequence(Qt::Key_Escape), this, nullptr, nullptr, Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, this, &FindBar::closed);
}

void FindBar::setStatus(const QString &s) { m_status->setText(s); }
bool FindBar::caseSensitive() const { return m_case->isChecked(); }
bool FindBar::wholeWords() const { return m_whole->isChecked(); }
bool FindBar::comments() const { return m_comments->isChecked(); }

DocTab::DocTab(const DocPtr &doc, QWidget *parent)
    : QWidget(parent)
    , m_doc(doc)
{
    auto *v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);
    m_find = new FindBar(this);
    m_find->hide();
    v->addWidget(m_find);
    m_view = new PageView(this);
    v->addWidget(m_view, 1);
    m_view->setDocument(doc);
    connect(m_find, &FindBar::search, this, &DocTab::runFind);
    connect(m_find, &FindBar::next, this, [this] { findNext(+1); });
    connect(m_find, &FindBar::prev, this, [this] { findNext(-1); });
    connect(m_find, &FindBar::closed, this, [this] {
        m_find->hide();
        m_view->clearHighlights();
        m_hits.clear();
        m_view->setFocus();
    });
    connect(&m_watcher, &QFutureWatcher<QVector<SearchHit>>::finished, this, &DocTab::onFindDone);
    connect(m_view, &PageView::viewChanged, this, &DocTab::updateVisibleHighlights);
    connect(m_view, &PageView::statusMessage, this, &DocTab::statusMessage);
}

DocTab::~DocTab()
{
    m_watcher.waitForFinished();
}

void DocTab::showFind(const QString &text)
{
    m_find->show();
    if (!text.isEmpty())
        m_find->edit()->setText(text);
    m_find->edit()->setFocus();
    m_find->edit()->selectAll();
}

void DocTab::runFind(const QString &text)
{
    m_hits.clear();
    m_hitIndex = -1;
    m_pageHighlights.clear();
    m_pagesDone.clear();
    m_view->clearHighlights();
    if (text.trimmed().isEmpty()) {
        m_find->setStatus(QString());
        return;
    }
    if (m_watcher.isRunning()) {
        m_pendingText = text;
        return;
    }
    SearchOptions o;
    o.text = text;
    o.caseSensitive = m_find->caseSensitive();
    o.wholeWords = m_find->wholeWords();
    o.comments = m_find->comments();
    m_findOpts = o;
    m_find->setStatus(tr("Searching..."));
    const QString path = m_doc->path();
    m_watcher.setFuture(QtConcurrent::run([path, o]() {
        IndexedFilePtr idx = TextIndex::get(path);
        if (!idx->ok)
            return QVector<SearchHit>();
        Matcher m(o);
        return searchIndexed(*idx, m, 50000);
    }));
}

void DocTab::onFindDone()
{
    if (!m_pendingText.isEmpty()) {
        const QString t = m_pendingText;
        m_pendingText.clear();
        runFind(t);
        return;
    }
    m_hits = m_watcher.result();
    if (m_hits.isEmpty()) {
        m_find->setStatus(tr("No matches"));
        return;
    }
    QSet<int> pages;
    for (const SearchHit &h : m_hits)
        pages.insert(h.page);
    m_find->setStatus(tr("%1 matches on %2 pages").arg(m_hits.size()).arg(pages.size()));
    // Start from the first hit at or after the current page.
    m_hitIndex = -1;
    for (int i = 0; i < m_hits.size(); ++i)
        if (m_hits[i].page >= m_view->currentPage()) {
            m_hitIndex = i - 1;
            break;
        }
    updateVisibleHighlights();
    findNext(+1);
}

QVector<QPolygonF> DocTab::polysForHit(const SearchHit &h, const Matcher &m)
{
    if (h.source == SearchHit::Comment || h.source == SearchHit::Tag) {
        const QRectF r = h.rect.adjusted(-1, -1, 1, 1);
        return { QPolygonF(r) };
    }
    if (h.source != SearchHit::PageText)
        return {};
    const PageText pt = m_doc->contentText(tctx(), h.page);
    const QVector<QVector<QPolygonF>> all = matchQuads(pt, m);
    return all.value(h.nth);
}

void DocTab::findNext(int dir)
{
    if (m_hits.isEmpty())
        return;
    m_hitIndex = (m_hitIndex + dir + m_hits.size()) % m_hits.size();
    const SearchHit &h = m_hits[m_hitIndex];
    Matcher m(m_findOpts);
    const QVector<QPolygonF> polys = polysForHit(h, m);
    m_view->setActiveHighlight(h.page, polys);
    if (polys.isEmpty())
        m_view->goToPage(h.page);
    m_find->setStatus(tr("%1 of %2").arg(m_hitIndex + 1).arg(m_hits.size()));
    updateVisibleHighlights();
}

void DocTab::updateVisibleHighlights()
{
    if (m_hits.isEmpty())
        return;
    // Compute all-hit highlights for pages near the view (lazy; content text is cached per page).
    const int cur = m_view->currentPage();
    Matcher m(m_findOpts);
    bool changed = false;
    for (int p = qMax(0, cur - 2); p <= qMin(m_doc->pageCount() - 1, cur + 2); ++p) {
        if (m_pagesDone.contains(p))
            continue;
        m_pagesDone.insert(p);
        QVector<QPolygonF> polys;
        bool any = false;
        for (const SearchHit &h : m_hits)
            if (h.page == p) {
                any = true;
                break;
            }
        if (!any)
            continue;
        if (m_findOpts.pageText) {
            const PageText pt = m_doc->contentText(tctx(), p);
            for (const auto &q : matchQuads(pt, m))
                polys += q;
        }
        for (const SearchHit &h : m_hits)
            if (h.page == p && (h.source == SearchHit::Comment || h.source == SearchHit::Tag))
                polys << QPolygonF(h.rect.adjusted(-1, -1, 1, 1));
        m_pageHighlights.insert(p, polys);
        changed = true;
    }
    if (changed)
        m_view->setHighlights(m_pageHighlights);
}

void DocTab::showHit(const SearchHit &hit, const SearchOptions &opts)
{
    Matcher m(opts);
    const QVector<QPolygonF> polys = polysForHit(hit, m);
    if (polys.isEmpty())
        m_view->goToPage(hit.page);
    else
        m_view->setActiveHighlight(hit.page, polys);
}

} // namespace era
