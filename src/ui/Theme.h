// PDF ERA - colour palette and style sheet (Foxit-like dark and light themes).
#pragma once

#include <QColor>
#include <QString>

class QApplication;

namespace era {

class Theme {
public:
    enum Mode { Dark, Light };
    static void apply(Mode m);
    static Mode mode();

    static QColor chrome();        // ribbon, title, status bar, panes
    static QColor chromeHover();
    static QColor chromePressed();
    static QColor strip();         // document tab strip, left icon bar
    static QColor canvas();        // area around pages
    static QColor text();
    static QColor textMuted();
    static QColor accent();        // violet
    static QColor accentStrong();
    static QColor border();
    static QColor input();
    static QColor icon();          // icon stroke colour
    static QColor searchHighlight();
    static QColor activeSearchHighlight();
    static QColor textSelection();
};

} // namespace era
