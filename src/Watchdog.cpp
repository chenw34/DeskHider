#include "Watchdog.h"

#include <sddl.h>

#include <string>
#include <vector>

#include "Log.h"
#include "Sha256.h"
#include "Shell.h"

namespace {

constexpr wchar_t kRecoveryTaskName[] = L"DeskHiderRecovery";
constexpr DWORD kSchtasksTimeoutMs = 15000;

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

bool SameFileHash(const std::wstring& a, const std::wstring& b) {
    std::wstring ha;
    std::wstring hb;
    std::wstring error;
    if (!sha256::ComputeFileSha256(a, ha, error)) return false;
    if (!sha256::ComputeFileSha256(b, hb, error)) return false;
    return ha == hb;
}

// 把主程序复制到独立路径和进程名，避免按 DeskHider 进程名清理时连带结束守护进程。
bool PrepareWatchdogExe(const std::wstring& self, std::wstring& outPath) {
    wchar_t local[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        logger::Warn(L"Watchdog copy skipped: LOCALAPPDATA unavailable error=%lu; using current exe", GetLastError());
        outPath = self;
        return false;
    }

    std::wstring dir(local, n);
    dir += L"\\DeskHider";
    CreateDirectoryW(dir.c_str(), nullptr);
    dir += L"\\watchdog";
    CreateDirectoryW(dir.c_str(), nullptr);

    const std::wstring dest = dir + L"\\DeskHiderWatchdog.exe";
    if (SameFileHash(self, dest)) {
        outPath = dest;
        return true;
    }

    const std::wstring tmp = dest + L".tmp";
    DeleteFileW(tmp.c_str());
    if (!CopyFileW(self.c_str(), tmp.c_str(), FALSE)) {
        const DWORD error = GetLastError();
        DeleteFileW(tmp.c_str());
        logger::Warn(L"Watchdog copy failed: copy source to temp error=%lu; using current exe", error);
        outPath = self;
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD error = GetLastError();
        DeleteFileW(tmp.c_str());
        logger::Warn(L"Watchdog copy failed: replace dest error=%lu; using current exe", error);
        outPath = self;
        return false;
    }
    outPath = dest;
    return true;
}

std::wstring SystemToolPath(const wchar_t* tool) {
    wchar_t sysDir[MAX_PATH] = {};
    const UINT n = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return tool;
    std::wstring path(sysDir, n);
    path += L"\\";
    path += tool;
    return path;
}

bool RunHiddenProcess(const std::wstring& commandLine, DWORD& exitCode) {
    exitCode = 1;
    std::wstring cmd = commandLine;
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW;
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi)) {
        logger::Warn(L"Recovery task command failed to start: error=%lu", GetLastError());
        return false;
    }
    const DWORD wait = WaitForSingleObject(pi.hProcess, kSchtasksTimeoutMs);
    bool ok = false;
    if (wait == WAIT_OBJECT_0) {
        ok = GetExitCodeProcess(pi.hProcess, &exitCode) != FALSE;
    } else {
        logger::Warn(L"Recovery task command timed out after %lu ms", kSchtasksTimeoutMs);
        TerminateProcess(pi.hProcess, 1);
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return ok;
}

bool RecoveryTaskExists() {
    const std::wstring schtasks = SystemToolPath(L"schtasks.exe");
    std::wstring cmd = L"\"" + schtasks + L"\" /Query /TN \"" + kRecoveryTaskName + L"\"";
    DWORD exitCode = 1;
    return RunHiddenProcess(cmd, exitCode) && exitCode == 0;
}

bool CurrentUserSid(std::wstring& sid) {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    DWORD needed = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &needed);
    std::vector<BYTE> buffer(needed);
    bool ok = false;
    if (needed > 0 && GetTokenInformation(token, TokenUser, buffer.data(), needed, &needed)) {
        const auto* user = reinterpret_cast<const TOKEN_USER*>(buffer.data());
        LPWSTR text = nullptr;
        if (ConvertSidToStringSidW(user->User.Sid, &text) && text) {
            sid = text;
            LocalFree(text);
            ok = true;
        }
    }
    CloseHandle(token);
    return ok;
}

std::wstring XmlEscape(const std::wstring& text) {
    std::wstring out;
    out.reserve(text.size() + 16);
    for (const wchar_t ch : text) {
        switch (ch) {
            case L'&': out += L"&amp;"; break;
            case L'<': out += L"&lt;"; break;
            case L'>': out += L"&gt;"; break;
            case L'"': out += L"&quot;"; break;
            case L'\'': out += L"&apos;"; break;
            default: out.push_back(ch); break;
        }
    }
    return out;
}

bool WriteUtf16File(const std::wstring& path, const std::wstring& text) {
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    const WORD bom = 0xFEFF;
    DWORD written = 0;
    bool ok = WriteFile(file, &bom, sizeof(bom), &written, nullptr) != FALSE && written == sizeof(bom);
    if (ok) {
        const DWORD bytes = static_cast<DWORD>(text.size() * sizeof(wchar_t));
        ok = WriteFile(file, text.data(), bytes, &written, nullptr) != FALSE && written == bytes;
    }
    CloseHandle(file);
    return ok;
}

}  // namespace

