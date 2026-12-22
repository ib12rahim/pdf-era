// PDF ERA - reads CAD lettering straight from its pen strokes (no picture, no OCR model).
//
// Vendor drawings such as the Solar Turbines P&IDs are plotted from AutoCAD with every letter drawn as a few
// hairline pen strokes ("simplex" lettering). At A3 the letters are about 1.2 mm high and one pixel thin, which
// picture-based OCR reads badly. The strokes themselves are exact, so each letter is recognised by its shape:
// same number of strokes and points, same proportions, on one baseline with the font's own spacing.
#pragma once

#include "MuCore.h"

#include <QPolygonF>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

namespace era {

struct StrokeWord {
    QString text;
    QPolygonF quad;              // page space: ul, ur, lr, ll (reading direction)
    double angle = 0;            // reading direction in degrees, clockwise on the page (0 = left to right)
    double height = 0;           // capital height in points
    int line = -1;               // words of one string share this number
    QStringList rows;            // stacked tag ("PIT" over "601A"): its rows, top to bottom
    QVector<QPolygonF> rowQuads;
};

struct StrokeTextStats {
    int strokes = 0;     // short pen strokes on the page
    int used = 0;        // strokes that belong to recognised letters
    int circles = 0;
};

// isCode tells whether letters are an instrument function code (PIT, PSV ...), for tags drawn without a circle.
QVector<StrokeWord> readStrokeText(fz_context *ctx, fz_display_list *list, const std::function<bool(const QString &)> &isCode,
                                   StrokeTextStats *stats = nullptr);

} // namespace era
