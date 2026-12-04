// PDF ERA - one open document: the page view plus its quick-find bar.
#pragma once

#include "../core/PdfDocument.h"
#include "../core/TextIndex.h"

#include <QWidget>
#include <QFutureWatcher>
#include <QSet>

class QLineEdit;
class QLabel;
class QToolButton;

namespace era {

class PageView;

class FindBar : public QWidget {
    Q_OBJECT
public:
    explicit FindBar(QWidget *parent = nullptr);
    QLineEdit *edit() const { return m_edit; }
    void setStatus(const QString &s);
    bool caseSensitive() const;
    bool wholeWords() const;
    bool comments() const;
signals:
    void search(const QString &text);
    void next();
    void prev();
    void closed();
private:
    QLineEdit *m_edit;
    QLabel *m_status;
    QToolButton *m_case, *m_whole, *m_comments;
};

class DocTab : public QWidget {
    Q_OBJECT
public:
    explicit DocTab(const DocPtr &doc, QWidget *parent = nullptr);
    ~DocTab() override;
    DocPtr document() const { return m_doc; }
    PageView *view() const { return m_view; }
    FindBar *findBar() const { return m_find; }
    void showFind(const QString &text = QString());
    // Highlight a hit found by the search pane.
    void showHit(const SearchHit &hit, const SearchOptions &opts);

signals:
    void statusMessage(const QString &msg);

private slots:
    void runFind(const QString &text);
    void findNext(int dir);
    void onFindDone();
    void updateVisibleHighlights();

private:
    QVector<QPolygonF> polysForHit(const SearchHit &h, const Matcher &m);

    DocPtr m_doc;
    PageView *m_view;
    FindBar *m_find;
    QFutureWatcher<QVector<SearchHit>> m_watcher;
    QVector<SearchHit> m_hits;
    int m_hitIndex = -1;
    SearchOptions m_findOpts;
    QHash<int, QVector<QPolygonF>> m_pageHighlights;
    QSet<int> m_pagesDone;
    QString m_pendingText;
};

} // namespace era
