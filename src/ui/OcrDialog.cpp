#include "OcrDialog.h"
#include "OcrReportDialog.h"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QRadioButton>
#include <QLineEdit>
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSettings>
#include <QMessageBox>

namespace era {

QVector<int> parsePageRange(const QString &s, int count, bool *ok)
{
    QVector<int> out;
    bool good = true;
    for (QString part : s.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        part = part.trimmed();
        const QStringList r = part.split(QLatin1Char('-'));
        bool a = false, b = true;
        int from = r.value(0).trimmed().toInt(&a);
        int to = r.size() > 1 ? r.value(1).trimmed().toInt(&b) : from;
        if (!a || !b || r.size() > 2) {
            good = false;
            continue;
        }
        if (from > to)
            std::swap(from, to);
        for (int p = qMax(1, from); p <= qMin(count, to); ++p)
            if (!out.contains(p - 1))
                out << p - 1;
    }
    if (ok)
        *ok = good && !out.isEmpty();
    return out;
}

OcrDialog::OcrDialog(int pageCount, int currentPage, const QString &tessdata, QWidget *parent)
    : QDialog(parent)
    , m_pages(pageCount)
    , m_currentPage(currentPage)
    , m_tessdata(tessdata)
{
    setWindowTitle(tr("Recognize Text (OCR)"));
    setMinimumWidth(460);
    QSettings st;
    auto *v = new QVBoxLayout(this);

    auto *range = new QGroupBox(tr("Page range"), this);
    auto *rg = new QGridLayout(range);
    m_all = new QRadioButton(tr("All pages (%1)").arg(pageCount), range);
    m_current = new QRadioButton(tr("Current page (%1)").arg(currentPage + 1), range);
    m_range = new QRadioButton(tr("Pages:"), range);
    m_rangeEdit = new QLineEdit(range);
    m_rangeEdit->setPlaceholderText(tr("e.g. 1-3, 7, 10-12"));
    m_subset = new QComboBox(range);
    m_subset->addItems({ tr("All pages in range"), tr("Odd pages only"), tr("Even pages only") });
    m_skip = new QCheckBox(tr("Skip pages that already contain text"), range);
    m_skip->setChecked(st.value(QStringLiteral("ocr/skip"), true).toBool());
    m_replace = new QCheckBox(tr("Replace hidden text from an earlier OCR"), range);
    m_replace->setToolTip(tr("Removes the invisible text another OCR left on the page, so its misreadings are not "
                             "searched or copied, and reads that lettering again. Visible text is kept."));
    m_replace->setChecked(st.value(QStringLiteral("ocr/replace"), true).toBool());
    m_all->setChecked(true);
    rg->addWidget(m_all, 0, 0, 1, 2);
    rg->addWidget(m_current, 1, 0, 1, 2);
    rg->addWidget(m_range, 2, 0);
    rg->addWidget(m_rangeEdit, 2, 1);
    rg->addWidget(new QLabel(tr("Subset:"), range), 3, 0);
    rg->addWidget(m_subset, 3, 1);
    rg->addWidget(m_skip, 4, 0, 1, 2);
    rg->addWidget(m_replace, 5, 0, 1, 2);
    v->addWidget(range);
    connect(m_rangeEdit, &QLineEdit::textEdited, this, [this] { m_range->setChecked(true); });

    auto *rec = new QGroupBox(tr("Recognition"), this);
    auto *rl = new QGridLayout(rec);
    const QStringList langs = OcrEngine::availableLanguages(tessdata);
    m_eng = new QCheckBox(tr("English"), rec);
    m_ara = new QCheckBox(tr("Arabic"), rec);
    m_eng->setEnabled(langs.contains(QStringLiteral("eng")));
    m_ara->setEnabled(langs.contains(QStringLiteral("ara")));
    m_eng->setChecked(st.value(QStringLiteral("ocr/eng"), true).toBool() && m_eng->isEnabled());
    m_ara->setChecked(st.value(QStringLiteral("ocr/ara"), false).toBool() && m_ara->isEnabled());
    auto *lh = new QHBoxLayout;
    lh->addWidget(m_eng);
    lh->addWidget(m_ara);
    lh->addStretch();
    rl->addWidget(new QLabel(tr("Languages:"), rec), 0, 0);
    rl->addLayout(lh, 0, 1);
    m_mode = new QComboBox(rec);
    m_mode->addItem(tr("Engineering drawing (P&ID, isometric, layout) - 400 dpi"), int(OcrOptions::Drawing));
    m_mode->addItem(tr("High accuracy document - 400 dpi"), int(OcrOptions::High));
    m_mode->addItem(tr("Fast document - 300 dpi"), int(OcrOptions::Fast));
    m_mode->setCurrentIndex(st.value(QStringLiteral("ocr/mode"), 0).toInt());
    rl->addWidget(new QLabel(tr("Accuracy:"), rec), 1, 0);
    rl->addWidget(m_mode, 1, 1);
    m_rotated = new QCheckBox(tr("Read vertical text (tags along vertical lines)"), rec);
    m_rotated->setChecked(st.value(QStringLiteral("ocr/rotated"), true).toBool());
    m_lines = new QCheckBox(tr("Remove ruled lines before reading"), rec);
    m_lines->setChecked(st.value(QStringLiteral("ocr/lines"), true).toBool());
    rl->addWidget(m_rotated, 2, 0, 1, 2);
    rl->addWidget(m_lines, 3, 0, 1, 2);
    v->addWidget(rec);
    auto updateMode = [this] {
        const bool drawing = m_mode->currentData().toInt() == int(OcrOptions::Drawing);
        m_rotated->setEnabled(drawing);
        m_lines->setEnabled(drawing);
        // Drawings keep their real text (notes, title block) and get the drawn lettering read around it.
        m_skip->setText(drawing ? tr("Skip pages already read by PDF ERA") : tr("Skip pages that already contain text"));
        m_skip->setToolTip(drawing ? tr("Text the drawing already has is kept; only lettering drawn as lines is read.")
                                   : QString());
    };
    updateMode();
    connect(m_mode, &QComboBox::currentIndexChanged, this, updateMode);

    auto *outBox = new QGroupBox(tr("Output"), this);
    auto *ol = new QVBoxLayout(outBox);
    m_newFile = new QRadioButton(tr("Save as a new file (name_OCR.pdf) and open it"), outBox);
    m_overwrite = new QRadioButton(tr("Update the original file"), outBox);
    (st.value(QStringLiteral("ocr/newfile"), true).toBool() ? m_newFile : m_overwrite)->setChecked(true);
    ol->addWidget(m_newFile);
    ol->addWidget(m_overwrite);
    auto *note = new QLabel(tr("Text is added as an invisible layer; the page looks the same."), outBox);
    note->setStyleSheet(QStringLiteral("color: gray"));
    ol->addWidget(note);
    v->addWidget(outBox);

    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    bb->button(QDialogButtonBox::Ok)->setText(tr("Recognize"));
    m_check = bb->addButton(tr("Check Pages First"), QDialogButtonBox::ActionRole);
    m_check->setAutoDefault(false);
    m_check->setToolTip(tr("Quick look for pages that may fail: reads a sample of each page. Nothing is changed."));
    v->addWidget(bb);
    connect(m_check, &QPushButton::clicked, this, [this, bb] {
        m_checkOnly = true;
        bb->button(QDialogButtonBox::Ok)->click();
        m_checkOnly = result() == QDialog::Accepted; // the input was not valid: stay open
    });
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bb, &QDialogButtonBox::accepted, this, [this] {
        if (!m_eng->isChecked() && !m_ara->isChecked()) {
            QMessageBox::warning(this, windowTitle(), tr("Choose at least one language."));
            return;
        }
        bool ok = true;
        if (m_range->isChecked())
            parsePageRange(m_rangeEdit->text(), m_pages, &ok);
        if (!ok) {
            QMessageBox::warning(this, windowTitle(), tr("The page range is not valid."));
            return;
        }
        QSettings st;
        st.setValue(QStringLiteral("ocr/skip"), m_skip->isChecked());
        st.setValue(QStringLiteral("ocr/replace"), m_replace->isChecked());
        st.setValue(QStringLiteral("ocr/eng"), m_eng->isChecked());
        st.setValue(QStringLiteral("ocr/ara"), m_ara->isChecked());
        st.setValue(QStringLiteral("ocr/mode"), m_mode->currentIndex());
        st.setValue(QStringLiteral("ocr/rotated"), m_rotated->isChecked());
        st.setValue(QStringLiteral("ocr/lines"), m_lines->isChecked());
        st.setValue(QStringLiteral("ocr/newfile"), m_newFile->isChecked());
        accept();
    });
}

