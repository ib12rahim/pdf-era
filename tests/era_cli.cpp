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

    // annots <file> [page]: list visible comments.
    if (cmd == QLatin1String("annots")) {
        QString err;
        DocPtr d = PdfDocument::open(a[2], &err);
        if (!d) {
            printf("ERROR %s\n", qPrintable(err));
            return 2;
        }
        const int from = a.size() > 3 ? a[3].toInt() - 1 : 0;
        const int to = a.size() > 3 ? from : d->pageCount() - 1;
        int total = 0;
        for (int p = from; p <= to; ++p)
            for (const AnnotInfo &x : d->annotations(p)) {
                ++total;
                printf("p%d obj%d %s [%s] rect %.1f,%.1f,%.1f,%.1f pts %d color %s op %.2f w %.1f author '%s' text '%s'%s%s\n",
                       p + 1, x.obj, qPrintable(x.subtype), qPrintable(annotKindName(x.kind)), x.rect.left(), x.rect.top(),
                       x.rect.right(), x.rect.bottom(), int(x.points.size()), qPrintable(x.style.color.name()), x.style.opacity,
                       x.style.width, qPrintable(x.author), qPrintable(x.contents.left(40)),
                       x.groupChild ? qPrintable(QStringLiteral(" group->%1").arg(x.inReplyTo)) : "",
                       x.reply ? " reply" : "");
            }
        printf("TOTAL %d\n", total);
        return 0;
    }

    // annot-selftest <in> <out>: create every comment kind on page 1, edit, undo/redo, group, save, reopen.
    if (cmd == QLatin1String("annot-selftest") && a.size() >= 4) {
        QFile::remove(a[3]);
        QFile::copy(a[2], a[3]);
        QFile(a[3]).setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        QString err;
        DocPtr d = PdfDocument::open(a[3], &err);
        if (!d) {
            printf("ERROR %s\n", qPrintable(err));
            return 2;
        }
        d->setAuthor(QStringLiteral("PDF ERA test"));
        int fails = 0;
        auto check = [&](bool ok, const char *what) {
            printf("%s %s\n", ok ? "PASS" : "FAIL", what);
            if (!ok)
                ++fails;
        };
        const int before = d->annotations(0).size();
        QVector<int> made;
        auto add = [&](AnnotKind k, QRectF r, QVector<QPointF> pts = {}, QVector<QPolygonF> quads = {}) {
            AnnotInfo i;
            i.page = 0;
            i.kind = k;
            i.rect = r;
            i.points = pts;
            i.quads = quads;
            i.style.color = QColor(0, 102, 255);
            i.style.opacity = 0.72;
            i.style.width = 5;
            if (k == AnnotKind::Pencil)
                i.ink = { { QPointF(100, 700), QPointF(120, 720), QPointF(150, 705) } };
            if (k == AnnotKind::TextBox || k == AnnotKind::Typewriter || k == AnnotKind::Callout) {
                i.contents = QStringLiteral("Hold point: hydrotest witness");
                i.style.color = QColor(255, 0, 0);
                i.style.width = 1;
                i.style.opacity = 1;
                i.style.fontSize = 12;
            }
            if (k == AnnotKind::Note)
                i.contents = QStringLiteral("Check this valve");
            const int o = d->createAnnot(i, &err);
            check(o > 0, qPrintable(QStringLiteral("create %1 %2").arg(annotKindName(k), err)));
            made << o;
            return o;
        };
        add(AnnotKind::Note, QRectF(50, 50, 20, 20));
        add(AnnotKind::Line, QRectF(), { QPointF(100, 100), QPointF(300, 100) });
        const int arrow = add(AnnotKind::Arrow, QRectF(), { QPointF(100, 130), QPointF(300, 160) });
        d->setAnnotStyle(0, { arrow }, [] { AnnotStyle s; s.endEnd = 5; return s; }(), StyleEnds);
        const int poly = add(AnnotKind::Polyline, QRectF(), { QPointF(100, 200), QPointF(200, 200), QPointF(200, 300), QPointF(350, 300) });
        add(AnnotKind::Polygon, QRectF(), { QPointF(400, 200), QPointF(500, 200), QPointF(450, 280) });
        add(AnnotKind::Cloud, QRectF(), { QPointF(550, 200), QPointF(700, 200), QPointF(700, 300), QPointF(550, 300) });
        const int sq = add(AnnotKind::Rectangle, QRectF(100, 400, 150, 80));
        add(AnnotKind::Oval, QRectF(300, 400, 150, 80));
        add(AnnotKind::Pencil, QRectF());
        add(AnnotKind::TextBox, QRectF(500, 400, 200, 50));
        add(AnnotKind::Typewriter, QRectF(500, 480, 200, 30));
        add(AnnotKind::Callout, QRectF(500, 560, 200, 50), { QPointF(420, 640), QPointF(470, 585), QPointF(500, 585) });
        add(AnnotKind::Highlight, QRectF(), {}, { QPolygonF({ QPointF(100, 800), QPointF(300, 800), QPointF(300, 815), QPointF(100, 815) }) });
        add(AnnotKind::StrikeOut, QRectF(), {}, { QPolygonF({ QPointF(100, 830), QPointF(300, 830), QPointF(300, 845), QPointF(100, 845) }) });
        add(AnnotKind::AreaHighlight, QRectF(400, 700, 200, 80));
        add(AnnotKind::Stamp, QRectF(700, 50, 150, 50));
        const auto list = d->annotations(0);
        check(list.size() == before + made.size(), "all comments listed");
        // Move a polyline and check its vertices moved.
        d->translateAnnots(0, { poly }, QPointF(10, 20));
        QPointF v0;
        for (const auto &x : d->annotations(0))
            if (x.obj == poly && !x.points.isEmpty())
                v0 = x.points[0];
        check(qAbs(v0.x() - 110) < 0.01 && qAbs(v0.y() - 220) < 0.01, "move polyline");
        check(d->undo(), "undo");
        for (const auto &x : d->annotations(0))
            if (x.obj == poly && !x.points.isEmpty())
                v0 = x.points[0];
        check(qAbs(v0.x() - 100) < 0.01 && qAbs(v0.y() - 200) < 0.01, "undo restores position");
        check(d->redo(), "redo");
        // Style change on the rectangle.
        AnnotStyle st;
        st.color = QColor(255, 0, 0);
        st.opacity = 0.5;
        st.width = 3;
        st.dash = 1;
        d->setAnnotStyle(0, { sq }, st, StyleColor | StyleOpacity | StyleWidth | StyleDash);
        for (const auto &x : d->annotations(0))
            if (x.obj == sq)
                check(x.style.color == QColor(255, 0, 0) && qAbs(x.style.opacity - 0.5) < 0.01 && qAbs(x.style.width - 3) < 0.01
                          && x.style.dash == 1,
                      "style change");
        check(d->groupAnnots(0, { sq, poly }, true), "group");
        const int dupCount = d->duplicateAnnots(0, { sq }, QPointF(0, 120)).size();
        check(dupCount == 1, "duplicate");
        const int rep = d->addReply(0, sq, QStringLiteral("Agreed"));
        check(rep > 0 && d->replies(0, sq).size() == 1, "reply");
        check(d->isModified(), "modified flag");
        QElapsedTimer st2;
        st2.start();
        const qint64 sizeBefore = QFileInfo(a[3]).size();
        check(d->save(QString(), true, &err), qPrintable(QStringLiteral("incremental save %1").arg(err)));
        printf("save_ms %lld grew_bytes %lld\n", st2.elapsed(), QFileInfo(a[3]).size() - sizeBefore);
        check(!d->isModified(), "clean after save");
        // Reopen from disk and compare.
        DocPtr d2 = PdfDocument::open(a[3], &err);
        const auto again = d2 ? d2->annotations(0) : QVector<AnnotInfo>();
        check(again.size() == before + made.size() + 1, "reopened count");
        bool grouped = false;
        for (const auto &x : again)
            if (x.obj == poly)
                grouped = x.groupChild && x.inReplyTo == sq;
        check(grouped, "group survives save");
        // Delete after save (document was reopened) and save again.
        check(d->deleteAnnots(0, { sq }), "delete");
        check(d->save(QString(), true, &err), "second incremental save");
        DocPtr d3 = PdfDocument::open(a[3], &err);
        bool gone = true;
        for (const auto &x : d3->annotations(0, true))
            if (x.obj == sq || x.obj == poly || x.obj == rep)
                gone = false;
        check(gone, "delete takes group members and replies");
        printf("FAILS %d\n", fails);
        return fails ? 1 : 0;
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
