// PDF ERA - OCR page report: which pages could not be read well, and why.
#pragma once

#include "../core/OcrEngine.h"

#include <QDialog>

class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QCheckBox;
class QPushButton;

namespace era {

class OcrReportDialog : public QDialog {
    Q_OBJECT
public:
    explicit OcrReportDialog(QWidget *parent = nullptr);
    // file: the document the pages belong to; empty for a batch run (every page names its own file).
    void setReport(const OcrReport &r, const QString &file);
    bool hasReport() const { return !m_pages.isEmpty(); }
    bool writeCsv(const QString &fileName, QString *error) const;

    static int attentionCount(const OcrReport &r);
    static QString statusText(const OcrPageResult &p, bool checkOnly);
    static QString pageList(const QVector<int> &pages); // zero-based pages -> "1-3, 7"

signals:
    void pageActivated(const QString &file, int page, const QVector<QPolygonF> &areas);
    void recognizeRequested(const QString &file, const QVector<int> &pages);

private:
    void fill();
    void activate(QTreeWidgetItem *it);
    void exportCsv();
    void recognize();
    void updateButtons();
    QString fileOf(const OcrPageResult &p) const { return p.file.isEmpty() ? m_file : p.file; }

    QLabel *m_summary;
    QCheckBox *m_onlyAttention;
    QTreeWidget *m_list;
    QPushButton *m_go, *m_again, *m_export;
    QVector<OcrPageResult> m_pages;
    QString m_file;
    bool m_checkOnly = false;
};

} // namespace era
