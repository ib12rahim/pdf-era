#include "OcrEngine.h"
#include "TextIndex.h"
#include "GlyphlessFont.h"
#include "StrokeText.h"

#include <tesseract/baseapi.h>

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtMath>
#include <QRegularExpression>
#include <QImage>
#include <QSet>
#include <QPainter>
#include <array>
#include <cmath>
#include <climits>
#include <mutex>
#include <vector>
#include <algorithm>
#include <memory>
#include <string>
#include <cstring>
#include <functional>

extern "C" {
// Exported by libmupdf (source/fitz/leptonica-wrap.c): route Leptonica allocations through MuPDF.
void fz_set_leptonica_mem(fz_context *ctx);
void fz_clear_leptonica_mem(fz_context *ctx);
}

namespace era {

namespace {

std::mutex g_ocrMutex;

struct TessSession {
    fz_context *ctx = nullptr;
    tesseract::TessBaseAPI *api = nullptr;
    QString error;

    TessSession(fz_context *c, const OcrOptions &o)
        : ctx(c)
    {
        fz_try(ctx)
            fz_set_leptonica_mem(ctx);
        fz_catch(ctx)
        {
            error = QStringLiteral("OCR engine is busy");
            ctx = nullptr;
            return;
        }
        api = new tesseract::TessBaseAPI();
        const QByteArray data = QDir::toNativeSeparators(o.tessdata).toUtf8();
        const QByteArray lang = o.languages.toUtf8();
        std::vector<std::string> keys, vals;
        if (o.mode == OcrOptions::Drawing) {
            // Tags and line numbers are not dictionary words.
            keys = { "load_system_dawg", "load_freq_dawg" };
            vals = { "0", "0" };
        }
        if (api->Init(data.constData(), lang.constData(), tesseract::OEM_LSTM_ONLY, nullptr, 0, &keys, &vals,
                      false) != 0) {
            error = QStringLiteral("Cannot load OCR language data '%1' from %2").arg(o.languages, o.tessdata);
            delete api;
            api = nullptr;
            return;
        }
#ifndef _WIN32
        api->SetVariable("debug_file", "/dev/null");
#endif
        api->SetPageSegMode(o.mode == OcrOptions::Drawing ? tesseract::PSM_SPARSE_TEXT : tesseract::PSM_AUTO);
    }
    ~TessSession()
    {
        if (api) {
            api->End();
            delete api;
        }
        if (ctx)
            fz_clear_leptonica_mem(ctx);
    }
    bool ok() const { return api != nullptr; }
};

int modeDpi(const OcrOptions &o)
{
    if (o.dpi > 0)
        return o.dpi;
    switch (o.mode) {
    case OcrOptions::Fast: return 300;
    case OcrOptions::High: return 400;
    case OcrOptions::Drawing: return 400;
    }
    return 300;
}

// Remove long horizontal / vertical dark runs (pipe lines, borders) that confuse recognition.
void removeLongLines(std::vector<uint8_t> &img, int w, int h, int minRun)
{
    std::vector<uint8_t> mask(size_t(w) * h, 0);
    const uint8_t dark = 140;
    for (int y = 0; y < h; ++y) {
        const uint8_t *row = img.data() + size_t(y) * w;
        int start = -1;
        for (int x = 0; x <= w; ++x) {
            const bool d = x < w && row[x] < dark;
            if (d && start < 0)
                start = x;
            if (!d && start >= 0) {
                if (x - start >= minRun)
                    std::memset(mask.data() + size_t(y) * w + start, 1, size_t(x - start));
                start = -1;
            }
        }
    }
    for (int x = 0; x < w; ++x) {
        int start = -1;
        for (int y = 0; y <= h; ++y) {
            const bool d = y < h && img[size_t(y) * w + x] < dark;
            if (d && start < 0)
                start = y;
            if (!d && start >= 0) {
                if (y - start >= minRun)
                    for (int k = start; k < y; ++k)
                        mask[size_t(k) * w + x] = 1;
                start = -1;
            }
        }
    }
    for (size_t i = 0; i < img.size(); ++i)
        if (mask[i])
            img[i] = 255;
}

std::vector<uint8_t> rotateBuffer(const std::vector<uint8_t> &src, int w, int h, int rot, int *ow, int *oh)
{
    std::vector<uint8_t> dst(src.size());
    if (rot == 90) { // clockwise: x' = h-1-y, y' = x
        *ow = h;
        *oh = w;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                dst[size_t(x) * h + (h - 1 - y)] = src[size_t(y) * w + x];
    } else { // 270 clockwise: x' = y, y' = w-1-x
        *ow = h;
        *oh = w;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < w; ++x)
                dst[size_t(w - 1 - x) * h + y] = src[size_t(y) * w + x];
    }
    return dst;
}

// Map a point in a rotated buffer back to the unrotated tile.
QPointF unrotate(QPointF p, int rot, int w, int h)
{
    if (rot == 90)
        return QPointF(p.y(), h - p.x());
    if (rot == 270)
        return QPointF(w - p.y(), p.x());
    return p;
}

int alnumCount(const QString &s)
{
    int n = 0;
    for (QChar c : s)
        if (c.isLetterOrNumber())
            ++n;
    return n;
}

// Tag grammar repair: in tags such as 2"-OD-200024 or 200-HV-0109 the code segment is letters and the
// number segments are digits, so swap the usual look-alikes (0/O, 1/I, 5/S, 8/B, 2/Z) where they sit.
QString fixTagCharacters(const QString &t)
{
    const QStringList seg = t.split(QLatin1Char('-'));
    if (seg.size() < 2 || seg.size() > 6)
        return t;
    auto digitsOf = [](const QString &x) {
        int d = 0;
        for (QChar c : x)
            d += c.isDigit() ? 1 : 0;
        return d;
    };
    auto lettersOf = [](const QString &x) {
        int l = 0;
        for (QChar c : x)
            l += c.isLetter() ? 1 : 0;
        return l;
    };
    auto toDigits = [](QString x) {
        for (QChar &c : x) {
            switch (c.unicode()) {
            case 'O': case 'o': case 'D': c = QLatin1Char('0'); break;
            case 'I': case 'l': case '|': c = QLatin1Char('1'); break;
            case 'S': c = QLatin1Char('5'); break;
            case 'B': c = QLatin1Char('8'); break;
            case 'Z': c = QLatin1Char('2'); break;
            default: break;
            }
        }
        return x;
    };
    auto toLetters = [](QString x) {
        for (QChar &c : x) {
            switch (c.unicode()) {
            case '0': c = QLatin1Char('O'); break;
            case '1': c = QLatin1Char('I'); break;
            case '5': c = QLatin1Char('S'); break;
            case '8': c = QLatin1Char('B'); break;
            case '2': c = QLatin1Char('Z'); break;
            default: break;
            }
        }
        return x;
    };
    QStringList out = seg;
    // Pattern A: <number>[" ] - <CODE> - <number...>   (line numbers and instrument / valve tags)
    const bool firstNumeric = digitsOf(seg[0]) >= 1 && digitsOf(seg[0]) >= lettersOf(seg[0]);
    if (seg.size() >= 3 && firstNumeric && seg[1].size() <= 4 && lettersOf(seg[1]) >= 1 && digitsOf(seg[2]) >= 2) {
        out[0] = toDigits(seg[0]);
        out[1] = toLetters(seg[1]);
        if (lettersOf(seg[2]) <= 1)
            out[2] = toDigits(seg[2]);
    }
    // Pattern B: <CODE> - <number> (size prefix lost), e.g. 0D-200001
    else if (seg.size() == 2 && seg[0].size() <= 3 && lettersOf(seg[0]) >= 1 && digitsOf(seg[1]) >= 4
             && lettersOf(seg[1]) <= 1) {
        out[0] = toLetters(seg[0]);
        out[1] = toDigits(seg[1]);
    }
    return out.join(QLatin1Char('-'));
}

// Clean up typical misreads on CAD (SHX) lettering.
QString normalizeOcrText(QString t)
{
    t = t.trimmed();
    static const QRegularExpression dashes(QStringLiteral("[\\x{2010}-\\x{2015}\\x{2212}\\-]{1,3}"));
    t.replace(dashes, QStringLiteral("-"));
    // inch mark misread as degree / quotes after a size number: 2°-P-... -> 2"-P-...
    static const QRegularExpression inch(QStringLiteral("^(\\d{1,2}(?:/\\d{1,2})?)[\\x{00B0}\\x{00BA}\\x{201C}\\x{201D}\\x{2019}\\\"]+-"));
    t.replace(inch, QStringLiteral("\\1\"-"));
    static const QRegularExpression inchEnd(QStringLiteral("^(\\d{1,2}(?:/\\d{1,2})?)[\\x{00B0}\\x{00BA}\\x{201C}\\x{201D}\\x{2019}]+$"));
    t.replace(inchEnd, QStringLiteral("\\1\""));
    return fixTagCharacters(t);
}

// Tag-like tokens (line numbers, instrument and valve tags) get a lower confidence bar.
bool looksLikeTag(const QString &t)
{
    static const QRegularExpression re(QStringLiteral("^[\\w\"/]{1,8}(-[\\w\"/]{1,8}){1,5}$"));
    bool digit = false, letter = false;
    for (QChar c : t) {
        digit |= c.isDigit();
        letter |= c.isLetter();
    }
    return digit && t.size() >= 4 && (re.match(t).hasMatch() || (letter && digit));
}

struct Box {
    int x0, y0, x1, y1; // inclusive-exclusive
    int area = 0;       // dark pixels
    int w() const { return x1 - x0; }
    int h() const { return y1 - y0; }
};

// Connected components of dark pixels (run-based union-find, 8-connected).
std::vector<Box> components(const std::vector<uint8_t> &img, int w, int h, uint8_t threshold)
{
    struct Run { int y, x0, x1, parent; };
    std::vector<Run> runs;
    runs.reserve(size_t(h) * 8);
    std::vector<int> rowStart(static_cast<size_t>(h) + 1, 0);
    for (int y = 0; y < h; ++y) {
        rowStart[y] = int(runs.size());
        const uint8_t *row = img.data() + size_t(y) * w;
        int x = 0;
        while (x < w) {
            while (x < w && row[x] >= threshold)
                ++x;
            if (x >= w)
                break;
            const int s0 = x;
            while (x < w && row[x] < threshold)
                ++x;
            runs.push_back({ y, s0, x, int(runs.size()) });
        }
    }
    rowStart[h] = int(runs.size());
    auto find = [&](int i) {
        while (runs[i].parent != i) {
            runs[i].parent = runs[runs[i].parent].parent;
            i = runs[i].parent;
        }
        return i;
    };
    for (int y = 1; y < h; ++y) {
        int a = rowStart[y - 1];
        const int aEnd = rowStart[y];
        for (int b = rowStart[y]; b < rowStart[y + 1]; ++b) {
            while (a < aEnd && runs[a].x1 < runs[b].x0) // 8-connectivity: touching diagonally counts
                ++a;
            for (int k = a; k < aEnd && runs[k].x0 <= runs[b].x1; ++k) {
                const int ra = find(k), rb = find(b);
                if (ra != rb)
                    runs[rb].parent = ra;
            }
        }
    }
    std::vector<int> idx(runs.size(), -1);
    std::vector<Box> boxes;
    for (size_t i = 0; i < runs.size(); ++i) {
        const int r = find(int(i));
        if (idx[r] < 0) {
            idx[r] = int(boxes.size());
            boxes.push_back({ runs[i].x0, runs[i].y, runs[i].x1, runs[i].y + 1, 0 });
        }
        Box &b = boxes[size_t(idx[r])];
        b.area += runs[i].x1 - runs[i].x0;
        b.x0 = qMin(b.x0, runs[i].x0);
        b.x1 = qMax(b.x1, runs[i].x1);
        b.y0 = qMin(b.y0, runs[i].y);
        b.y1 = qMax(b.y1, runs[i].y + 1);
    }
    return boxes;
}

bool isSolidShape(const std::vector<uint8_t> &img, int w, const Box &b)
{
    const int bw = b.w(), bh = b.h();
    const int T = qMax(10, int(0.3 * qMin(bw, bh)));
    std::vector<uint16_t> hrun(size_t(bw) * bh, 0), vrun(size_t(bw) * bh, 0);
    auto dark = [&](int x, int y) { return img[size_t(b.y0 + y) * w + b.x0 + x] < 160; };
    for (int y = 0; y < bh; ++y) {
        int x = 0;
        while (x < bw) {
            if (!dark(x, y)) { ++x; continue; }
            int e = x;
            while (e < bw && dark(e, y))
                ++e;
            for (int k = x; k < e; ++k)
                hrun[size_t(y) * bw + k] = uint16_t(e - x);
            x = e;
        }
    }
    for (int x = 0; x < bw; ++x) {
        int y = 0;
        while (y < bh) {
            if (!dark(x, y)) { ++y; continue; }
            int e = y;
            while (e < bh && dark(x, e))
                ++e;
            for (int k = y; k < e; ++k)
                vrun[size_t(k) * bw + x] = uint16_t(e - y);
            y = e;
        }
    }
    int deep = 0, total = 0;
    for (size_t i = 0; i < hrun.size(); ++i) {
        if (!hrun[i])
            continue;
        ++total;
        if (hrun[i] >= T && vrun[i] >= T)
            ++deep;
    }
    return total > 0 && deep > 0.35 * total;
}

// Group glyph-sized components into horizontal and vertical (bottom-to-top) text lines.
void findTextLines(const std::vector<uint8_t> &img, int w, int h, int dpi, QVector<QRect> *hLines)
{
    std::vector<Box> all = components(img, w, h, 160);
    const int minH = qMax(8, int(dpi * 0.035));  // ~0.9 mm
    const int maxH = int(dpi * 0.32);            // ~8 mm
    std::vector<Box> glyphs;
    glyphs.reserve(all.size());
    for (const Box &b : all) {
        const int bw = b.w(), bh = b.h();
        const int big = qMax(bw, bh), small = qMin(bw, bh);
        if (big < minH || big > maxH)
            continue;
        if (small < 2)
            continue;
        // Filled symbols (valve bodies, arrow heads, solid triangles) have a solid interior; lettering is
        // made of thin strokes whose pixels are never deep inside both a long horizontal and vertical run.
        const double density = double(b.area) / (double(bw) * bh);
        if (density > 0.35 && small >= 10 && isSolidShape(img, w, b))
            continue;
        glyphs.push_back(b);
    }
    const int n = int(glyphs.size());
    // Union-find over glyphs for horizontal neighbours.
    auto groupBy = [&](bool horizontal) {
        std::vector<int> parent(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            parent[size_t(i)] = i;
        std::function<int(int)> find = [&](int i) {
            while (parent[size_t(i)] != i) {
                parent[size_t(i)] = parent[size_t(parent[size_t(i)])];
                i = parent[size_t(i)];
            }
            return i;
        };
        // Sort indices along the reading axis.
        std::vector<int> order(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            order[size_t(i)] = i;
        std::sort(order.begin(), order.end(), [&](int a, int b) {
            return horizontal ? glyphs[size_t(a)].x0 < glyphs[size_t(b)].x0 : glyphs[size_t(a)].y1 > glyphs[size_t(b)].y1;
        });
        for (int oi = 0; oi < n; ++oi) {
            const Box &a = glyphs[size_t(order[size_t(oi)])];
            const int ah = horizontal ? a.h() : a.w(); // text height along the cross axis
            for (int oj = oi + 1; oj < n; ++oj) {
                const Box &b = glyphs[size_t(order[size_t(oj)])];
                const int bh = horizontal ? b.h() : b.w();
                const int hmax = qMax(ah, bh);
                // gap along the reading axis
                const int gap = horizontal ? b.x0 - a.x1 : a.y0 - b.y1;
                const int start = horizontal ? b.x0 - a.x0 : a.y1 - b.y1;
                if (start > 3 * hmax + (horizontal ? a.w() : a.h()))
                    break;
                // Vertical text has tight letter spacing and uniform glyph width; stacked lines of
                // horizontal text (notes) have wider gaps and varying widths, so they do not chain.
                if (gap > int((horizontal ? 0.9 : 0.7) * hmax))
                    continue;
                if (horizontal ? qMax(ah, bh) > 2 * qMin(ah, bh) + 4 : qMax(ah, bh) > 1.35 * qMin(ah, bh) + 3)
                    continue;
                const int ov = horizontal ? qMin(a.y1, b.y1) - qMax(a.y0, b.y0) : qMin(a.x1, b.x1) - qMax(a.x0, b.x0);
                if (ov < 0.55 * qMin(ah, bh))
                    continue;
                const int ra = find(order[size_t(oi)]), rb = find(order[size_t(oj)]);
                if (ra != rb)
                    parent[size_t(rb)] = ra;
            }
        }
        std::vector<std::vector<int>> groups(static_cast<size_t>(n));
        for (int i = 0; i < n; ++i)
            groups[size_t(find(i))].push_back(i);
        return groups;
    };

    std::vector<char> usedH(static_cast<size_t>(n), 0);
    const auto hg = groupBy(true);
    // Second stage: merge neighbouring groups on the same baseline (joins size prefixes such as 2" to
    // the rest of a line number across a long dash).
    struct Line { QRect r; int glyphs; std::vector<int> members; };
    std::vector<Line> lines;
    for (const auto &g : hg) {
        if (g.empty())
            continue;
        Line l { QRect(), int(g.size()), g };
        for (int i : g) {
            const Box &b = glyphs[size_t(i)];
            l.r = l.r.united(QRect(b.x0, b.y0, b.w(), b.h()));
        }
        if (l.r.width() < l.r.height() && g.size() > 1)
            continue; // vertical stack
        lines.push_back(l);
    }
    std::sort(lines.begin(), lines.end(), [](const Line &a, const Line &b) { return a.r.left() < b.r.left(); });
    std::vector<int> lp(lines.size());
    for (size_t i = 0; i < lines.size(); ++i)
        lp[i] = int(i);
    std::function<int(int)> lfind = [&](int i) {
        while (lp[size_t(i)] != i) {
            lp[size_t(i)] = lp[size_t(lp[size_t(i)])];
            i = lp[size_t(i)];
        }
        return i;
    };
    for (size_t i = 0; i < lines.size(); ++i) {
        const QRect a = lines[i].r;
        for (size_t j = i + 1; j < lines.size(); ++j) {
            const QRect b = lines[j].r;
            const int hmax = qMax(a.height(), b.height());
            const int hmin = qMin(a.height(), b.height());
            if (b.left() - (a.right() + 1) > int(1.7 * hmax))
                break;
            const int gap = b.left() - (a.right() + 1);
            if (gap < -hmin || gap > int(1.7 * hmax))
                continue;
            if (hmax > 1.7 * hmin + 3)
                continue;
            const int ov = qMin(a.bottom(), b.bottom()) - qMax(a.top(), b.top());
            if (ov < 0.6 * hmin)
                continue;
            const int ra = lfind(int(i)), rb = lfind(int(j));
            if (ra != rb)
                lp[size_t(rb)] = ra;
        }
    }
    std::vector<Line> merged(lines.size());
    for (size_t i = 0; i < lines.size(); ++i) {
        Line &m = merged[size_t(lfind(int(i)))];
        m.r = m.r.united(lines[i].r);
        m.glyphs += lines[i].glyphs;
        m.members.insert(m.members.end(), lines[i].members.begin(), lines[i].members.end());
    }
    for (const Line &m : merged) {
        if (m.glyphs < 2)
            continue;
        for (int i : m.members)
            usedH[size_t(i)] = 1;
        hLines->push_back(m.r);
    }
}


constexpr double kPi = 3.14159265358979323846;

// ---- Instrument bubbles -------------------------------------------------------------------------
// Circles are found with a Hough transform on a ~100 dpi copy of the tile (dark pixels vote for the
// centres of circles through them), then each peak is checked at full resolution: a real bubble has a
// ring on at least 80% of its circumference and a mostly white inside. Text touching the ring, a split
// line or leader lines do not stop it. Returns the inside of each ring, in tile pixels.
QVector<QRect> findBubbles(const std::vector<uint8_t> &img, int w, int h, int dpi)
{
    QVector<QRect> out;
    const int f = qMax(1, qRound(dpi / 100.0));
    const int sw = w / f, sh = h / f;
    if (sw < 16 || sh < 16)
        return out;
    std::vector<uint8_t> small(size_t(sw) * sh);
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x) {
            uint8_t m = 255;
            for (int j = 0; j < f; ++j) {
                const uint8_t *row = img.data() + size_t(y * f + j) * w + size_t(x) * f;
                for (int i = 0; i < f; ++i)
                    m = qMin(m, row[i]);
            }
            small[size_t(y) * sw + x] = m;
        }
    const double pxPerMm = dpi / 25.4 / f;
    const int rMin = qMax(3, qRound(1.1 * pxPerMm)), rMax = qRound(8.0 * pxPerMm);
    // Edge direction from a lightly blurred copy: each edge pixel votes along its gradient, both ways.
    std::vector<float> bl(size_t(sw) * sh, 255.f);
    for (int y = 1; y < sh - 1; ++y)
        for (int x = 1; x < sw - 1; ++x) {
            float acc = 0;
            for (int j = -1; j <= 1; ++j)
                for (int i = -1; i <= 1; ++i)
                    acc += small[size_t(y + j) * sw + x + i] * ((i == 0 ? 2 : 1) * (j == 0 ? 2 : 1));
            bl[size_t(y) * sw + x] = acc / 16.f;
        }
    struct Edge { int x, y; float nx, ny; };
    std::vector<Edge> edges;
    for (int y = 2; y < sh - 2; ++y)
        for (int x = 2; x < sw - 2; ++x) {
            const auto B = [&](int i, int j) { return bl[size_t(y + j) * sw + x + i]; };
            const float gx = (B(1, -1) + 2 * B(1, 0) + B(1, 1)) - (B(-1, -1) + 2 * B(-1, 0) + B(-1, 1));
            const float gy = (B(-1, 1) + 2 * B(0, 1) + B(1, 1)) - (B(-1, -1) + 2 * B(0, -1) + B(1, -1));
            const float m = std::sqrt(gx * gx + gy * gy);
            if (m > 160.f)
                edges.push_back({ x, y, gx / m, gy / m });
        }
    if (edges.empty())
        return out;
    const auto fullDark = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && img[size_t(y) * w + x] < 160; };
    struct Found { double cx, cy, r, score; };
    const int na = 72;
    std::vector<double> cosT(na), sinT(na);
    for (int k = 0; k < na; ++k) {
        cosT[size_t(k)] = std::cos(2 * kPi * k / na);
        sinT[size_t(k)] = std::sin(2 * kPi * k / na);
    }
    // Ring hits, with one pixel of radial tolerance.
    const auto hits = [&](double ccx, double ccy, double R) {
        int hit = 0;
        for (int k = 0; k < na; ++k) {
            const double c = cosT[size_t(k)], sn = sinT[size_t(k)];
            if (fullDark(qRound(ccx + R * c), qRound(ccy + R * sn)) || fullDark(qRound(ccx + (R - 1) * c), qRound(ccy + (R - 1) * sn))
                || fullDark(qRound(ccx + (R + 1) * c), qRound(ccy + (R + 1) * sn)))
                ++hit;
        }
        return hit;
    };
    std::vector<Found> found;
    std::vector<uint8_t> acc(size_t(sw) * sh);
    for (int r = rMin; r <= rMax; ++r) {
        std::fill(acc.begin(), acc.end(), uint8_t(0));
        for (const Edge &e : edges)
            for (int sgn = -1; sgn <= 1; sgn += 2) {
                const int x = qRound(e.x + sgn * r * e.nx), y = qRound(e.y + sgn * r * e.ny);
                if (x < 1 || y < 1 || x >= sw - 1 || y >= sh - 1)
                    continue;
                uint8_t &a = acc[size_t(y) * sw + x];
                if (a < 255)
                    ++a;
            }
        // Votes summed over 3x3 (the centre is only known to a pixel at this scale).
        const int T = qMin(2000, int(0.6 * 2 * kPi * r));
        for (int y = 2; y < sh - 2; ++y)
            for (int x = 2; x < sw - 2; ++x) {
                if (!acc[size_t(y) * sw + x])
                    continue;
                int v = 0;
                for (int j = -1; j <= 1; ++j)
                    for (int i = -1; i <= 1; ++i)
                        v += acc[size_t(y + j) * sw + x + i];
                if (v < T)
                    continue;
                bool peak = true;
                for (int j = -1; j <= 1 && peak; ++j)
                    for (int i = -1; i <= 1; ++i) {
                        if (!i && !j)
                            continue;
                        int u = 0;
                        for (int jj = -1; jj <= 1; ++jj)
                            for (int ii = -1; ii <= 1; ++ii)
                                u += acc[size_t(qBound(0, y + j + jj, sh - 1)) * sw + qBound(0, x + i + ii, sw - 1)];
                        if (u > v || (u == v && (j < 0 || (j == 0 && i < 0)))) {
                            peak = false;
                            break;
                        }
                    }
                if (!peak)
                    continue;
                // Verify at full resolution, refining centre and radius (the ring may be only 1-2 px thick).
                double bestR = 0, bestHit = 0, bx = 0, by = 0;
                const double cx0 = (x + 0.5) * f, cy0 = (y + 0.5) * f;
                // Several centres fit a ring a few pixels thick equally well: take the mean of all best fits.
                double sx = 0, sy = 0, sr = 0;
                int ns = 0;
                for (int j = -f; j <= f; ++j)
                    for (int i = -f; i <= f; ++i)
                        for (double R = (r - 1.0) * f; R <= (r + 1.0) * f; R += 1.0) {
                            const int hit = hits(cx0 + i, cy0 + j, R);
                            if (hit > bestHit) {
                                bestHit = hit;
                                sx = sy = sr = 0;
                                ns = 0;
                            }
                            if (hit == bestHit) {
                                sx += cx0 + i;
                                sy += cy0 + j;
                                sr += R;
                                ++ns;
                            }
                        }
                if (ns) {
                    bx = sx / ns;
                    by = sy / ns;
                    bestR = sr / ns;
                }
#ifdef ERA_OCR_DEBUG_BUILD
                if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG2"))
                    qWarning("peak r=%d at %.0f,%.0f votes=%d/%d hit=%.2f", r, bx, by, v, T, bestHit / na);
#endif
                if (bestHit < 0.85 * na)
                    continue;
                // Ring contrast: dark on the ring, white just outside and just inside it.
                int contrast = 0, thick = 0, nt = 0;
                double inner = 0;
                for (int k = 0; k < na; ++k) {
                    const double c = cosT[size_t(k)], sn = sinT[size_t(k)];
                    double Rd = bestR;
                    if (!fullDark(qRound(bx + Rd * c), qRound(by + Rd * sn))) {
                        if (fullDark(qRound(bx + (Rd - 1) * c), qRound(by + (Rd - 1) * sn)))
                            Rd -= 1;
                        else if (fullDark(qRound(bx + (Rd + 1) * c), qRound(by + (Rd + 1) * sn)))
                            Rd += 1;
                        else
                            continue;
                    }
                    double ro = Rd, ri = Rd;
                    while (ro < 1.3 * bestR && fullDark(qRound(bx + ro * c), qRound(by + ro * sn)))
                        ro += 0.5;
                    while (ri > 0.6 * bestR && fullDark(qRound(bx + ri * c), qRound(by + ri * sn)))
                        ri -= 0.5;
                    if (ro - ri <= 0.15 * bestR + 2) {
                        ++contrast;
                        thick += int(ro - ri);
                        inner += ri;
                        ++nt;
                    }
                }
                if (contrast < 0.5 * na)
                    continue;
                const double rin = inner / nt;
                // Mostly white inside (rejects filled dots and dense hatching).
                int dk = 0, tot = 0;
                for (int j = -int(rin * 0.7); j <= int(rin * 0.7); j += 2)
                    for (int i = -int(rin * 0.7); i <= int(rin * 0.7); i += 2) {
                        ++tot;
                        dk += fullDark(qRound(bx + i), qRound(by + j)) ? 1 : 0;
                    }
                if (tot == 0 || dk > 0.4 * tot)
                    continue;
                found.push_back({ bx, by, rin, bestHit / na + double(contrast) / na });
            }
    }
    // One circle per centre: keep the best score among near-duplicates (nested circles stay apart).
    std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) { return a.score > b.score; });
    std::vector<Found> kept;
    for (const Found &c : found) {
        bool dup = false;
        for (const Found &k : kept)
            if (std::hypot(c.cx - k.cx, c.cy - k.cy) < 0.35 * k.r && std::abs(c.r - k.r) < 0.25 * k.r) {
                dup = true;
                break;
            }
        if (!dup)
            kept.push_back(c);
    }
    for (const Found &c : kept)
        out.push_back(QRect(qRound(c.cx + 0.5 - c.r), qRound(c.cy + 0.5 - c.r), qRound(2 * c.r), qRound(2 * c.r)));
    return out;
}

