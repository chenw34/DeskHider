#include <windows.h>

#include <shellapi.h>

#include <cwctype>
#include <string>

#include "App.h"
#include "Config.h"
#include "Hooks.h"
#include "Shell.h"

namespace {

// 未处理异常时按状态日志兜底恢复系统外壳状态（任务栏 / 自动隐藏 / 光标）
LONG WINAPI CrashRecoverShell(EXCEPTION_POINTERS*) {
    shell::RecoverFromJournal();
    shell::ForceRestoreCursor();
    return EXCEPTION_EXECUTE_HANDLER;
}

void ShowUsage() {
    MessageBoxW(nullptr,
                L"DeskHider — 桌面图标 / 任务栏自动隐藏工具\n\n"
                L"用法：DeskHider.exe [选项]\n"
                L"  （无选项）         启动并常驻托盘\n"
                L"  --no-tray          不显示托盘图标\n"
                L"  --settings         启动后直接打开设置窗口\n"
                L"  --restore          恢复图标、任务栏、自动隐藏设置与光标（有运行实例时转发，无实例时直接恢复残留状态）\n"
                L"  --toggle-icons     切换桌面图标显示 / 隐藏\n"
                L"  --toggle-taskbar   切换任务栏显示 / 隐藏\n"
                L"  --toggle-full      切换全部（图标 + 任务栏）显示 / 隐藏\n"
                L"  --exit             恢复全部显示并退出已运行实例\n"
                L"  --help             显示本帮助",
                L"DeskHider", MB_ICONINFORMATION | MB_OK);
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    SetUnhandledExceptionFilter(CrashRecoverShell);

    int action = kCliNone;
    bool noTray = false;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (argv) {
        for (int i = 1; i < argc; ++i) {
            const std::wstring a = ToLower(argv[i]);
            if (a == L"--no-tray") {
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
            } else if (a == L"--help" || a == L"-h" || a == L"/?") {
                ShowUsage();
                LocalFree(argv);
                return 0;
            }
        }
        LocalFree(argv);
    }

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
        CloseHandle(mutex);
        return 1;
    }
    if (action == kCliSettings) app.RequestCliAction(kCliSettings);
    const int rc = app.Run();
    CloseHandle(mutex);
    return rc;
}
