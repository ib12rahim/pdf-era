#include "CrashHandler.h"

#include <QDir>

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <cstdio>
#endif

namespace era {

#ifdef _WIN32
namespace {
wchar_t g_dumpDir[MAX_PATH] = { 0 };

void printStack(EXCEPTION_POINTERS *info)
{
    HANDLE process = GetCurrentProcess();
    HANDLE thread = GetCurrentThread();
    SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
    SymInitialize(process, nullptr, TRUE);
    CONTEXT ctx = *info->ContextRecord;
    STACKFRAME64 frame = {};
    frame.AddrPC.Offset = ctx.Rip;
    frame.AddrPC.Mode = AddrModeFlat;
    frame.AddrFrame.Offset = ctx.Rbp;
    frame.AddrFrame.Mode = AddrModeFlat;
    frame.AddrStack.Offset = ctx.Rsp;
    frame.AddrStack.Mode = AddrModeFlat;
    fprintf(stderr, "PDF ERA crash: exception 0x%08lX at %p\n", info->ExceptionRecord->ExceptionCode,
            info->ExceptionRecord->ExceptionAddress);
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2)
        fprintf(stderr, "  access violation %s address %p\n",
                info->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading",
                reinterpret_cast<void *>(info->ExceptionRecord->ExceptionInformation[1]));
    char buf[sizeof(SYMBOL_INFO) + 512];
    for (int i = 0; i < 48; ++i) {
        if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, thread, &frame, &ctx, nullptr, SymFunctionTableAccess64,
                         SymGetModuleBase64, nullptr))
            break;
        if (frame.AddrPC.Offset == 0)
            break;
        auto *sym = reinterpret_cast<SYMBOL_INFO *>(buf);
        memset(buf, 0, sizeof buf);
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 511;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 line = {};
        line.SizeOfStruct = sizeof line;
        DWORD ldisp = 0;
        char modName[MAX_PATH] = "?";
        HMODULE mod = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(frame.AddrPC.Offset), &mod))
            GetModuleFileNameA(mod, modName, MAX_PATH);
        const char *base = strrchr(modName, '\\');
        base = base ? base + 1 : modName;
        if (SymFromAddr(process, frame.AddrPC.Offset, &disp, sym)) {
            if (SymGetLineFromAddr64(process, frame.AddrPC.Offset, &ldisp, &line))
                fprintf(stderr, "  #%02d %s!%s+0x%llx (%s:%lu)\n", i, base, sym->Name, disp, line.FileName,
                        line.LineNumber);
            else
                fprintf(stderr, "  #%02d %s!%s+0x%llx\n", i, base, sym->Name, disp);
        } else {
            fprintf(stderr, "  #%02d %s+%p\n", i, base, reinterpret_cast<void *>(frame.AddrPC.Offset));
        }
    }
    fflush(stderr);
}

LONG WINAPI filter(EXCEPTION_POINTERS *info)
{
    printStack(info);
    if (g_dumpDir[0]) {
        SYSTEMTIME t;
        GetLocalTime(&t);
        wchar_t path[MAX_PATH];
        swprintf(path, MAX_PATH, L"%s\\PDF-ERA-crash-%04d%02d%02d-%02d%02d%02d.dmp", g_dumpDir, t.wYear, t.wMonth,
                 t.wDay, t.wHour, t.wMinute, t.wSecond);
        HANDLE f = CreateFileW(path, GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f != INVALID_HANDLE_VALUE) {
            MINIDUMP_EXCEPTION_INFORMATION mei;
            mei.ThreadId = GetCurrentThreadId();
            mei.ExceptionPointers = info;
            mei.ClientPointers = FALSE;
            MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f,
                              MINIDUMP_TYPE(MiniDumpWithIndirectlyReferencedMemory | MiniDumpScanMemory), &mei,
                              nullptr, nullptr);
            CloseHandle(f);
        }
    }
    return EXCEPTION_CONTINUE_SEARCH;
}
} // namespace
#endif

void installCrashHandler(const QString &dumpDir)
{
#ifdef _WIN32
    if (!dumpDir.isEmpty()) {
        QDir().mkpath(dumpDir);
        const std::wstring d = QDir::toNativeSeparators(dumpDir).toStdWString();
        wcsncpy(g_dumpDir, d.c_str(), MAX_PATH - 1);
    }
    SetUnhandledExceptionFilter(filter);
#else
    Q_UNUSED(dumpDir);
#endif
}

} // namespace era