// Instrument bubble rows: number / letters / number. Fix look-alikes by the row's role.
QStringList fixBubbleRows(QStringList rows)
{
    auto toDigits = [](QString x) {
        for (QChar &c : x) {
            switch (c.unicode()) {
            case 'O': case 'D': case 'Q': case 'U': c = QLatin1Char('0'); break;
            case 'I': case 'L': case 'T': case '|': c = QLatin1Char('1'); break;
            case 'S': c = QLatin1Char('5'); break;
            case 'B': c = QLatin1Char('8'); break;
            case 'Z': c = QLatin1Char('2'); break;
            case 'G': c = QLatin1Char('6'); break;
            default: break;
            }
        }
        return x;
    };
    auto toLetters = [](QString x) {
        for (QChar &c : x) {
            switch (c.unicode()) {
            case '0': c = QLatin1Char('O'); break;
            case '1': case '|': c = QLatin1Char('I'); break;
            case '5': c = QLatin1Char('S'); break;
            case '8': c = QLatin1Char('B'); break;
            case '2': c = QLatin1Char('Z'); break;
            case '6': c = QLatin1Char('G'); break;
            default: break;
            }
        }
        return x;
    };
    // A loop number may end in a letter suffix (0014A): keep the last character if it is a letter.
    auto loopDigits = [&](const QString &x) {
        if (x.size() >= 3 && x.back().isLetter() && !QStringLiteral("OIDQSBZGLT").contains(x.back()))
            return toDigits(x.left(x.size() - 1)) + x.back();
        return toDigits(x);
    };
    if (rows.size() == 3) {
        rows[0] = toDigits(rows[0]);
        rows[1] = toLetters(rows[1]);
        rows[2] = loopDigits(rows[2]);
    } else if (rows.size() == 2) {
        rows[0] = toLetters(rows[0]);
        rows[1] = loopDigits(rows[1]);
    }
    return rows;
}

// Paint a (slightly enlarged) quad white.
void whiteOut(std::vector<uint8_t> &img, int w, int h, const QPolygonF &q, double pad)
{
    if (q.size() != 4)
        return;
    QPointF u = q[1] - q[0], v = q[3] - q[0];
    const double lu = std::hypot(u.x(), u.y()), lv = std::hypot(v.x(), v.y());
    if (lu < 1e-6 || lv < 1e-6)
        return;
    u /= lu;
    v /= lv;
    const QRectF b = q.boundingRect().adjusted(-pad - 1, -pad - 1, pad + 1, pad + 1);
    const int xa = qMax(0, qFloor(b.left())), xb = qMin(w - 1, qCeil(b.right()));
    const int ya = qMax(0, qFloor(b.top())), yb = qMin(h - 1, qCeil(b.bottom()));
    for (int y = ya; y <= yb; ++y)
        for (int x = xa; x <= xb; ++x) {
            const QPointF d = QPointF(x + 0.5, y + 0.5) - q[0];
            const double a = QPointF::dotProduct(d, u), c = QPointF::dotProduct(d, v);
            if (a >= -pad && a <= lu + pad && c >= -pad && c <= lv + pad)
                img[size_t(y) * w + x] = 255;
        }
}

double polyArea(const QRectF &r) { return qMax(0.0, r.width()) * qMax(0.0, r.height()); }

struct Candidate {
    bool bubble = false;
    int group = -1; // words of one bubble, written together
    OcrWord w;
    QRectF box;
    double score;
};

} // namespace

QString OcrEngine::defaultTessdata()
{
    const QString app = QCoreApplication::applicationDirPath();
    for (const QString &p : { app + QStringLiteral("/tessdata"), app + QStringLiteral("/../share/tessdata"),
                              QStringLiteral("/usr/share/tesseract-ocr/5/tessdata"),
                              QStringLiteral("/usr/share/tessdata") }) {
        if (QFileInfo::exists(p + QStringLiteral("/eng.traineddata")))
            return QDir::cleanPath(p);
    }
    return app + QStringLiteral("/tessdata");
}

QStringList OcrEngine::availableLanguages(const QString &tessdata)
{
    QStringList out;
    const QStringList files = QDir(tessdata).entryList({ QStringLiteral("*.traineddata") }, QDir::Files, QDir::Name);
    for (const QString &f : files) {
        const QString code = QFileInfo(f).completeBaseName();
        if (code != QLatin1String("osd") && code != QLatin1String("equ"))
            out << code;
    }
    return out;
}


// ---------------------------------------------------------------------------- bubble glyph reading

// A row of a bubble read glyph by glyph: Tesseract reads tight monoline CAD lettering as a word poorly
// (TIT -> LLL, TI -> T: the bare I stroke merges with its neighbours or vanishes), but it reads each
// letter well on its own. Rows and glyphs are found from the dark pixels of the masked bubble image.
struct GlyphRow {
    QRect box;
    QString text;
    double conf = 0;
    int glyphs = 0;
};

static bool isFunctionCode(const QString &t)
{
    // Common ISA 5.1 identifications on P&IDs (first letter = measured variable, then readout / function).
    static const QSet<QString> codes = [] {
        QSet<QString> s;
        const char *list[] = {
            "PI", "PT", "PIT", "PE", "PG", "PCV", "PSV", "PSE", "PSH", "PSL", "PSHH", "PSLL", "PDI", "PDIT", "PDT",
            "PDG", "PDS", "PIC", "PY", "PZT", "PZE", "PV", "PCE", "PK", "PR", "PRC", "PAH", "PAL",
            "TI", "TT", "TIT", "TE", "TW", "TG", "TCV", "TSH", "TSL", "TSHH", "TSLL", "TIC", "TY", "TZT", "TZE", "TV",
            "TR", "TAH", "TAL", "TDI", "TDT",
            "FI", "FT", "FIT", "FE", "FG", "FCV", "FQI", "FQIT", "FQ", "FY", "FO", "FIC", "FSL", "FSH", "FV", "FZT",
            "FR", "FAL", "FAH", "FX",
            "LI", "LT", "LIT", "LG", "LCV", "LSH", "LSL", "LSHH", "LSLL", "LIC", "LY", "LZT", "LE", "LV", "LAH", "LAL",
            "AI", "AT", "AIT", "AE", "AIC", "AY", "AV", "AAH", "AAL", "AR",
            "HV", "HS", "HC", "HY", "HIC", "HSS", "HCV", "HZ",
            "XV", "XY", "XS", "XI", "XL", "XA", "XZV",
            "SDV", "BDV", "ESDV", "MOV", "ROV", "RO", "SV", "SSV", "BV",
            "ZSO", "ZSC", "ZS", "ZT", "ZI", "ZIT", "ZE", "ZSH", "ZSL", "ZY", "ZV", "ZZ",
            "YI", "YS", "YL", "YC", "YY", "UV", "US", "UY", "UA", "UI", "KS", "KY", "KI", "JI", "JT", "JE",
            "EI", "ET", "EE", "II", "IT", "WI", "WT", "WIT", "WE", "VT", "VE", "VI", "VIT", "VSH", "VS", "VY",
            "GD", "GT", "GI", "GDT", "BE", "BS", "BI", "BG", "BSH", "BSL", "BX", "QI", "QT", "QE", "MI", "MT", "MV",
            "NI", "NT", "OI", "CI", "CT", "CE", "SI", "ST", "SE", "SIT", "SC", "SY", "DI", "DT", "RV", "RI", "RT",
        };
        for (const char *c : list)
            s.insert(QString::fromLatin1(c));
        return s;
    }();
    return codes.contains(t);
}

// Codes used on vendor P&IDs (Solar Turbines) besides the common ones, for tags stacked without a circle.
bool isInstrumentCode(const QString &t)
{
    static const QSet<QString> more = { QStringLiteral("SP"), QStringLiteral("TP"), QStringLiteral("ASV"), QStringLiteral("ASC"), QStringLiteral("HBV"),
                                        QStringLiteral("ZIO"), QStringLiteral("ZIC"), QStringLiteral("ZIP"), QStringLiteral("YIC"),
                                        QStringLiteral("HSA"), QStringLiteral("CSA"), QStringLiteral("CTA"), QStringLiteral("DTG"),
                                        QStringLiteral("LAHH"), QStringLiteral("LALL"), QStringLiteral("PAHH"), QStringLiteral("PALL"),
                                        QStringLiteral("TAHH"), QStringLiteral("TALL"), QStringLiteral("XFA") };
    return isFunctionCode(t) || more.contains(t);
}