OcrOptions OcrDialog::options() const
{
    OcrOptions o;
    o.tessdata = m_tessdata;
    o.mode = OcrOptions::Mode(m_mode->currentData().toInt());
    QStringList l;
    if (m_eng->isChecked())
        l << QStringLiteral("eng");
    if (m_ara->isChecked())
        l << QStringLiteral("ara");
    o.languages = l.join(QLatin1Char('+'));
    o.skipPagesWithText = m_skip->isChecked();
    o.replaceHiddenText = m_replace->isChecked();
    o.rotatedText = m_rotated->isChecked();
    o.removeLines = m_lines->isChecked();
    QVector<int> pages;
    if (m_current->isChecked())
        pages << m_currentPage;
    else if (m_range->isChecked())
        pages = parsePageRange(m_rangeEdit->text(), m_pages);
    else
        for (int i = 0; i < m_pages; ++i)
            pages << i;
    const int subset = m_subset->currentIndex();
    if (subset) {
        QVector<int> f;
        for (int p : pages)
            if ((subset == 1 && p % 2 == 0) || (subset == 2 && p % 2 == 1))
                f << p;
        pages = f;
    }
    o.pages = pages;
    return o;
}

void OcrDialog::hideCheck()
{
    m_check->hide();
}

void OcrDialog::setPages(const QVector<int> &pages)
{
    m_rangeEdit->setText(OcrReportDialog::pageList(pages));
    m_range->setChecked(true);
    m_skip->setChecked(false);
}

bool OcrDialog::saveAsNewFile() const
{
    return m_newFile->isChecked();
}

} // namespace era
