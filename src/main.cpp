#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <dbghelp.h>

#include <shellapi.h>

#include <algorithm>
#include <cwchar>
#include <cwctype>
#include <cstdlib>
#include <string>
#include <vector>

#include "App.h"
#include "Config.h"
#include "Hooks.h"
#include "Log.h"
#include "Shell.h"
#include "Updater.h"
#include "Version.h"
#include "Watchdog.h"

namespace {

constexpr int kMaxCrashDumps = 5;

void PruneCrashDumps(const std::wstring& dir) {
    struct DumpItem {
        std::wstring path;
        FILETIME time{};
    };
    std::vector<DumpItem> items;
    WIN32_FIND_DATAW fd{};
    HANDLE find = FindFirstFileW((dir + L"\\DeskHider-*.dmp").c_str(), &fd);
    if (find != INVALID_HANDLE_VALUE) {
        do {
            if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
                items.push_back({dir + L"\\" + fd.cFileName, fd.ftLastWriteTime});
            }
        } while (FindNextFileW(find, &fd));
        FindClose(find);
    }
    if (items.size() < static_cast<size_t>(kMaxCrashDumps)) return;
    std::sort(items.begin(), items.end(),
              [](const DumpItem& a, const DumpItem& b) { return CompareFileTime(&a.time, &b.time) < 0; });
    while (items.size() >= static_cast<size_t>(kMaxCrashDumps)) {
        // 删除失败时保留该项并停止清理，避免实际数量继续超过上限
        if (!DeleteFileW(items.front().path.c_str())) break;
        items.erase(items.begin());
    }
}

void WriteCrashDump(EXCEPTION_POINTERS* ep) {
    const std::wstring dir = logger::LogDir() + L"\\crash";
    if (!CreateDirectoryW(dir.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        logger::Warn(L"Failed to create crash dump directory: %ls", dir.c_str());
        return;
    }
    PruneCrashDumps(dir);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t name[96] = {};
    swprintf_s(name, L"DeskHider-%lu-%04u%02u%02u-%02u%02u%02u.dmp", GetCurrentProcessId(), st.wYear, st.wMonth,
               st.wDay, st.wHour, st.wMinute, st.wSecond);
    const std::wstring path = dir + L"\\" + name;
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        logger::Warn(L"Failed to create crash dump file: error=%lu", GetLastError());
        return;
    }
    MINIDUMP_EXCEPTION_INFORMATION mei{};
    mei.ThreadId = GetCurrentThreadId();
    mei.ExceptionPointers = ep;
    mei.ClientPointers = FALSE;
    const BOOL ok = MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), file, MiniDumpNormal,
                                      ep ? &mei : nullptr, nullptr, nullptr);
    CloseHandle(file);
    if (ok) {
        logger::Warn(L"Crash dump written: %ls", path.c_str());
    } else {
        logger::Warn(L"MiniDumpWriteDump failed: error=%lu", GetLastError());
        DeleteFileW(path.c_str());
    }
}