static QVector<GlyphRow> readBubbleGlyphs(tesseract::TessBaseAPI *api, const std::vector<uint8_t> &img, int bw, int bh,
                                          int D, int dpi)
{
    QVector<GlyphRow> rows;
    const size_t N = size_t(bw) * bh;
    std::vector<uint8_t> ink(N);
    for (size_t i = 0; i < N; ++i)
        ink[i] = img[i] < 160 ? 1 : 0;
    // Stroke width: the median horizontal run of ink.
    std::vector<int> runs;
    for (int y = 0; y < bh; ++y)
        for (int x = 0; x < bw;) {
            if (!ink[size_t(y) * bw + x]) { ++x; continue; }
            int e = x;
            while (e < bw && ink[size_t(y) * bw + e])
                ++e;
            runs.push_back(e - x);
            x = e;
        }
    if (runs.empty())
        return rows;
    std::nth_element(runs.begin(), runs.begin() + runs.size() / 2, runs.end());
    const int sw = runs[runs.size() / 2];
    // Thin the strokes by about a third of their width: letters printed touching (CAD fonts are kerned
    // tight and plotted with wide pens) come apart, while each letter stays in one piece.
    const int er = qMax(1, qRound(sw * 0.3));
    std::vector<uint8_t> thin = ink, tmp(N);
    for (int it = 0; it < er; ++it) {
        for (int y = 0; y < bh; ++y)
            for (int x = 0; x < bw; ++x) {
                uint8_t v = thin[size_t(y) * bw + x];
                if (v)
                    for (int j = -1; j <= 1 && v; ++j)
                        for (int k = -1; k <= 1 && v; ++k) {
                            const int nx = x + k, ny = y + j;
                            if (nx < 0 || ny < 0 || nx >= bw || ny >= bh || !thin[size_t(ny) * bw + nx])
                                v = 0;
                        }
                tmp[size_t(y) * bw + x] = v;
            }
        thin.swap(tmp);
    }
    // Rows: bands of the horizontal projection of the original ink.
    QVector<QPair<int, int>> bands;
    for (int y = 0; y < bh;) {
        int cnt = 0;
        for (int x = 0; x < bw; ++x)
            cnt += ink[size_t(y) * bw + x];
        if (!cnt) { ++y; continue; }
        int e = y + 1;
        for (; e < bh; ++e) {
            int c2 = 0;
            for (int x = 0; x < bw; ++x)
                c2 += ink[size_t(e) * bw + x];
            if (!c2)
                break;
        }
        if (!bands.isEmpty() && y - bands.last().second < D * 0.03)
            bands.last().second = e;
        else
            bands.append({ y, e });
        y = e;
    }
    struct RowGlyphs { int top, h; QVector<QRect> glyphs; };
    QVector<RowGlyphs> found;
    for (const auto &band : bands) {
        const int h = band.second - band.first;
        if (h < D * 0.10 || h > D * 0.45)
            continue;
        // Glyphs: components of the thinned ink inside the band.
        std::vector<int> lab(size_t(bw) * h, -1);
        QVector<QRect> boxes;
        std::vector<int> stack;
        for (int y = 0; y < h; ++y)
            for (int x = 0; x < bw; ++x) {
                const size_t i0 = size_t(y) * bw + x;
                if (lab[i0] >= 0 || !thin[size_t(band.first + y) * bw + x])
                    continue;
                QRect r(x, y, 1, 1);
                int n = 0;
                stack.assign(1, int(i0));
                lab[i0] = 1;
                while (!stack.empty()) {
                    const int i = stack.back();
                    stack.pop_back();
                    ++n;
                    const int px = i % bw, py = i / bw;
                    r |= QRect(px, py, 1, 1);
                    for (int j = -1; j <= 1; ++j)
                        for (int k = -1; k <= 1; ++k) {
                            const int nx = px + k, ny = py + j;
                            if (nx < 0 || ny < 0 || nx >= bw || ny >= h)
                                continue;
                            const size_t ni = size_t(ny) * bw + nx;
                            if (lab[ni] < 0 && thin[size_t(band.first + ny) * bw + nx]) {
                                lab[ni] = 1;
                                stack.push_back(int(ni));
                            }
                        }
                }
                if (r.height() < h * 0.25 && r.width() < h * 0.25)
                    continue; // a speck
                boxes << r.adjusted(-er, 0, er, 0);
            }
        std::sort(boxes.begin(), boxes.end(), [](const QRect &a, const QRect &b) { return a.left() < b.left(); });
        QVector<QRect> glyphs;
        for (const QRect &r : boxes) {
            if (!glyphs.isEmpty()) {
                QRect &g = glyphs.last();
                const int ov = qMin(g.right(), r.right()) - qMax(g.left(), r.left());
                if (ov > 0.5 * qMin(g.width(), r.width())) {
                    g |= r; // parts of one glyph
                    continue;
                }
            }
            glyphs << r;
        }
        // Letters still joined after thinning (FY): split a too-wide glyph at its thinnest columns.
        QVector<QRect> split;
        for (const QRect &g : glyphs) {
            const int k = g.width() > h * 0.95 ? qMax(2, qRound(g.width() / (h * 0.62))) : 1;
            if (k == 1) {
                split << g;
                continue;
            }
            int left = g.left();
            for (int part = 1; part < k; ++part) {
                const int want = g.left() + g.width() * part / k;
                int best = want, bestInk = INT_MAX;
                for (int x = want - g.width() / (3 * k); x <= want + g.width() / (3 * k); ++x) {
                    int c = 0;
                    for (int y = g.top(); y <= g.bottom(); ++y)
                        c += thin[size_t(band.first + y) * bw + qBound(0, x, bw - 1)];
                    if (c < bestInk) {
                        bestInk = c;
                        best = x;
                    }
                }
                split << QRect(left, g.top(), best - left, g.height());
                left = best;
            }
            split << QRect(left, g.top(), g.right() - left + 1, g.height());
        }
        if (split.isEmpty() || split.size() > 8)
            continue;
        found.append({ band.first, h, split });
    }
    // Roles: two rows = letters / number; three = area / letters / number.
    const int letterRow = found.size() == 3 ? 1 : (found.size() == 2 ? 0 : -1);
    for (int ri = 0; ri < found.size(); ++ri) {
        const RowGlyphs &rg = found[ri];
        const int h = rg.h;
        const bool letters = ri == letterRow;
        GlyphRow row;
        row.box = QRect(rg.glyphs.first().left(), rg.top, rg.glyphs.last().right() - rg.glyphs.first().left() + 1, h);
        row.glyphs = rg.glyphs.size();
        double confSum = 0;
        for (int gi = 0; gi < rg.glyphs.size(); ++gi) {
            const QRect g = rg.glyphs[gi];
            QString ch;
            double conf = 0;
            if (g.height() < h * 0.3 && g.width() > g.height() * 2) {
                ch = QStringLiteral("-");
                conf = 90;
            } else if (g.width() - 2 * er < h * 0.22) {
                ch = letters ? QStringLiteral("I") : QStringLiteral("1"); // a bare stroke
                conf = 90;
            } else {
                // The glyph alone on a white canvas: only its own columns of the original ink.
                const int x0 = qMax(0, g.left()), x1 = qMin(bw - 1, g.right());
                const int cw = (x1 - x0 + 1) + h, chh = h * 2;
                std::vector<uint8_t> canvas(size_t(cw) * chh, 255);
                const int ox = h / 2, oy = h / 2;
                for (int y = 0; y < h; ++y)
                    for (int x = x0; x <= x1; ++x)
                        if (ink[size_t(rg.top + y) * bw + x])
                            canvas[size_t(oy + y) * cw + ox + (x - x0)] = 0;
                auto read = [&](const char *wl, QString *out, double *c) {
                    api->SetVariable("tessedit_char_whitelist", wl);
                    api->SetPageSegMode(tesseract::PSM_SINGLE_CHAR);
                    api->SetImage(canvas.data(), cw, chh, 1, cw);
                    api->SetSourceResolution(dpi);
                    *c = -1;
                    if (api->Recognize(nullptr) != 0)
                        return;
                    std::unique_ptr<tesseract::ResultIterator> it(api->GetIterator());
                    if (!it)
                        return;
                    std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_SYMBOL));
                    if (t && t[0]) {
                        *out = QString::fromUtf8(t.get()).trimmed().left(1);
                        *c = it->Confidence(tesseract::RIL_SYMBOL);
                    }
                };
                if (letters) {
                    read("ABCDEFGHIJKLMNOPQRSTUVWXYZ", &ch, &conf);
                } else if (ri == found.size() - 1 && gi == rg.glyphs.size() - 1 && gi >= 2) {
                    // The last character of a loop number may be a suffix letter (0014A).
                    QString d, l;
                    double dc, lc;
                    read("0123456789", &d, &dc);
                    read("ACEFHJKMNPRTUVWXY", &l, &lc);
                    ch = (lc > dc + 15) ? l : d;
                    conf = qMax(dc, lc);
                } else {
                    read("0123456789", &ch, &conf);
                }
            }
            row.text += ch.isEmpty() ? QStringLiteral("?") : ch;
            confSum += qMax(0.0, conf);
        }
        row.conf = confSum / qMax(1, int(row.text.size()));
        // The whole row again with the glyphs set apart: LSTM reads a spaced word better than lone
        // characters (it returns nothing for some single P, R or B glyphs). Used where the two agree on
        // the number of characters: it fills the gaps and settles disagreements by confidence.
        {
            const int gap = h / 2;
            int cw = gap;
            for (const QRect &g : rg.glyphs)
                cw += g.width() + gap;
            const int chh = h * 2;
            std::vector<uint8_t> canvas(size_t(cw) * chh, 255);
            int ox = gap;
            for (const QRect &g : rg.glyphs) {
                for (int y = 0; y < h; ++y)
                    for (int x = qMax(0, g.left()); x <= qMin(bw - 1, g.right()); ++x)
                        if (ink[size_t(rg.top + y) * bw + x])
                            canvas[size_t(h / 2 + y) * cw + ox + (x - g.left())] = 0;
                ox += g.width() + gap;
            }
            api->SetVariable("tessedit_char_whitelist", letters ? "ABCDEFGHIJKLMNOPQRSTUVWXYZ" : "0123456789ACEFHJKMNPRTUVWXY");
            api->SetPageSegMode(tesseract::PSM_SINGLE_LINE);
            api->SetImage(canvas.data(), cw, chh, 1, cw);
            api->SetSourceResolution(dpi);
            if (api->Recognize(nullptr) == 0) {
                std::unique_ptr<tesseract::ResultIterator> it(api->GetIterator());
                QString spaced;
                QVector<double> confs;
                if (it) {
                    do {
                        std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_SYMBOL));
                        if (t && t[0]) {
                            const QString c = QString::fromUtf8(t.get()).trimmed();
                            if (!c.isEmpty()) {
                                spaced += c.left(1);
                                confs << it->Confidence(tesseract::RIL_SYMBOL);
                            }
                        }
                    } while (it->Next(tesseract::RIL_SYMBOL));
                }
                if (spaced.size() == row.text.size()) {
                    QString merged = row.text;
                    for (int i = 0; i < merged.size(); ++i)
                        if (merged[i] == QLatin1Char('?') || (merged[i] != spaced[i] && confs[i] > 85
                                                               && merged[i] != QLatin1Char('I') && merged[i] != QLatin1Char('1')))
                            merged[i] = spaced[i];
                    row.text = merged;
                }
            }
        }
        rows << row;
    }
    api->SetVariable("tessedit_char_whitelist", "");
    return rows;
}

// Typographic look-alikes in OCR output become the plain characters people type: dashes to '-', curly or
// double-prime quotes to '"', single quotes and primes to '\''.
static QString plainChars(const QString &t)
{
    QString o = t;
    for (QChar &c : o) {
        switch (c.unicode()) {
        case 0x2010: case 0x2011: case 0x2012: case 0x2013: case 0x2014: case 0x2015: case 0x2212:
        case 0xFE58: case 0xFE63: case 0xFF0D:
            c = QLatin1Char('-');
            break;
        case 0x201C: case 0x201D: case 0x201E: case 0x201F: case 0x2033: case 0x2036: case 0xFF02:
            c = QLatin1Char('"');
            break;
        case 0x2018: case 0x2019: case 0x201A: case 0x201B: case 0x2032: case 0xFF07:
            c = QLatin1Char('\'');
            break;
        default:
            break;
        }
    }
    return o;
}

// Characters OCR confuses on CAD lettering.
static bool confusable(QChar a, QChar b)
{
    static const char *groups[] = { "B8S5", "O0DQ", "I1L", "Z2", "G6" };
    for (const char *g : groups) {
        const QByteArray ga(g);
        if (ga.contains(char(a.unicode())) && ga.contains(char(b.unicode())))
            return true;
    }
    return false;
}

// A pipe size read as its own word ("40\"", "3/4\"") is joined to the line code that follows it on the
// same line ("P-240043-DBB2AB8-N"), with the hyphen OCR tends to drop after the inch mark.
static void joinLineSizes(QVector<OcrWord> &words)
{
    static const QRegularExpression sizeRe(QStringLiteral("^\\d{1,2}(\\.\\d|/\\d{1,2}|\\s?\\d/\\d)?[\"']-?$"));
    static const QRegularExpression lineRe(QStringLiteral("^-?[A-Z]{1,4}-\\d{3,}"));
    auto pt = [](const QPointF &p) { return p; };
    QVector<bool> gone(words.size(), false);
    for (int i = 0; i < words.size(); ++i) {
        OcrWord &a = words[i];
        static const QRegularExpression bareRe(QStringLiteral("^\\d{1,2}$"));
        if (gone[i] || !a.rows.isEmpty() || a.quad.size() != 4)
            continue;
        const bool bare = bareRe.match(a.text).hasMatch();
        if (!bare && !sizeRe.match(plainChars(a.text)).hasMatch())
            continue;
        const QPointF ul = pt(a.quad[0]), ur = pt(a.quad[1]), ll = pt(a.quad[3]);
        const double len = std::hypot(ur.x() - ul.x(), ur.y() - ul.y());
        const double h = std::hypot(ll.x() - ul.x(), ll.y() - ul.y());
        if (len < 1e-3 || h < 1e-3)
            continue;
        const QPointF d((ur.x() - ul.x()) / len, (ur.y() - ul.y()) / len);
        const QPointF n((ll.x() - ul.x()) / h, (ll.y() - ul.y()) / h);
        int best = -1;
        double bestGap = 1e9;
        for (int j = 0; j < words.size(); ++j) {
            const OcrWord &b = words[j];
            if (j == i || gone[j] || !b.rows.isEmpty() || b.quad.size() != 4 || b.rotation != a.rotation
                || !lineRe.match(plainChars(b.text).toUpper()).hasMatch())
                continue;
            const QPointF bl = b.quad[0];
            const double hb = std::hypot(b.quad[3].x() - bl.x(), b.quad[3].y() - bl.y());
            const double gap = (bl.x() - ur.x()) * d.x() + (bl.y() - ur.y()) * d.y();
            const double off = (bl.x() - ul.x()) * n.x() + (bl.y() - ul.y()) * n.y();
            if (gap < -0.3 * h || gap > 1.6 * h || std::abs(off) > 0.5 * h || hb < 0.7 * h || hb > 1.4 * h)
                continue;
            if (gap < bestGap) {
                bestGap = gap;
                best = j;
            }
        }
        if (best < 0)
            continue;
        OcrWord &b = words[best];
        QString left = plainChars(a.text);
        if (left.endsWith(QLatin1Char('-')))
            left.chop(1);
        if (bare) // the inch mark was lost: a number right before a line code is its size
            left += QLatin1Char('"');
        QString right = plainChars(b.text);
        if (right.startsWith(QLatin1Char('-')))
            right.remove(0, 1);
        a.text = left + QLatin1Char('-') + right;
        a.quad = QPolygonF({ a.quad[0], b.quad[1], b.quad[2], a.quad[3] });
        a.confidence = std::min(a.confidence, b.confidence);
        gone[best] = true;
    }
    QVector<OcrWord> out;
    out.reserve(words.size());
    for (int i = 0; i < words.size(); ++i)
        if (!gone[i])
            out.push_back(std::move(words[i]));
    words = std::move(out);
}

// Codes on a drawing (line numbers, tag numbers) are upper case, and a piping class such as DBB2AB8 is printed
// many times on one sheet. A code read only once that differs from a code read several times only by
// characters OCR confuses (DBB2ABB, DBB2ABS for DBB2AB8) takes the spelling the sheet uses most.
static void cleanCodes(QVector<OcrWord> &words)
{
    static const QRegularExpression codeRe(QStringLiteral("^[A-Za-z0-9\"'./]*[0-9][A-Za-z0-9\"'./]*([-][A-Za-z0-9\"'./]+)+$|"
                                                          "^[A-Za-z0-9\"'./]+([-][A-Za-z0-9\"'./]*[0-9][A-Za-z0-9\"'./]*)+$"));
    auto isClass = [](const QString &seg) {
        bool l = false, d = false;
        for (QChar c : seg) {
            l |= c.isLetter();
            d |= c.isDigit();
        }
        return l && d && seg.size() >= 4;
    };
    QHash<QString, int> freq;
    QVector<bool> isCode(words.size(), false);
    for (int i = 0; i < words.size(); ++i) {
        OcrWord &w = words[i];
        w.text = plainChars(w.text);
        for (QString &r : w.rows)
            r = plainChars(r);
        if (!w.rows.isEmpty())
            continue; // instrument bubbles have their own reader
        // Stray marks OCR adds at the ends of a code (a ruled line read as '|').
        static const QRegularExpression ends(QStringLiteral("^[|!)(\\]\\[]+|[|!;:,°)(\\]\\[]+$"));
        static const QRegularExpression classRe(QStringLiteral("^(?=.*[A-Za-z])(?=.*\\d)[A-Za-z0-9]{5,}$"));
        const QString trimmed = QString(w.text).remove(ends);
        if (trimmed != w.text && (codeRe.match(trimmed).hasMatch() || classRe.match(trimmed).hasMatch()))
            w.text = trimmed;
        if (codeRe.match(w.text).hasMatch() || classRe.match(w.text).hasMatch()
            || (w.text.endsWith(QLatin1Char('-')) && codeRe.match(w.text.chopped(1)).hasMatch())) {
            w.text = w.text.toUpper();
            isCode[i] = true;
            for (const QString &seg : w.text.split(QLatin1Char('-')))
                if (isClass(seg))
                    ++freq[seg];
        }
    }
    QHash<QString, QString> fix;
    for (auto it = freq.cbegin(); it != freq.cend(); ++it) {
        const QString &s = it.key();
        QString best;
        int bestN = 0;
        for (auto jt = freq.cbegin(); jt != freq.cend(); ++jt) {
            const QString &v = jt.key();
            if (v.size() != s.size() || v == s || jt.value() < 2 || jt.value() < 2 * it.value())
                continue;
            int diff = 0;
            bool ok = true;
            for (int k = 0; k < s.size() && ok; ++k)
                if (s[k] != v[k]) {
                    ++diff;
                    ok = confusable(s[k], v[k]);
                }
            if (ok && diff > 0 && diff <= (s.size() >= 6 ? 2 : 1) && jt.value() > bestN) {
                best = v;
                bestN = jt.value();
            }
        }
        if (!best.isEmpty())
            fix.insert(s, best);
    }
    // Function letters of tag numbers (250-HV-0313): one odd spelling among many of the same length that
    // differs by one letter OCR swaps on thin CAD strokes (HN, HY for HV) takes the common one.
    static const QRegularExpression tagRe(QStringLiteral("^(\\d{3})-([A-Z]{1,4})-(\\d{3,5}[A-Z]?)$"));
    QHash<QString, int> codes;
    for (int i = 0; i < words.size(); ++i)
        if (isCode[i]) {
            const QRegularExpressionMatch m = tagRe.match(words[i].text);
            if (m.hasMatch())
                ++codes[m.captured(2)];
        }
    // Tag letters read as look-alike digits (ZSO as 250 in 250-250-0027): when the digits spell letters that
    // differ by at most one from letters the sheet uses for other tags (ZSC), they are those letters.
    static const QRegularExpression digitTag(QStringLiteral("^(\\d{3})-(\\d{2,4})-(\\d{3,5})$"));
    for (int i = 0; i < words.size(); ++i) {
        if (!isCode[i])
            continue;
        const QRegularExpressionMatch m = digitTag.match(words[i].text);
        if (!m.hasMatch())
            continue;
        QString letters = m.captured(2);
        bool all = true;
        for (QChar &c : letters) {
            switch (c.unicode()) {
            case '0': c = QLatin1Char('O'); break;
            case '1': c = QLatin1Char('I'); break;
            case '2': c = QLatin1Char('Z'); break;
            case '5': c = QLatin1Char('S'); break;
            case '6': c = QLatin1Char('G'); break;
            case '8': c = QLatin1Char('B'); break;
            default: all = false; break;
            }
        }
        if (!all)
            continue;
        for (auto it = codes.cbegin(); it != codes.cend(); ++it) {
            if (it.value() < 2 || it.key().size() != letters.size() || letters.size() < 2)
                continue;
            int diff = 0;
            for (int k = 0; k < letters.size(); ++k)
                diff += letters[k] != it.key()[k];
            if (diff <= 1) {
                words[i].text = m.captured(1) + QLatin1Char('-') + letters + QLatin1Char('-') + m.captured(3);
                break;
            }
        }
    }
    QHash<QString, QString> codeFix;
    for (auto it = codes.cbegin(); it != codes.cend(); ++it) {
        if (it.value() > 1)
            continue;
        for (auto jt = codes.cbegin(); jt != codes.cend(); ++jt) {
            const QString &a = it.key(), &b = jt.key();
            if (jt.value() < 5 || a.size() != b.size() || a == b)
                continue;
            int diff = 0, pos = -1;
            for (int k = 0; k < a.size(); ++k)
                if (a[k] != b[k]) {
                    ++diff;
                    pos = k;
                }
            static const QByteArray thin("VYNWU");
            if (diff == 1 && ((thin.contains(char(a[pos].unicode())) && thin.contains(char(b[pos].unicode())))
                              || confusable(a[pos], b[pos]))) {
                codeFix.insert(a, b);
                break;
            }
        }
    }
    for (int i = 0; i < words.size(); ++i) {
        if (!isCode[i] || codeFix.isEmpty())
            continue;
        const QRegularExpressionMatch m = tagRe.match(words[i].text);
        if (m.hasMatch() && codeFix.contains(m.captured(2)))
            words[i].text = m.captured(1) + QLatin1Char('-') + codeFix.value(m.captured(2)) + QLatin1Char('-') + m.captured(3);
    }
    if (fix.isEmpty())
        return;
    for (int i = 0; i < words.size(); ++i) {
        if (!isCode[i])
            continue;
        QStringList segs = words[i].text.split(QLatin1Char('-'));
        for (QString &seg : segs)
            seg = fix.value(seg, seg);
        words[i].text = segs.join(QLatin1Char('-'));
    }
}

