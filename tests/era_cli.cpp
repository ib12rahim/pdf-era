// PDF ERA command-line test tool: exercises the same core code as the GUI for automated checks.
#include "core/MuCore.h"
#include "core/PdfDocument.h"
#include "core/TextIndex.h"
#include "core/OcrEngine.h"
#include "core/StrokeText.h"
#include "core/CrashHandler.h"

#include <QGuiApplication>
#include <QCoreApplication>
#include <QDirIterator>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImage>
#include <QTextStream>
#include <cstdio>
#include <cstdlib>
#include <thread>
#include <chrono>

using namespace era;

static QTextStream out(stdout);

static int usage()
{
    out << "era-cli info <pdf>\n"
           "era-cli render <pdf> <page1> <zoom> <out.png> [rotation]\n"
           "era-cli search <pdf|folder> <query> [--regex] [--case] [--whole] [--no-comments] [--bookmarks]\n"
           "era-cli ocr <in.pdf> <out.pdf> [--lang eng+ara] [--mode fast|high|drawing] [--pages 1,2,5-7] [--tessdata dir] [--no-skip] [--keep-hidden]\n"
           "era-cli strokes <pdf> [pages]\n"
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

    // Self-tests must fail, never hang the build.
    if (cmd.endsWith(QLatin1String("-selftest")))
        std::thread([] {
            std::this_thread::sleep_for(std::chrono::minutes(5));
            printf("FAIL watchdog: the self-test did not finish in 5 minutes\n");
            fflush(stdout);
            std::_Exit(3);
        }).detach();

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

    // pid-selftest <in> <out>: measurement, highlight sets and legend, limit flags, text and image stamps.
    if (cmd == QLatin1String("pid-selftest") && a.size() >= 4) {
        QFile::remove(a[3]);
        QFile::copy(a[2], a[3]);
        QFile(a[3]).setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        QString err;
        DocPtr d = PdfDocument::open(a[3], &err);
        if (!d)
            return 2;
        d->setAuthor(QStringLiteral("PDF ERA test"));
        int fails = 0;
        auto check = [&](bool ok, const QString &what) {
            printf("%s %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
            if (!ok)
                ++fails;
        };
        auto find = [&](int page, int obj) {
            for (const auto &x : d->annotations(page, true))
                if (x.obj == obj)
                    return x;
            return AnnotInfo();
        };
        auto countColour = [&](int page, QRectF r, auto pred) {
            DisplayListPtr dl = d->displayList(tctx(), page);
            const QRectF b = d->pageBounds(page);
            const QImage img = PdfDocument::renderArea(tctx(), dl.get(), b, 1.0, 0,
                                                       QRect(int(r.left() - b.left()), int(r.top() - b.top()), int(r.width()), int(r.height())));
            int n = 0;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    n += pred(img.pixelColor(x, y)) ? 1 : 0;
            return n;
        };
        auto red = [](QColor c) { return c.red() > 180 && c.green() < 90 && c.blue() < 90; };
        auto blue = [](QColor c) { return c.blue() > 180 && c.red() < 90; };
        auto green = [](QColor c) { return c.green() > 150 && c.red() < 80 && c.blue() < 80; };
        auto make = [&](AnnotKind k, QVector<QPointF> pts, QColor col = QColor(0, 0, 255)) {
            AnnotInfo i;
            i.page = 0;
            i.kind = k;
            i.points = pts;
            i.style.color = col;
            i.style.width = 1.5;
            i.measureScale = 0.01; // 1 pt = 10 mm
            i.measureUnit = QStringLiteral("m");
            if (k == AnnotKind::Distance)
                i.style.startEnd = i.style.endEnd = PDF_ANNOT_LE_OPEN_ARROW;
            return d->createAnnot(i, &err);
        };
        // 1. Measurement.
        const int dist = make(AnnotKind::Distance, { QPointF(100, 600), QPointF(400, 600) });
        AnnotInfo di = find(0, dist);
        check(di.kind == AnnotKind::Distance && di.contents == QLatin1String("3.00 m") && qAbs(di.measureScale - 0.01) < 1e-6,
              QStringLiteral("distance 300 pt at 1 pt = 10 mm reads 3.00 m ('%1')").arg(di.contents));
        di.points = { QPointF(100, 600), QPointF(100, 200) };
        d->setAnnotGeometry(di);
        check(find(0, dist).contents == QLatin1String("4.00 m"), QStringLiteral("value follows the geometry ('%1')").arg(find(0, dist).contents));
        const int per = make(AnnotKind::Perimeter, { QPointF(500, 600), QPointF(600, 600), QPointF(600, 700) });
        check(find(0, per).contents == QLatin1String("2.00 m") && find(0, per).kind == AnnotKind::Perimeter,
              QStringLiteral("perimeter reads 2.00 m ('%1')").arg(find(0, per).contents));
        const int area = make(AnnotKind::Area, { QPointF(700, 500), QPointF(800, 500), QPointF(800, 600), QPointF(700, 600) });
        check(find(0, area).contents == QString::fromUtf8("1.00 m²"), QStringLiteral("area reads 1.00 m2 ('%1')").arg(find(0, area).contents));
        check(d->setMeasureScale(0, { area }, 0.02, QStringLiteral("m")) && find(0, area).contents == QString::fromUtf8("4.00 m²"),
              QStringLiteral("recalibrated area reads 4.00 m2 ('%1')").arg(find(0, area).contents));
        check(countColour(0, QRectF(730, 535, 45, 30), [](QColor c) { return c.red() < 120 && c.green() < 120 && c.blue() > 100; }) > 10,
              QStringLiteral("area label drawn on the page"));

        // 2. Highlight sets and legend.
        AnnotInfo hl;
        hl.page = 0;
        hl.kind = AnnotKind::Polyline;
        hl.points = { QPointF(100, 300), QPointF(300, 300), QPointF(300, 380) };
        hl.style.color = QColor(230, 30, 30);
        hl.style.width = 6;
        hl.style.opacity = 0.5;
        hl.set = QStringLiteral("TP-21-001");
        const int h1 = d->createAnnot(hl, &err);
        hl.points = { QPointF(320, 300), QPointF(480, 300) };
        hl.style.color = QColor(30, 60, 230);
        hl.set = QStringLiteral("TP-21-002");
        const int h2 = d->createAnnot(hl, &err);
        check(find(0, h1).set == QLatin1String("TP-21-001") && find(0, h1).subject == QLatin1String("Polyline") ? true : find(0, h1).set == QLatin1String("TP-21-001"),
              QStringLiteral("set stored on the comment"));
        const QVector<LegendRow> rows = d->setsOnPage(0);
        check(rows.size() == 2 && rows[0].name == QLatin1String("TP-21-001") && rows[1].name == QLatin1String("TP-21-002"),
              QStringLiteral("sets on page: %1").arg(rows.size()));
        const QRectF lbox(850, 60, 220, 80);
        const int leg = d->createLegend(0, lbox, QStringLiteral("TEST PACKS"), rows, &err);
        const AnnotInfo li = find(0, leg);
        check(leg > 0 && li.icon == QLatin1String(kEraLegend), QStringLiteral("legend created %1").arg(err));
        check(countColour(0, lbox, red) > 20 && countColour(0, lbox, blue) > 20, QStringLiteral("legend shows both set colours"));
        AnnotInfo third;
        third.page = 0;
        third.kind = AnnotKind::Rectangle;
        third.rect = QRectF(100, 420, 80, 40);
        third.style.color = QColor(0, 0, 0);
        const int h3 = d->createAnnot(third, &err);
        check(d->assignSet(0, { h3 }, QStringLiteral("SYS-30"), QColor(0, 160, 60)) && find(0, h3).set == QLatin1String("SYS-30")
                  && find(0, h3).style.color == QColor(0, 160, 60),
              QStringLiteral("assign an existing comment to a set"));
        check(d->updateLegend(0, leg, QStringLiteral("TEST PACKS"), d->setsOnPage(0)) && find(0, leg).rect.height() > lbox.height() + 10,
              QStringLiteral("legend grows with a third set (%1)").arg(find(0, leg).rect.height()));
        check(countColour(0, find(0, leg).rect, green) > 20, QStringLiteral("updated legend shows the new set"));

        // 3. System limit flag, text stamp and image stamp.
        auto stamp = [&](const char *icon, QRectF r, QString contents, QColor col, QString image = QString()) {
            AnnotInfo s;
            s.page = 0;
            s.kind = AnnotKind::Stamp;
            s.icon = QString::fromLatin1(icon);
            s.rect = r;
            s.contents = contents;
            s.style.color = col;
            s.stampImage = image;
            return d->createAnnot(s, &err);
        };
        const QRectF fr(500, 250, 60, 50);
        const int flag = stamp(kEraLimitFlag, fr, QStringLiteral("SL-1"), QColor(220, 20, 20));
        check(flag > 0 && countColour(0, fr, red) > 50, QStringLiteral("limit flag drawn %1").arg(err));
        const QRectF tr(850, 400, 200, 80);
        const int ts = stamp(kEraTextStamp, tr, QStringLiteral("TEST PACK APPROVED\nI. Fareed\n13/12/2026"), QColor(220, 20, 20));
        check(ts > 0 && qAbs(find(0, ts).rect.width() - 200) < 1 && countColour(0, tr, red) > 200, QStringLiteral("text stamp keeps its box and draws"));
        QImage gimg(60, 30, QImage::Format_ARGB32);
        gimg.fill(QColor(0, 200, 0));
        const QString gpath = QFileInfo(a[3]).absolutePath() + QStringLiteral("/era_sig.png");
        gimg.save(gpath);
        const QRectF ir(850, 520, 120, 60);
        const int is = stamp(kEraImageStamp, ir, QString(), QColor(), gpath);
        check(is > 0 && countColour(0, ir.adjusted(10, 10, -10, -10), green) > 1000, QStringLiteral("image stamp drawn %1").arg(err));
        d->translateAnnots(0, { ts }, QPointF(0, 100));
        check(countColour(0, tr.translated(0, 100), red) > 200, QStringLiteral("moved text stamp redrawn"));

        // 4. Rotated page: stamps stay upright and keep the drawn box.
        d->rotatePages({ 1 }, 90);
        AnnotInfo rs;
        rs.page = 1;
        rs.kind = AnnotKind::Stamp;
        rs.icon = QString::fromLatin1(kEraTextStamp);
        rs.rect = QRectF(100, 100, 240, 70);
        rs.contents = QStringLiteral("MC ACCEPTED");
        rs.style.color = QColor(20, 120, 20);
        const int rso = d->createAnnot(rs, &err);
        const AnnotInfo rsi = [&] { for (const auto &x : d->annotations(1)) if (x.obj == rso) return x; return AnnotInfo(); }();
        check(rsi.rect.width() > rsi.rect.height() && rsi.rotation == 90, QStringLiteral("text stamp on rotated page upright (%1 x %2)")
                                                                              .arg(rsi.rect.width()).arg(rsi.rect.height()));

        // 5. Save, check, reopen.
        check(d->save(QString(), true, &err), QStringLiteral("save %1").arg(err));
        DocPtr r = PdfDocument::open(a[3], &err);
        bool distOk = false, legOk = false;
        for (const auto &x : r->annotations(0)) {
            distOk = distOk || (x.kind == AnnotKind::Distance && x.contents == QLatin1String("4.00 m") && qAbs(x.measureValue - 4) < 0.01);
            legOk = legOk || x.icon == QLatin1String(kEraLegend);
        }
        check(distOk && legOk, QStringLiteral("measurements and legend survive save"));
        printf("FAILS %d\n", fails);
        return fails ? 1 : 0;
    }

    // edit-selftest <in> <out>: comment rotation, rotated stamps, XFDF, flatten, page and content editing.
    if (cmd == QLatin1String("edit-selftest") && a.size() >= 4) {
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
        auto check = [&](bool ok, const QString &what) {
            printf("%s %s\n", ok ? "PASS" : "FAIL", qPrintable(what));
            if (!ok)
                ++fails;
        };
        const QString tmp = QFileInfo(a[3]).absolutePath() + QLatin1Char('/');
        const int n0 = d->pageCount();
        auto find = [&](int page, int obj) {
            for (const auto &x : d->annotations(page, true))
                if (x.obj == obj)
                    return x;
            return AnnotInfo();
        };
        auto pixel = [&](int page, QPointF pt) {
            DisplayListPtr dl = d->displayList(tctx(), page);
            const QRectF b = d->pageBounds(page);
            const QImage img = PdfDocument::renderArea(tctx(), dl.get(), b, 1.0, 0,
                                                       QRect(int(pt.x() - b.left()) - 1, int(pt.y() - b.top()) - 1, 3, 3));
            return img.isNull() ? QColor() : img.pixelColor(1, 1);
        };
        auto isRed = [](QColor c) { return c.red() > 200 && c.green() < 80 && c.blue() < 80; };

        // 1. Text box rotation.
        AnnotInfo tb;
        tb.page = 0;
        tb.kind = AnnotKind::TextBox;
        tb.rect = QRectF(100, 100, 60, 200);
        tb.contents = QStringLiteral("Rotated note");
        tb.style.color = QColor(255, 0, 0);
        tb.style.width = 1;
        tb.style.fontSize = 12;
        const int tbo = d->createAnnot(tb, &err);
        check(d->setAnnotRotation(0, tbo, 90) && find(0, tbo).rotation == 90, QStringLiteral("text box rotation 90"));

        // 2. Stamp on a page rotated 90: appearance turned with the page.
        const QSizeF s0 = d->pageSize(0);
        check(d->rotatePages({ 0 }, 90) && qAbs(d->pageSize(0).width() - s0.height()) < 0.5, QStringLiteral("rotate page 90"));
        AnnotInfo stamp;
        stamp.page = 0;
        stamp.kind = AnnotKind::Stamp;
        stamp.rect = QRectF(150, 150, 220, 70);
        stamp.icon = QStringLiteral("Approved");
        stamp.style.color = QColor(220, 0, 0);
        stamp.style.opacity = 1;
        const int so = d->createAnnot(stamp, &err);
        const AnnotInfo sAfter = find(0, so);
        check(so > 0 && sAfter.rotation == 90, QStringLiteral("stamp on rotated page carries /Rotate 90"));
        // Upright: the stamp's display box keeps the drawn width > height.
        check(sAfter.rect.width() > sAfter.rect.height(), QStringLiteral("stamp box stays landscape on screen (%1 x %2)")
                                                              .arg(sAfter.rect.width()).arg(sAfter.rect.height()));
        check(d->rotatePages({ 0 }, -90), QStringLiteral("rotate page back"));

        // 3. XFDF export / import / no duplicates.
        const int countBefore = d->annotations(0).size();
        check(d->exportXfdf(tmp + QStringLiteral("era_test.xfdf"), &err), QStringLiteral("export XFDF %1").arg(err));
        const QString copy2 = tmp + QStringLiteral("era_xfdf_target.pdf");
        QFile::remove(copy2);
        QFile::copy(a[2], copy2);
        QFile(copy2).setPermissions(QFile::ReadOwner | QFile::WriteOwner);
        DocPtr t = PdfDocument::open(copy2, &err);
        const int tBefore = t->annotations(0).size();
        const int added = t->importXfdf(tmp + QStringLiteral("era_test.xfdf"), &err);
        check(added >= 2 && t->annotations(0).size() >= tBefore + 2, QStringLiteral("import XFDF added %1").arg(added));
        bool rotOk = false;
        for (const auto &x : t->annotations(0))
            if (x.kind == AnnotKind::TextBox && x.contents == QLatin1String("Rotated note"))
                rotOk = x.rotation == 90;
        check(rotOk, QStringLiteral("XFDF keeps text box text and rotation"));
        check(t->importXfdf(tmp + QStringLiteral("era_test.xfdf"), &err) == 0, QStringLiteral("second import adds nothing"));
        check(t->save(QString(), true, &err), QStringLiteral("save imported %1").arg(err));
        t.reset();

        // 4. Pages: insert blank, undo/redo, delete, insert from file, move, extract.
        check(d->insertBlankPages(1, 2, QSizeF(595, 842), &err) && d->pageCount() == n0 + 2, QStringLiteral("insert 2 blank pages"));
        check(d->undo() && d->pageCount() == n0, QStringLiteral("undo insert"));
        check(d->redo() && d->pageCount() == n0 + 2, QStringLiteral("redo insert"));
        check(d->deletePages({ 1, 2 }, &err) && d->pageCount() == n0, QStringLiteral("delete 2 pages"));
        check(!d->deletePages([&] { QVector<int> all; for (int i = 0; i < n0; ++i) all << i; return all; }(), &err),
              QStringLiteral("refuses to delete every page"));
        check(d->insertPagesFromFile(n0, a[2], &err) && d->pageCount() == 2 * n0, QStringLiteral("insert pages from file %1").arg(err));
        d->insertBlankPages(d->pageCount(), 1, QSizeF(300, 200), &err);
        const int last = d->pageCount() - 1;
        check(d->movePages({ last }, 0, &err) && qAbs(d->pageSize(0).width() - 300) < 0.5, QStringLiteral("move last page to front"));
        check(d->extractPages({ 0, 1 }, tmp + QStringLiteral("era_extract.pdf"), &err), QStringLiteral("extract %1").arg(err));
        DocPtr ex = PdfDocument::open(tmp + QStringLiteral("era_extract.pdf"), &err);
        check(ex && ex->pageCount() == 2, QStringLiteral("extracted file has 2 pages"));
        ex.reset();
        d->deletePages({ 0 }, &err);
        while (d->pageCount() > n0)
            d->deletePages({ d->pageCount() - 1 }, &err);
        check(d->pageCount() == n0, QStringLiteral("back to original page count"));

        // 5. Content: add text, edit it, white-out, image, crop.
        const int pg = 0;
        check(d->addTextToPage(pg, QPointF(60, 60), QStringLiteral("ERA TEXT TEST"), 14, QColor(0, 0, 0), false, &err),
              QStringLiteral("add text %1").arg(err));
        PageText pt = d->contentText(tctx(), pg);
        const int at = pt.text.indexOf(QStringLiteral("ERA TEXT TEST"));
        check(at >= 0, QStringLiteral("added text is page text"));
        QRectF line;
        if (at >= 0) {
            for (int i = at; i < at + 13; ++i)
                line |= pt.quads[i].boundingRect();
            check(qAbs(line.left() - 60) < 2 && qAbs(line.bottom() - 60) < 6, QStringLiteral("text placed at baseline (%1,%2)")
                                                                                   .arg(line.left()).arg(line.bottom()));
        }
        check(d->replaceText(pg, { line }, QStringLiteral("REPLACED"), 14, QColor(0, 0, 255), &err), QStringLiteral("edit text %1").arg(err));
        pt = d->contentText(tctx(), pg);
        check(!pt.text.contains(QStringLiteral("ERA TEXT TEST")) && pt.text.contains(QStringLiteral("REPLACED")),
              QStringLiteral("old text removed, new text present"));
        check(d->whiteoutArea(pg, line.adjusted(-2, -4, 80, 4), &err), QStringLiteral("delete content %1").arg(err));
        check(!d->contentText(tctx(), pg).text.contains(QStringLiteral("REPLACED")), QStringLiteral("white-out removed the text"));
        QImage red(40, 20, QImage::Format_RGB32);
        red.fill(QColor(255, 0, 0));
        red.save(tmp + QStringLiteral("era_red.png"));
        check(d->addImageToPage(pg, QRectF(300, 60, 80, 40), tmp + QStringLiteral("era_red.png"), &err), QStringLiteral("add image %1").arg(err));
        check(isRed(pixel(pg, QPointF(340, 80))), QStringLiteral("image drawn where placed"));

        // 6. Flatten: a filled rectangle comment becomes page content.
        AnnotInfo box;
        box.page = pg;
        box.kind = AnnotKind::Rectangle;
        box.rect = QRectF(450, 60, 60, 40);
        box.style.color = QColor(255, 0, 0);
        box.style.fill = QColor(255, 0, 0);
        box.style.opacity = 1;
        box.style.width = 1;
        d->createAnnot(box, &err);
        const int visibleBefore = d->annotations(pg).size();
        const int flat = d->flattenPages({ pg }, &err);
        check(flat >= 1 && d->annotations(pg).size() == 0, QStringLiteral("flatten removed %1 of %2 comments").arg(flat).arg(visibleBefore));
        check(isRed(pixel(pg, QPointF(480, 80))), QStringLiteral("flattened comment still drawn"));
        check(d->undo() && d->annotations(pg).size() == visibleBefore, QStringLiteral("undo flatten"));
        check(d->redo(), QStringLiteral("redo flatten"));

        // 7. Crop.
        const QRectF crop(20, 20, 400, 300);
        check(d->cropPages({ pg }, crop, &err) && qAbs(d->pageSize(pg).width() - 400) < 1 && qAbs(d->pageSize(pg).height() - 300) < 1,
              QStringLiteral("crop page to 400 x 300 (%1 x %2)").arg(d->pageSize(pg).width()).arg(d->pageSize(pg).height()));
        check(isRed(pixel(pg, QPointF(340 - 20, 80 - 20))), QStringLiteral("content keeps its place after crop"));

        // 8. Crash recovery copy: complete, and the document stays unsaved with its undo history.
        const QString jr = tmp + QStringLiteral("era_recovery.pdf");
        check(d->saveRecovery(jr, &err), QStringLiteral("write recovery copy %1").arg(err));
        {
            DocPtr rc = PdfDocument::open(jr, &err);
            check(rc && rc->pageCount() == n0 && qAbs(rc->pageSize(pg).width() - 400) < 1 && rc->annotations(pg).isEmpty()
                      && rc->contentText(tctx(), pg).text.isEmpty() == d->contentText(tctx(), pg).text.isEmpty(),
                  QStringLiteral("recovery copy holds the edits"));
        }
        check(d->isModified() && d->canUndo(), QStringLiteral("document still unsaved with undo history"));
        d->addTextToPage(pg, QPointF(60, 200), QStringLiteral("AFTER COPY"), 12, QColor(0, 0, 0), false, &err);
        // 9. Save and reopen.
        check(d->save(QString(), true, &err), QStringLiteral("incremental save %1").arg(err));
        DocPtr r = PdfDocument::open(a[3], &err);
        check(r && r->pageCount() == n0 && qAbs(r->pageSize(pg).width() - 400) < 1
                  && r->contentText(tctx(), pg).text.contains(QStringLiteral("AFTER COPY")),
              QStringLiteral("reopened document has the changes from before and after the recovery copy"));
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
    // Words read straight from the pen strokes of CAD lettering, one per line: page, box, angle, text.
    if (cmd == QLatin1String("strokes")) {
        fz_context *ctx = tctx();
        fz_document *doc = nullptr;
        const QByteArray path = fzPath(a[2]);
        const QVector<int> want = a.size() > 3 ? parsePages(a[3]) : QVector<int>();
        fz_try(ctx)
            doc = fz_open_document(ctx, path.constData());
        fz_catch(ctx)
        {
            out << "ERROR " << fz_caught_message(ctx) << "\n";
            return 1;
        }
        for (int i = 0; i < fz_count_pages(ctx, doc); ++i) {
            if (!want.isEmpty() && !want.contains(i))
                continue;
            fz_display_list *list = fz_new_display_list_from_page_number(ctx, doc, i);
            const qint64 t0 = t.elapsed();
            StrokeTextStats st;
            const QVector<StrokeWord> words = readStrokeText(ctx, list, isInstrumentCode, &st);
            fz_drop_display_list(ctx, list);
            out << "PAGE " << i + 1 << " words " << words.size() << " strokes " << st.strokes << " used " << st.used
                << " circles " << st.circles << " ms " << t.elapsed() - t0 << "\n";
            for (const StrokeWord &w : words) {
                const QRectF r = w.quad.boundingRect();
                out << i + 1 << "\t" << r.left() << "\t" << r.top() << "\t" << r.right() << "\t" << r.bottom() << "\t"
                    << qRound(w.angle) << "\t" << w.text << "\n";
            }
        }
        fz_drop_document(ctx, doc);
        return 0;
    }
    // One line per page: page, result, confidence, words, unread lines, scan dpi, reasons.
    auto printPages = [&](const OcrReport &r) {
        static const char *names[] = { "good", "check", "poor", "blank", "skipped" };
        for (const OcrPageResult &p : r.pages)
            out << "PAGE " << p.page + 1 << " " << names[p.status] << " confidence " << p.confidence << " words " << p.words
                << " unread " << p.unread << " dpi " << p.scanDpi << " areas " << p.areas.size() << " | "
                << p.reasons.join(QStringLiteral("; ")) << "\n";
    };
    // ocr-check <in> -: which pages would OCR fail on (nothing is written)
    if ((cmd == QLatin1String("ocr") || cmd == QLatin1String("ocr-check")) && a.size() >= 4) {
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
            else if (a[i] == QLatin1String("--keep-hidden"))
                o.replaceHiddenText = false;
            else if (a[i] == QLatin1String("--dpi") && i + 1 < a.size())
                o.dpi = a[++i].toInt();
        }
        std::atomic<bool> cancel { false };
        if (cmd == QLatin1String("ocr-check")) {
            const OcrReport r = OcrEngine::checkFile(a[2], o, &cancel, {});
            printPages(r);
            out << "pages_done " << r.pagesDone << "\nerror " << r.error << "\nelapsed_ms " << t.elapsed() << "\n";
            return r.error.isEmpty() ? 0 : 1;
        }
        OcrReport r = OcrEngine::ocrFile(a[2], a[3], o, &cancel, [&](int i, int n, int pc, const QString &msg) {
            if (!msg.isEmpty() || pc == 100) {
                out << "progress " << i << "/" << n << " " << pc << "% " << msg << "\n";
                out.flush();
            }
        });
        printPages(r);
        out << "pages_done " << r.pagesDone << "\npages_skipped " << r.pagesSkipped << "\nwords " << r.wordsWritten << "\nhidden_removed " << r.hiddenRemoved
            << "\nerror " << r.error << "\noutput " << r.output << "\nelapsed_ms " << t.elapsed() << "\n";
        return r.error.isEmpty() ? 0 : 1;
    }
    return usage();
}
