// PDF ERA - OCR options dialog.
#pragma once

#include "../core/OcrEngine.h"

#include <QDialog>

class QRadioButton;
class QLineEdit;
class QCheckBox;
class QComboBox;
class QPushButton;

namespace era {

class OcrDialog : public QDialog {
    Q_OBJECT
public:
    OcrDialog(int pageCount, int currentPage, const QString &tessdata, QWidget *parent = nullptr);
    OcrOptions options() const;
    bool saveAsNewFile() const;
    // "Check Pages First" was pressed: only look for pages that may fail.
    bool checkOnly() const { return m_checkOnly; }
    void hideCheck();                         // a batch run has no check
    void setPages(const QVector<int> &pages); // start with these pages, read again even if they have text

private:
    QRadioButton *m_all, *m_current, *m_range;
    QLineEdit *m_rangeEdit;
    QComboBox *m_subset;
    QCheckBox *m_skip;
    QCheckBox *m_replace;
    QCheckBox *m_eng, *m_ara;
    QComboBox *m_mode;
    QCheckBox *m_rotated, *m_lines;
    QRadioButton *m_newFile, *m_overwrite;
    QPushButton *m_check;
    bool m_checkOnly = false;
    int m_pages;
    int m_currentPage;
    QString m_tessdata;
};

// "1-3, 7, 10-12" -> zero-based page list (clamped to count).
QVector<int> parsePageRange(const QString &s, int count, bool *ok = nullptr);

} // namespace era