// A line number OCR read without its size ("P-250042-DBB2AB8-N") or its last part ("...-DBB2AB8-") is read
// again on its own: the line is drawn straight from the page at high resolution, turned level, with room before
// and after, and read as one line. The new reading is taken only when it is a whole line number with the same
// serial number.
static void rereadLineNumbers(TessSession &s, fz_context *ctx, fz_display_list *list, QVector<OcrWord> &words,
                              const std::atomic<bool> *cancel)
{
    static const QRegularExpression partRe(QStringLiteral("^[\"'-]*[A-Z]{1,4}-(\\d{5,})(-[A-Z0-9]*)+$|"
                                                          "^\\d{1,2}[\"']-[A-Z]{1,4}-(\\d{5,})(-[A-Z0-9]+)*-$"));
    // size, inch mark, fluid code, serial; anything OCR adds around it is ignored
    static const QRegularExpression headRe(QStringLiteral("(\\d{1,2}(?:\\.\\d|/\\d{1,2})?)[\"']?-?([A-Z]{1,4})-(\\d{5,})"));
    // Tag numbers (250-HV-0313): area, function letters, number. A tag read with junk at its ends, without its
    // area, or with a number shorter than the sheet's usual length is read again the same way.
    static const QRegularExpression tagStrict(QStringLiteral("^(\\d{3})-([A-Z]{1,4})-(\\d{3,5})[A-Z]?$"));
    static const QRegularExpression tagLoose(QStringLiteral("^[^A-Z0-9]*(\\d{0,3})-?([A-Z]{1,4})-(\\d{2,5})[^A-Z0-9]*$"));
    static const QRegularExpression tagFind(QStringLiteral("(\\d{3})-?([A-Z]{1,4})-(\\d{3,5})(?![0-9])"));
    // Usual number length per function code (HV numbers have 4 digits here), and the areas the sheet uses.
    QHash<QString, QHash<int, int>> numLen;
    QHash<QString, QHash<QString, int>> areas; // per function code
    for (const OcrWord &w : std::as_const(words)) {
        const QRegularExpressionMatch m = tagStrict.match(plainChars(w.text).toUpper());
        if (w.rows.isEmpty() && m.hasMatch()) {
            ++numLen[m.captured(2)][int(m.captured(3).size())];
            ++areas[m.captured(2)][m.captured(1)];
        }
    }
    auto usualLen = [&](const QString &code) {
        int best = 0, bestN = 0;
        const QHash<int, int> &h = numLen[code];
        for (auto it = h.cbegin(); it != h.cend(); ++it)
            if (it.value() >= 3 && it.value() > bestN) {
                best = it.key();
                bestN = it.value();
            }
        return best;
    };
    QVector<bool> drop(words.size(), false);
    for (int i = 0; i < words.size(); ++i) {
        if (cancel && cancel->load())
            return;
        OcrWord &w = words[i];
        if (!w.rows.isEmpty() || w.quad.size() != 4)
            continue;
        const QString t = plainChars(w.text).toUpper();
        const QRegularExpressionMatch pm = partRe.match(t);
        bool tag = false;
        QString serial, tagCode;
        if (pm.hasMatch()) {
            serial = pm.captured(1).isEmpty() ? pm.captured(3) : pm.captured(1);
        } else {
            const QRegularExpressionMatch sm = tagStrict.match(t);
            const QRegularExpressionMatch lm = tagLoose.match(t);
            if (sm.hasMatch() ? (sm.captured(3).size() < usualLen(sm.captured(2))) : lm.hasMatch()) {
                tag = true;
                const QRegularExpressionMatch &m = sm.hasMatch() ? sm : lm;
                serial = m.captured(3);
                tagCode = m.captured(2);
            }
        }
        if (serial.isEmpty())
            continue;
        const QPointF ul = w.quad[0], ur = w.quad[1], ll = w.quad[3];
        const double len = std::hypot(ur.x() - ul.x(), ur.y() - ul.y());
        const double h = std::hypot(ll.x() - ul.x(), ll.y() - ul.y());
        if (len < 1e-3 || h < 0.5)
            continue;
        const QPointF d((ur.x() - ul.x()) / len, (ur.y() - ul.y()) / len);
        const QPointF n((ll.x() - ul.x()) / h, (ll.y() - ul.y()) / h);
        const double back = (tag ? 4.0 : 5.0) * h, fwd = (tag ? 1.5 : 2.0) * h, pad = 0.45 * h;
        const double k = 40.0 / h; // pixels per point: letters about 40 px tall
        const QPointF o = ul - d * back - n * pad;
        const int iw = int((back + len + fwd) * k), ih = int((h + 2 * pad) * k);
        if (iw < 20 || ih < 10 || iw > 8000)
            continue;
        std::vector<uint8_t> img(size_t(iw) * ih, 255);
        bool ok = true;
        fz_pixmap *pix = nullptr;
        fz_device *dev = nullptr;
        fz_var(pix);
        fz_var(dev);
        fz_try(ctx)
        {
            const fz_irect ib = fz_make_irect(0, 0, iw, ih);
            pix = fz_new_pixmap_with_bbox_and_data(ctx, fz_device_gray(ctx), ib, nullptr, 0, img.data());
            fz_clear_pixmap_with_value(ctx, pix, 255);
            dev = fz_new_draw_device(ctx, fz_identity, pix);
            fz_matrix m;
            m.a = float(k * d.x());
            m.b = float(k * n.x());
            m.c = float(k * d.y());
            m.d = float(k * n.y());
            m.e = float(-k * (d.x() * o.x() + d.y() * o.y()));
            m.f = float(-k * (n.x() * o.x() + n.y() * o.y()));
            fz_run_display_list(ctx, list, dev, m, fz_rect_from_irect(ib), nullptr);
            fz_close_device(ctx, dev);
        }
        fz_always(ctx)
        {
            fz_drop_device(ctx, dev);
            fz_drop_pixmap(ctx, pix);
        }
        fz_catch(ctx)
            ok = false;
        if (!ok)
            continue;
        removeLongLines(img, iw, ih, int(3.0 * h * k)); // the pipe the number sits on
        // Lines crossing the strip (a pipe meeting the line number) run from edge to edge: letters never do.
        for (int x = 0; x < iw; ++x) {
            int dark = 0;
            for (int y = 0; y < ih; ++y)
                dark += img[size_t(y) * iw + x] < 128;
            if (dark >= int(0.85 * ih))
                for (int y = 0; y < ih; ++y)
                    img[size_t(y) * iw + x] = 255;
        }
        s.api->SetPageSegMode(tesseract::PSM_SINGLE_LINE);
        s.api->SetVariable("tessedit_char_whitelist", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-\"'/.");
        s.api->SetImage(img.data(), iw, ih, 1, iw);
        s.api->SetSourceResolution(int(k * 72));
        QString got;
        int gx1 = -1, gx2 = -1;
        if (s.api->Recognize(nullptr) == 0) {
            std::unique_ptr<tesseract::ResultIterator> it(s.api->GetIterator());
            if (it) {
                // The word holding the serial number, joined to the words right before it (size, inch mark).
                QStringList texts;
                QVector<QPair<int, int>> xs;
                do {
                    std::unique_ptr<char[]> wt(it->GetUTF8Text(tesseract::RIL_WORD));
                    int x1, y1, x2, y2;
                    if (!wt || !it->BoundingBox(tesseract::RIL_WORD, &x1, &y1, &x2, &y2))
                        continue;
                    texts << plainChars(QString::fromUtf8(wt.get())).toUpper();
                    xs << qMakePair(x1, x2);
                } while (it->Next(tesseract::RIL_WORD));
#ifdef ERA_OCR_DEBUG_BUILD
                if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
                    qWarning("line reread try '%s': %s", qPrintable(w.text), qPrintable(texts.join(QLatin1Char('|'))));
                if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG2")) {
                    QImage qi(img.data(), iw, ih, iw, QImage::Format_Grayscale8);
                    qi.save(QStringLiteral("/tmp/reread_%1.png").arg(serial));
                }
#endif
                for (int a = 0; a < texts.size() && tag; ++a) {
                    // The word with the number, alone or joined to the word before it (the area).
                    for (int first = a; first >= std::max(0, a - 1) && got.isEmpty(); --first) {
                        QString cand;
                        for (int b = first; b <= a; ++b)
                            cand += texts[b];
                        QRegularExpressionMatchIterator ti = tagFind.globalMatch(cand);
                        while (ti.hasNext()) {
                            const QRegularExpressionMatch tm = ti.next();
                            const QString num = tm.captured(3);
                            if (!num.startsWith(serial) || !tm.captured(2).endsWith(tagCode))
                                continue;
                            // An area the old reading did not have, which no other tag with these letters uses,
                            // one digit off the area they all use (950-HV for 250-HV), is that area.
                            QString area = tm.captured(1);
                            const QHash<QString, int> &known = areas[tm.captured(2)];
                            if (!known.contains(area) && !t.startsWith(area))
                                for (auto at = known.cbegin(); at != known.cend(); ++at) {
                                    int diff = 0;
                                    for (int q = 0; q < 3; ++q)
                                        diff += at.key()[q] != area[q];
                                    if (diff == 1 && at.value() >= 5) {
                                        area = at.key();
                                        break;
                                    }
                                }
                            got = area + QLatin1Char('-') + tm.captured(2) + QLatin1Char('-') + num;
                            const int span = xs[a].second - xs[first].first;
                            const int cs = std::max<qsizetype>(1, cand.size());
                            gx1 = xs[first].first + int(span * double(tm.capturedStart()) / cs);
                            gx2 = xs[first].first + int(span * double(tm.capturedEnd()) / cs);
                            break;
                        }
                    }
                    if (!got.isEmpty())
                        break;
                }
                for (int a = 0; a < texts.size() && !tag; ++a) {
                    if (!texts[a].contains(serial))
                        continue;
                    QString cand = texts[a];
                    int first = a;
                    // join up to two words before it that sit close (the size and the inch mark)
                    while (first > 0 && a - first < 2 && xs[first].first - xs[first - 1].second < int(1.2 * h * k)) {
                        --first;
                        cand = texts[first] + cand;
                    }
                    QRegularExpressionMatchIterator hi = headRe.globalMatch(cand);
                    while (hi.hasNext()) {
                        const QRegularExpressionMatch hm = hi.next();
                        if (hm.captured(3) != serial)
                            continue;
                        // The rest after the serial: the original reading when it was whole, else the new one.
                        const QString origTail = t.mid(t.indexOf(serial) + serial.size());
                        QString tail;
                        static const QRegularExpression wholeTail(QStringLiteral("^(-[A-Z0-9]+)+$"));
                        if (wholeTail.match(origTail).hasMatch()) {
                            tail = origTail;
                        } else {
                            const QString nt = cand.mid(hm.capturedEnd());
                            static const QRegularExpression newTail(QStringLiteral("^(-[A-Z0-9]+)+"));
                            const QRegularExpressionMatch tm = newTail.match(nt);
                            if (!tm.hasMatch())
                                break;
                            tail = tm.captured(0);
                        }
                        got = hm.captured(1) + QStringLiteral("\"-") + hm.captured(2) + QLatin1Char('-') + serial + tail;
                        // Box: from the size to the end of the word.
                        const int span = xs[a].second - xs[first].first;
                        gx1 = xs[first].first + int(span * double(hm.capturedStart()) / std::max<qsizetype>(1, cand.size()));
                        gx2 = xs[a].second;
                        break;
                    }
                    break;
                }
            }
        }
        s.api->SetVariable("tessedit_char_whitelist", "");
        if (got.isEmpty() || got.endsWith(QLatin1Char('-')))
            continue;
#ifdef ERA_OCR_DEBUG_BUILD
        if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
            qWarning("line reread '%s' -> '%s'", qPrintable(w.text), qPrintable(got));
#endif
        // New extent along the line, from the re-read word boxes.
        const double s0 = gx1 / k - back, s1 = gx2 / k - back; // relative to ul, in points along d
        const QPointF nul = ul + d * std::min(0.0, s0);
        const QPointF nur = ul + d * (tag ? s1 : std::max(len, s1));
        w.text = got;
        w.quad = QPolygonF({ nul, nur, nur + n * h, nul + n * h });
        // Words now inside the line number (a size read on its own) are dropped.
        const QRectF nb = w.quad.boundingRect();
        for (int j = 0; j < words.size(); ++j)
            if (j != i && words[j].rows.isEmpty() && words[j].quad.size() == 4
                && nb.contains(words[j].quad.boundingRect().center()))
                drop[j] = true;
    }
    QVector<OcrWord> out;
    out.reserve(words.size());
    for (int i = 0; i < words.size(); ++i)
        if (!drop[i])
            out.push_back(std::move(words[i]));
    words = std::move(out);
}

// Average confidence below which a page is marked "Check" and "Poor". Measured on sheets of known text scanned at 50 to
// 300 dpi, blurred, tilted, faint and speckled: above kCheckConfidence nearly every tag was read whole, below
// kPoorConfidence most were lost. The page check reads each line once only, so its values run lower.
constexpr int kCheckConfidence = 82, kPoorConfidence = 66;
constexpr int kSampleCheckConfidence = 75, kSamplePoorConfidence = 55;
// A single word is marked on the page below this.
constexpr int kWeakWord = 55;

// ---------------------------------------------------------------------------
// Page quality: which pages could not be read, and why

struct SeenLine {
    QRectF box;          // page space
    bool vertical = false;
    int letters = 0;     // letters and digits read there, whatever their confidence
    double conf = 0;     // average over those letters
};

// What the reader saw of one page, filled in while it reads.
struct PageProbe {
    std::array<qint64, 256> hist {};  // grey levels of the page picture
    QVector<SeenLine> lines;
    bool tileFailed = false;          // part of the page could not be drawn
};

struct ScanInfo {
    double area = 0;      // page area under pictures, square points
    double dpiArea = 0;   // area-weighted resolution
    double dpi() const { return area > 0 ? dpiArea / area : 0; }
};

struct ScanDevice {
    fz_device super;
    ScanInfo *info;
};

static void addPicture(fz_device *dev, fz_image *img, fz_matrix m)
{
    const double w = std::hypot(m.a, m.b), h = std::hypot(m.c, m.d);
    if (!img || w < 36 || h < 6) // logos and symbols say nothing about the scan
        return;
    ScanInfo *i = reinterpret_cast<ScanDevice *>(dev)->info;
    const double dpi = qMin(img->w * 72.0 / w, img->h * 72.0 / h);
    i->area += w * h;
    i->dpiArea += w * h * dpi;
}

// Resolution of the scanned picture that fills the page; 0 when the page is not a scan.
static int scanResolution(fz_context *ctx, fz_display_list *list, fz_rect bounds)
{
    ScanInfo info;
    ScanDevice *dev = nullptr;
    fz_var(dev);
    fz_try(ctx)
    {
        dev = fz_new_derived_device(ctx, ScanDevice);
        dev->super.fill_image = [](fz_context *, fz_device *d, fz_image *img, fz_matrix m, float, fz_color_params) {
            addPicture(d, img, m);
        };
        dev->super.fill_image_mask = [](fz_context *, fz_device *d, fz_image *img, fz_matrix m, fz_colorspace *,
                                        const float *, float, fz_color_params) { addPicture(d, img, m); };
        dev->info = &info;
        fz_run_display_list(ctx, list, &dev->super, fz_identity, fz_infinite_rect, nullptr);
        fz_close_device(ctx, &dev->super);
    }
    fz_always(ctx)
        fz_drop_device(ctx, reinterpret_cast<fz_device *>(dev));
    fz_catch(ctx)
        return 0;
    const double page = double(bounds.x1 - bounds.x0) * (bounds.y1 - bounds.y0);
    return info.area > 0.4 * page ? qRound(info.dpi()) : 0;
}

// Grey picture of a page area at a resolution. False when it cannot be drawn.
static bool drawArea(fz_context *ctx, fz_display_list *list, const QRectF &r, double dpi, float hair,
                     std::vector<uint8_t> *buf, int *w, int *h)
{
    const double scale = dpi / 72.0;
    *w = qMax(1, qCeil(r.width() * scale));
    *h = qMax(1, qCeil(r.height() * scale));
    buf->assign(size_t(*w) * *h, 255);
    fz_pixmap *pix = nullptr;
    fz_device *dev = nullptr;
    fz_var(pix);
    fz_var(dev);
    bool ok = true;
    const float thinnest = fz_graphics_min_line_width(ctx);
    fz_set_graphics_min_line_width(ctx, hair);
    fz_try(ctx)
    {
        const fz_irect ib = fz_make_irect(0, 0, *w, *h);
        pix = fz_new_pixmap_with_bbox_and_data(ctx, fz_device_gray(ctx), ib, nullptr, 0, buf->data());
        fz_clear_pixmap_with_value(ctx, pix, 255);
        dev = fz_new_draw_device(ctx, fz_identity, pix);
        const fz_matrix m = fz_concat(fz_translate(float(-r.x()), float(-r.y())), fz_scale(float(scale), float(scale)));
        fz_run_display_list(ctx, list, dev, m, fz_rect_from_irect(ib), nullptr);
        fz_close_device(ctx, dev);
    }
    fz_always(ctx)
    {
        fz_set_graphics_min_line_width(ctx, thinnest);
        fz_drop_device(ctx, dev);
        fz_drop_pixmap(ctx, pix);
    }
    fz_catch(ctx)
        ok = false;
    return ok;
}

// Grey level of the paper: the commonest level on the page.
static int paperLevel(const std::array<qint64, 256> &hist)
{
    return int(std::max_element(hist.begin(), hist.end()) - hist.begin());
}

// Grey level of the ink: the darkest 0.2% of the page.
static int inkLevel(const std::array<qint64, 256> &hist)
{
    qint64 total = 0, sum = 0;
    for (qint64 n : hist)
        total += n;
    for (int i = 0; i < 256; ++i) {
        sum += hist[size_t(i)];
        if (sum * 500 >= total)
            return i;
    }
    return 255;
}

struct ScanLook {
    double sharpness = 1;  // 0 (smeared) to 1: the steepest steps between neighbouring pixels against the contrast of
                           // ink and paper. Printed lettering in a clean scan is above 0.6.
    double speckle = 0;    // share of the ink that is single stray dots
};

static ScanLook lookAtScan(fz_context *ctx, fz_display_list *list, const QRectF &page, const PageProbe &probe)
{
    ScanLook look;
    const int paper = paperLevel(probe.hist), contrast = paper - inkLevel(probe.hist);
    if (contrast < 8)
        return look;
    std::vector<uint8_t> buf;
    int w = 0, h = 0;
    const double dpi = qMin(150.0, 72.0 * std::sqrt(4.0e7 / qMax(1.0, page.width() * page.height())));
    if (!drawArea(ctx, list, page, dpi, 1.0f, &buf, &w, &h))
        return look;
    std::array<qint64, 256> steps {};
    for (int y = 0; y < h; ++y)
        for (int x = 2; x < w; ++x) {
            const uint8_t *q = buf.data() + size_t(y) * w + x;
            ++steps[size_t(std::abs(int(q[0]) - int(q[-2])))];
        }
    qint64 sum = 0;
    for (int i = 255; i >= 0; --i) {
        sum += steps[size_t(i)];
        if (sum * 3000 >= qint64(w) * h) {
            look.sharpness = double(i) / contrast;
            break;
        }
    }
    const int mid = paper - contrast / 2;
    qint64 ink = 0, stray = 0;
    for (int y = 1; y + 1 < h; ++y)
        for (int x = 1; x + 1 < w; ++x) {
            const uint8_t *q = buf.data() + size_t(y) * w + x;
            if (*q >= mid)
                continue;
            ++ink;
            int near = 0;
            for (int dy = -1; dy <= 1; ++dy)
                for (int dx = -1; dx <= 1; ++dx)
                    near += (dx || dy) && q[dy * w + dx] < mid ? 1 : 0;
            stray += near <= 1 ? 1 : 0;
        }
    if (ink > 500)
        look.speckle = double(stray) / ink;
    return look;
}

struct Reading {
    int letters = 0;
    double conf = 0;
};

