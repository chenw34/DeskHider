#include "Updater.h"

#include <cwchar>
#include <string>
#include <vector>

#include "Log.h"

namespace {

std::wstring QuoteArg(const std::wstring& s) {
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (const wchar_t c : s) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out.push_back(L'"');
            backslashes = 0;
        } else {
            if (backslashes) {
                out.append(backslashes, L'\\');
                backslashes = 0;
            }
            out.push_back(c);
        }
    }
    out.append(backslashes * 2, L'\\');
    out.push_back(L'"');
    return out;
}

std::wstring FullPath(const std::wstring& p) {
    if (p.empty()) return {};
    const DWORD need = GetFullPathNameW(p.c_str(), 0, nullptr, nullptr);
    if (need == 0) return {};
    std::vector<wchar_t> buf(need);
    const DWORD n = GetFullPathNameW(p.c_str(), need, buf.data(), nullptr);
    if (n == 0 || n >= need) return {};
    return std::wstring(buf.data(), n);
}

std::wstring CurrentModulePath() {
    std::vector<wchar_t> buf(1024);
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size() - 1) return std::wstring(buf.data(), n);
        if (buf.size() >= 32768) return {};
        buf.resize(buf.size() * 2);
    }
}

bool IsExeFile(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY)) return false;
    if (path.size() < 4) return false;
    return _wcsicmp(path.c_str() + path.size() - 4, L".exe") == 0;
}

bool SamePath(const std::wstring& a, const std::wstring& b) {
    return !a.empty() && !b.empty() && _wcsicmp(a.c_str(), b.c_str()) == 0;
}

bool WaitForProcessExit(DWORD pid, DWORD timeoutMs) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    while (GetTickCount64() < deadline) {
        HANDLE h = OpenProcess(SYNCHRONIZE, FALSE, pid);
        if (!h) {
            const DWORD err = GetLastError();
            if (err == ERROR_INVALID_PARAMETER) return true;  // 进程已不存在
            Sleep(100);
            continue;
        }
        const DWORD wait = WaitForSingleObject(h, 500);
        CloseHandle(h);
        if (wait == WAIT_OBJECT_0) return true;
    }
    return false;
}

void ReportFailure(const std::wstring& message) {
    logger::Error(L"Updater failed: %ls", message.c_str());
    MessageBoxW(nullptr, (L"DeskHider 自动更新失败：\n" + message + L"\n\n当前版本保持不变，可手动下载新版。").c_str(),
                L"DeskHider 更新失败", MB_ICONERROR | MB_OK);
}

void RemoveDirectoryContents(const std::wstring& dir) {
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    if (find == INVALID_HANDLE_VALUE) return;
    do {
        if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
        const std::wstring path = dir + L"\\" + fd.cFileName;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            RemoveDirectoryContents(path);
            RemoveDirectoryW(path.c_str());
        } else {
            DeleteFileW(path.c_str());
        }
    } while (FindNextFileW(find, &fd));
    FindClose(find);
}

}  // namespace

std::wstring updater::BuildApplyUpdateCommandLine(DWORD oldPid, const std::wstring& targetExe,
                                                  const std::wstring& newExe) {
    return QuoteArg(newExe) + L" --apply-update " + std::to_wstring(oldPid) + L" " + QuoteArg(targetExe) + L" " +
           QuoteArg(newExe);
}

void updater::CleanupOldExecutable(const std::wstring& currentExe) {
    if (currentExe.empty()) return;
    const std::wstring oldFile = currentExe + L".old";
    if (GetFileAttributesW(oldFile.c_str()) != INVALID_FILE_ATTRIBUTES) {
        if (DeleteFileW(oldFile.c_str())) logger::Info(L"Removed previous update backup: %ls", oldFile.c_str());
    }
}

void updater::CleanupUpdateCache() {
    wchar_t base[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;
    const std::wstring root = std::wstring(base, n) + L"\\DeskHider\\updates";
    RemoveDirectoryContents(root);
    RemoveDirectoryW(root.c_str());
}

bool updater::ValidateApplyUpdate(DWORD oldPid, const std::wstring& helperExe, const std::wstring& targetExe,
                                  const std::wstring& newExe) {
    const std::wstring helperFull = FullPath(helperExe);
    const std::wstring targetFull = FullPath(targetExe);
    const std::wstring newFull = FullPath(newExe);
    if (oldPid == 0 || helperFull.empty() || !IsExeFile(targetFull) || !IsExeFile(newFull)) return false;
    return SamePath(helperFull, newFull) && !SamePath(targetFull, newFull);
}

int updater::Run(DWORD oldPid, const std::wstring& targetExe, const std::wstring& newExe) {
    const std::wstring helperExe = CurrentModulePath();
    const std::wstring targetFull = FullPath(targetExe);
    const std::wstring newFull = FullPath(newExe);
    logger::Info(L"Updater started: oldPid=%lu target=%ls newExe=%ls", oldPid, targetFull.c_str(), newFull.c_str());
    if (!ValidateApplyUpdate(oldPid, helperExe, targetExe, newExe)) {
        ReportFailure(L"更新参数无效或更新来源校验失败");
        return 1;
    }
    if (!WaitForProcessExit(oldPid, 30000)) {
        ReportFailure(L"等待旧进程退出超时");
        return 1;
    }
    // watchdog 以旧 exe 启动，主进程退出后需要短暂时间自行退出并释放 exe 文件占用
    const std::wstring backup = targetFull + L".old";
    bool renamed = false;
    DWORD renameErr = 0;
    for (int i = 0; i < 100; ++i) {
        DeleteFileW(backup.c_str());
        if (MoveFileExW(targetFull.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING)) {
            renamed = true;
            break;
        }
        renameErr = GetLastError();
        Sleep(100);
    }
    if (!renamed) {
        ReportFailure(L"无法替换当前程序文件（错误码 " + std::to_wstring(renameErr) + L"）");
        return 1;
    }

    if (!CopyFileW(newFull.c_str(), targetFull.c_str(), FALSE)) {
        const DWORD err = GetLastError();
        const bool rolledBack = MoveFileExW(backup.c_str(), targetFull.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
        if (rolledBack) {
            ReportFailure(L"复制新版本失败（错误码 " + std::to_wstring(err) + L"）");
        } else {
            ReportFailure(L"复制新版本失败（错误码 " + std::to_wstring(err) + L"），且自动回滚失败。请手动将\n" + backup +
                          L"\n重命名为\n" + targetFull);
        }
        return 1;
    }

    std::wstring cmd = QuoteArg(targetFull);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(targetFull.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        const DWORD err = GetLastError();
        DeleteFileW(targetFull.c_str());
        const bool rolledBack = MoveFileExW(backup.c_str(), targetFull.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
        if (rolledBack) {
            ReportFailure(L"启动新版本失败（错误码 " + std::to_wstring(err) + L"）");
        } else {
            ReportFailure(L"启动新版本失败（错误码 " + std::to_wstring(err) + L"），且自动回滚失败。请手动将\n" + backup +
                          L"\n重命名为\n" + targetFull);
        }
        return 1;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    // 保留 .old 备份，等新版本成功启动后在 Init 末尾清理；缓存 exe 由新版本启动时的 CleanupUpdateCache 清理
    logger::Info(L"Updater completed: newPid=%lu target=%ls backup=%ls", pi.dwProcessId, targetFull.c_str(),
                 backup.c_str());
    return 0;
}
