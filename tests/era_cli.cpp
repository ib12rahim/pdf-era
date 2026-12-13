// PDF ERA command-line test tool: exercises the same core code as the GUI for automated checks.
#include "core/MuCore.h"
#include "core/PdfDocument.h"
#include "core/TextIndex.h"
#include "core/OcrEngine.h"
#include "core/CrashHandler.h"

#include <QGuiApplication>
#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QTextStream>
#include <cstdio>

using namespace era;

static QTextStream out(stdout);

static int usage()
{
    out << "era-cli info <pdf>\n"
           "era-cli render <pdf> <page1> <zoom> <out.png> [rotation]\n"
           "era-cli search <pdf|folder> <query> [--regex] [--case] [--whole] [--no-comments] [--bookmarks]\n"
           "era-cli ocr <in.pdf> <out.pdf> [--lang eng+ara] [--mode fast|high|drawing] [--pages 1,2,5-7] [--tessdata dir] [--no-skip]\n"
           "era-cli hastext <pdf>\n";
    out.flush();
    return 2;
}

static QVector<int> parsePages(const QString &s)
{
    QVector<int> pages;
    for (const QString &part : s.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList r = part.split(QLatin1Char('-'));
        if (r.size() == 2)
            for (int i = r[0].toInt(); i <= r[1].toInt(); ++i)
                pages << i - 1;
        else
            pages << part.toInt() - 1;
    }
    return pages;
}

