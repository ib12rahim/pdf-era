// PDF ERA - OCR for scanned drawings: Tesseract LSTM, tiled high-resolution rendering,
// multi-orientation passes and an invisible text layer written like Adobe Paper Capture.
#pragma once

#include "MuCore.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QPolygonF>
#include <atomic>
#include <functional>

namespace era {

struct OcrOptions {
    enum Mode { Fast, High, Drawing };
    Mode mode = Drawing;
    QString languages = QStringLiteral("eng");   // Tesseract codes joined by '+', e.g. "eng+ara"
    QString tessdata;                            // folder with *.traineddata and pdf.ttf
    QVector<int> pages;                          // 0-based; empty = all
    bool skipPagesWithText = true;
    bool removeLines = true;                     // drawing mode: drop long ruled lines before recognition
    bool rotatedText = true;                     // drawing mode: also read 90 / 270 degree text
    bool replaceHiddenText = true;               // remove hidden text of an earlier OCR before reading
    int dpi = 0;                                 // 0 = mode default
};

struct OcrWord {
    QString text;
    QPolygonF quad;    // page space: ul, ur, lr, ll (reading direction)
    float confidence = 0;
    int rotation = 0;  // 0, 90, 270
    // Stacked rows of one tag (instrument bubble: "PIT" over "002"). When set, text is the rows joined
    // by spaces, and the text layer writes them on one line so the tag reads as one phrase.
    QStringList rows;
    QVector<QPolygonF> rowQuads; // page space, ul, ur, lr, ll, one per row
};

// How well one page was read, or is expected to be read (OcrEngine::checkFile).
struct OcrPageResult {
    enum Status {
        Good,     // read well
        Check,    // read, but parts are doubtful or missing
        Poor,     // mostly unreadable, or nothing could be read
        Blank,    // nothing on the page
        Skipped   // not read: it already has text
    };
    int page = 0;                // 0-based
    Status status = Good;
    int confidence = -1;         // 0-100, average over the letters read; -1 = nothing to rate
    int words = 0;               // words read (check: words in the sample)
    int unread = 0;              // lines that look like lettering but could not be read
    int scanDpi = 0;             // resolution of the scanned picture; 0 = not a scan
    QStringList reasons;         // plain English: what is wrong and what to do
    QVector<QPolygonF> areas;    // page space: unread or doubtful places
    QString file;                // set for a batch run
    bool needsAttention() const { return status == Check || status == Poor; }
};

struct OcrReport {
    QVector<OcrPageResult> pages;   // one per page asked for, in page order
    bool checkOnly = false;         // from checkFile: nothing was written
    int pagesTotal = 0;
    int pagesDone = 0;
    int pagesSkipped = 0;
    int wordsWritten = 0;
    int hiddenRemoved = 0;   // characters of earlier hidden OCR text removed
    bool cancelled = false;
    QString error;
    QString output;
};

// Letters of an instrument tag (PIT, PSV, ZSO ...).
bool isInstrumentCode(const QString &letters);

class OcrEngine {
public:
    using Progress = std::function<void(int pageIndex, int pageCount, int percent, const QString &msg)>;

    // Recognise one page of an open document (thread-safe; OCR runs one page at a time per process).
    static QVector<OcrWord> recognizePage(fz_context *ctx, fz_document *doc, int page, const OcrOptions &o,
                                          const std::atomic<bool> *cancel, QString *error,
                                          const std::function<void(int)> &pct = {});

    // Add invisible text for the words to a PDF page.
    static bool writeTextLayer(fz_context *ctx, pdf_document *doc, int page, const QVector<OcrWord> &words,
                               const QString &tessdata, QString *error);

    // OCR a file and save the result to output (may equal input; written via a temporary file).
    static OcrReport ocrFile(const QString &input, const QString &output, const OcrOptions &o,
                             const std::atomic<bool> *cancel, const Progress &progress);

    // Look at the pages without writing anything: which ones would OCR fail on? Reads a sample of each page.
    static OcrReport checkFile(const QString &input, const OcrOptions &o, const std::atomic<bool> *cancel,
                               const Progress &progress);

    static QString defaultTessdata();
    static QStringList availableLanguages(const QString &tessdata);
};

} // namespace era
