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

// Windows "Open with" registration for PDF files, per user (HKCU, no admin rights).
// The installer writes the same keys; the portable build uses these from the Help tab.
bool isOpenWithRegistered();
bool registerOpenWith(bool on);
// If the registered PDF ERA exe no longer exists (a portable folder moved), point the entries at this exe.
void refreshOpenWithPath();

} // namespace era::platform