// 异常过滤器内堆或加载器状态可能已损坏，转储失败不能影响外壳恢复与进程退出
void SafeWriteCrashDump(EXCEPTION_POINTERS* ep) {
    __try {
        WriteCrashDump(ep);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// 未处理异常时按状态日志兜底恢复系统外壳状态（任务栏 / 自动隐藏 / 光标）
LONG WINAPI CrashRecoverShell(EXCEPTION_POINTERS* ep) {
    const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0;
    const void* address = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionAddress : nullptr;
    logger::Error(L"Unhandled exception in main: code=0x%08lX address=%p", code, address);
    const bool recovered = shell::RecoverFromJournal();
    shell::ForceRestoreCursor();
    SafeWriteCrashDump(ep);
    if (recovered) {
        logger::Warn(L"Main crash recovery completed");
    } else {
        logger::Info(L"Main crash recovery had no pending shell journal");
    }
    return EXCEPTION_EXECUTE_HANDLER;
}

void ShowUsage() {
    const std::wstring versionLine = std::wstring(L"当前版本：v") + deskhider::kVersion + L"\n\n";
    const std::wstring text =
        L"DeskHider — 桌面图标 / 任务栏自动隐藏工具\n" + versionLine +
        L"用法：DeskHider.exe [选项]\n"
        L"  （无选项）         启动并常驻托盘\n"
        L"  --no-tray          不显示托盘图标\n"
        L"  --settings         启动后直接打开设置窗口\n"
        L"  --restore          恢复图标、任务栏、自动隐藏设置与光标（有运行实例时转发，无实例时直接恢复残留状态）\n"
        L"  --recover-if-needed  定时任务内部使用：主进程已退出且存在残留状态日志时恢复桌面\n"
        L"  --toggle-icons     切换桌面图标显示 / 隐藏\n"
        L"  --toggle-taskbar   切换任务栏显示 / 隐藏\n"
        L"  --toggle-full      切换全部（图标 + 任务栏）显示 / 隐藏\n"
        L"  --exit             恢复全部显示并退出已运行实例\n"
        L"  --version          显示版本号\n"
        L"  --help             显示本帮助";
    MessageBoxW(nullptr, text.c_str(), L"DeskHider", MB_ICONINFORMATION | MB_OK);
}

void ShowVersion() {
    const std::wstring text = std::wstring(L"DeskHider v") + deskhider::kVersion + L"\r\n";
    std::string bytes;
    bytes.reserve(text.size());
    for (const wchar_t c : text) bytes.push_back(static_cast<char>(c));
    auto writeOut = [&bytes](HANDLE out) {
        if (!out || out == INVALID_HANDLE_VALUE || GetFileType(out) == FILE_TYPE_UNKNOWN) return false;
        DWORD written = 0;
        return WriteFile(out, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != FALSE;
    };
    // GUI 子系统程序：优先写继承的 stdout（重定向/管道），否则附着父控制台；都没有时退回消息框
    bool wrote = writeOut(GetStdHandle(STD_OUTPUT_HANDLE));
    if (!wrote && AttachConsole(ATTACH_PARENT_PROCESS)) {
        wrote = writeOut(GetStdHandle(STD_OUTPUT_HANDLE));
        FreeConsole();
    }
    if (!wrote) MessageBoxW(nullptr, text.c_str(), L"DeskHider", MB_ICONINFORMATION | MB_OK);
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    int action = kCliNone;
    bool noTray = false;
    DWORD watchdogPid = 0;
    DWORD applyUpdatePid = 0;
    bool applyUpdateRequested = false;
    bool recoverIfNeeded = false;
    bool checkUpdateRequested = false;
    std::wstring checkUpdateResultPath;
    std::wstring applyUpdateTarget;
    std::wstring applyUpdateNewExe;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring a = ToLower(argv[i]);
            if (a == L"--apply-update") {
                applyUpdateRequested = true;
                if (i + 3 < argc) {
                    wchar_t* end = nullptr;
                    const unsigned long pid = wcstoul(argv[i + 1], &end, 10);
                    if (end != argv[i + 1] && *end == L'\0' && pid != 0) {
                        applyUpdatePid = static_cast<DWORD>(pid);
                        applyUpdateTarget = argv[i + 2];
                        applyUpdateNewExe = argv[i + 3];
                    }
                    i += 3;
                } else {
                    i = argc;
                }
            } else if (a == L"--watchdog" && i + 1 < argc) {
                wchar_t* end = nullptr;
                const unsigned long pid = wcstoul(argv[++i], &end, 10);
                if (end != argv[i] && *end == L'\0' && pid != 0) watchdogPid = static_cast<DWORD>(pid);
            } else if (a == L"--check-update") {
                checkUpdateRequested = true;
                if (i + 1 < argc) {
                    checkUpdateResultPath = argv[++i];
                } else {
                    i = argc;
                }
            } else if (a == L"--recover-if-needed") {
                recoverIfNeeded = true;
            } else if (a == L"--no-tray") {
                noTray = true;
            } else if (a == L"--settings") {
                action = kCliSettings;
            } else if (a == L"--restore") {
                action = kCliRestore;
            } else if (a == L"--toggle-icons") {
                action = kCliToggleIcons;
            } else if (a == L"--toggle-taskbar") {
                action = kCliToggleTaskbar;
            } else if (a == L"--toggle-full") {
                action = kCliToggleFull;
            } else if (a == L"--exit") {
                action = kCliExit;
            } else if (a == L"--version" || a == L"-v") {
                ShowVersion();
                LocalFree(argv);
                return 0;
            } else if (a == L"--help" || a == L"-h" || a == L"/?") {
                ShowUsage();
                LocalFree(argv);
                return 0;
            }
        }
        LocalFree(argv);
    }

    // 更新检查辅助进程：不进入单实例互斥，也不初始化 UI / 配置，执行一次 HTTPS 检查后写结果文件退出
    if (checkUpdateRequested) return update::RunCheckHelper(deskhider::kVersion, checkUpdateResultPath);
    // 定时计划任务兜底：无窗口、不进入单实例互斥，只在主进程已退出且存在残留状态日志时恢复
    if (recoverIfNeeded) return watchdog::RecoverIfNeeded();
    // 更新助手模式：不进入单实例互斥，等待旧主进程退出后替换 exe 并启动新版本
    // 只要出现 --apply-update 就进入助手流程，参数缺失或非法由 updater::Run 校验并报错
    if (applyUpdateRequested) {
        return updater::Run(applyUpdatePid, applyUpdateTarget, applyUpdateNewExe);
    }
    // 守护进程模式：不进入单实例互斥，也不初始化 UI / 配置，只等待主进程退出
    if (watchdogPid != 0) return watchdog::Run(watchdogPid);

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetUnhandledExceptionFilter(CrashRecoverShell);

    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\DeskHider.SingleInstance");
    if (!mutex) return 1;  // 无法保证单实例时不再启动，避免出现两个常驻实例互相抢占
    const bool alreadyRunning = (GetLastError() == ERROR_ALREADY_EXISTS);
    if (alreadyRunning) {
        // 已有实例在运行：把命令行指令转发过去（等窗口就绪，处理刚启动时的竞态）
        HWND existing = nullptr;
        for (int i = 0; i < 60 && !existing; ++i) {
            existing = FindWindowW(kMainWindowClass, nullptr);
            if (!existing) Sleep(25);
        }
        int rc = 0;
        if (existing && action != kCliNone) {
            if (!PostMessageW(existing, WM_APP_CLI, static_cast<WPARAM>(action), 0)) rc = 1;
        } else if (!existing && action != kCliNone) {
            rc = 1;  // 常驻实例未响应，指令未送达
        }
        CloseHandle(mutex);
        return rc;
    }

    // 没有常驻实例时：--restore 直接按状态日志恢复上次被强杀 / 崩溃留下的系统外壳状态
    if (action == kCliRestore) {
        shell::RecoverFromJournal();
        shell::SyncIcons(false);
        shell::ShowTaskbars();
        shell::ForceRestoreCursor();
        CloseHandle(mutex);
        return 0;
    }
    // 没有常驻实例时，其余切换 / 退出类命令无需启动程序
    if (action == kCliToggleIcons || action == kCliToggleTaskbar || action == kCliToggleFull ||
        action == kCliExit) {
        CloseHandle(mutex);
        return 0;
    }

    AppConfig cfg;
    LoadConfig(cfg);
    cfg.noTray = cfg.noTray || noTray;

    App app;
    if (!app.Init(hInst, cfg, cfg.noTray)) {
        logger::Error(L"Main initialization failed");
        CloseHandle(mutex);
        return 1;
    }
    logger::Info(L"Main started: pid=%lu action=%d noTray=%d", GetCurrentProcessId(), action, noTray ? 1 : 0);
    // 主进程就绪后拉起守护进程：主进程被强杀 / 崩溃后由守护进程按状态日志恢复桌面
    watchdog::StartForCurrentProcess();
    if (!watchdog::SyncRecoveryTask(cfg.recoveryTask)) {
        logger::Warn(L"Recovery scheduled task is not active; watchdog recovery still applies");
    }
    if (action == kCliSettings) app.RequestCliAction(kCliSettings);
    const int rc = app.Run();
    logger::Info(L"Main exited: code=%d", rc);
    CloseHandle(mutex);
    return rc;
}
