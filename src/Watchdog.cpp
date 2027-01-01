#include "Watchdog.h"

#include <string>

#include "Log.h"
#include "Shell.h"

namespace {

DWORD g_parentPid = 0;

LONG WINAPI WatchdogCrashFilter(EXCEPTION_POINTERS* ep) {
    const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    const void* address = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    logger::Error(L"Unhandled exception in watchdog: code=0x%08lX address=%p parentPid=%lu", code, address, g_parentPid);
    if (shell::RecoverFromJournal(g_parentPid)) {
        shell::ForceRestoreCursor();
        logger::Warn(L"Watchdog crash recovery completed for parentPid=%lu", g_parentPid);
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void RecoverAfterParentExit(DWORD parentPid) {
    shell::ShellJournal journal;
    if (!shell::LoadShellJournal(journal)) {
        logger::Info(L"Parent exited with no pending shell journal; nothing to restore");
        return;
    }
    if (journal.ownerPid != parentPid) {
        logger::Warn(L"Pending shell journal belongs to pid=%lu, not exited parentPid=%lu; skipped", journal.ownerPid,
                     parentPid);
        return;
    }
    logger::Warn(L"Parent exited with pending shell state: iconsHidden=%d taskbar=%d autoHideOriginal=%u "
                 L"cursorHidden=%d; restoring",
                 journal.iconsHidden ? 1 : 0, static_cast<int>(journal.taskbar), journal.autoHideOriginal,
                 journal.cursorHidden ? 1 : 0);
    const bool recovered = shell::RecoverFromJournal(parentPid);
    if (recovered) shell::ForceRestoreCursor();
    if (recovered) {
        logger::Info(L"Watchdog recovery completed for parentPid=%lu", parentPid);
    } else {
        logger::Warn(L"Watchdog recovery skipped for parentPid=%lu (journal changed before restore)", parentPid);
    }
}

}  // namespace

bool watchdog::StartForCurrentProcess() {
    wchar_t exe[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        logger::Error(L"Failed to start watchdog: GetModuleFileName failed error=%lu", GetLastError());
        return false;
    }

    std::wstring cmd = L"\"" + std::wstring(exe, n) + L"\" --watchdog " +
                       std::to_wstring(GetCurrentProcessId());
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
    if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi)) {
        logger::Error(L"Failed to start watchdog: parentPid=%lu error=%lu", GetCurrentProcessId(), GetLastError());
        return false;
    }
    logger::Info(L"Watchdog started: parentPid=%lu watchdogPid=%lu", GetCurrentProcessId(), pi.dwProcessId);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return true;
}

int watchdog::Run(DWORD parentPid) {
    g_parentPid = parentPid;
    SetUnhandledExceptionFilter(WatchdogCrashFilter);
    logger::Info(L"Watchdog process started: parentPid=%lu selfPid=%lu", parentPid, GetCurrentProcessId());

    HANDLE parent = OpenProcess(SYNCHRONIZE, FALSE, parentPid);
    if (!parent) {
        const DWORD error = GetLastError();
        if (error == ERROR_INVALID_PARAMETER) {
            // 主进程可能在守护进程打开句柄前就已退出
            logger::Warn(L"Parent already exited before watchdog attach: parentPid=%lu", parentPid);
            RecoverAfterParentExit(parentPid);
        } else {
            logger::Error(L"Watchdog OpenProcess failed: parentPid=%lu error=%lu", parentPid, error);
        }
        return 0;
    }
    // 常驻期间不占用多余工作集
    SetProcessWorkingSetSize(GetCurrentProcess(), static_cast<SIZE_T>(-1), static_cast<SIZE_T>(-1));
    WaitForSingleObject(parent, INFINITE);
    CloseHandle(parent);
    logger::Info(L"Parent process exited: parentPid=%lu", parentPid);
    RecoverAfterParentExit(parentPid);
    return 0;
}