bool watchdog::StartForCurrentProcess() {
    wchar_t exe[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        logger::Error(L"Failed to start watchdog: GetModuleFileName failed error=%lu", GetLastError());
        return false;
    }
    const std::wstring self(exe, n);
    std::wstring launchExe;
    const bool dedicated = PrepareWatchdogExe(self, launchExe);

    const DWORD parentPid = GetCurrentProcessId();
    std::wstring cmd = L"\"" + launchExe + L"\" --watchdog " + std::to_wstring(parentPid);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    const DWORD flags = CREATE_NO_WINDOW | BELOW_NORMAL_PRIORITY_CLASS;
    if (!CreateProcessW(launchExe.c_str(), cmd.data(), nullptr, nullptr, FALSE, flags, nullptr, nullptr, &si, &pi)) {
        logger::Error(L"Failed to start watchdog: parentPid=%lu error=%lu", parentPid, GetLastError());
        return false;
    }
    logger::Info(L"Watchdog started: parentPid=%lu watchdogPid=%lu dedicated=%d path=%ls", parentPid, pi.dwProcessId,
                 dedicated ? 1 : 0, launchExe.c_str());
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

int watchdog::RecoverIfNeeded() {
    shell::ShellJournal journal;
    if (!shell::LoadShellJournal(journal)) return 0;

    if (journal.ownerPid != 0) {
        HANDLE owner = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, journal.ownerPid);
        if (owner) {
            const DWORD wait = WaitForSingleObject(owner, 0);
            CloseHandle(owner);
            if (wait == WAIT_TIMEOUT) return 0;  // 主进程仍存活，不干预
        } else if (GetLastError() == ERROR_ACCESS_DENIED) {
            return 0;  // 无法确认已退出时保守跳过
        }
    }

    logger::Warn(L"Scheduled recovery found stale shell state: ownerPid=%lu iconsHidden=%d taskbar=%d "
                 L"autoHideOriginal=%u cursorHidden=%d; restoring",
                 journal.ownerPid, journal.iconsHidden ? 1 : 0, static_cast<int>(journal.taskbar),
                 journal.autoHideOriginal, journal.cursorHidden ? 1 : 0);
    if (shell::RecoverFromJournal(journal.ownerPid)) {
        shell::ForceRestoreCursor();
        logger::Info(L"Scheduled recovery completed for ownerPid=%lu", journal.ownerPid);
    } else {
        logger::Warn(L"Scheduled recovery skipped for ownerPid=%lu (journal changed before restore)", journal.ownerPid);
    }
    return 0;
}

bool watchdog::SyncRecoveryTask(bool enabled) {
    const std::wstring schtasks = SystemToolPath(L"schtasks.exe");
    if (!enabled) {
        if (!RecoveryTaskExists()) return true;
        std::wstring cmd = L"\"" + schtasks + L"\" /Delete /F /TN \"" + kRecoveryTaskName + L"\"";
        DWORD exitCode = 1;
        if (!RunHiddenProcess(cmd, exitCode) || exitCode != 0) {
            logger::Warn(L"Disabling recovery task failed: exitCode=%lu", exitCode);
            return false;
        }
        logger::Info(L"Recovery task disabled");
        return true;
    }

    wchar_t exe[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        logger::Warn(L"Enabling recovery task failed: GetModuleFileName error=%lu", GetLastError());
        return false;
    }
    std::wstring sid;
    if (!CurrentUserSid(sid)) {
        logger::Warn(L"Enabling recovery task failed: cannot resolve current user SID error=%lu", GetLastError());
        return false;
    }

    wchar_t local[MAX_PATH] = {};
    const DWORD localLen = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    const std::wstring baseDir =
        (localLen > 0 && localLen < MAX_PATH) ? std::wstring(local, localLen) + L"\\DeskHider" : logger::LogDir();
    const std::wstring taskDir = baseDir + L"\\watchdog";
    CreateDirectoryW(baseDir.c_str(), nullptr);
    CreateDirectoryW(taskDir.c_str(), nullptr);
    const std::wstring xmlPath = taskDir + L"\\DeskHiderRecovery.xml";

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t startBoundary[32] = {};
    swprintf_s(startBoundary, L"%04u-%02u-%02uT00:00:00", st.wYear, st.wMonth, st.wDay);

    const std::wstring xml =
        L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
        L"<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
        L"  <RegistrationInfo><URI>\\" + std::wstring(kRecoveryTaskName) + L"</URI></RegistrationInfo>\r\n"
        L"  <Principals><Principal id=\"Author\"><UserId>" + sid +
        L"</UserId><LogonType>InteractiveToken</LogonType></Principal></Principals>\r\n"
        L"  <Settings>\r\n"
        L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
        L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
        L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
        L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
        L"    <ExecutionTimeLimit>PT1M</ExecutionTimeLimit>\r\n"
        L"  </Settings>\r\n"
        L"  <Triggers><TimeTrigger><StartBoundary>" + std::wstring(startBoundary) +
        L"</StartBoundary><Repetition><Interval>PT1M</Interval><StopAtDurationEnd>false</StopAtDurationEnd></Repetition>"
        L"</TimeTrigger></Triggers>\r\n"
        L"  <Actions Context=\"Author\"><Exec><Command>" + XmlEscape(std::wstring(exe, n)) +
        L"</Command><Arguments>--recover-if-needed</Arguments></Exec></Actions>\r\n"
        L"</Task>\r\n";
    if (!WriteUtf16File(xmlPath, xml)) {
        logger::Warn(L"Enabling recovery task failed: cannot write task XML error=%lu", GetLastError());
        return false;
    }

    const std::wstring command = L"\"" + std::wstring(exe, n) + L"\" --recover-if-needed";
    std::wstring cmd = L"\"" + schtasks + L"\" /Create /F /TN \"" + kRecoveryTaskName + L"\" /XML \"" + xmlPath + L"\"";
    DWORD exitCode = 1;
    const bool ok = RunHiddenProcess(cmd, exitCode) && exitCode == 0;
    DeleteFileW(xmlPath.c_str());
    if (!ok) {
        logger::Warn(L"Enabling recovery task failed: exitCode=%lu", exitCode);
        return false;
    }
    logger::Info(L"Recovery task enabled: every 1 minute command=%ls", command.c_str());
    return true;
}
