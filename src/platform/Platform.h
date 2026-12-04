// PDF ERA - platform helpers (Windows title bar colour, crash dumps, portable mode).
#pragma once

#include <QString>

class QWidget;

namespace era::platform {

// Dark or light native title bar on Windows 10 2004+ / 11 (no-op elsewhere).
void setDarkTitleBar(QWidget *w, bool dark);
// Write a minidump to dir on an unhandled crash (Windows); no-op elsewhere.
void installCrashHandler(const QString &dir);
// Portable mode: a file named "portable" next to the executable keeps settings and caches beside it.
bool isPortable();
QString portableDataDir();

} // namespace era::platform
