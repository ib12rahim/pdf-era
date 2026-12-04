#include "Platform.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QWidget>

#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#include <dbghelp.h>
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

#ifdef _WIN32
static wchar_t g_dumpDir[MAX_PATH] = { 0 };

static LONG WINAPI crashFilter(EXCEPTION_POINTERS *info)
{
    SYSTEMTIME t;
    GetLocalTime(&t);
    wchar_t path[MAX_PATH];
    swprintf(path, MAX_PATH, L"%s\\PDF-ERA-crash-%04d%02d%02d-%02d%02d%02d.dmp", g_dumpDir, t.wYear, t.wMonth, t.wDay,
             t.wHour, t.wMinute, t.wSecond);
    HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei;
        mei.ThreadId = GetCurrentThreadId();
        mei.ExceptionPointers = info;
        mei.ClientPointers = FALSE;
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                          MINIDUMP_TYPE(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory), &mei, nullptr,
                          nullptr);
        CloseHandle(f);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

void installCrashHandler(const QString &dir)
{
#ifdef _WIN32
    QDir().mkpath(dir);
    const std::wstring d = QDir::toNativeSeparators(dir).toStdWString();
    wcsncpy(g_dumpDir, d.c_str(), MAX_PATH - 1);
    SetUnhandledExceptionFilter(crashFilter);
#else
    Q_UNUSED(dir);
#endif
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
