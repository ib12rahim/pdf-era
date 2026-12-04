// PDF ERA - advanced search pane (current document, open documents or a whole folder).
#pragma once

#include "../core/TextIndex.h"

#include <QWidget>
#include <QThreadPool>
#include <atomic>
#include <memory>

class QLineEdit;
class QComboBox;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QProgressBar;
class QPushButton;
class QToolButton;
class QAction;

namespace era {

class SearchPane : public QWidget {
    Q_OBJECT
public:
    explicit SearchPane(QWidget *parent = nullptr);
    ~SearchPane() override;
    void setCurrentDocumentPath(const QString &path) { m_currentPath = path; }
    void setOpenDocumentPaths(const QStringList &paths) { m_openPaths = paths; }
    void focusQuery(const QString &text = QString());
    void setFolder(const QString &folder);
    SearchOptions options() const;

signals:
    // Open the file (if needed) and show the hit.
    void hitActivated(const era::SearchHit &hit, const era::SearchOptions &opts);

private slots:
    void start();
    void stop();
    void exportCsv();

private:
    void addHits(const QString &path, const QVector<SearchHit> &hits, int indexMs);
    void finished();

    QLineEdit *m_query;
    QComboBox *m_where;
    QLineEdit *m_folder;
    QToolButton *m_browse;
    QPushButton *m_go;
    QToolButton *m_options;
    QAction *m_case, *m_whole, *m_regex, *m_diacritics, *m_pageText, *m_comments, *m_bookmarks, *m_docInfo,
        *m_subfolders;
    QTreeWidget *m_results;
    QLabel *m_status;
    QProgressBar *m_progress;
    QString m_currentPath;
    QStringList m_openPaths;
    QThreadPool m_pool;
    std::shared_ptr<std::atomic<bool>> m_cancel;
    int m_filesTotal = 0;
    int m_filesDone = 0;
    int m_hitsTotal = 0;
    qint64 m_started = 0;
    SearchOptions m_running;
};

} // namespace era