// Average confidence of the last Recognize() call, over every letter and digit.
static Reading lastReading(tesseract::TessBaseAPI *api)
{
    Reading r;
    std::unique_ptr<tesseract::ResultIterator> it(api->GetIterator());
    if (!it)
        return r;
    do {
        std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_WORD));
        if (!t)
            continue;
        const int an = alnumCount(QString::fromUtf8(t.get()));
        r.letters += an;
        r.conf += an * double(it->Confidence(tesseract::RIL_WORD));
    } while (it->Next(tesseract::RIL_WORD));
    if (r.letters)
        r.conf /= r.letters;
    return r;
}

// Read one line of the page on its own. turn: degrees the picture is turned clockwise before reading.
static Reading readLine(TessSession &s, fz_context *ctx, fz_display_list *list, const QRectF &line, int turn,
                        const OcrOptions &o)
{
    const int dpi = modeDpi(o);
    const double pad = 0.33 * qMin(line.width(), line.height()) + 1;
    std::vector<uint8_t> buf;
    int w = 0, h = 0;
    if (!drawArea(ctx, list, line.adjusted(-pad, -pad, pad, pad), dpi, o.mode == OcrOptions::Drawing ? 2.0f : 1.0f,
                  &buf, &w, &h))
        return {};
    if (o.mode == OcrOptions::Drawing && o.removeLines)
        removeLongLines(buf, w, h, qRound(dpi * 0.30));
    if (turn == 180) {
        std::reverse(buf.begin(), buf.end());
    } else if (turn) {
        int rw = 0, rh = 0;
        buf = rotateBuffer(buf, w, h, turn, &rw, &rh);
        w = rw;
        h = rh;
    }
    s.api->SetPageSegMode(tesseract::PSM_SINGLE_LINE);
    s.api->SetImage(buf.data(), w, h, 1, w);
    s.api->SetSourceResolution(dpi);
    if (s.api->Recognize(nullptr) != 0)
        return {};
    return lastReading(s.api);
}

// Tilt of the page in degrees (clockwise positive): the angle at which the ink falls into the sharpest rows.
static double pageTilt(fz_context *ctx, fz_display_list *list, const QRectF &page)
{
    const double dpi = qMin(100.0, 1600 * 72.0 / qMax(1.0, qMax(page.width(), page.height())));
    std::vector<uint8_t> buf;
    int w = 0, h = 0;
    if (!drawArea(ctx, list, page, dpi, 1.0f, &buf, &w, &h))
        return 0;
    std::vector<std::pair<float, float>> ink;
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
            if (buf[size_t(y) * w + x] < 170)
                ink.push_back({ float(x), float(y) });
    if (ink.size() < 200)
        return 0;
    const size_t stepBy = qMax(size_t(1), ink.size() / 60000);
    double best = 0, bestScore = -1, zero = 0;
    std::vector<int> rows(size_t(w + 2 * h + 2));
    for (int k = -32; k <= 32; ++k) {
        const double deg = k * 0.25;
        const double t = std::tan(qDegreesToRadians(deg));
        std::fill(rows.begin(), rows.end(), 0);
        for (size_t i = 0; i < ink.size(); i += stepBy) {
            const int r = int(ink[i].second - t * ink[i].first + 0.5 * w + 0.5 * h);
            if (r >= 0 && r < int(rows.size()))
                ++rows[size_t(r)];
        }
        double score = 0;
        for (size_t i = 1; i < rows.size(); ++i) {
            const double d = rows[i] - rows[i - 1];
            score += d * d;
        }
        if (k == 0)
            zero = score;
        if (score > bestScore) {
            bestScore = score;
            best = deg;
        }
    }
    return bestScore > 1.3 * zero ? best : 0;
}

// Why a page reads badly. Only called for pages that do.
static void explainPage(TessSession &s, fz_context *ctx, fz_display_list *list, const QRectF &page, const OcrOptions &o,
                        const PageProbe &probe, OcrPageResult *res)
{
    // Dark background, light print or a smeared scan: compare the ink with the paper.
    const int paper = paperLevel(probe.hist);
    const int inkAt = inkLevel(probe.hist);
    const ScanLook look = lookAtScan(ctx, list, page, probe);
    const bool blurred = look.sharpness < 0.45;
#ifdef ERA_OCR_DEBUG_BUILD
    qWarning("page look: sharpness %.2f speckle %.2f paper %d ink %d", look.sharpness, look.speckle, paper, inkAt);
#endif
    if (paper < 170)
        res->reasons << QStringLiteral("Dark background; scan it as black lettering on white");
    else if (inkAt > 150 && !blurred && paper - inkAt >= 8)
        res->reasons << QStringLiteral("Very light print; scan it again darker or with more contrast");

    if (look.speckle > 0.08)
        res->reasons << QStringLiteral("Speckled scan (stray dots); clean the glass or scan with noise removal");

    // Turned pages: the longest lines are read both ways round.
    QVector<SeenLine> lines = probe.lines;
    std::sort(lines.begin(), lines.end(), [](const SeenLine &a, const SeenLine &b) {
        return qMax(a.box.width(), a.box.height()) > qMax(b.box.width(), b.box.height());
    });
    double score[4] = { 0, 0, 0, 0 };   // letters read well with the page turned by 0, 90, 180, 270 degrees
    double confs[4] = { 0, 0, 0, 0 };
    int good[4] = { 0, 0, 0, 0 };
    int taken = 0;
    for (const SeenLine &l : std::as_const(lines)) {
        if (taken++ >= 8)
            break;
        for (int turn : l.vertical ? std::array<int, 2>{ 90, 270 } : std::array<int, 2>{ 0, 180 }) {
            const Reading r = readLine(s, ctx, list, l.box, turn, o);
            if (r.letters >= 3) {
                confs[turn / 90] = qMax(confs[turn / 90], r.conf);
                if (r.conf >= 70) {
                    score[turn / 90] += r.letters * r.conf;
                    ++good[turn / 90];
                }
            }
        }
    }
    const int best = int(std::max_element(score, score + 4) - score);
    // One lucky line proves nothing: most of the lines must read well the other way round.
    const bool sure = good[best] * 2 > qMin(8, int(lines.size()));
    if (sure && best == 2 && score[2] > 2 * score[0])
        res->reasons << QStringLiteral("The page is upside down; rotate it, save, and run OCR again");
    else if (sure && (best == 1 || best == 3) && score[best] > 4 * qMax(score[0], score[2]) && confs[0] < 70
             && !(best == 1 && o.mode == OcrOptions::Drawing && o.rotatedText))
        res->reasons << QStringLiteral("The page is lying on its side; rotate it, save, and run OCR again");

    // Tilt and resolution matter only where there is lettering.
    if (lines.isEmpty() && !blurred)
        return;
    const double tilt = paper < 170 ? 0 : pageTilt(ctx, list, page);
    if (std::abs(tilt) >= 1.0 && std::abs(tilt) < 8.0)
        res->reasons << QStringLiteral("The page is tilted by about %1 degrees; scan it straight")
                            .arg(std::abs(tilt), 0, 'f', 1);

    if (res->scanDpi > 0 && !lines.isEmpty()) {
        QVector<double> hs;
        for (const SeenLine &l : std::as_const(lines))
            hs << qMin(l.box.width(), l.box.height()) / 72.0 * res->scanDpi;
        std::sort(hs.begin(), hs.end());
        const double tall = hs.isEmpty() ? 0 : hs[hs.size() / 2];
        if (res->scanDpi < 180)
            res->reasons << QStringLiteral("Low scan resolution (%1 dpi); scan at 300 dpi or more").arg(res->scanDpi);
        else if (tall > 0 && tall < 15 && !blurred)
            res->reasons << QStringLiteral("Lettering too small for the scan (about %1 pixels high at %2 dpi); scan at a higher resolution")
                                .arg(qRound(tall)).arg(res->scanDpi);
    }
    if (blurred && res->scanDpi >= 150)
        res->reasons << QStringLiteral("Blurred scan; scan it again in focus");
}

// Rate a page from what was read. letters / confidence cover the words kept; trusted counts letters that need no
// rating (real text, pen strokes).
static void ratePage(OcrPageResult *res, const PageProbe &probe, qint64 letters, double confSum, qint64 trusted,
                     qint64 unreadLetters, bool sample)
{
    res->confidence = letters + trusted > 0 ? qRound((confSum + 99.0 * trusted) / double(letters + trusted)) : -1;
    if (letters + trusted == 0) {
        qint64 total = 0, ink = 0;
        const int paper = paperLevel(probe.hist);
        for (int i = 0; i < 256; ++i) {
            total += probe.hist[size_t(i)];
            if (i < paper - 24)
                ink += probe.hist[size_t(i)];
        }
        if (!probe.tileFailed && probe.lines.isEmpty() && ink <= total / 5000) {
            res->status = OcrPageResult::Blank;
            return;
        }
        res->status = OcrPageResult::Poor;
        return;
    }
    const double lost = double(unreadLetters) / double(letters + trusted + unreadLetters);
    if (res->confidence < (sample ? kSamplePoorConfidence : kPoorConfidence) || lost > 0.5)
        res->status = OcrPageResult::Poor;
    else if (res->confidence < (sample ? kSampleCheckConfidence : kCheckConfidence) || lost > 0.15 || probe.tileFailed)
        res->status = OcrPageResult::Check;
    else if (letters >= 40 && confSum / letters < (sample ? kSamplePoorConfidence : kPoorConfidence))
        res->status = OcrPageResult::Check; // plenty of real text, but the lettering drawn around it reads badly
    else
        res->status = OcrPageResult::Good;
}

static void describePage(OcrPageResult *res, const PageProbe &probe, bool sample)
{
    if (probe.tileFailed)
        res->reasons.prepend(QStringLiteral("Part of the page could not be drawn; the file may be damaged"));
    if (!res->needsAttention() || !res->reasons.isEmpty())
        return;
    if (res->confidence < 0 && probe.lines.isEmpty()) {
        res->status = OcrPageResult::Check;
        res->reasons << QStringLiteral("No lettering found; the page may hold only a picture, or be too blurred to read");
    } else if (res->confidence < 0)
        res->reasons << QStringLiteral("No text could be read; the page may be handwritten");
    else if (res->confidence < (sample ? kSampleCheckConfidence : kCheckConfidence))
        res->reasons << QStringLiteral("Unclear lettering (blurred, broken, handwritten or an unusual font)");
    else
        res->reasons << QStringLiteral("Some lettering could not be read");
}

static bool sameSpot(const QRectF &line, const QRectF &word)
{
    const QRectF in = line.intersected(word);
    return !in.isEmpty()
           && in.width() * in.height() > 0.3 * qMin(line.width() * line.height(), word.width() * word.height());
}

