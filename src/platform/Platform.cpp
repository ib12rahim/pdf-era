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
#include <shlobj.h>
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

#ifdef _WIN32
namespace {

const wchar_t kProgId[] = L"PDFERA.Document";
const wchar_t kAppName[] = L"PDF ERA";

std::wstring w(const QString &s) { return s.toStdWString(); }

QString exePath() { return QDir::toNativeSeparators(QCoreApplication::applicationFilePath()); }
QString exeName() { return QFileInfo(QCoreApplication::applicationFilePath()).fileName(); }

bool setStr(const std::wstring &key, const wchar_t *name, const std::wstring &value)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_SZ, value.c_str(),
                           DWORD((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS;
}

bool setEmpty(const std::wstring &key, const wchar_t *name)
{
    return RegSetKeyValueW(HKEY_CURRENT_USER, key.c_str(), name, REG_NONE, nullptr, 0) == ERROR_SUCCESS;
}

std::wstring readStr(const std::wstring &key, const wchar_t *name)
{
    wchar_t buf[2048];
    DWORD size = sizeof buf;
    if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), name, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return buf;
}

const std::wstring kClasses = L"Software\\Classes\\";

bool writeKeys()
{
    const std::wstring exe = w(exePath());
    const std::wstring cmd = L"\"" + exe + L"\" \"%1\"";
    const std::wstring icon = exe + L",0";
    const std::wstring prog = kClasses + kProgId;
    const std::wstring app = kClasses + L"Applications\\" + w(exeName());
    const std::wstring caps = L"Software\\PDF ERA\\Capabilities";
    bool ok = true;
    ok &= setStr(prog, nullptr, L"PDF Document (PDF ERA)");
    ok &= setStr(prog + L"\\DefaultIcon", nullptr, icon);
    ok &= setStr(prog + L"\\shell\\open\\command", nullptr, cmd);
    ok &= setStr(prog + L"\\Application", L"ApplicationName", kAppName);
    ok &= setEmpty(kClasses + L".pdf\\OpenWithProgids", kProgId);
    ok &= setStr(app, L"FriendlyAppName", kAppName);
    ok &= setStr(app + L"\\DefaultIcon", nullptr, icon);
    ok &= setStr(app + L"\\shell\\open\\command", nullptr, cmd);
    ok &= setStr(app + L"\\SupportedTypes", L".pdf", L"");
    ok &= setStr(caps, L"ApplicationName", kAppName);
    ok &= setStr(caps, L"ApplicationDescription", L"PDF reader, search and OCR for engineering documents");
    ok &= setStr(caps + L"\\FileAssociations", L".pdf", kProgId);
    ok &= setStr(L"Software\\RegisteredApplications", kAppName, L"Software\\PDF ERA\\Capabilities");
    ok &= setStr(L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + w(exeName()), nullptr, exe);
    return ok;
}

void notifyShell() { SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr); }

} // namespace
#endif

bool isOpenWithRegistered()
{
#ifdef _WIN32
    return !readStr(kClasses + kProgId + L"\\shell\\open\\command", nullptr).empty();
#else
    return false;
#endif
}

bool registerOpenWith(bool on)
{
#ifdef _WIN32
    bool ok = true;
    if (on) {
        ok = writeKeys();
    } else {
        RegDeleteTreeW(HKEY_CURRENT_USER, (kClasses + kProgId).c_str());
        RegDeleteKeyValueW(HKEY_CURRENT_USER, (kClasses + L".pdf\\OpenWithProgids").c_str(), kProgId);
        RegDeleteTreeW(HKEY_CURRENT_USER, (kClasses + L"Applications\\" + w(exeName())).c_str());
        RegDeleteTreeW(HKEY_CURRENT_USER, L"Software\\PDF ERA\\Capabilities");
        RegDeleteKeyValueW(HKEY_CURRENT_USER, L"Software\\RegisteredApplications", kAppName);
        RegDeleteTreeW(HKEY_CURRENT_USER, (L"Software\\Microsoft\\Windows\\CurrentVersion\\App Paths\\" + w(exeName())).c_str());
    }
    notifyShell();
    return ok;
#else
    Q_UNUSED(on);
    return false;
#endif
}

void refreshOpenWithPath()
{
#ifdef _WIN32
    const std::wstring cur = readStr(kClasses + kProgId + L"\\shell\\open\\command", nullptr);
    if (cur.empty())
        return;
    // Command is "<exe>" "%1": only repoint when the registered exe no longer exists, so a portable copy
    // never takes over from an installed PDF ERA (or another copy) that still works.
    const size_t end = cur.find(L'"', 1);
    const QString registered = end == std::wstring::npos ? QString() : QString::fromStdWString(cur.substr(1, end - 1));
    if (!registered.isEmpty() && !QFileInfo::exists(registered) && writeKeys())
        notifyShell();
#endif
}

} // namespace era::platform
