#include "Platform.h"
#include "../core/CrashHandler.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif

namespace era::platform {

void setDarkTitleBar(QWidget *w, bool dark)
{
#ifdef _WIN32
    if (!w)
        return;
    HWND hwnd = reinterpret_cast<HWND>(w->winId());
    BOOL value = dark ? TRUE : FALSE;
    // DWMWA_USE_IMMERSIVE_DARK_MODE = 20 (19 on older Windows 10 builds)
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &value, sizeof value)))
        DwmSetWindowAttribute(hwnd, 19, &value, sizeof value);
    // Windows 11: caption colour matching the ribbon (DWMWA_CAPTION_COLOR = 35).
    COLORREF caption = dark ? RGB(0x33, 0x33, 0x33) : RGB(0xff, 0xff, 0xff);
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof caption);
#else
    Q_UNUSED(w);
    Q_UNUSED(dark);
#endif
}

void installCrashHandler(const QString &dir)
{
    era::installCrashHandler(dir);
}

bool isPortable()
{
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/portable"));
}

QString portableDataDir()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/data");
}

} // namespace era::platform