static QVector<OcrWord> recognizeWithSession(TessSession &s, fz_context *ctx, fz_document *doc, int pageNo,
                                             const OcrOptions &o, const std::atomic<bool> *cancel, QString *error,
                                             const std::function<void(int)> &pct, OcrPageResult *info = nullptr)
{
    PageProbe probe;
    QVector<OcrWord> result;
    QString existingText;
    QVector<QPolygonF> existingQuads;
    fz_page *page = nullptr;
    fz_display_list *list = nullptr;
    fz_device *ldev = nullptr;
    fz_rect bounds;
    fz_var(page);
    fz_var(list);
    fz_var(ldev);
    bool ok = true;
    fz_try(ctx)
    {
        page = fz_load_page(ctx, doc, pageNo);
        bounds = fz_bound_page(ctx, page);
        // Text the page already has (vector drawings carry some): OCR does not write it a second time.
        extractPageContentText(ctx, page, &existingText, &existingQuads, nullptr);
        list = fz_new_display_list(ctx, bounds);
        ldev = fz_new_list_device(ctx, list);
        fz_run_page_contents(ctx, page, ldev, fz_identity, nullptr);
        fz_close_device(ctx, ldev);
    }
    fz_always(ctx)
    {
        fz_drop_device(ctx, ldev);
        fz_drop_page(ctx, page);
    }
    fz_catch(ctx)
    {
        ok = false;
        if (error)
            *error = lastError(ctx);
    }
    if (!ok) {
        fz_drop_display_list(ctx, list);
        return result;
    }

    // CAD lettering drawn as pen strokes is read from the strokes themselves; the picture reader below then only
    // sees what is left (scans, logos, stamps, other lettering).
    QVector<StrokeWord> strokeWords;
    bool readStrokes = true;
#ifdef ERA_OCR_DEBUG_BUILD
    if (qEnvironmentVariableIsSet("ERA_NO_STROKES"))
        readStrokes = false;
#endif
    if (readStrokes) {
        StrokeTextStats st;
        strokeWords = readStrokeText(ctx, list, isInstrumentCode, &st);
#ifdef ERA_OCR_DEBUG_BUILD
        if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
            qWarning("strokes %d, in letters %d, circles %d, words %d", st.strokes, st.used, st.circles, int(strokeWords.size()));
#endif
    }
    const bool strokeDrawing = strokeWords.size() >= 40;

    const int dpi = modeDpi(o);
    const double scale = dpi / 72.0;
    const QRectF qb(bounds.x0, bounds.y0, bounds.x1 - bounds.x0, bounds.y1 - bounds.y0);
    // page -> device: translate(-x0,-y0) * scale
    const int W = qCeil(qb.width() * scale);
    const int H = qCeil(qb.height() * scale);
    const int tile = 3600;
    const int overlap = 200;
    const int nx = qMax(1, qCeil(double(W) / (tile - 2 * overlap)));
    const int ny = qMax(1, qCeil(double(H) / (tile - 2 * overlap)));
    const bool drawing = o.mode == OcrOptions::Drawing;

    std::vector<Candidate> cands;
    QVector<QRectF> bubbleAreas;
    int bubbleGroup = 0;
    int step = 0;
    for (int ty = 0; ty < ny; ++ty) {
        for (int tx = 0; tx < nx; ++tx) {
            if (cancel && cancel->load())
                break;
            // Core area of this tile (a fixed grid); words whose centre lies here belong to it.
            const double cx0 = double(W) * tx / nx;
            const double cx1 = double(W) * (tx + 1) / nx;
            const double cy0 = double(H) * ty / ny;
            const double cy1 = double(H) * (ty + 1) / ny;
            const int x0 = qMax(0, int(cx0) - overlap);
            const int y0 = qMax(0, int(cy0) - overlap);
            const int tw = qMin(W, int(std::ceil(cx1)) + overlap) - x0;
            const int th = qMin(H, int(std::ceil(cy1)) + overlap) - y0;

            std::vector<uint8_t> buf(size_t(tw) * th, 255);
            fz_pixmap *pix = nullptr;
            fz_device *dev = nullptr;
            fz_var(pix);
            fz_var(dev);
            bool rok = true;
            // Hairlines (vector drawings) come out as one faint pixel; give them the weight of a printed stroke.
            const float thinnest = fz_graphics_min_line_width(ctx);
            float hair = 2.0f;
#ifdef ERA_OCR_DEBUG_BUILD
            if (qEnvironmentVariableIsSet("ERA_HAIR"))
                hair = qEnvironmentVariable("ERA_HAIR").toFloat();
#endif
            if (drawing)
                fz_set_graphics_min_line_width(ctx, hair);
            fz_try(ctx)
            {
                fz_irect ib = fz_make_irect(x0, y0, x0 + tw, y0 + th);
                pix = fz_new_pixmap_with_bbox_and_data(ctx, fz_device_gray(ctx), ib, nullptr, 0, buf.data());
                fz_clear_pixmap_with_value(ctx, pix, 255);
                dev = fz_new_draw_device(ctx, fz_identity, pix);
                fz_matrix ctm = fz_concat(fz_translate(-bounds.x0, -bounds.y0), fz_scale(float(scale), float(scale)));
                fz_run_display_list(ctx, list, dev, ctm, fz_rect_from_irect(ib), nullptr);
                fz_close_device(ctx, dev);
            }
            fz_always(ctx)
            {
                fz_set_graphics_min_line_width(ctx, thinnest);
                fz_drop_device(ctx, dev);
                fz_drop_pixmap(ctx, pix);
            }
            fz_catch(ctx)
                rok = false;
            if (!rok) {
                probe.tileFailed = true;
                continue;
            }
            if (info)
                for (uint8_t g : buf)
                    ++probe.hist[g];
            // Instrument bubbles are found before line removal, which would cut their rings where leader lines join.
            QVector<QRect> bubbles;
            if (drawing)
                bubbles = findBubbles(buf, tw, th, dpi);
            // Lettering already read from its strokes is painted out.
            for (const StrokeWord &w : std::as_const(strokeWords)) {
                const QVector<QPolygonF> quads = w.rowQuads.isEmpty() ? QVector<QPolygonF>{ w.quad } : w.rowQuads;
                for (const QPolygonF &q : quads) {
                    QPolygonF d;
                    for (const QPointF &p : q)
                        d << QPointF((p.x() - qb.x()) * scale - x0, (p.y() - qb.y()) * scale - y0);
                    whiteOut(buf, tw, th, d, 0.16 * w.height * scale);
                    if (!w.rows.isEmpty())
                        for (int k = int(bubbles.size()) - 1; k >= 0; --k)
                            if (bubbles[k].contains(d.boundingRect().center().toPoint()))
                                bubbles.removeAt(k);
                }
            }
            if (drawing && o.removeLines)
                removeLongLines(buf, tw, th, qRound(dpi * 0.30)); // runs longer than 7.6 mm

            // Collect the words of the last Recognize() call. rot: 0 or 90 (buffer rotated clockwise).
            auto collect = [&](int rot, bool lineMode) {
                std::unique_ptr<tesseract::ResultIterator> it(s.api->GetIterator());
                if (!it)
                    return;
                do {
                    std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_WORD));
                    if (!t)
                        continue;
                    QString text = normalizeOcrText(QString::fromUtf8(t.get()));
                    const int an = alnumCount(text);
                    if (text.isEmpty() || an == 0)
                        continue;
                    const float conf = it->Confidence(tesseract::RIL_WORD);
#ifdef ERA_OCR_DEBUG_BUILD
                    if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
                        qWarning("word rot=%d conf=%.0f '%s'", rot, conf, qPrintable(text));
#endif
                    float minConf = lineMode ? 20.0f : (rot ? 60.0f : (drawing ? 30.0f : 10.0f));
                    if (looksLikeTag(text))
                        minConf = lineMode ? 5.0f : (rot ? 35.0f : 10.0f);
                    // On a drawing whose lettering was read from its strokes, what is left is mostly symbols.
                    if (strokeDrawing && (conf < 75 || an < 3))
                        continue;
                    if (conf < minConf)
                        continue;
                    if (rot && (text.size() < 2 || an * 2 < text.size()))
                        continue;
                    int x1, y1, x2, y2;
                    if (!it->BoundingBox(tesseract::RIL_WORD, &x1, &y1, &x2, &y2))
                        continue;
                    const QPointF corners[4] = { { double(x1), double(y1) }, { double(x2), double(y1) },
                                                 { double(x2), double(y2) }, { double(x1), double(y2) } };
                    QPolygonF dev;
                    for (const QPointF &c : corners) {
                        const QPointF u = unrotate(c, rot, tw, th);
                        dev << QPointF(u.x() + x0, u.y() + y0);
                    }
                    const QPointF centre = dev.boundingRect().center();
                    if (centre.x() < cx0 || centre.x() >= cx1 || centre.y() < cy0 || centre.y() >= cy1)
                        continue;
                    QPolygonF pq;
                    for (const QPointF &d : dev)
                        pq << QPointF(d.x() / scale + qb.x(), d.y() / scale + qb.y());
                    Candidate c;
                    c.w.text = text;
                    c.w.quad = pq;
                    c.w.confidence = conf;
                    c.w.rotation = rot;
                    c.box = pq.boundingRect();
                    c.score = (conf + 5.0) * std::sqrt(double(an)) * (rot ? 0.95 : 1.0);
                    cands.push_back(std::move(c));
                } while (it->Next(tesseract::RIL_WORD));
            };

            // Note a line that looks like lettering, and how well it read. Lines on the tile's overlap belong to
            // the neighbouring tile.
            auto noteLine = [&](const QRect &tileRect, bool vertical) {
                const QPointF c(tileRect.center().x() + x0, tileRect.center().y() + y0);
                if (!info || c.x() < cx0 || c.x() >= cx1 || c.y() < cy0 || c.y() >= cy1)
                    return;
                const Reading r = lastReading(s.api);
                SeenLine l;
                l.box = QRectF((tileRect.x() + x0) / scale + qb.x(), (tileRect.y() + y0) / scale + qb.y(),
                               tileRect.width() / scale, tileRect.height() / scale);
                l.vertical = vertical;
                l.letters = r.letters;
                l.conf = r.conf;
                probe.lines << l;
            };

            if (drawing) {
                // Engineering drawings: find text lines from glyph-sized connected components,
                // then read each line on its own (much better than page layout analysis on P&IDs).
                QVector<QRect> hLines, vLines;
                findTextLines(buf, tw, th, dpi, &hLines);
                int rw = 0, rh = 0;
                std::vector<uint8_t> rbuf;
                if (o.rotatedText) {
                    // Vertical (bottom-to-top) text becomes horizontal in the clockwise-rotated tile.
                    rbuf = rotateBuffer(buf, tw, th, 90, &rw, &rh);
                    findTextLines(rbuf, rw, rh, dpi, &vLines);
                }
#ifdef ERA_OCR_DEBUG_BUILD
                if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG")) {
                    QImage dbg(buf.data(), tw, th, tw, QImage::Format_Grayscale8);
                    QImage col = dbg.convertToFormat(QImage::Format_RGB32);
                    QPainter p(&col);
                    p.setPen(QPen(Qt::red, 3));
                    for (const QRect &r : hLines)
                        p.drawRect(r);
                    p.setPen(QPen(Qt::blue, 3));
                    for (const QRect &r : vLines) // back to tile coordinates: (x', y') -> (y', th - x')
                        p.drawRect(QRect(r.y(), th - (r.x() + r.width()), r.height(), r.width()));
                    p.end();
                    col.save(QStringLiteral("ocr_debug_p%1_t%2_%3.png").arg(pageNo).arg(tx).arg(ty));
                    qWarning("tile %d,%d: %d horizontal, %d vertical lines", tx, ty, int(hLines.size()), int(vLines.size()));
                }
#endif
                const int jobs = hLines.size() + vLines.size();
                int done = 0;
                s.api->SetPageSegMode(tesseract::PSM_SINGLE_LINE);
                s.api->SetImage(buf.data(), tw, th, 1, tw);
                s.api->SetSourceResolution(dpi);
                for (const QRect &r : hLines) {
                    if (cancel && cancel->load())
                        break;
                    const int pad = qMax(4, r.height() / 3);
                    const QRect rr = r.adjusted(-pad, -pad, pad, pad).intersected(QRect(0, 0, tw, th));
                    s.api->SetRectangle(rr.x(), rr.y(), rr.width(), rr.height());
                    if (s.api->Recognize(nullptr) == 0) {
                        collect(0, true);
                        noteLine(r, false);
                    }
                    if (pct && (++done % 32) == 0)
                        pct(int(100.0 * (step + double(done) / qMax(1, jobs)) / (nx * ny)));
                }
                if (o.rotatedText && !vLines.isEmpty()) {
                    s.api->SetImage(rbuf.data(), rw, rh, 1, rw);
                    s.api->SetSourceResolution(dpi);
                    for (const QRect &r : vLines) {
                        if (cancel && cancel->load())
                            break;
                        const int pad = qMax(4, r.height() / 3);
                        const QRect rr = r.adjusted(-pad, -pad, pad, pad).intersected(QRect(0, 0, rw, rh));
                        s.api->SetRectangle(rr.x(), rr.y(), rr.width(), rr.height());
                        if (s.api->Recognize(nullptr) == 0) {
                            collect(90, true);
                            noteLine(QRect(r.y(), th - (r.x() + r.width()), r.height(), r.width()), true);
                        }
                        if (pct && (++done % 32) == 0)
                            pct(int(100.0 * (step + double(done) / qMax(1, jobs)) / (nx * ny)));
                    }
                }
                // Instrument bubbles: read the inside of each circle on its own, re-rendered large and with the
                // ring masked off, as stacked rows (area number / function letters / loop number).
                for (const QRect &bb : bubbles) {
                    if (cancel && cancel->load())
                        break;
                    const QPointF bc(bb.center().x() + 0.5 + x0, bb.center().y() + 0.5 + y0);
                    if (bc.x() < cx0 || bc.x() >= cx1 || bc.y() < cy0 || bc.y() >= cy1)
                        continue;
                    const QRectF pr((bb.x() + x0) / scale + qb.x(), (bb.y() + y0) / scale + qb.y(),
                                    bb.width() / scale, bb.height() / scale);
                    bubbleAreas.push_back(pr);
                    const int D = 300, pad = 24;
                    const double z = D / pr.width(); // px per point
                    const int bw = D + 2 * pad, bh = qRound(pr.height() * z) + 2 * pad;
                    std::vector<uint8_t> bbuf(size_t(bw) * bh, 255);
                    fz_pixmap *bp = nullptr;
                    fz_device *bd = nullptr;
                    fz_var(bp);
                    fz_var(bd);
                    bool bok = true;
                    fz_try(ctx)
                    {
                        fz_irect ib = fz_make_irect(0, 0, bw, bh);
                        bp = fz_new_pixmap_with_bbox_and_data(ctx, fz_device_gray(ctx), ib, nullptr, 0, bbuf.data());
                        fz_clear_pixmap_with_value(ctx, bp, 255);
                        bd = fz_new_draw_device(ctx, fz_identity, bp);
                        fz_matrix m = fz_concat(fz_translate(float(-pr.x() + pad / z), float(-pr.y() + pad / z)),
                                                fz_scale(float(z), float(z)));
                        fz_run_display_list(ctx, list, bd, m, fz_rect_from_irect(ib), nullptr);
                        fz_close_device(ctx, bd);
                    }
                    fz_always(ctx)
                    {
                        fz_drop_device(ctx, bd);
                        fz_drop_pixmap(ctx, bp);
                    }
                    fz_catch(ctx)
                        bok = false;
                    if (!bok)
                        continue;
                    // Mask the ring and everything outside it, and the split line of a split bubble.
                    const double rcx = bw / 2.0, rcy = bh / 2.0, rr = 0.5 * D * 0.99;
                    for (int y = 0; y < bh; ++y) {
                        uint8_t *row = bbuf.data() + size_t(y) * bw;
                        for (int x = 0; x < bw; ++x) {
                            const double dx = x + 0.5 - rcx, dy = y + 0.5 - rcy;
                            if (dx * dx + dy * dy > rr * rr)
                                row[x] = 255;
                        }
                        int x = 0;
                        while (x < bw) {
                            if (row[x] >= 160) { ++x; continue; }
                            int e = x;
                            while (e < bw && row[e] < 160)
                                ++e;
                            if (e - x > D / 2)
                                std::fill(row + x, row + e, uint8_t(255));
                            x = e;
                        }
                    }
                    // Left-over pieces of the ring (the centre is only known to a pixel or two): drop dark
                    // components that are too large for a character or that lie along the rim.
                    {
                        std::vector<int> lab(bbuf.size(), -1);
                        std::vector<int> stack, pix;
                        for (int y0p = 0; y0p < bh; ++y0p)
                            for (int x0p = 0; x0p < bw; ++x0p) {
                                const size_t i0 = size_t(y0p) * bw + x0p;
                                if (bbuf[i0] >= 160 || lab[i0] >= 0)
                                    continue;
                                pix.clear();
                                stack.assign(1, int(i0));
                                lab[i0] = 1;
                                int minx = x0p, maxx = x0p, miny = y0p, maxy = y0p, outer = 0;
                                while (!stack.empty()) {
                                    const int i = stack.back();
                                    stack.pop_back();
                                    pix.push_back(i);
                                    const int px = i % bw, py = i / bw;
                                    minx = qMin(minx, px); maxx = qMax(maxx, px); miny = qMin(miny, py); maxy = qMax(maxy, py);
                                    const double dx = px + 0.5 - rcx, dy = py + 0.5 - rcy;
                                    if (dx * dx + dy * dy > 0.78 * 0.78 * rr * rr)
                                        ++outer;
                                    for (int j = -1; j <= 1; ++j)
                                        for (int k = -1; k <= 1; ++k) {
                                            const int nx = px + k, ny = py + j;
                                            if (nx < 0 || ny < 0 || nx >= bw || ny >= bh)
                                                continue;
                                            const size_t ni = size_t(ny) * bw + nx;
                                            if (bbuf[ni] < 160 && lab[ni] < 0) {
                                                lab[ni] = 1;
                                                stack.push_back(int(ni));
                                            }
                                        }
                                }
                                const int cw = maxx - minx + 1, ch = maxy - miny + 1;
                                const bool tooBig = cw > 0.6 * D || ch > 0.45 * D;
                                const bool rim = outer > 0.8 * pix.size() && (cw > 0.25 * D || ch > 0.25 * D
                                                                                || pix.size() < 0.002 * D * D);
                                if (tooBig || rim)
                                    for (int i : pix)
                                        bbuf[size_t(i)] = 255;
                            }
                    }
#ifdef ERA_OCR_DEBUG_BUILD
                    if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG2"))
                        QImage(bbuf.data(), bw, bh, bw, QImage::Format_Grayscale8)
                            .save(QStringLiteral("bub_%1_%2.png").arg(qRound(pr.x())).arg(qRound(pr.y())));
#endif
                    s.api->SetVariable("tessedit_char_whitelist", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-|");
                    s.api->SetPageSegMode(tesseract::PSM_SINGLE_BLOCK);
                    s.api->SetImage(bbuf.data(), bw, bh, 1, bw);
                    s.api->SetSourceResolution(qRound(z * 72));
                    QStringList rows;
                    QVector<QRectF> rowBoxes;
                    double confSum = 0;
                    if (s.api->Recognize(nullptr) == 0) {
                        std::unique_ptr<tesseract::ResultIterator> it(s.api->GetIterator());
                        if (it) {
                            do {
                                std::unique_ptr<char[]> t(it->GetUTF8Text(tesseract::RIL_TEXTLINE));
                                if (!t)
                                    continue;
                                QString text = QString::fromUtf8(t.get()).simplified().remove(QLatin1Char(' '));
                                if (alnumCount(text) == 0)
                                    continue;
                                int a1, b1, a2, b2;
                                if (!it->BoundingBox(tesseract::RIL_TEXTLINE, &a1, &b1, &a2, &b2))
                                    continue;
                                rows << text;
                                rowBoxes << QRectF(pr.x() + (a1 - pad) / z, pr.y() + (b1 - pad) / z, (a2 - a1) / z,
                                                   (b2 - b1) / z);
                                confSum += it->Confidence(tesseract::RIL_TEXTLINE);
                            } while (it->Next(tesseract::RIL_TEXTLINE));
                        }
                    }
                    s.api->SetVariable("tessedit_char_whitelist", "");
                    // Second reading, glyph by glyph; the two are combined row by row below.
                    const QVector<GlyphRow> grows = readBubbleGlyphs(s.api, bbuf, bw, bh, D, qRound(z * 72));
#ifdef ERA_OCR_DEBUG_BUILD
                    if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG")) {
                        QStringList g;
                        for (const GlyphRow &r : grows)
                            g << r.text;
                        qWarning("bubble-raw '%s' glyphs '%s' at %.1f,%.1f", qPrintable(rows.join(QLatin1Char('/'))),
                                 qPrintable(g.join(QLatin1Char('/'))), pr.center().x(), pr.center().y());
                    }
#endif
                    static const QRegularExpression letters(QStringLiteral("^[A-Z]{1,5}$"));
                    static const QRegularExpression number(QStringLiteral("^\\d{2,6}[A-Z]?$")); // loop numbers have 2+ digits
                    double conf = 0;
                    const bool blockShape = rows.size() >= 2 && rows.size() <= 3;
                    const bool glyphShape = grows.size() >= 2 && grows.size() <= 3;
                    if (glyphShape && (!blockShape || rows.size() == grows.size())) {
                        QStringList g;
                        for (const GlyphRow &r : grows)
                            g << r.text;
                        g = fixBubbleRows(g);
                        const QStringList b = blockShape ? fixBubbleRows(rows) : QStringList();
                        const int letterRow = grows.size() == 3 ? 1 : 0;
                        QStringList pick;
                        QVector<QRectF> boxes;
                        double cs = 0;
                        for (int k = 0; k < grows.size(); ++k) {
                            const QString bt = b.value(k);
                            QString t = bt;
                            if (k == letterRow) {
                                // Function letters: the word reading when it is an ISA code; otherwise the glyph
                                // reading, which keeps bare I strokes that the word reading drops or merges
                                // (TIT read as LLL, TI as T).
                                const bool glyphOk = !g[k].contains(QLatin1Char('?'));
                                if (glyphOk && !isFunctionCode(bt)
                                    && (isFunctionCode(g[k]) || bt.isEmpty() || !letters.match(bt).hasMatch()))
                                    t = g[k];
                                // The word reading lost a letter (FQI read as FQ, TIT as TT): every glyph is
                                // counted, so a valid code with one letter per glyph wins.
                                else if (glyphOk && isFunctionCode(g[k]) && g[k].size() == grows[k].glyphs
                                         && bt.size() != grows[k].glyphs)
                                    t = g[k];
                            } else if (!number.match(bt).hasMatch() && number.match(g[k]).hasMatch()) {
                                t = g[k]; // digits: the word reading unless it failed
                            }
                            pick << t;
                            const QRect gb = grows[k].box;
                            boxes << QRectF(pr.x() + (gb.x() - pad) / z, pr.y() + (gb.y() - pad) / z, gb.width() / z,
                                            gb.height() / z);
                            cs += grows[k].conf;
                        }
                        if (blockShape) {
                            conf = confSum / rows.size();
                            if (pick != b) // a row came from the glyph reading
                                conf = qMax(conf, cs / grows.size());
                            rowBoxes = blockShape && rowBoxes.size() == pick.size() ? rowBoxes : boxes;
                        } else {
                            conf = cs / grows.size();
                            rowBoxes = boxes;
                        }
                        rows = pick;
                    } else {
                        if (!blockShape)
                            continue;
                        rows = fixBubbleRows(rows);
                        conf = confSum / rows.size();
                    }
                    const int li = rows.size() == 3 ? 1 : 0;
                    if (!letters.match(rows[li]).hasMatch() || !number.match(rows.last()).hasMatch()
                        || (rows.size() == 3 && !number.match(rows[0]).hasMatch()))
                        continue;
                    if (conf < 25)
                        continue;
#ifdef ERA_OCR_DEBUG_BUILD
                    if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
                        qWarning("bubble conf=%.0f '%s' at %.1f,%.1f d=%.1f", conf, qPrintable(rows.join(QLatin1Char('/'))),
                                 pr.center().x(), pr.center().y(), pr.width());
#endif
                    // The tag is one phrase ("PIT 002", "240 PIT 214") that keeps its rows: the text layer
                    // writes every row on one shared line (see writeLayer), so viewers that rebuild lines from
                    // positions (PDF-XChange, Edge) cannot join a row with the row of a neighbouring bubble.
                    ++bubbleGroup;
                    QRectF area;
                    for (const QRectF &r : std::as_const(rowBoxes))
                        area |= r;
                    {
                        Candidate c;
                        c.w.text = rows.join(QLatin1Char(' '));
                        c.w.quad = QPolygonF({ area.topLeft(), area.topRight(), area.bottomRight(), area.bottomLeft() });
                        c.w.confidence = float(conf);
                        c.w.rotation = 0;
                        c.w.rows = rows;
                        for (int k = 0; k < rows.size(); ++k) {
                            QRectF r = rowBoxes.size() == rows.size()
                                           ? rowBoxes[k]
                                           : QRectF(area.x(), area.y() + area.height() * k / rows.size(), area.width(),
                                                    area.height() / rows.size());
                            c.w.rowQuads << QPolygonF({ r.topLeft(), r.topRight(), r.bottomRight(), r.bottomLeft() });
                        }
                        c.box = area;
                        c.score = 1e6;
                        c.bubble = true;
                        c.group = bubbleGroup;
                        cands.push_back(std::move(c));
                    }
                }
                // Second opinion: Tesseract's own sparse-text layout on the whole tile. Overlaps with the
                // line readings are resolved below by confidence.
                // Not needed where the lettering was read from its strokes.
                if (!strokeDrawing && !(cancel && cancel->load())) {
                    s.api->SetPageSegMode(tesseract::PSM_SPARSE_TEXT);
                    s.api->SetImage(buf.data(), tw, th, 1, tw);
                    s.api->SetSourceResolution(dpi);
                    if (s.api->Recognize(nullptr) == 0)
                        collect(0, false);
                }
                ++step;
                if (pct)
                    pct(int(100.0 * step / (nx * ny)));
            } else {
                s.api->SetPageSegMode(tesseract::PSM_AUTO);
                s.api->SetImage(buf.data(), tw, th, 1, tw);
                s.api->SetSourceResolution(dpi);
                if (s.api->Recognize(nullptr) == 0)
                    collect(0, false);
                if (info) {
                    // Lines the page layout step passed over are tried on their own, for the page report only.
                    QVector<QRect> lines;
                    findTextLines(buf, tw, th, dpi, &lines);
                    s.api->SetPageSegMode(tesseract::PSM_SINGLE_LINE);
                    int tried = 0;
                    for (const QRect &r : std::as_const(lines)) {
                        const QRectF pr((r.x() + x0) / scale + qb.x(), (r.y() + y0) / scale + qb.y(), r.width() / scale,
                                        r.height() / scale);
                        const bool read = std::any_of(cands.begin(), cands.end(),
                                                      [&](const Candidate &c) { return sameSpot(pr, c.box); });
                        if (read || tried >= 60 || (cancel && cancel->load()))
                            continue;
                        ++tried;
                        const int pad = qMax(4, r.height() / 3);
                        const QRect rr = r.adjusted(-pad, -pad, pad, pad).intersected(QRect(0, 0, tw, th));
                        s.api->SetRectangle(rr.x(), rr.y(), rr.width(), rr.height());
                        if (s.api->Recognize(nullptr) == 0)
                            noteLine(r, false);
                    }
                }
                ++step;
                if (pct)
                    pct(int(100.0 * step / (nx * ny)));
            }
        }
    }
    // Inside an instrument bubble the bubble reading is the only one kept.
    cands.erase(std::remove_if(cands.begin(), cands.end(), [&](const Candidate &c) {
                    if (c.bubble)
                        return false;
                    const QPointF ctr = c.box.center();
                    for (const QRectF &b : bubbleAreas)
                        if (b.contains(ctr))
                            return true;
                    return false;
                }), cands.end());
    // Words the page already has as text: keep the page's own text and drop OCR readings of it.
    {
        struct ExWord { QRectF box; QString raw; };
        QVector<ExWord> ex;
        ExWord cur;
        for (int i = 0; i <= existingText.size(); ++i) {
            const bool end = i == existingText.size() || existingText[i].isSpace() || i >= existingQuads.size();
            if (end) {
                if (!cur.box.isEmpty())
                    ex.push_back(cur);
                cur = ExWord();
                continue;
            }
            cur.box |= existingQuads[i].boundingRect();
            cur.raw += existingText[i];
        }
        if (!ex.isEmpty()) {
            cands.erase(std::remove_if(cands.begin(), cands.end(), [&](const Candidate &c) {
                            const double area = polyArea(c.box);
                            if (area <= 0)
                                return false;
                            if (c.bubble) {
                                // A bubble the page already spells out (an earlier OCR, or real text).
                                QVector<const ExWord *> in;
                                for (const ExWord &e : ex)
                                    if (c.box.contains(e.box.center()))
                                        in.push_back(&e);
                                std::sort(in.begin(), in.end(), [](const ExWord *a, const ExWord *b) {
                                    return a->box.top() < b->box.top() - 0.3 * a->box.height()
                                           || (qAbs(a->box.top() - b->box.top()) <= 0.3 * a->box.height()
                                               && a->box.left() < b->box.left());
                                });
                                // Only clean text counts: exactly the bubble's rows as words ("HV", "0311"). Garbled
                                // text from CAD exports ("' FQI >") cannot be searched, so the reading is kept.
                                QStringList have;
                                for (const ExWord *e : in)
                                    have << e->raw;
#ifdef ERA_OCR_DEBUG_BUILD
                                if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG"))
                                    qWarning("bubble-dedupe '%s' page has '%s'", qPrintable(c.w.text), qPrintable(have.join(QLatin1Char('|'))));
#endif
                                return !have.isEmpty() && have == c.w.text.split(QLatin1Char(' '));
                            }
                            double covered = 0;
                            for (const ExWord &e : ex)
                                covered += polyArea(e.box.intersected(c.box));
                            return covered > 0.5 * area;
                        }),
                        cands.end());
        }
    }
    // Resolve overlaps between orientations: keep the better-scoring reading.
    std::sort(cands.begin(), cands.end(), [](const Candidate &a, const Candidate &b) { return a.score > b.score; });
    std::vector<const Candidate *> kept;
    kept.reserve(cands.size());
    for (const Candidate &c : cands) {
        bool clash = false;
        for (const Candidate *k : kept) {
            const QRectF in = k->box.intersected(c.box);
            const double a = polyArea(in);
            const double limit = k->w.rotation == c.w.rotation ? 0.5 : 0.35;
            if (a > limit * qMin(polyArea(k->box), polyArea(c.box))) {
                clash = true;
                break;
            }
        }
        if (!clash)
            kept.push_back(&c);
    }
    // Write in reading order: orientation, then line, then position along the line.
    std::sort(kept.begin(), kept.end(), [](const Candidate *a, const Candidate *b) {
        if (a->w.rotation != b->w.rotation)
            return a->w.rotation < b->w.rotation;
        const QPointF ca = a->box.center(), cb = b->box.center();
        if (a->w.rotation == 0) {
            const double tol = 0.5 * qMin(a->box.height(), b->box.height());
            if (std::abs(ca.y() - cb.y()) > tol)
                return ca.y() < cb.y();
            return ca.x() < cb.x();
        }
        const double tol = 0.5 * qMin(a->box.width(), b->box.width());
        if (std::abs(ca.x() - cb.x()) > tol)
            return ca.x() < cb.x();
        return ca.y() > cb.y();
    });
    // A bubble's words stay together, in row order, so "240 PIT 214" reads as one phrase in any viewer.
    result.reserve(int(kept.size()));
    QSet<int> emitted;
    for (const Candidate *k : kept) {
        if (k->group < 0) {
            result.push_back(k->w);
            continue;
        }
        if (emitted.contains(k->group))
            continue;
        emitted.insert(k->group);
        std::vector<const Candidate *> g;
        for (const Candidate *o : kept)
            if (o->group == k->group)
                g.push_back(o);
        std::sort(g.begin(), g.end(), [](const Candidate *a, const Candidate *b) { return a->box.y() < b->box.y(); });
        for (const Candidate *o : g)
            result.push_back(o->w);
    }
    if (drawing) {
        joinLineSizes(result);
        if (!(cancel && cancel->load()))
            rereadLineNumbers(s, ctx, list, result, cancel);
    }
    cleanCodes(result);
    if (info && !(cancel && cancel->load())) {
        qint64 letters = 0, trusted = 0, unreadLetters = 0;
        double confSum = 0, shortSum = 0;
        qint64 shortLetters = 0;
        QVector<QRectF> read;
        for (const OcrWord &w : std::as_const(result)) {
            const int an = alnumCount(w.text);
            if (an >= 3) { // stray dots and symbols read as a letter or two do not count against the page
                letters += an;
                confSum += an * double(w.confidence);
            } else {
                shortLetters += an;
                shortSum += an * double(w.confidence);
            }
            const QRectF b = w.quad.boundingRect();
            read << b;
            if (w.confidence < kWeakWord && an >= 2)
                info->areas << w.quad;
        }
        if (!letters) {
            letters = shortLetters;
            confSum = shortSum;
        }
        for (const QChar c : std::as_const(existingText))
            trusted += c.isLetterOrNumber() ? 1 : 0;
        for (const StrokeWord &w : std::as_const(strokeWords))
            trusted += alnumCount(w.text);
        for (const SeenLine &l : std::as_const(probe.lines)) {
            // Symbols also form "lines", but they give one or two letters at most, or none.
            if (strokeDrawing || l.letters < 3 || qMax(l.box.width(), l.box.height()) < 1.8 * qMin(l.box.width(), l.box.height()))
                continue;
            const bool known = std::any_of(read.begin(), read.end(), [&](const QRectF &b) { return sameSpot(l.box, b); })
                               || std::any_of(existingQuads.begin(), existingQuads.end(), [&](const QPolygonF &q) {
                                      return l.box.contains(q.boundingRect().center());
                                  });
            if (known)
                continue;
            ++info->unread;
            unreadLetters += l.letters;
            info->areas << QPolygonF({ l.box.topLeft(), l.box.topRight(), l.box.bottomRight(), l.box.bottomLeft() });
        }
        info->words = int(result.size() + strokeWords.size());
        info->scanDpi = scanResolution(ctx, list, bounds);
        ratePage(info, probe, letters, confSum, trusted, unreadLetters, false);
        if (info->needsAttention())
            explainPage(s, ctx, list, qb, o, probe, info);
        describePage(info, probe, false);
    }
    fz_drop_display_list(ctx, list);
    for (const StrokeWord &w : std::as_const(strokeWords)) {
        OcrWord x;
        x.text = w.text;
        x.quad = w.quad;
        x.confidence = 99;
        x.rotation = std::abs(w.angle) <= 45 ? 0 : (w.angle < 0 ? 90 : 270);
        x.rows = w.rows;
        x.rowQuads = w.rowQuads;
        result.push_back(std::move(x));
    }
    return result;
}

