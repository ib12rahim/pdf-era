#include "StrokeText.h"
#include "StrokeFont.h"

#include <QHash>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <map>
#include <vector>

namespace era {

namespace {

struct Pt {
    double x = 0, y = 0;
};

struct Stroke {
    std::vector<Pt> p;
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    double size() const { return std::max(x1 - x0, y1 - y0); }
};

struct Circle {
    double x, y, r;
};

constexpr double kMaxLetter = 26.0;  // points; taller lettering is left to picture OCR
constexpr double kMinLetter = 1.2;

// ---------------------------------------------------------------- collecting the pen strokes

struct StrokeDevice {
    fz_device super;
    std::vector<Stroke> *out;
    std::vector<Circle> *circles;
};

struct Walk {
    fz_matrix m;
    std::vector<Pt> cur;
    StrokeDevice *dev;
    bool moved = false;
};

void finishStroke(Walk *w)
{
    std::vector<Pt> &c = w->cur;
    if (c.empty())
        return;
    // Drop repeated points; a stroke of no length is a pen dot (the full stop).
    std::vector<Pt> p;
    p.reserve(c.size());
    for (const Pt &q : c)
        if (p.empty() || std::hypot(q.x - p.back().x, q.y - p.back().y) > 1e-3)
            p.push_back(q);
    c.clear();
    Stroke s;
    s.x0 = s.x1 = p[0].x;
    s.y0 = s.y1 = p[0].y;
    for (const Pt &q : p) {
        s.x0 = std::min(s.x0, q.x);
        s.x1 = std::max(s.x1, q.x);
        s.y0 = std::min(s.y0, q.y);
        s.y1 = std::max(s.y1, q.y);
    }
    const double w1 = s.x1 - s.x0, h1 = s.y1 - s.y0;
    // Circles (instrument bubbles).
    if (p.size() >= 9 && std::abs(w1 - h1) < 0.05 * std::max(w1, h1) && w1 > 6 && w1 < 60
        && std::hypot(p.front().x - p.back().x, p.front().y - p.back().y) < 0.2 * w1) {
        const double cx = (s.x0 + s.x1) / 2, cy = (s.y0 + s.y1) / 2, r = (w1 + h1) / 4;
        bool round = true;
        for (const Pt &q : p)
            if (std::abs(std::hypot(q.x - cx, q.y - cy) - r) > 0.05 * r) {
                round = false;
                break;
            }
        if (round)
            w->dev->circles->push_back({ cx, cy, r });
    }
    // Half circles (a bubble drawn in two arcs): the centre is midway between the ends.
    const double chord = std::hypot(p.front().x - p.back().x, p.front().y - p.back().y);
    if (p.size() >= 7 && chord > 6 && chord < 60) {
        const double cx = (p.front().x + p.back().x) / 2, cy = (p.front().y + p.back().y) / 2, r = chord / 2;
        bool round = true;
        for (const Pt &q : p)
            if (std::abs(std::hypot(q.x - cx, q.y - cy) - r) > 0.05 * r) {
                round = false;
                break;
            }
        if (round)
            w->dev->circles->push_back({ cx, cy, r });
    }
    std::vector<Stroke> &out = *w->dev->out;
    // A line written as separate pieces that join end to end is one stroke.
    if (!out.empty() && p.size() >= 2) {
        Stroke &l = out.back();
        if (l.p.size() >= 2 && std::hypot(l.p.back().x - p[0].x, l.p.back().y - p[0].y) < 0.004
            && std::max(l.size(), s.size()) <= kMaxLetter) {
            l.p.insert(l.p.end(), p.begin() + 1, p.end());
            l.x0 = std::min(l.x0, s.x0);
            l.x1 = std::max(l.x1, s.x1);
            l.y0 = std::min(l.y0, s.y0);
            l.y1 = std::max(l.y1, s.y1);
            return;
        }
    }
    s.p = std::move(p);
    out.push_back(std::move(s));
}

void walkMove(fz_context *, void *arg, float x, float y)
{
    Walk *w = static_cast<Walk *>(arg);
    finishStroke(w);
    const fz_point q = fz_transform_point_xy(x, y, w->m);
    w->cur.push_back({ q.x, q.y });
}

void walkLine(fz_context *, void *arg, float x, float y)
{
    Walk *w = static_cast<Walk *>(arg);
    const fz_point q = fz_transform_point_xy(x, y, w->m);
    w->cur.push_back({ q.x, q.y });
}

void walkCurve(fz_context *, void *arg, float x1, float y1, float x2, float y2, float x3, float y3)
{
    Walk *w = static_cast<Walk *>(arg);
    if (w->cur.empty())
        return;
    const Pt a = w->cur.back();
    const fz_point b = fz_transform_point_xy(x1, y1, w->m), c = fz_transform_point_xy(x2, y2, w->m),
                   d = fz_transform_point_xy(x3, y3, w->m);
    for (int k = 1; k <= 6; ++k) {
        const double t = k / 6.0, u = 1 - t;
        w->cur.push_back({ u * u * u * a.x + 3 * u * u * t * b.x + 3 * u * t * t * c.x + t * t * t * d.x,
                           u * u * u * a.y + 3 * u * u * t * b.y + 3 * u * t * t * c.y + t * t * t * d.y });
    }
}

void walkClose(fz_context *, void *arg)
{
    Walk *w = static_cast<Walk *>(arg);
    if (!w->cur.empty())
        w->cur.push_back(w->cur.front());
}

void devStrokePath(fz_context *ctx, fz_device *dev, const fz_path *path, const fz_stroke_state *, fz_matrix ctm,
                   fz_colorspace *, const float *, float alpha, fz_color_params)
{
    if (alpha <= 0)
        return;
    static const fz_path_walker walker = { walkMove, walkLine, walkCurve, walkClose, nullptr, nullptr, nullptr, nullptr };
    Walk w;
    w.m = ctm;
    w.dev = reinterpret_cast<StrokeDevice *>(dev);
    fz_walk_path(ctx, path, &walker, &w);
    finishStroke(&w);
}

// ---------------------------------------------------------------- the lettering

struct Glyph {
    QChar ch;
    double lb, rb, width;                // side bearings and width, 21 units = capital height
    std::vector<std::vector<Pt>> s;      // strokes
    int points = 0;
    bool straight = false;               // one straight line (I, l, -, /)
};

const std::vector<Glyph> &font()
{
    static const std::vector<Glyph> f = [] {
        std::vector<Glyph> v;
        for (const StrokeGlyphDef &d : kStrokeGlyphs) {
            Glyph g;
            g.ch = QChar(d.ch);
            g.lb = d.lb;
            g.rb = d.rb;
            g.width = 0;
            int k = d.first;
            for (int i = 0; i < d.strokes; ++i) {
                std::vector<Pt> s;
                for (int j = 0; j < d.points[i]; ++j, ++k) {
                    s.push_back({ kStrokePoints[k][0] / 10.0, kStrokePoints[k][1] / 10.0 });
                    g.width = std::max(g.width, s.back().x);
                }
                g.points += int(s.size());
                g.s.push_back(std::move(s));
            }
            g.straight = g.s.size() == 1 && g.points == 2;
            v.push_back(std::move(g));
        }
        return v;
    }();
    return f;
}

// Text style: page vectors of one unit along the line (X) and up from it (Y).
struct Style {
    Pt X, Y;
    int n = 0;
    double h() const { return 21 * std::hypot(Y.x, Y.y); }
};

// Least-squares page position of a glyph with free size, slant and direction.
bool fitGlyph(const Glyph &g, const std::vector<Stroke> &st, size_t at, Style *out)
{
    double n = 0, su = 0, sv = 0, suu = 0, suv = 0, svv = 0, sx = 0, sy = 0, sux = 0, suy = 0, svx = 0, svy = 0;
    // Straight strokes are left out: plotter drivers draw them from either end.
    for (size_t i = 0; i < g.s.size(); ++i)
        for (size_t j = 0; j < g.s[i].size() && g.s[i].size() > 2; ++j) {
            const Pt &t = g.s[i][j], &p = st[at + i].p[j];
            n += 1;
            su += t.x; sv += t.y; suu += t.x * t.x; suv += t.x * t.y; svv += t.y * t.y;
            sx += p.x; sy += p.y; sux += t.x * p.x; suy += t.x * p.y; svx += t.y * p.x; svy += t.y * p.y;
        }
    const double a = suu - su * su / n, b = suv - su * sv / n, c = svv - sv * sv / n, det = a * c - b * b;
    if (det < 1e-3 * a * c || det <= 0)
        return false;
    const double ux = sux - su * sx / n, uy = suy - su * sy / n, vx = svx - sv * sx / n, vy = svy - sv * sy / n;
    out->X = { (c * ux - b * vx) / det, (c * uy - b * vy) / det };
    out->Y = { (a * vx - b * ux) / det, (a * vy - b * uy) / det };
    const double lx = std::hypot(out->X.x, out->X.y), ly = std::hypot(out->Y.x, out->Y.y);
    if (ly * 21 < kMinLetter || ly * 21 > kMaxLetter || lx < 0.45 * ly || lx > 1.7 * ly)
        return false;
    const double cr = (out->X.x * out->Y.y - out->X.y * out->Y.x) / (lx * ly);
    if (cr > -0.93) // up is up (not mirrored), slant within about 20 degrees
        return false;
    const Pt o { (sx - su * out->X.x - sv * out->Y.x) / n, (sy - su * out->X.y - sv * out->Y.y) / n };
    double e = 0;
    for (size_t i = 0; i < g.s.size(); ++i)
        for (size_t j = 0; j < g.s[i].size() && g.s[i].size() > 2; ++j) {
            const Pt &t = g.s[i][j], &p = st[at + i].p[j];
            const double dx = o.x + t.x * out->X.x + t.y * out->Y.x - p.x, dy = o.y + t.x * out->X.y + t.y * out->Y.y - p.y;
            e += dx * dx + dy * dy;
        }
    return std::sqrt(e / n) < std::max(0.035 * ly * 21, 0.05);
}

struct Hyp {
    int glyph;
    int at;          // first stroke
    double a, b;     // glyph origin on the line and across it, in font units
    double err;      // rms distance / tolerance, 0..1
    int next = -1;   // following letter in the best chain
    int spaces = 0;  // spaces before the following letter
    double score = 0;
};

constexpr int kEven = 16;

// The stroke as n points evenly spaced along its length.
std::vector<Pt> evenly(const std::vector<Pt> &p, int n)
{
    std::vector<Pt> o;
    double len = 0;
    for (size_t i = 1; i < p.size(); ++i)
        len += std::hypot(p[i].x - p[i - 1].x, p[i].y - p[i - 1].y);
    if (p.size() < 2 || len <= 0)
        return std::vector<Pt>(size_t(n), p.empty() ? Pt() : p[0]);
    size_t k = 1;
    double done = 0;
    for (int j = 0; j < n; ++j) {
        const double want = len * j / (n - 1);
        double seg = std::hypot(p[k].x - p[k - 1].x, p[k].y - p[k - 1].y);
        while (k + 1 < p.size() && done + seg < want) {
            done += seg;
            ++k;
            seg = std::hypot(p[k].x - p[k - 1].x, p[k].y - p[k - 1].y);
        }
        const double t = seg > 0 ? std::min(1.0, (want - done) / seg) : 0;
        o.push_back({ p[k - 1].x + (p[k].x - p[k - 1].x) * t, p[k - 1].y + (p[k].y - p[k - 1].y) * t });
    }
    return o;
}

} // namespace

QVector<StrokeWord> readStrokeText(fz_context *ctx, fz_display_list *list, const std::function<bool(const QString &)> &isCode,
                                   StrokeTextStats *stats)
{
    QVector<StrokeWord> result;
    std::vector<Stroke> all;
    std::vector<Circle> circles;
    StrokeDevice *dev = nullptr;
    fz_var(dev);
    fz_try(ctx)
    {
        dev = fz_new_derived_device(ctx, StrokeDevice);
        dev->super.stroke_path = devStrokePath;
        dev->out = &all;
        dev->circles = &circles;
        fz_run_display_list(ctx, list, &dev->super, fz_identity, fz_infinite_rect, nullptr);
        fz_close_device(ctx, &dev->super);
    }
    fz_always(ctx)
        fz_drop_device(ctx, reinterpret_cast<fz_device *>(dev));
    fz_catch(ctx)
        return result;

    std::vector<Stroke> st;
    st.reserve(all.size());
    for (Stroke &s : all)
        if (s.size() <= 1.5 * kMaxLetter)
            st.push_back(std::move(s));
    if (stats) {
        stats->strokes = int(st.size());
        stats->circles = int(circles.size());
    }
#ifdef ERA_OCR_DEBUG_BUILD
    if (qEnvironmentVariableIsSet("ERA_OCR_DEBUG_STROKES"))
        for (size_t i = 0; i < st.size(); ++i) {
            QString t;
            for (const Pt &q : st[i].p)
                t += QStringLiteral(" %1,%2").arg(q.x, 0, 'f', 2).arg(q.y, 0, 'f', 2);
            qWarning("stroke %d n=%d%s", int(i), int(st[i].p.size()), qPrintable(t));
        }
#endif
    const std::vector<Glyph> &gl = font();
    const int N = int(st.size());
    if (N < 3)
        return result;

    // Glyphs by the number of points of their first stroke.
    std::map<int, std::vector<int>> byFirst;
    for (int g = 0; g < int(gl.size()); ++g)
        byFirst[int(gl[size_t(g)].s[0].size())].push_back(g);
    auto countsFit = [&](const Glyph &g, int at) {
        if (at + int(g.s.size()) > N)
            return false;
        for (size_t i = 0; i < g.s.size(); ++i)
            if (st[size_t(at) + i].p.size() != g.s[i].size())
                return false;
        return true;
    };
    // Small lettering loses points that fall together on the plotter's grid: a curved stroke may be a few points
    // short. It is then compared along its length instead of point by point.
    auto countsNear = [&](const Glyph &g, int at) {
        if (at + int(g.s.size()) > N)
            return false;
        bool curved = false;
        for (size_t i = 0; i < g.s.size(); ++i) {
            const int have = int(st[size_t(at) + i].p.size()), want = int(g.s[i].size());
            if (have == want)
                continue;
            if (want < 7 || have > want || have < 5 || have < 0.6 * want)
                return false;
            curved = true;
        }
        return curved;
    };
    std::vector<std::vector<std::vector<Pt>>> along(gl.size()); // template strokes, evenly spaced
    for (size_t g = 0; g < gl.size(); ++g)
        for (const std::vector<Pt> &s : gl[g].s)
            along[g].push_back(evenly(s, kEven));
    std::vector<std::vector<Pt>> strokeEven(st.size());
    std::vector<std::vector<char>> fallsInFont(gl.size());
    for (size_t g = 0; g < gl.size(); ++g)
        for (const std::vector<Pt> &s : gl[g].s) {
            const double u = s.back().x - s[0].x, v = s.back().y - s[0].y;
            fallsInFont[g].push_back(std::abs(v) > 0.3 * std::abs(u) ? v < 0 : u > 0);
        }

    // 1. Letters with many points fix their own size, slant and direction: they give the text styles in use.
    std::vector<Style> styles;
    for (int i = 0; i < N; ++i) {
        const auto it = byFirst.find(int(st[size_t(i)].p.size()));
        if (it == byFirst.end())
            continue;
        for (int g : it->second) {
            if (gl[size_t(g)].points < 10 || !countsFit(gl[size_t(g)], i))
                continue;
            Style s;
            if (!fitGlyph(gl[size_t(g)], st, size_t(i), &s))
                continue;
            Style *best = nullptr;
            double bd = 1e9;
            for (Style &k : styles) {
                const double d = (std::hypot(k.X.x - s.X.x, k.X.y - s.X.y) + std::hypot(k.Y.x - s.Y.x, k.Y.y - s.Y.y)) * 21 / k.h();
                if (d < bd) {
                    bd = d;
                    best = &k;
                }
            }
            if (best && bd < 0.07) {
                const double w = 1.0 / (best->n + 1);
                best->X = { best->X.x + (s.X.x - best->X.x) * w, best->X.y + (s.X.y - best->X.y) * w };
                best->Y = { best->Y.x + (s.Y.x - best->Y.x) * w, best->Y.y + (s.Y.y - best->Y.y) * w };
                ++best->n;
            } else if (styles.size() < 400) {
                s.n = 1;
                styles.push_back(s);
            }
        }
    }
    if (styles.empty())
        return result;

    // 2. In each style every letter is only slid into place; letters that follow each other in the drawing, on one
    // baseline and with the spacing of the font, make a string.
    struct Chain {
        int style;
        std::vector<Hyp> h;
        double score;
    };
    std::vector<Chain> chains;
    auto chainScore = [&](const std::vector<Hyp> &h) {
        double s = 0;
        for (const Hyp &x : h)
            s += gl[size_t(x.glyph)].points * (1.0 - 0.35 * x.err) - 0.6;
        return s;
    };
    auto accept = [&](const std::vector<Hyp> &h, const Style &s) {
        if (std::none_of(h.begin(), h.end(), [&](const Hyp &x) {
                return gl[size_t(x.glyph)].ch.isLetterOrNumber() || gl[size_t(x.glyph)].points >= 28;
            }))
            return false;
        // A mark, a small letter or a round shape on its own is a symbol, not text.
        const bool noCaps = std::all_of(h.begin(), h.end(), [&](const Hyp &x) { return !gl[size_t(x.glyph)].ch.isUpper() && !gl[size_t(x.glyph)].ch.isDigit(); });
        if (noCaps && h.size() <= 2)
            return h.size() == 1 && gl[size_t(h[0].glyph)].points >= 28; // & and @ have a shape of their own
        if (h.size() == 1 && QStringLiteral("O0UCG1IDJ").contains(gl[size_t(h[0].glyph)].ch))
            return false;
        int pts = 0, strong = 0, shaped = 0, bent = 0;
        for (const Hyp &x : h) {
            const Glyph &g = gl[size_t(x.glyph)];
            pts += g.points;
            strong += g.points >= 10;
            shaped += g.points >= 4;
            bent += g.points >= 3;
        }
        if (strong)
            return h.size() >= 2 || s.n >= 3;
        if (h.size() >= 2)
            return pts >= 6 && ((shaped >= 1 && s.n >= 3) || (bent == int(h.size()) && s.n >= 15));
        const QChar c = gl[size_t(h[0].glyph)].ch;
        return s.n >= 15 && pts >= 4 && c != QLatin1Char('X') && c != QLatin1Char('T') && c != QLatin1Char('x')
               && c != QLatin1Char('=') && c != QLatin1Char('+') && c != QLatin1Char(',') && c != QLatin1Char('\'');
    };
    for (int si = 0; si < int(styles.size()); ++si) {
        const Style &S = styles[size_t(si)];
        const double det = S.X.x * S.Y.y - S.X.y * S.Y.x;
        const double h = S.h(), tol = std::max(0.045 * h, 0.075);
        // Direction of a straight stroke in the letter's own frame: true when it runs down, or level to the right.
        auto down = [&](double dx, double dy) {
            const double u = (dx * S.Y.y - dy * S.Y.x) / det, v = (dy * S.X.x - dx * S.X.y) / det;
            return std::abs(v) > 0.3 * std::abs(u) ? v < 0 : u > 0;
        };
        std::vector<Hyp> hy;
        std::vector<int> firstAt(size_t(N) + 1, 0);
        for (int i = 0; i < N; ++i) {
            firstAt[size_t(i)] = int(hy.size());
            if (st[size_t(i)].size() > 1.8 * h * std::max(1.0, std::hypot(S.X.x, S.X.y) * 21 / h))
                continue;
            for (int gi = 0; gi < int(gl.size()); ++gi) {
                const Glyph &g = gl[size_t(gi)];
                const int have = int(st[size_t(i)].p.size()), want = int(g.s[0].size());
                if (have != want && (want < 7 || have > want))
                    continue;
                const bool exact = countsFit(g, i);
                if (!exact && !countsNear(g, i))
                    continue;
                // Distance between the letter and the strokes once slid together.
                double ox = 0, oy = 0, e = 0;
                int n = 0;
                for (int pass = 0; pass < 2; ++pass) {
                    for (size_t k = 0; k < g.s.size(); ++k) {
                        const std::vector<Pt> *t = &g.s[k], *p = &st[size_t(i) + k].p;
                        if (!exact) {
                            std::vector<Pt> &q = strokeEven[size_t(i) + k];
                            if (q.empty())
                                q = evenly(*p, kEven);
                            t = &along[size_t(gi)][k];
                            p = &q;
                        }
                        // A straight stroke may be drawn from either end.
                        std::vector<Pt> flipped;
                        if (p->size() == 2 && down((*p)[1].x - (*p)[0].x, (*p)[1].y - (*p)[0].y) != bool(fallsInFont[size_t(gi)][k])) {
                            flipped = { (*p)[1], (*p)[0] };
                            p = &flipped;
                        }
                        for (size_t j = 0; j < t->size(); ++j) {
                            const double dx = (*p)[j].x - (*t)[j].x * S.X.x - (*t)[j].y * S.Y.x;
                            const double dy = (*p)[j].y - (*t)[j].x * S.X.y - (*t)[j].y * S.Y.y;
                            if (!pass) {
                                ox += dx;
                                oy += dy;
                                ++n;
                            } else {
                                e += (dx - ox) * (dx - ox) + (dy - oy) * (dy - oy);
                            }
                        }
                    }
                    if (!pass) {
                        ox /= n;
                        oy /= n;
                    }
                }
                e = std::sqrt(e / n) / tol;
                if (e > 1)
                    continue;
                Hyp x;
                x.glyph = gi;
                x.at = i;
                x.err = exact ? e : std::min(1.0, e + 0.25);
                x.a = (ox * S.Y.y - oy * S.Y.x) / det;
                x.b = (oy * S.X.x - ox * S.X.y) / det;
                hy.push_back(x);
            }
        }
        firstAt[size_t(N)] = int(hy.size());
        if (hy.empty())
            continue;
        // Best string from each letter on, from the end of the drawing backwards.
        for (int k = int(hy.size()) - 1; k >= 0; --k) {
            Hyp &x = hy[size_t(k)];
            const Glyph &g = gl[size_t(x.glyph)];
            const double own = g.points * (1.0 - 0.35 * x.err) - 0.6;
            x.score = own;
            const int t = x.at + int(g.s.size());
            if (t >= N)
                continue;
            for (int m = firstAt[size_t(t)]; m < firstAt[size_t(t) + 1]; ++m) {
                const Hyp &y = hy[size_t(m)];
                const Glyph &q = gl[size_t(y.glyph)];
                if (std::abs(y.b - x.b) > 1.6)
                    continue;
                const double d = (y.a - x.a) - (g.width + g.rb + q.lb);
                const int sp = d < 6 ? 0 : qRound(d / 16.0);
                if (d < -4.5 || sp > 3 || std::abs(d - 16.0 * sp) > 5.5)
                    continue;
                if (own + y.score > x.score) {
                    x.score = own + y.score;
                    x.next = m;
                    x.spaces = sp;
                }
            }
        }
        std::vector<int> order(hy.size());
        for (size_t k = 0; k < hy.size(); ++k)
            order[k] = int(k);
        std::sort(order.begin(), order.end(), [&](int a, int b) { return hy[size_t(a)].score > hy[size_t(b)].score; });
        std::vector<char> used(size_t(N), 0);
        for (int k : order) {
            Chain c;
            c.style = si;
            bool free = true;
            for (int m = k; m >= 0 && free; m = hy[size_t(m)].next) {
                const Glyph &g = gl[size_t(hy[size_t(m)].glyph)];
                for (size_t j = 0; j < g.s.size(); ++j)
                    free = free && !used[size_t(hy[size_t(m)].at) + j];
                if (free)
                    c.h.push_back(hy[size_t(m)]);
            }
            if (c.h.empty())
                continue;
            for (const Hyp &x : c.h)
                for (size_t j = 0; j < gl[size_t(x.glyph)].s.size(); ++j)
                    used[size_t(x.at) + j] = 1;
            if (!accept(c.h, S))
                continue;
            c.score = chainScore(c.h);
            chains.push_back(std::move(c));
        }
    }

    // 3. Each stroke belongs to one letter: the longest, best-fitting strings are taken first.
    std::vector<char> taken(size_t(N), 0);
    auto less = [](const Chain &a, const Chain &b) { return a.score < b.score; };
    std::make_heap(chains.begin(), chains.end(), less);
    std::vector<Chain> kept;
    while (!chains.empty()) {
        std::pop_heap(chains.begin(), chains.end(), less);
        Chain c = std::move(chains.back());
        chains.pop_back();
        std::vector<std::vector<Hyp>> runs(1);
        bool cut = false;
        for (const Hyp &x : c.h) {
            bool f = true;
            for (size_t j = 0; j < gl[size_t(x.glyph)].s.size(); ++j)
                f = f && !taken[size_t(x.at) + j];
            if (f) {
                runs.back().push_back(x);
            } else {
                cut = true;
                if (!runs.back().empty())
                    runs.emplace_back();
            }
        }
        if (cut) {
            for (std::vector<Hyp> &r : runs)
                if (!r.empty() && accept(r, styles[size_t(c.style)])) {
                    Chain n { c.style, r, 0 };
                    n.score = chainScore(r);
                    chains.push_back(std::move(n));
                    std::push_heap(chains.begin(), chains.end(), less);
                }
            continue;
        }
        for (const Hyp &x : c.h)
            for (size_t j = 0; j < gl[size_t(x.glyph)].s.size(); ++j)
                taken[size_t(x.at) + j] = 1;
        kept.push_back(std::move(c));
    }
    if (stats)
        stats->used = int(std::count(taken.begin(), taken.end(), char(1)));
    std::sort(kept.begin(), kept.end(), [](const Chain &a, const Chain &b) { return a.h[0].at < b.h[0].at; });

    // 4. Words.
    auto quadOf = [](const Style &S, double a0, double a1, double b) {
        auto at = [&](double a, double v) { return QPointF(a * S.X.x + v * S.Y.x, a * S.X.y + v * S.Y.y); };
        return QPolygonF({ at(a0, b + 21), at(a1, b + 21), at(a1, b), at(a0, b) });
    };
    int line = 0;
    for (const Chain &c : kept) {
        const Style &S = styles[size_t(c.style)];
        double ang = qRadiansToDegrees(std::atan2(S.X.y, S.X.x));
        if (std::abs(ang) < 0.5)
            ang = 0;
        StrokeWord w;
        double a0 = 0, a1 = 0, b = 0;
        int n = 0;
        auto flush = [&] {
            if (n) {
                w.quad = quadOf(S, a0, std::max(a1, a0 + 1), b / n);
                w.angle = ang;
                w.height = S.h();
                w.line = line;
                result.push_back(w);
            }
            w = StrokeWord();
            n = 0;
            b = 0;
        };
        for (size_t i = 0; i < c.h.size(); ++i) {
            const Glyph &g = gl[size_t(c.h[i].glyph)];
            QChar ch = g.ch;
            // A plain upright stroke is I among capitals and l among small letters.
            if (ch == QLatin1Char('I') || ch == QLatin1Char('l')) {
                const QChar p = i > 0 && !c.h[i - 1].spaces ? gl[size_t(c.h[i - 1].glyph)].ch : QChar();
                const QChar q = i + 1 < c.h.size() && !c.h[i].spaces ? gl[size_t(c.h[i + 1].glyph)].ch : QChar();
                ch = QLatin1Char(p.isLower() || (p.isNull() && q.isLower()) || (p.isUpper() && q.isLower()) ? 'l' : 'I');
            }
            if (!n)
                a0 = c.h[i].a;
            a1 = c.h[i].a + g.width;
            b += c.h[i].b;
            ++n;
            w.text += ch;
            if (c.h[i].spaces)
                flush();
        }
        flush();
        ++line;
    }

    for (StrokeWord &w : result) {
        w.text.replace(QLatin1String("\'\'"), QLatin1String("\""));
        // Very small 0 and O look the same: in a number it is a zero.
        for (int i = 0; i < w.text.size(); ++i)
            if (w.text[i] == QLatin1Char('O')) {
                const QChar p = i ? w.text[i - 1] : QChar(), q = i + 1 < w.text.size() ? w.text[i + 1] : QChar();
                if ((p.isDigit() && (q.isDigit() || q.isNull())) || (q.isDigit() && !p.isLetter()))
                    w.text[i] = QLatin1Char('0');
            }
    }

    // The same string drawn twice on the same spot is written once.
    QHash<QString, QVector<int>> seen;
    QVector<StrokeWord> uniq;
    for (const StrokeWord &w : std::as_const(result)) {
        const QPointF m = w.quad.boundingRect().center();
        bool dup = false;
        for (int k : std::as_const(seen[w.text])) {
            const QPointF q = uniq[k].quad.boundingRect().center();
            dup = dup || std::hypot(q.x() - m.x(), q.y() - m.y()) < 0.3 * w.height;
        }
        if (dup)
            continue;
        seen[w.text] << int(uniq.size());
        uniq << w;
    }
    result = uniq;

    // 5. Stacked tags: "PIT" over "601A" is one phrase, as in the picture reader.
    QHash<int, int> wordsOnLine;
    for (const StrokeWord &w : std::as_const(result))
        ++wordsOnLine[w.line];
    auto lettersOnly = [](const QString &t) {
        for (QChar c : t)
            if (!c.isUpper())
                return false;
        return !t.isEmpty() && t.size() <= 5;
    };
    auto loopNumber = [](const QString &t) {
        int d = 0;
        while (d < t.size() && t[d].isDigit())
            ++d;
        if (d < 1 || d > 6 || t.size() - d > 3)
            return false;
        for (int k = d; k < t.size(); ++k)
            if (!t[k].isLetterOrNumber() && t[k] != QLatin1Char('/') && t[k] != QLatin1Char('-'))
                return false;
        return true;
    };
    QVector<bool> gone(result.size(), false);
    for (int i = 0; i < result.size(); ++i) {
        if (gone[i] || !lettersOnly(result[i].text) || wordsOnLine[result[i].line] != 1)
            continue;
        const StrokeWord top = result[i];
        const QPointF c = (top.quad[0] + top.quad[2]) / 2;
        const double h = top.height;
        const double r = qDegreesToRadians(top.angle);
        const QPointF ex(std::cos(r), std::sin(r)), ey(-std::sin(r), std::cos(r)); // along the line, down the page
        const Circle *ring = nullptr;
        for (const Circle &k : circles)
            if (std::hypot(k.x - c.x(), k.y - c.y()) < 0.75 * k.r && (!ring || k.r < ring->r))
                ring = &k;
        if (!ring && !isCode(top.text))
            continue;
        int best = -1, above = -1;
        double bd = 1e9;
        for (int j = 0; j < result.size(); ++j) {
            if (j == i || gone[j] || !result[j].rows.isEmpty() || std::abs(result[j].angle - top.angle) > 3
                || !loopNumber(result[j].text) || wordsOnLine[result[j].line] != 1)
                continue;
            const QPointF q = (result[j].quad[0] + result[j].quad[2]) / 2 - c;
            const double along = QPointF::dotProduct(q, ex), down = QPointF::dotProduct(q, ey);
            const double hj = result[j].height;
            if (hj > 1.6 * h || hj < 0.6 * h || std::abs(along) > (top.text == QLatin1String("SP") ? 2.4 : 0.9) * h)
                continue;
            if (ring && std::hypot(q.x() + c.x() - ring->x, q.y() + c.y() - ring->y) > 0.85 * ring->r)
                continue;
            if (down > 0.95 * h && down < (ring ? 3.5 : 2.6) * h && down < bd) {
                bd = down;
                best = j;
            } else if (ring && down < -0.95 * h && down > -3 * h) {
                above = j;
            }
        }
        if (best < 0)
            continue;
        StrokeWord t = top;
        QVector<int> parts;
        if (above >= 0)
            parts << above;
        parts << i << best;
        t.rows.clear();
        QPolygonF pts;
        for (int k : std::as_const(parts)) {
            t.rows << result[k].text;
            t.rowQuads << result[k].quad;
            pts += result[k].quad;
        }
        // Box of all rows, in the reading direction.
        double u0 = 1e9, u1 = -1e9, v0 = 1e9, v1 = -1e9;
        for (const QPointF &p : std::as_const(pts)) {
            const double u = QPointF::dotProduct(p, ex), v = QPointF::dotProduct(p, ey);
            u0 = std::min(u0, u); u1 = std::max(u1, u); v0 = std::min(v0, v); v1 = std::max(v1, v);
        }
        auto at = [&](double u, double v) { return ex * u + ey * v; };
        t.quad = QPolygonF({ at(u0, v0), at(u1, v0), at(u1, v1), at(u0, v1) });
        t.text = t.rows.join(QLatin1Char(' '));
        for (int k : std::as_const(parts))
            gone[k] = true;
        gone[i] = false;
        result[i] = t;
    }
    QVector<StrokeWord> out;
    for (int i = 0; i < result.size(); ++i)
        if (!gone[i])
            out << result[i];
    return out;
}

} // namespace era
