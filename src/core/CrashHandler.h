// PDF ERA - crash reporting: minidump plus a symbolised stack trace on stderr (Windows).
#pragma once

#include <QString>

namespace era {

// dumpDir may be empty (stack trace only). Safe to call once at start-up.
void installCrashHandler(const QString &dumpDir);

} // namespace era