QVector<OcrWord> OcrEngine::recognizePage(fz_context *ctx, fz_document *doc, int page, const OcrOptions &o,
                                          const std::atomic<bool> *cancel, QString *error,
                                          const std::function<void(int)> &pct)
{
    std::lock_guard<std::mutex> lock(g_ocrMutex);
    TessSession s(ctx, o);
    if (!s.ok()) {
        if (error)
            *error = s.error;
        return {};
    }
    return recognizeWithSession(s, ctx, doc, page, o, cancel, error, pct);
}

// ---------------------------------------------------------------------------
// Invisible text layer

static pdf_obj *createGlyphlessFont(fz_context *ctx, pdf_document *doc, const QString &tessdata)
{
    Q_UNUSED(tessdata);
    // Our own glyph-less font (tools/make_glyphless_font.py): 1000 units per em and one glyph 500 x 1000
    // from the baseline up, with matching ascent in every table, so highlights match the OCR boxes.
    const QByteArray ttf = QByteArray::fromRawData(reinterpret_cast<const char *>(kGlyphlessFont), int(kGlyphlessFontSize));
    pdf_obj *type0 = nullptr;
    fz_buffer *buf = nullptr;
    fz_var(buf);
    fz_var(type0);
    fz_try(ctx)
    {
        if (ttf.isEmpty()) {
            // Fallback: base-14 font; invisible text still searchable for Latin scripts.
            pdf_obj *font = pdf_new_dict(ctx, doc, 4);
            pdf_dict_put(ctx, font, PDF_NAME(Type), PDF_NAME(Font));
            pdf_dict_put(ctx, font, PDF_NAME(Subtype), PDF_NAME(Type1));
            pdf_dict_put_name(ctx, font, PDF_NAME(BaseFont), "Helvetica");
            pdf_dict_put(ctx, font, PDF_NAME(Encoding), PDF_NAME(WinAnsiEncoding));
            type0 = pdf_add_object_drop(ctx, doc, font);
        } else {
            // Glyph-less TrueType (same approach as Tesseract's PDF renderer): every CID maps to GID 1,
            // ToUnicode is the identity, so CID == UTF-16 code unit.
            buf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>(ttf.constData()),
                                                 size_t(ttf.size()));
            pdf_obj *ff = pdf_add_stream(ctx, doc, buf, nullptr, 0);
            pdf_dict_put_int(ctx, ff, PDF_NAME(Length1), ttf.size());
            fz_drop_buffer(ctx, buf);
            buf = nullptr;

            std::vector<unsigned char> map(2 * 65536);
            for (size_t i = 0; i < 65536; ++i) {
                map[2 * i] = 0;
                map[2 * i + 1] = 1;
            }
            buf = fz_new_buffer_from_copied_data(ctx, map.data(), map.size());
            pdf_obj *cidmap = pdf_add_stream(ctx, doc, buf, nullptr, 0);
            fz_drop_buffer(ctx, buf);
            buf = nullptr;

            static const char *cmap =
                "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n"
                "/CIDSystemInfo << /Registry (Adobe) /Ordering (UCS) /Supplement 0 >> def\n"
                "/CMapName /Adobe-Identity-UCS def\n/CMapType 2 def\n"
                "1 begincodespacerange\n<0000> <FFFF>\nendcodespacerange\n"
                "1 beginbfrange\n<0000> <FFFF> <0000>\nendbfrange\n"
                "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
            buf = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>(cmap), strlen(cmap));
            pdf_obj *tounicode = pdf_add_stream(ctx, doc, buf, nullptr, 0);
            fz_drop_buffer(ctx, buf);
            buf = nullptr;

            pdf_obj *fd = pdf_new_dict(ctx, doc, 10);
            pdf_dict_put(ctx, fd, PDF_NAME(Type), PDF_NAME(FontDescriptor));
            pdf_dict_put_name(ctx, fd, PDF_NAME(FontName), "GlyphLessFont");
            pdf_dict_put_int(ctx, fd, PDF_NAME(Flags), 5);
            pdf_dict_put_rect(ctx, fd, PDF_NAME(FontBBox), fz_make_rect(0, 0, 500, 1000));
            pdf_dict_put_int(ctx, fd, PDF_NAME(ItalicAngle), 0);
            pdf_dict_put_int(ctx, fd, PDF_NAME(Ascent), 1000);
            pdf_dict_put_int(ctx, fd, PDF_NAME(Descent), 0);
            pdf_dict_put_int(ctx, fd, PDF_NAME(CapHeight), 1000);
            pdf_dict_put_int(ctx, fd, PDF_NAME(StemV), 80);
            pdf_dict_put(ctx, fd, PDF_NAME(FontFile2), ff);
            pdf_obj *fdRef = pdf_add_object_drop(ctx, doc, fd);

            pdf_obj *cid = pdf_new_dict(ctx, doc, 8);
            pdf_dict_put(ctx, cid, PDF_NAME(Type), PDF_NAME(Font));
            pdf_dict_put(ctx, cid, PDF_NAME(Subtype), PDF_NAME(CIDFontType2));
            pdf_dict_put_name(ctx, cid, PDF_NAME(BaseFont), "GlyphLessFont");
            pdf_obj *csi = pdf_dict_put_dict(ctx, cid, PDF_NAME(CIDSystemInfo), 3);
            pdf_dict_put_string(ctx, csi, PDF_NAME(Registry), "Adobe", 5);
            pdf_dict_put_string(ctx, csi, PDF_NAME(Ordering), "Identity", 8);
            pdf_dict_put_int(ctx, csi, PDF_NAME(Supplement), 0);
            pdf_dict_put(ctx, cid, PDF_NAME(FontDescriptor), fdRef);
            pdf_dict_put_int(ctx, cid, PDF_NAME(DW), 500);
            pdf_dict_put(ctx, cid, PDF_NAME(CIDToGIDMap), cidmap);
            pdf_obj *cidRef = pdf_add_object_drop(ctx, doc, cid);

            pdf_obj *t0 = pdf_new_dict(ctx, doc, 6);
            pdf_dict_put(ctx, t0, PDF_NAME(Type), PDF_NAME(Font));
            pdf_dict_put(ctx, t0, PDF_NAME(Subtype), PDF_NAME(Type0));
            pdf_dict_put_name(ctx, t0, PDF_NAME(BaseFont), "GlyphLessFont");
            pdf_dict_put(ctx, t0, PDF_NAME(Encoding), PDF_NAME(Identity_H));
            pdf_obj *arr = pdf_dict_put_array(ctx, t0, PDF_NAME(DescendantFonts), 1);
            pdf_array_push(ctx, arr, cidRef);
            pdf_dict_put(ctx, t0, PDF_NAME(ToUnicode), tounicode);
            type0 = pdf_add_object_drop(ctx, doc, t0);

            pdf_drop_obj(ctx, ff);
            pdf_drop_obj(ctx, cidmap);
            pdf_drop_obj(ctx, tounicode);
            pdf_drop_obj(ctx, fdRef);
            pdf_drop_obj(ctx, cidRef);
        }
    }
    fz_catch(ctx)
    {
        fz_drop_buffer(ctx, buf);
        pdf_drop_obj(ctx, type0);
        return nullptr;
    }
    return type0;
}

// Page dictionary mark of the reader that wrote the hidden text; raised when the reader learns something new.
constexpr int kOcrVersion = 2;

static bool writeLayer(fz_context *ctx, pdf_document *doc, int pageNo, const QVector<OcrWord> &words,
                       pdf_obj *fontRef, bool unicodeFont, QString *error)
{
    if (words.isEmpty())
        return true;
    pdf_page *page = nullptr;
    fz_buffer *buf = nullptr;
    pdf_obj *q1 = nullptr;
    pdf_obj *q2 = nullptr;
    fz_var(page);
    fz_var(buf);
    fz_var(q1);
    fz_var(q2);
    bool ok = true;

    // Prepare the word strings outside fz_try.
    // A word is one run; a stacked tag is one run per row, all on the baseline of its last row.
    struct Run { QByteArray hex; int units; fz_point ll, lr, ul; };
    struct W { std::vector<Run> runs; };
    auto hexOf = [unicodeFont](const QString &t, int *units) {
        QByteArray hex;
        if (unicodeFont) {
            for (QChar c : t)
                hex += QByteArray::number(c.unicode() | 0x10000, 16).mid(1).toUpper();
            *units = int(t.size());
        } else {
            const QByteArray l1 = t.toLatin1();
            hex = l1.toHex().toUpper();
            *units = int(l1.size());
        }
        return hex;
    };
    auto runOf = [&](const QString &t, const QPolygonF &q) {
        Run r;
        r.hex = hexOf(t, &r.units);
        r.ul = fz_make_point(float(q[0].x()), float(q[0].y()));
        r.lr = fz_make_point(float(q[2].x()), float(q[2].y()));
        r.ll = fz_make_point(float(q[3].x()), float(q[3].y()));
        return r;
    };
    std::vector<W> ws;
    ws.reserve(size_t(words.size()));
    for (const OcrWord &w : words) {
        W x;
        if (!w.rows.isEmpty() && w.rows.size() == w.rowQuads.size()) {
            for (int k = 0; k < w.rows.size(); ++k)
                if (w.rowQuads[k].size() == 4 && !w.rows[k].isEmpty())
                    x.runs.push_back(runOf(w.rows[k], w.rowQuads[k]));
        } else if (w.quad.size() == 4) {
            x.runs.push_back(runOf(w.text, w.quad));
        }
        if (!x.runs.empty() && x.runs.front().units > 0)
            ws.push_back(std::move(x));
    }

    fz_try(ctx)
    {
        page = pdf_load_page(ctx, doc, pageNo);
        fz_rect mediabox;
        fz_matrix pageCtm;
        pdf_page_transform(ctx, page, &mediabox, &pageCtm);
        const fz_matrix inv = fz_invert_matrix(pageCtm);

        buf = fz_new_buffer(ctx, 4096);
        fz_append_string(ctx, buf, "\nQ\nq\n% PDF ERA OCR text layer\nBT\n3 Tr\n");
        const char *space = unicodeFont ? "0020" : "20";
        for (const W &w : ws) {
            // The line: direction and baseline of the last run (a tag's bottom row).
            const Run &base = w.runs.back();
            const fz_point bll = fz_transform_point(base.ll, inv);
            const fz_point blr = fz_transform_point(base.lr, inv);
            const float bx = blr.x - bll.x, by = blr.y - bll.y;
            const float blen = std::sqrt(bx * bx + by * by);
            if (blen < 0.1f)
                continue;
            const float c = bx / blen, s = by / blen;
            bool first = true;
            for (const Run &r : w.runs) {
                const fz_point ll = fz_transform_point(r.ll, inv);
                const fz_point lr = fz_transform_point(r.lr, inv);
                const fz_point ul = fz_transform_point(r.ul, inv);
                // Along the line and up from it: a row above the baseline gets a font as tall as from the
                // baseline to its top, so the run stays on the line and its glyphs still reach the row.
                const float ox = (ll.x - bll.x) * c + (ll.y - bll.y) * s;
                const float width = (lr.x - ll.x) * c + (lr.y - ll.y) * s;
                const float height = -(ul.x - bll.x) * s + (ul.y - bll.y) * c;
                if (width < 0.1f || height < 0.1f || r.units <= 0)
                    continue;
                const float fs = height;
                float tz = 100.0f * width / (r.units * 0.5f * fs);
                if (!unicodeFont)
                    tz = 100.0f * width / (r.units * 0.55f * fs);
                if (!first) // A space with no width joins the rows into one phrase.
                    fz_append_printf(ctx, buf, "1 Tz <%s> Tj\n", space);
                fz_append_printf(ctx, buf, "/FERAOCR %g Tf %g Tz %g %g %g %g %g %g Tm <%s> Tj\n", fs, tz, c, s, -s, c,
                                 bll.x + ox * c, bll.y + ox * s, r.hex.constData());
                first = false;
            }
        }
        fz_append_string(ctx, buf, "ET\nQ\n");

        pdf_obj *pageObj = page->obj;
        // Resources / Font
        pdf_obj *res = pdf_dict_get(ctx, pageObj, PDF_NAME(Resources));
        if (!res) {
            pdf_obj *inh = pdf_dict_get_inheritable(ctx, pageObj, PDF_NAME(Resources));
            res = inh ? pdf_deep_copy_obj(ctx, inh) : pdf_new_dict(ctx, doc, 2);
            pdf_dict_put_drop(ctx, pageObj, PDF_NAME(Resources), res);
        }
        pdf_obj *fonts = pdf_dict_get(ctx, res, PDF_NAME(Font));
        if (!fonts)
            fonts = pdf_dict_put_dict(ctx, res, PDF_NAME(Font), 2);
        pdf_dict_puts(ctx, fonts, "FERAOCR", fontRef);
        pdf_dict_puts_drop(ctx, pageObj, "ERAOcrVersion", pdf_new_int(ctx, kOcrVersion));

        // Contents: [q-stream, original..., our stream]
        fz_buffer *qb = fz_new_buffer_from_copied_data(ctx, reinterpret_cast<const unsigned char *>("q\n"), 2);
        fz_try(ctx)
            q1 = pdf_add_stream(ctx, doc, qb, nullptr, 0);
        fz_always(ctx)
            fz_drop_buffer(ctx, qb);
        fz_catch(ctx)
            fz_rethrow(ctx);
        q2 = pdf_add_stream(ctx, doc, buf, nullptr, 0);
        pdf_obj *contents = pdf_dict_get(ctx, pageObj, PDF_NAME(Contents));
        pdf_obj *arr = pdf_new_array(ctx, doc, 4);
        pdf_array_push(ctx, arr, q1);
        if (pdf_is_array(ctx, contents)) {
            const int n = pdf_array_len(ctx, contents);
            for (int i = 0; i < n; ++i)
                pdf_array_push(ctx, arr, pdf_array_get(ctx, contents, i));
        } else if (contents) {
            pdf_array_push(ctx, arr, contents);
        }
        pdf_array_push(ctx, arr, q2);
        pdf_dict_put_drop(ctx, pageObj, PDF_NAME(Contents), arr);
    }
    fz_always(ctx)
    {
        pdf_drop_obj(ctx, q1);
        pdf_drop_obj(ctx, q2);
        fz_drop_buffer(ctx, buf);
        fz_drop_page(ctx, reinterpret_cast<fz_page *>(page));
    }
    fz_catch(ctx)
    {
        ok = false;
        if (error)
            *error = lastError(ctx);
    }
    return ok;
}

