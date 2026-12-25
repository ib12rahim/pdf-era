#include "OcrReportDialog.h"

#include <QCheckBox>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QTextStream>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <algorithm>

namespace era {

namespace {
enum Column { ColFile, ColPage, ColResult, ColConfidence, ColScan, ColReason, ColCount };
constexpr int IndexRole = Qt::UserRole + 1;

// Pages sort by number, not by text.
class PageItem : public QTreeWidgetItem {
public:
    using QTreeWidgetItem::QTreeWidgetItem;
    bool operator<(const QTreeWidgetItem &o) const override
    {
        const int c = treeWidget() ? treeWidget()->sortColumn() : 0;
        const QVariant a = data(c, Qt::UserRole), b = o.data(c, Qt::UserRole);
        if (a.isValid() && b.isValid() && a != b)
            return a.toInt() < b.toInt();
        if (a.isValid() && b.isValid())
            return data(ColPage, Qt::UserRole).toInt() < o.data(ColPage, Qt::UserRole).toInt();
        return QTreeWidgetItem::operator<(o);
    }
};
} // namespace

OcrReportDialog::OcrReportDialog(QWidget *parent)
    : QDialog(parent)
{
    setObjectName(QStringLiteral("ocrReport"));
    resize(820, 420);
    auto *v = new QVBoxLayout(this);
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    v->addWidget(m_summary);
    m_onlyAttention = new QCheckBox(tr("Show only pages that need attention"), this);
    v->addWidget(m_onlyAttention);
    m_list = new QTreeWidget(this);
    m_list->setColumnCount(ColCount);
    m_list->setHeaderLabels({ tr("File"), tr("Page"), tr("Result"), tr("Confidence"), tr("Scan"), tr("Reason") });
    m_list->headerItem()->setToolTip(ColConfidence, tr("How sure the reader is of the letters it read. A high value is "
                                                       "a good sign, not a proof that every tag is right."));
    m_list->headerItem()->setToolTip(ColScan, tr("Resolution of the scanned picture; empty for a drawing made by CAD."));
    m_list->setRootIsDecorated(false);
    m_list->setAlternatingRowColors(true);
    m_list->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_list->setSortingEnabled(true);
    m_list->header()->setStretchLastSection(true);
    v->addWidget(m_list, 1);
    auto *h = new QHBoxLayout;
    m_go = new QPushButton(tr("Go to Page"), this);
    m_again = new QPushButton(this);
    m_export = new QPushButton(tr("Save List..."), this);
    m_export->setToolTip(tr("Save the list as a CSV file for Excel"));
    auto *close = new QPushButton(tr("Close"), this);
    for (QPushButton *b : { m_go, m_again, m_export, close })
        b->setAutoDefault(false);
    h->addWidget(m_go);
    h->addWidget(m_again);
    h->addWidget(m_export);
    h->addStretch();
    h->addWidget(close);
    v->addLayout(h);
    connect(close, &QPushButton::clicked, this, &QDialog::close);
    connect(m_onlyAttention, &QCheckBox::toggled, this, &OcrReportDialog::fill);
    connect(m_list, &QTreeWidget::itemActivated, this, &OcrReportDialog::activate);
    connect(m_list, &QTreeWidget::itemSelectionChanged, this, &OcrReportDialog::updateButtons);
    connect(m_go, &QPushButton::clicked, this, [this] { activate(m_list->currentItem()); });
    connect(m_export, &QPushButton::clicked, this, &OcrReportDialog::exportCsv);
    connect(m_again, &QPushButton::clicked, this, &OcrReportDialog::recognize);
}

int OcrReportDialog::attentionCount(const OcrReport &r)
{
    return int(std::count_if(r.pages.begin(), r.pages.end(), [](const OcrPageResult &p) { return p.needsAttention(); }));
}

QString OcrReportDialog::statusText(const OcrPageResult &p, bool checkOnly)
{
    switch (p.status) {
    case OcrPageResult::Good: return checkOnly ? tr("Should read well") : tr("Read well");
    case OcrPageResult::Check: return checkOnly ? tr("May read partly") : tr("Partly read");
    case OcrPageResult::Poor: return checkOnly ? tr("Likely to fail") : p.words ? tr("Read poorly") : tr("Nothing read");
    case OcrPageResult::Blank: return tr("Blank page");
    case OcrPageResult::Skipped: return tr("Skipped (has text)");
    }
    return {};
}

QString OcrReportDialog::pageList(const QVector<int> &pages)
{
    QVector<int> p = pages;
    std::sort(p.begin(), p.end());
    p.erase(std::unique(p.begin(), p.end()), p.end());
    QStringList out;
    for (int i = 0; i < p.size();) {
        int k = i;
        while (k + 1 < p.size() && p[k + 1] == p[k] + 1)
            ++k;
        out << (k == i ? QString::number(p[i] + 1) : QStringLiteral("%1-%2").arg(p[i] + 1).arg(p[k] + 1));
        i = k + 1;
    }
    return out.join(QStringLiteral(", "));
}

void OcrReportDialog::setReport(const OcrReport &r, const QString &file)
{
    m_pages = r.pages;
    m_file = file;
    m_checkOnly = r.checkOnly;
    setWindowTitle(m_checkOnly ? tr("Page Check before OCR") : tr("OCR Page Report"));
    m_again->setText(m_checkOnly ? tr("Recognize Pages...") : tr("Recognize Again..."));
    const int bad = attentionCount(r);
    QString s;
    if (!bad)
        s = m_checkOnly ? tr("All %n page(s) should read well.", nullptr, int(m_pages.size()))
                        : tr("No problem found on %n page(s).", nullptr, int(m_pages.size()));
    else if (m_checkOnly)
        s = tr("<b>%1 of %2 pages may fail</b> or read only partly. A sample of each page was read; nothing was changed.")
                .arg(bad).arg(m_pages.size());
    else
        s = tr("<b>%1 of %2 pages were not read well.</b> Search may miss text on them.").arg(bad).arg(m_pages.size());
    if (bad && !m_file.isEmpty()) {
        QVector<int> pages;
        for (const OcrPageResult &p : std::as_const(m_pages))
            if (p.needsAttention())
                pages << p.page;
        s += tr("<br>Pages: %1").arg(pageList(pages));
    }
    m_summary->setText(s);
    m_list->setColumnHidden(ColFile, !m_file.isEmpty());
    m_onlyAttention->blockSignals(true);
    m_onlyAttention->setChecked(bad > 0);
    m_onlyAttention->setEnabled(bad > 0);
    m_onlyAttention->blockSignals(false);
    fill();
}

void OcrReportDialog::fill()
{
    m_list->setSortingEnabled(false);
    m_list->clear();
    for (int i = 0; i < m_pages.size(); ++i) {
        const OcrPageResult &p = m_pages[i];
        if (m_onlyAttention->isChecked() && !p.needsAttention())
            continue;
        auto *it = new PageItem(m_list);
        it->setData(0, IndexRole, i);
        it->setText(ColFile, QFileInfo(fileOf(p)).fileName());
        it->setToolTip(ColFile, QDir::toNativeSeparators(fileOf(p)));
        it->setText(ColPage, QString::number(p.page + 1));
        it->setData(ColPage, Qt::UserRole, p.page);
        it->setText(ColResult, statusText(p, m_checkOnly));
        it->setData(ColResult, Qt::UserRole, p.status == OcrPageResult::Poor ? 0 : p.status == OcrPageResult::Check ? 1 : 2 + int(p.status));
        if (p.status == OcrPageResult::Poor)
            it->setForeground(ColResult, QColor(0xd9, 0x3a, 0x3a));
        else if (p.status == OcrPageResult::Check)
            it->setForeground(ColResult, QColor(0xc7, 0x7a, 0x12));
        it->setText(ColConfidence, p.confidence >= 0 ? QStringLiteral("%1%").arg(p.confidence) : QString());
        it->setData(ColConfidence, Qt::UserRole, p.confidence);
        it->setText(ColScan, p.scanDpi > 0 ? tr("%1 dpi").arg(p.scanDpi) : QString());
        it->setData(ColScan, Qt::UserRole, p.scanDpi);
        const QString why = p.reasons.join(QStringLiteral(". "));
        it->setText(ColReason, why);
        it->setToolTip(ColReason, p.reasons.join(QLatin1Char('\n')));
    }
    m_list->setSortingEnabled(true);
    m_list->sortByColumn(m_file.isEmpty() ? ColFile : ColPage, Qt::AscendingOrder);
    for (int c = 0; c < ColReason; ++c)
        m_list->resizeColumnToContents(c);
    if (m_list->topLevelItemCount())
        m_list->setCurrentItem(m_list->topLevelItem(0));
    updateButtons();
}

void OcrReportDialog::updateButtons()
{
    m_go->setEnabled(m_list->currentItem() != nullptr);
    m_again->setEnabled(m_list->topLevelItemCount() > 0);
    m_export->setEnabled(!m_pages.isEmpty());
}

void OcrReportDialog::activate(QTreeWidgetItem *it)
{
    if (!it)
        return;
    const OcrPageResult &p = m_pages[it->data(0, IndexRole).toInt()];
    emit pageActivated(fileOf(p), p.page, p.areas);
}

// The selected pages when several are selected, otherwise every page in the list. One file at a time.
void OcrReportDialog::recognize()
{
    if (!m_list->currentItem())
        return;
    const QString file = fileOf(m_pages[m_list->currentItem()->data(0, IndexRole).toInt()]);
    const bool chosen = m_list->selectedItems().size() > 1;
    QVector<int> pages;
    for (int i = 0; i < m_list->topLevelItemCount(); ++i) {
        QTreeWidgetItem *it = m_list->topLevelItem(i);
        const OcrPageResult &p = m_pages[it->data(0, IndexRole).toInt()];
        if (fileOf(p) == file && (!chosen || it->isSelected()))
            pages << p.page;
    }
    emit recognizeRequested(file, pages);
}

bool OcrReportDialog::writeCsv(const QString &fileName, QString *error) const
{
    QSaveFile f(fileName);
    if (!f.open(QIODevice::WriteOnly)) {
        if (error)
            *error = f.errorString();
        return false;
    }
    QTextStream out(&f);
    out.setEncoding(QStringConverter::Utf8);
    auto q = [](QString s) {
        s.replace(QLatin1Char('"'), QStringLiteral("\"\""));
        return QLatin1Char('"') + s + QLatin1Char('"');
    };
    out << QChar(0xFEFF) << "File,Page,Result,Confidence %,Scan dpi,Reason\n";
    for (const OcrPageResult &p : m_pages) {
        out << q(QDir::toNativeSeparators(fileOf(p))) << ',' << p.page + 1 << ',' << q(statusText(p, m_checkOnly)) << ',';
        if (p.confidence >= 0)
            out << p.confidence;
        out << ',';
        if (p.scanDpi > 0)
            out << p.scanDpi;
        out << ',' << q(p.reasons.join(QStringLiteral(". "))) << '\n';
    }
    out.flush();
    if (!f.commit()) {
        if (error)
            *error = f.errorString();
        return false;
    }
    return true;
}

void OcrReportDialog::exportCsv()
{
    const QString base = m_file.isEmpty() ? QStringLiteral("ocr-pages")
                                          : QFileInfo(m_file).absolutePath() + QLatin1Char('/')
                                                + QFileInfo(m_file).completeBaseName() + QStringLiteral("_pages");
    const QString fn = QFileDialog::getSaveFileName(this, tr("Save List"), base + QStringLiteral(".csv"), tr("CSV files (*.csv)"));
    QString err;
    if (!fn.isEmpty() && !writeCsv(fn, &err))
        QMessageBox::warning(this, tr("Save List"), err);
}

} // namespace era
