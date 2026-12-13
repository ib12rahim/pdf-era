// PDF ERA - comment/markup (annotation) data exchanged between the document and the UI.
// All coordinates are page space (points, top-left origin, as displayed by MuPDF's page transform).
#pragma once

#include <QColor>
#include <QDateTime>
#include <QPointF>
#include <QPolygonF>
#include <QRectF>
#include <QString>
#include <QVector>

namespace era {

// The comment tools. Values are PDF ERA's own; each maps to a PDF annotation subtype.
enum class AnnotKind {
    None = 0,
    Note,          // Text (sticky note)
    Highlight,     // text markup
    Underline,
    Squiggly,
    StrikeOut,
    ReplaceText,   // StrikeOut + reply FreeText caret (Foxit "Replace text"), written as StrikeOut with /IT
    InsertText,    // Caret
    Typewriter,    // FreeText, no border (/IT /FreeTextTypeWriter)
    TextBox,       // FreeText with border
    Callout,       // FreeText /IT /FreeTextCallout with /CL
    Line,
    Arrow,         // Line with an arrow end
    Polyline,
    Polygon,
    Rectangle,     // Square
    Oval,          // Circle
    Cloud,         // Polygon with cloudy border effect
    Pencil,        // Ink
    AreaHighlight, // Square, filled, multiply blend (Foxit "Area Highlight")
    Stamp,
    FileAttachment,
    Other,
    Distance,      // Line /IT /LineDimension with /Measure and a caption
    Perimeter,     // PolyLine /IT /PolyLineDimension
    Area           // Polygon /IT /PolygonDimension
};

// Custom stamps drawn by PDF ERA (stamp /Name values).
inline const char *kEraTextStamp = "ERA_Text";     // text lines from /Contents (first line bold)
inline const char *kEraImageStamp = "ERA_Image";   // image in /ERAImage
inline const char *kEraLimitFlag = "ERA_Limit";    // system limit flag, label from /Contents
inline const char *kEraLegend = "ERA_Legend";      // legend table from /ERALegend

// Which AnnotStyle fields a style change applies.
enum StyleField {
    StyleColor = 1, StyleFill = 2, StyleOpacity = 4, StyleWidth = 8, StyleDash = 16, StyleEnds = 32, StyleCloud = 64,
    StyleFont = 128, StyleAll = 255
};

struct AnnotStyle {
    QColor color = QColor(255, 0, 0);
    QColor fill;              // invalid = no fill
    double opacity = 1.0;     // 0..1 (/CA)
    double width = 1.0;       // border width (/BS /W), points
    int dash = 0;             // 0 solid, 1 dashed, 2 dotted
    int startEnd = 0;         // pdf_line_ending
    int endEnd = 0;
    double cloud = 0.0;       // cloudy border intensity (0 = none)
    QString fontName = QStringLiteral("Helv");
    double fontSize = 10.0;
    QColor textColor = QColor(0, 0, 0);
    int align = 0;            // 0 left, 1 centre, 2 right
};

struct AnnotInfo {
    int obj = 0;                 // PDF object number (stable id)
    int page = -1;
    AnnotKind kind = AnnotKind::None;
    QString subtype;             // PDF subtype name, e.g. "PolyLine"
    QRectF rect;                 // /Rect
    QVector<QPointF> points;     // Line: 2 points; Polyline/Polygon: vertices; Callout: callout line
    QVector<QVector<QPointF>> ink;
    QVector<QPolygonF> quads;    // text markup
    AnnotStyle style;
    QString contents;
    QString author;
    QString subject;
    QString status;              // review state of the latest /State reply (None, Accepted, ...)
    QString icon;                // Note / Stamp icon name
    QDateTime modified;
    QDateTime created;
    int inReplyTo = 0;           // obj of the parent (/IRT); with groupChild the parent of a group
    bool groupChild = false;     // /RT /Group
    bool locked = false;
    bool hidden = false;         // /F Hidden (e.g. AutoCAD SHX text)
    bool reply = false;          // a reply note in a thread (not drawn on its own)
    double rotation = 0;         // degrees, for FreeText / Stamp (/Rotate)
    QString set;                 // /ERASet: the highlight set (test pack, system) this markup belongs to
    double measureScale = 0;     // measurements: real units per point (/Measure /X /C); 0 = not a measurement
    QString measureUnit;         // measurements: unit label (/Measure /X /U)
    double measureValue = 0;     // measurements: length or area in measureUnit (or its square)
    QString stampImage;          // creating an image stamp: the image file
};

// A legend row: a highlight set and its colour.
struct LegendRow {
    QString name;
    QColor color;
    QString note;
};

QString annotKindName(AnnotKind k);
AnnotKind annotKindFromSubtype(const QString &subtype, const QString &intent, double cloud, bool multiplyBlend);

} // namespace era
