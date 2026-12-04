// PDF ERA - original line icon set (drawn for PDF ERA, rendered from inline SVG in theme colours).
#pragma once

#include <QIcon>
#include <QString>

namespace era {

class Icons {
public:
    // name: e.g. "open", "save", "zoom-in". Returns an icon tinted for the current theme.
    static QIcon get(const QString &name);
    static void clearCache();
    static QIcon appIcon();
};

} // namespace era