int main(int argc, char **argv)
{
    installCrashHandler(QString());
    if (qEnvironmentVariableIsSet("ERA_TRACE"))
        fprintf(stderr, "trace: start\n");
    QCoreApplication app(argc, argv);
    if (qEnvironmentVariableIsSet("ERA_TRACE"))
        fprintf(stderr, "trace: QGuiApplication ok\n");
    QStringList a = app.arguments();
    if (a.size() < 3)
        return usage();
    initMuPdf();
    if (qEnvironmentVariableIsSet("ERA_TRACE"))
        fprintf(stderr, "trace: MuPDF ok\n");
    const QString cmd = a[1];
    QElapsedTimer t;
    t.start();

    if (cmd == QLatin1String("info")) {
        QString err;
        DocPtr d = PdfDocument::open(a[2], &err);
        if (!d) {
            out << "ERROR " << err << "\n";
            return 1;
        }
        out << "open_ms " << t.elapsed() << "\npages " << d->pageCount() << "\n";
        out << "bookmarks_top " << d->outline().size() << "\n";
        const auto layers = d->layers();
        out << "layers_ui " << layers.size() << "\n";
        out << "attachments " << d->attachments().size() << "\n";
        for (const QString &m : d->metadata())
            out << "meta " << m << "\n";
        QMap<QString, int> sizes;
        for (int i = 0; i < d->pageCount(); ++i) {
            const QSizeF s = d->pageSize(i);
            sizes[QStringLiteral("%1x%2").arg(qRound(s.width())).arg(qRound(s.height()))]++;
        }
        for (auto it = sizes.begin(); it != sizes.end(); ++it)
            out << "size " << it.key() << " " << it.value() << "\n";
        return 0;
    }
    if (cmd == QLatin1String("render") && a.size() >= 6) {
        QString err;
        DocPtr d = PdfDocument::open(a[2], &err);
        if (!d) {
            out << "ERROR " << err << "\n";
            return 1;
        }
        const int page = a[3].toInt() - 1;
        const double zoom = a[4].toDouble();
        const int rot = a.size() > 6 ? a[6].toInt() : 0;
        const qint64 t0 = t.elapsed();
        DisplayListPtr dl = d->displayList(tctx(), page);
        const qint64 t1 = t.elapsed();
        const double scale = zoom * 96.0 / 72.0;
        QSizeF s = d->pageSize(page);
        if (rot % 180)
            s.transpose();
        QRect area(0, 0, qCeil(s.width() * scale), qCeil(s.height() * scale));
        if (area.width() > 8000 || area.height() > 8000) // render a centre crop when huge
            area = QRect(area.center().x() - 2000, area.center().y() - 1500, 4000, 3000);
        QImage img = PdfDocument::renderArea(tctx(), dl.get(), d->pageBounds(page), scale, rot, area);
        const qint64 t2 = t.elapsed();
        img.save(a[5]);
        out << "displaylist_ms " << (t1 - t0) << "\nrender_ms " << (t2 - t1) << "\nsize " << img.width() << "x"
            << img.height() << "\n";
        return img.isNull() ? 1 : 0;
    }
    if (cmd == QLatin1String("search") && a.size() >= 4) {
        SearchOptions o;
        o.text = a[3];
        o.regex = a.contains(QStringLiteral("--regex"));
        o.caseSensitive = a.contains(QStringLiteral("--case"));
        o.wholeWords = a.contains(QStringLiteral("--whole"));
        o.comments = !a.contains(QStringLiteral("--no-comments"));
        o.bookmarks = a.contains(QStringLiteral("--bookmarks"));
        Matcher m(o);
        if (!m.isValid()) {
            out << "ERROR bad query " << m.errorString() << "\n";
            return 1;
        }
        QStringList files;
        if (QFileInfo(a[2]).isDir()) {
            QDirIterator it(a[2], { QStringLiteral("*.pdf"), QStringLiteral("*.PDF") }, QDir::Files,
                            QDirIterator::Subdirectories);
            while (it.hasNext())
                files << it.next();
        } else {
            files << a[2];
        }
        int total = 0;
        for (const QString &f : files) {
            const qint64 t0 = t.elapsed();
            IndexedFilePtr idx = TextIndex::get(f);
            const qint64 t1 = t.elapsed();
            if (!idx->ok) {
                out << "FILE " << f << " ERROR " << idx->error << "\n";
                continue;
            }
            const QVector<SearchHit> hits = searchIndexed(*idx, m);
            total += hits.size();
            out << "FILE " << QFileInfo(f).fileName() << " hits " << hits.size() << " index_ms " << (t1 - t0)
                << "\n";
            int shown = 0;
            for (const SearchHit &h : hits) {
                if (shown++ >= 12)
                    break;
                const char *src = h.source == SearchHit::PageText ? "text" : h.source == SearchHit::Comment ? "comment"
                                : h.source == SearchHit::Tag ? "tag" : "bookmark";
                out << "  p" << (h.page + 1) << " [" << src << "] " << h.context.mid(h.ctxStart, h.ctxLength)
                    << " | " << h.context.simplified().left(90) << "\n";
            }
        }
        out << "TOTAL " << total << " elapsed_ms " << t.elapsed() << "\n";
        return 0;
    }
    if (cmd == QLatin1String("hastext")) {
        QString err;
        DocPtr d = PdfDocument::open(a[2], &err);
        if (!d)
            return 1;
        int with = 0;
        for (int i = 0; i < d->pageCount(); ++i)
            with += d->pageHasText(tctx(), i) ? 1 : 0;
        out << "pages_with_text " << with << " of " << d->pageCount() << "\n";
        return 0;
    }
    if (cmd == QLatin1String("ocr") && a.size() >= 4) {
        OcrOptions o;
        for (int i = 4; i < a.size(); ++i) {
            if (a[i] == QLatin1String("--lang") && i + 1 < a.size())
                o.languages = a[++i];
            else if (a[i] == QLatin1String("--mode") && i + 1 < a.size()) {
                const QString m = a[++i];
                o.mode = m == QLatin1String("fast") ? OcrOptions::Fast : m == QLatin1String("high") ? OcrOptions::High : OcrOptions::Drawing;
            } else if (a[i] == QLatin1String("--pages") && i + 1 < a.size())
                o.pages = parsePages(a[++i]);
            else if (a[i] == QLatin1String("--tessdata") && i + 1 < a.size())
                o.tessdata = a[++i];
            else if (a[i] == QLatin1String("--no-skip"))
                o.skipPagesWithText = false;
            else if (a[i] == QLatin1String("--dpi") && i + 1 < a.size())
                o.dpi = a[++i].toInt();
        }
        std::atomic<bool> cancel { false };
        OcrReport r = OcrEngine::ocrFile(a[2], a[3], o, &cancel, [&](int i, int n, int pc, const QString &msg) {
            if (!msg.isEmpty() || pc == 100) {
                out << "progress " << i << "/" << n << " " << pc << "% " << msg << "\n";
                out.flush();
            }
        });
        out << "pages_done " << r.pagesDone << "\npages_skipped " << r.pagesSkipped << "\nwords " << r.wordsWritten
            << "\nerror " << r.error << "\noutput " << r.output << "\nelapsed_ms " << t.elapsed() << "\n";
        return r.error.isEmpty() ? 0 : 1;
    }
    return usage();
}