bool OcrEngine::writeTextLayer(fz_context *ctx, pdf_document *doc, int page, const QVector<OcrWord> &words,
                               const QString &tessdata, QString *error)
{
    pdf_obj *font = createGlyphlessFont(ctx, doc, tessdata);
    if (!font) {
        if (error)
            *error = QStringLiteral("Cannot create OCR font");
        return false;
    }
    const bool unicode = true;
    const bool ok = writeLayer(ctx, doc, page, words, font, unicode, error);
    pdf_drop_obj(ctx, font);
    return ok;
}

// Hidden text from an earlier OCR (render mode 3 or 7: invisible, or clip only) is removed before the page is
// read, so its misreadings neither stay searchable nor stop PDF ERA from reading the lettering itself. Visible
// text (CAD text, typed notes) is kept. Returns the number of characters removed.
static int stripHiddenText(fz_context *ctx, pdf_document *doc, int pageNo)
{
    int removed = 0;
    pdf_page *page = nullptr;
    fz_var(page);
    fz_try(ctx)
    {
        page = pdf_load_page(ctx, doc, pageNo);
        // Quick look first: no "3 Tr" / "7 Tr" in the page or its forms means nothing to rewrite.
        static const QRegularExpression trRe(QStringLiteral("(^|[\\s\\]>)])[37]\\s+Tr\\b"));
        auto streamHas = [&](pdf_obj *st) {
            bool found = false;
            fz_buffer *b = nullptr;
            fz_var(b);
            fz_try(ctx)
            {
                b = pdf_load_stream(ctx, st);
                unsigned char *data = nullptr;
                const size_t len = fz_buffer_storage(ctx, b, &data);
                found = trRe.match(QString::fromLatin1(reinterpret_cast<const char *>(data), int(len))).hasMatch();
            }
            fz_always(ctx)
                fz_drop_buffer(ctx, b);
            fz_catch(ctx) {}
            return found;
        };
        bool hidden = false;
        pdf_obj *contents = pdf_dict_get(ctx, page->obj, PDF_NAME(Contents));
        if (pdf_is_array(ctx, contents)) {
            for (int i = 0; i < pdf_array_len(ctx, contents) && !hidden; ++i)
                hidden = streamHas(pdf_array_get(ctx, contents, i));
        } else if (contents) {
            hidden = streamHas(contents);
        }
        pdf_obj *xo = pdf_dict_getl(ctx, page->obj, PDF_NAME(Resources), PDF_NAME(XObject), nullptr);
        for (int i = 0; i < pdf_dict_len(ctx, xo) && !hidden; ++i) {
            pdf_obj *f = pdf_dict_get_val(ctx, xo, i);
            if (pdf_name_eq(ctx, pdf_dict_get(ctx, f, PDF_NAME(Subtype)), PDF_NAME(Form)))
                hidden = streamHas(f);
        }
        if (hidden) {
            pdf_sanitize_filter_options so = {};
            so.opaque = &removed;
            so.text_filter = [](fz_context *, void *opaque, int *, int, fz_matrix, fz_matrix, fz_rect, int tr, float,
                                float) -> int {
                if (tr == 3 || tr == 7) {
                    ++*static_cast<int *>(opaque);
                    return 1;
                }
                return 0;
            };
            pdf_filter_factory list[2] = { { pdf_new_sanitize_filter, &so }, { nullptr, nullptr } };
            pdf_filter_options fo = {};
            fo.recurse = 1;
            fo.filters = list;
            fo.newlines = 1;
            pdf_filter_page_contents(ctx, doc, page, &fo);
        }
    }
    fz_always(ctx)
        fz_drop_page(ctx, reinterpret_cast<fz_page *>(page));
    fz_catch(ctx)
    {
        qWarning("PDF ERA: could not remove earlier OCR text on page %d", pageNo + 1);
    }
    return removed;
}

static QVector<StrokeWord> strokeWordsOf(fz_context *ctx, fz_document *doc, int pageNo)
{
    fz_display_list *list = nullptr;
    fz_page *page = nullptr;
    fz_var(list);
    fz_var(page);
    fz_try(ctx)
    {
        page = fz_load_page(ctx, doc, pageNo);
        list = fz_new_display_list_from_page_contents(ctx, page);
    }
    fz_always(ctx)
        fz_drop_page(ctx, page);
    fz_catch(ctx)
        return {};
    const QVector<StrokeWord> w = readStrokeText(ctx, list, isInstrumentCode);
    fz_drop_display_list(ctx, list);
    return w;
}

// The page as OCR would see it, with only a sample of its lines read.
static OcrPageResult checkPage(TessSession &s, fz_context *ctx, fz_document *doc, int pageNo, const OcrOptions &o,
                               const std::atomic<bool> *cancel)
{
    OcrPageResult res;
    res.page = pageNo;
    QString existing;
    QVector<QPolygonF> existingQuads;
    fz_page *page = nullptr;
    fz_display_list *list = nullptr;
    fz_rect bounds = fz_empty_rect;
    fz_var(page);
    fz_var(list);
    fz_var(bounds);
    fz_try(ctx)
    {
        page = fz_load_page(ctx, doc, pageNo);
        bounds = fz_bound_page(ctx, page);
        extractPageContentText(ctx, page, &existing, &existingQuads, nullptr);
        list = fz_new_display_list_from_page_contents(ctx, page);
    }
    fz_always(ctx)
        fz_drop_page(ctx, page);
    fz_catch(ctx)
    {
        res.status = OcrPageResult::Poor;
        res.reasons << QStringLiteral("The page could not be opened: %1").arg(lastError(ctx));
        return res;
    }
    const QRectF qb(bounds.x0, bounds.y0, bounds.x1 - bounds.x0, bounds.y1 - bounds.y0);
    const bool drawing = o.mode == OcrOptions::Drawing;
    const QVector<StrokeWord> strokes = readStrokeText(ctx, list, isInstrumentCode);
    res.scanDpi = scanResolution(ctx, list, bounds);

    // The whole page at 200 dpi (less for very large sheets) shows where the lettering is.
    PageProbe probe;
    const double dpi = qMin(200.0, 72.0 * std::sqrt(9.0e7 / qMax(1.0, qb.width() * qb.height())));
    std::vector<uint8_t> buf;
    int w = 0, h = 0;
    QVector<SeenLine> lines;
    if (!drawArea(ctx, list, qb, dpi, drawing ? 1.2f : 1.0f, &buf, &w, &h)) {
        probe.tileFailed = true;
    } else {
        for (uint8_t g : buf)
            ++probe.hist[g];
        const double k = dpi / 72.0;
        for (const StrokeWord &sw : strokes) {
            for (const QPolygonF &q : sw.rowQuads.isEmpty() ? QVector<QPolygonF>{ sw.quad } : sw.rowQuads) {
                QPolygonF d;
                for (const QPointF &p : q)
                    d << QPointF((p.x() - qb.x()) * k, (p.y() - qb.y()) * k);
                whiteOut(buf, w, h, d, 0.16 * sw.height * k);
            }
        }
        // Light print is darkened to find its lines; Tesseract adapts to it by itself.
        const int paper = paperLevel(probe.hist), inkAt = inkLevel(probe.hist);
        if (paper >= 170 && inkAt > 110 && paper - inkAt >= 8)
            for (uint8_t &g : buf)
                g = uint8_t(qBound(0, (int(g) - inkAt) * 255 / (paper - inkAt), 255));
        if (drawing && o.removeLines)
            removeLongLines(buf, w, h, qRound(dpi * 0.30));
        auto add = [&](const QRect &r, bool vertical) {
            SeenLine l;
            l.box = QRectF(r.x() / k + qb.x(), r.y() / k + qb.y(), r.width() / k, r.height() / k);
            l.vertical = vertical;
            if (qMax(l.box.width(), l.box.height()) < 1.8 * qMin(l.box.width(), l.box.height()))
                return;
            for (const QPolygonF &q : std::as_const(existingQuads))
                if (l.box.contains(q.boundingRect().center()))
                    return;
            lines << l;
        };
        QVector<QRect> hl, vl;
        findTextLines(buf, w, h, qRound(dpi), &hl);
        for (const QRect &r : std::as_const(hl))
            add(r, false);
        {
            int rw = 0, rh = 0;
            const std::vector<uint8_t> rb = rotateBuffer(buf, w, h, 90, &rw, &rh);
            findTextLines(rb, rw, rh, qRound(dpi), &vl);
            for (const QRect &r : std::as_const(vl))
                add(QRect(r.y(), h - (r.x() + r.width()), r.height(), r.width()), true);
        }
    }

    // Read up to 30 of them, spread over the page.
    std::sort(lines.begin(), lines.end(), [](const SeenLine &a, const SeenLine &b) {
        return a.box.y() != b.box.y() ? a.box.y() < b.box.y() : a.box.x() < b.box.x();
    });
    qint64 letters = 0, trusted = 0;
    double confSum = 0;
    const int sample = qMin(30, int(lines.size()));
    for (int i = 0; i < sample && !(cancel && cancel->load()); ++i) {
        SeenLine l = lines[int(qint64(i) * lines.size() / sample)];
        Reading r = readLine(s, ctx, list, l.box, l.vertical ? 90 : 0, o);
        // Upright tags also form short vertical "lines", so a vertical one counts only when it is real lettering:
        // it reads well upwards, or downwards. Documents are read both ways, drawings only upwards.
        if (l.vertical && r.conf < 70) {
            const Reading down = readLine(s, ctx, list, l.box, 270, o);
            if (down.conf < 70 || down.letters < 3)
                continue;
            if (!drawing)
                r = down;
        }
        l.letters = r.letters;
        l.conf = r.conf;
        probe.lines << l;
        if (r.letters < 3 || strokes.size() >= 40)
            continue;
        ++res.words;
        letters += r.letters;
        confSum += r.letters * r.conf;
        if (r.conf < kWeakWord)
            res.areas << QPolygonF({ l.box.topLeft(), l.box.topRight(), l.box.bottomRight(), l.box.bottomLeft() });
    }
    for (const QChar c : std::as_const(existing))
        trusted += c.isLetterOrNumber() ? 1 : 0;
    for (const StrokeWord &sw : strokes)
        trusted += alnumCount(sw.text);
    if (!(cancel && cancel->load())) {
        ratePage(&res, probe, letters, confSum, trusted, 0, true);
        if (res.needsAttention())
            explainPage(s, ctx, list, qb, o, probe, &res);
        describePage(&res, probe, true);
    }
    fz_drop_display_list(ctx, list);
    return res;
}

OcrReport OcrEngine::checkFile(const QString &input, const OcrOptions &oIn, const std::atomic<bool> *cancel,
                               const Progress &progress)
{
    OcrReport rep;
    rep.checkOnly = true;
    OcrOptions o = oIn;
    if (o.tessdata.isEmpty())
        o.tessdata = defaultTessdata();
    std::lock_guard<std::mutex> lock(g_ocrMutex);
    fz_context *ctx = tctx();
    fz_document *doc = nullptr;
    const QByteArray path = fzPath(input);
    int n = 0;
    fz_var(doc);
    fz_try(ctx)
    {
        doc = fz_open_document(ctx, path.constData());
        n = fz_count_pages(ctx, doc);
    }
    fz_catch(ctx)
    {
        rep.error = lastError(ctx);
        fz_drop_document(ctx, doc);
        return rep;
    }
    QVector<int> pages = o.pages;
    if (pages.isEmpty())
        for (int i = 0; i < n; ++i)
            pages << i;
    rep.pagesTotal = pages.size();
    {
        TessSession session(ctx, o);
        if (!session.ok()) {
            rep.error = session.error;
        } else {
            for (int idx = 0; idx < pages.size(); ++idx) {
                const int p = pages[idx];
                if (p < 0 || p >= n)
                    continue;
                if (progress)
                    progress(idx, pages.size(), 0, QStringLiteral("Page %1").arg(p + 1));
                // Hidden text of an earlier OCR is not trusted (in memory only; the file is not touched).
                if (pdf_document *pdf = pdf_specifics(ctx, doc))
                    stripHiddenText(ctx, pdf, p);
                const OcrPageResult r = checkPage(session, ctx, doc, p, o, cancel);
                if (cancel && cancel->load()) {
                    rep.cancelled = true;
                    break;
                }
                rep.pages << r;
                ++rep.pagesDone;
            }
        }
    }
    fz_drop_document(ctx, doc);
    if (progress)
        progress(pages.size(), pages.size(), 100, QString());
    return rep;
}

OcrReport OcrEngine::ocrFile(const QString &input, const QString &output, const OcrOptions &oIn,
                             const std::atomic<bool> *cancel, const Progress &progress)
{
    OcrReport rep;
    OcrOptions o = oIn;
    if (o.tessdata.isEmpty())
        o.tessdata = defaultTessdata();
    const QString tmp = output + QStringLiteral(".era-tmp");
    QFile::remove(tmp);
    if (!QFile::copy(input, tmp)) {
        rep.error = QStringLiteral("Cannot write next to %1").arg(output);
        return rep;
    }
    QFile(tmp).setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ReadUser | QFile::WriteUser);

    std::lock_guard<std::mutex> lock(g_ocrMutex);
    fz_context *ctx = tctx();
    fz_document *doc = nullptr;
    const QByteArray tp = fzPath(tmp);
    int n = 0;
    fz_var(doc);
    fz_try(ctx)
    {
        doc = fz_open_document(ctx, tp.constData());
        n = fz_count_pages(ctx, doc);
    }
    fz_catch(ctx)
    {
        rep.error = lastError(ctx);
        fz_drop_document(ctx, doc);
        QFile::remove(tmp);
        return rep;
    }
    pdf_document *pdf = pdf_specifics(ctx, doc);
    if (!pdf) {
        rep.error = QStringLiteral("OCR output requires a PDF file");
        fz_drop_document(ctx, doc);
        QFile::remove(tmp);
        return rep;
    }

    QVector<int> pages = o.pages;
    if (pages.isEmpty())
        for (int i = 0; i < n; ++i)
            pages << i;
    rep.pagesTotal = pages.size();
    auto noteSkipped = [&rep](int p) {
        OcrPageResult r;
        r.page = p;
        r.status = OcrPageResult::Skipped;
        rep.pages << r;
    };

    pdf_obj *font = nullptr;
    bool unicodeFont = true;
    {
        std::unique_ptr<TessSession> session;
        for (int idx = 0; idx < pages.size(); ++idx) {
            const int p = pages[idx];
            if (cancel && cancel->load()) {
                rep.cancelled = true;
                break;
            }
            if (p < 0 || p >= n)
                continue;
            if (progress)
                progress(idx, pages.size(), 0, QStringLiteral("Page %1").arg(p + 1));
            if (o.skipPagesWithText && o.mode == OcrOptions::Drawing) {
                // Drawings nearly always carry some real text (title block, notes) while the tags are drawn as
                // lines, so "has text" is no reason to skip them: skip only pages PDF ERA has already read.
                bool read = false;
                if (pdf_document *pdf = pdf_specifics(ctx, doc)) {
                    fz_try(ctx)
                    {
                        pdf_obj *po = pdf_lookup_page_obj(ctx, pdf, p);
                        pdf_obj *fonts = pdf_dict_getl(ctx, po, PDF_NAME(Resources), PDF_NAME(Font), nullptr);
                        read = pdf_dict_gets(ctx, fonts, "FERAOCR") != nullptr;
                        // Pages read before the pen-stroke reader existed are read again (their old hidden text
                        // is replaced); vendor drawings gave almost nothing then.
                        if (read && o.replaceHiddenText && pdf_to_int(ctx, pdf_dict_gets(ctx, po, "ERAOcrVersion")) < kOcrVersion
                            && !strokeWordsOf(ctx, doc, p).isEmpty())
                            read = false;
                    }
                    fz_catch(ctx) {}
                }
                if (read) {
                    ++rep.pagesSkipped;
                    noteSkipped(p);
                    continue;
                }
            } else if (o.skipPagesWithText) {
                int count = 0;
                fz_page *pg = nullptr;
                fz_var(pg);
                fz_try(ctx)
                {
                    pg = fz_load_page(ctx, doc, p);
                    QString t;
                    extractPageContentText(ctx, pg, &t, nullptr);
                    for (QChar c : t)
                        if (c.isLetterOrNumber())
                            ++count;
                }
                fz_always(ctx)
                    fz_drop_page(ctx, pg);
                fz_catch(ctx) {}
                // A little real text (title block, stamp) on a drawing lettered with pen strokes is no reason to skip it.
                int drawn = 0;
                if (count >= 20)
                    for (const StrokeWord &w : strokeWordsOf(ctx, doc, p))
                        drawn += alnumCount(w.text);
                if (count >= 20 && drawn < 2 * count) {
                    ++rep.pagesSkipped;
                    noteSkipped(p);
                    continue;
                }
            }
            if (o.replaceHiddenText)
                rep.hiddenRemoved += stripHiddenText(ctx, pdf, p);
            if (!session) {
                session = std::make_unique<TessSession>(ctx, o);
                if (!session->ok()) {
                    rep.error = session->error;
                    break;
                }
            }
            QString err;
            OcrPageResult info;
            info.page = p;
            const QVector<OcrWord> words = recognizeWithSession(*session, ctx, doc, p, o, cancel, &err,
                                                                [&](int pc) {
                                                                    if (progress)
                                                                        progress(idx, pages.size(), pc, QString());
                                                                }, &info);
            if (cancel && cancel->load()) {
                rep.cancelled = true;
                break;
            }
            if (!err.isEmpty()) {
                info.status = OcrPageResult::Poor;
                info.reasons = QStringList(QStringLiteral("The page could not be opened: %1").arg(err));
            }
            rep.pages << info;
            if (!words.isEmpty()) {
                if (!font)
                    font = createGlyphlessFont(ctx, pdf, o.tessdata);
                if (!font || !writeLayer(ctx, pdf, p, words, font, unicodeFont, &err)) {
                    rep.error = err.isEmpty() ? QStringLiteral("Cannot write text layer") : err;
                    break;
                }
                rep.wordsWritten += words.size();
            }
            ++rep.pagesDone;
        }
    }
    pdf_drop_obj(ctx, font);

    bool saved = false;
    if (!rep.cancelled && rep.error.isEmpty() && rep.pagesDone > 0) {
        pdf_write_options opts = pdf_default_write_options;
        opts.do_compress = 1;
        opts.do_incremental = 1;
        fz_try(ctx)
        {
            if (!pdf_can_be_saved_incrementally(ctx, pdf))
                fz_throw(ctx, FZ_ERROR_GENERIC, "incremental save not possible");
            pdf_save_document(ctx, pdf, tp.constData(), &opts);
            saved = true;
        }
        fz_catch(ctx)
            saved = false;
        if (!saved) {
            const QByteArray tp2 = fzPath(tmp + QStringLiteral("2"));
            opts.do_incremental = 0;
            opts.do_garbage = 1;
            fz_try(ctx)
            {
                pdf_save_document(ctx, pdf, tp2.constData(), &opts);
                saved = true;
            }
            fz_catch(ctx)
                rep.error = lastError(ctx);
            fz_drop_document(ctx, doc);
            doc = nullptr;
            if (saved) {
                QFile::remove(tmp);
                QFile::rename(tmp + QStringLiteral("2"), tmp);
            }
        }
    }
    fz_drop_document(ctx, doc);

    if (saved) {
        if (QFileInfo::exists(output) && !QFile::remove(output)) {
            rep.error = QStringLiteral("Cannot replace %1 (is it open in another program?)").arg(output);
            rep.output = tmp;
            return rep;
        }
        QFile::rename(tmp, output);
        rep.output = output;
        TextIndex::invalidate(output);
    } else {
        QFile::remove(tmp);
        if (rep.error.isEmpty() && !rep.cancelled && rep.pagesDone == 0 && rep.pagesSkipped > 0)
            rep.output.clear(); // nothing to do: every page already had text
    }
    if (progress)
        progress(pages.size(), pages.size(), 100, QString());
    return rep;
}

} // namespace era
