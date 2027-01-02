#include "App.h"

#include <shellapi.h>
#include <strsafe.h>
#include <wtsapi32.h>

#include <iterator>
#include <memory>
#include <new>
#include <string>
#include <thread>

#include "Hooks.h"
#include "Log.h"
#include "SettingsDialog.h"
#include "Sha256.h"
#include "Shell.h"
#include "Updater.h"
#include "Version.h"
#include "Watchdog.h"

namespace {

constexpr UINT_PTR kTimerId = 1;
constexpr UINT kTrayIconId = 1;
constexpr int kTrayIconRes = 101;
constexpr UINT kHousekeepingMs = 500;  // 常规巡检间隔；到点时按剩余毫秒精确触发，不靠轮询凑秒
constexpr UINT kMsgUpdateResult = WM_APP + 5;
constexpr UINT kMsgUpdateDownloaded = WM_APP + 8;

struct UpdateDownloadResult {
    std::wstring tag;
    std::wstring exePath;
    std::wstring error;
};

enum MenuId : UINT {
    IDM_ENABLED = 1001,
    IDM_PAUSE = 1002,
    IDM_TOGGLE_ICONS = 1010,
    IDM_TOGGLE_TASKBAR = 1011,
    IDM_TOGGLE_ALL = 1012,
    IDM_SETTINGS = 1020,
    IDM_AUTOSTART = 1021,
    IDM_OPEN_CONFIG = 1022,
    IDM_CHECK_UPDATES = 1023,
    IDM_OPEN_LOG = 1024,
    IDM_ABOUT = 1025,
    IDM_EXIT = 1030,
};

enum HotkeyId : int {
    HK_ALL = 1,
    HK_ICONS = 2,
    HK_TASKBAR = 3,
    HK_TRIGGER = 4,  // 快捷切换：按配置的触发快捷键执行 ToggleTarget 动作
    HK_EMERGENCY = 9,
};

// 任务栏实际应用状态
enum AppliedTaskbar : int {
    kTbVisible = 0,
    kTbFullHidden = 1,
    kTbAutoHidden = 2,
};

std::wstring JoinHotkeys(const std::vector<std::wstring>& items) {
    std::wstring s;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) s += L"、";
        s += items[i];
    }
    return s;
}

std::wstring CurrentExecutablePath() {
    std::vector<wchar_t> buf(1024);
    for (;;) {
        const DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n == 0) return {};
        if (n < buf.size() - 1) return std::wstring(buf.data(), n);
        if (buf.size() >= 32768) return {};
        buf.resize(buf.size() * 2);
    }
}

bool IsExecutableDirectoryWritable(const std::wstring& exePath) {
    const size_t slash = exePath.find_last_of(L"\\/");
    if (slash == std::wstring::npos) return false;
    const std::wstring probe = exePath.substr(0, slash + 1) + L".deskhider-write-test-" +
                               std::to_wstring(GetCurrentProcessId()) + L".tmp";
    HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                           FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    CloseHandle(h);
    return true;
}

std::wstring UpdateCacheDir(const std::wstring& tag) {
    wchar_t base[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"LOCALAPPDATA", base, MAX_PATH);
    std::wstring dir = (n > 0 && n < MAX_PATH) ? std::wstring(base, n) : L".";
    dir += L"\\DeskHider\\updates\\" + tag;
    // 逐级创建，失败留给后续 CreateFile 报错
    std::wstring cur;
    for (size_t i = 0; i < dir.size(); ++i) {
        cur.push_back(dir[i]);
        if (dir[i] == L'\\' || i + 1 == dir.size()) CreateDirectoryW(cur.c_str(), nullptr);
    }
    return dir;
}

}  // namespace

bool App::Init(HINSTANCE hInst, const AppConfig& cfg, bool noTray) {
    hInst_ = hInst;
    cfg_ = cfg;
    noTray_ = noTray || cfg.noTray;

    const uint64_t now = GetTickCount64();
    core_ = Core(now, cfg_.core);
    // 上次被强杀 / 崩溃留下的外壳状态先按状态日志恢复，再读取系统原本的自动隐藏状态
    shell::RecoverFromJournal();
    origAbsState_ = shell::QueryTaskbarAutoState();
    // 兜底：旧版本被强杀留下的隐藏任务栏 / 空白光标（当时还没有状态日志）
    shell::ShowTaskbars();
    shell::ForceRestoreCursor();
    taskbarCreatedMsg_ = RegisterWindowMessageW(L"TaskbarCreated");

    icon_ = static_cast<HICON>(LoadImageW(hInst_, MAKEINTRESOURCEW(kTrayIconRes), IMAGE_ICON,
                                         GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                         LR_DEFAULTCOLOR));
    if (!icon_) icon_ = LoadIconW(nullptr, IDI_APPLICATION);

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst_;
    wc.hIcon = icon_;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = kMainWindowClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    hwnd_ = CreateWindowExW(0, kMainWindowClass, L"DeskHider", WS_OVERLAPPEDWINDOW, 0, 0, 0, 0, nullptr,
                            nullptr, hInst_, this);
    if (!hwnd_) return false;

    WTSRegisterSessionNotification(hwnd_, NOTIFY_FOR_THIS_SESSION);
    hooks::Install(hwnd_);
    hooks::SetMouseTrigger(cfg_.mouseTrigger);
    hooks::SetMouseDoubleTrigger(cfg_.mouseDoubleTrigger);
    hooks::SetMouseDoubleClickMs(cfg_.mouseDoubleClickMs);
    hooks::SetIdleInputMode(cfg_.idleInput);
    guardFailed_ = !shell::InstallTaskbarGuard();
    RefreshProtectionState();
    ProcessPendingInput(now);

    RegisterHotkeys();
    if (!noTray_) trayAdded_ = CreateTrayIcon();

    SyncShell();
    UpdateTray();
    ScheduleNextTick();

    if (!noTray_) {
        if (!failedHotkeys_.empty()) {
            logger::Warn(L"Hotkey registration failed: count=%zu", failedHotkeys_.size());
            const std::wstring text =
                L"以下快捷键注册失败（可能被其他程序占用）：\n" + JoinHotkeys(failedHotkeys_) +
                L"\n可在托盘菜单“设置”中修改。";
            NotifyBalloon(L"DeskHider", text.c_str());
        } else if (!emergencyHotkeyOk_) {
            NotifyBalloon(L"DeskHider",
                          L"应急恢复键 Ctrl+Alt+Shift+D 注册失败，可能被其他程序占用，请留意。");
        } else if (guardFailed_) {
            NotifyBalloon(L"DeskHider", L"任务栏守护钩子安装失败，任务栏隐藏后可能被系统弹回。");
        }
        // 启动时后台检查一次更新：失败或无新版本保持静默，仅发现新版本时提示
        CheckForUpdates(nullptr, true);
    }
    // 初始化成功后再清理上次更新留下的备份与缓存，避免新版本首启失败时失去回退文件
    updater::CleanupOldExecutable(CurrentExecutablePath());
    updater::CleanupUpdateCache();
    return true;
}

int App::Run() {
    MSG msg;
    while (true) {
        const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r == 0) return static_cast<int>(msg.wParam);
        if (r < 0) return 1;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
}

void App::RequestCliAction(int action) {
    if (hwnd_) PostMessageW(hwnd_, WM_APP_CLI, static_cast<WPARAM>(action), 0);
}

LRESULT CALLBACK App::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    App* self = reinterpret_cast<App*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<App*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        if (self) self->hwnd_ = hwnd;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (self) return self->OnMessage(msg, wp, lp);
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT App::OnMessage(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_TIMER:
            if (wp == kTimerId) {
                OnTick();
                return 0;
            }
            if (wp == kMouseDeferredTimerId) {
                hooks::FlushPendingClick();
                return 0;
            }
            break;
        case WM_APP_INPUT:
            ProcessPendingInput(GetTickCount64());
            hooks::InputProcessed();
            AfterStateChange();
            return 0;
        case WM_APP_TRIGGER:
            OnMouseTrigger(wp != 0, false);
            return 0;
        case WM_APP_TRIGGER_DOUBLE:
            OnMouseTrigger(wp != 0, true);
            return 0;
        case WM_APP_TRAY:
            switch (LOWORD(lp)) {
                case WM_LBUTTONUP:
                    ProcessPendingInput(GetTickCount64());
                    core_.ToggleIcons();
                    AfterStateChange();
                    break;
                case WM_RBUTTONUP:
                case WM_CONTEXTMENU:
                    ShowTrayMenu();
                    break;
                default:
                    break;
            }
            return 0;
        case kMsgUpdateResult: {
            std::unique_ptr<update::CheckResult> result(reinterpret_cast<update::CheckResult*>(lp));
            updateChecking_ = false;
            HWND dialog = updateDialog_;
            updateDialog_ = nullptr;
            if (dialog && !IsWindow(dialog)) dialog = nullptr;
            const HWND settings = (settingsDialog_ && IsWindow(settingsDialog_)) ? settingsDialog_ : nullptr;
            const HWND notify = dialog ? dialog : settings;
            if (notify) SendMessageW(notify, kSettingsMsgUpdateDone, 0, 0);
            if (result) HandleUpdateResult(*result, dialog ? dialog : settings, wp != 0);
            return 0;
        }
        case kMsgUpdateDownloaded: {
            std::unique_ptr<UpdateDownloadResult> result(reinterpret_cast<UpdateDownloadResult*>(lp));
            updateDownloading_ = false;
            HWND owner = updateOwner_;
            updateOwner_ = nullptr;
            if (owner && !IsWindow(owner)) owner = nullptr;
            if (result) HandleUpdateDownloaded(result->tag, result->exePath, result->error, owner);
            else HandleUpdateDownloaded({}, {}, L"更新下载内部错误", owner);
            return 0;
        }
        case WM_APP_CLI:
            switch (static_cast<int>(wp)) {                case kCliRestore:
                    core_.RestoreAll();
                    AfterStateChange();
                    break;
                case kCliToggleIcons:
                    PrepareAction();
                    core_.ToggleIcons();
                    AfterStateChange();
                    break;
                case kCliToggleTaskbar:
                    PrepareAction();
                    core_.ToggleTaskbar();
                    AfterStateChange();
                    break;
                case kCliToggleFull:
                    PrepareAction();
                    core_.ToggleAll();
                    AfterStateChange();
                    break;
                case kCliSettings:
                    OpenSettings();
                    break;
                case kCliExit:
                    PostMessageW(hwnd_, WM_CLOSE, 0, 0);
                    break;
                default:
                    break;
            }
            return 0;
        case WM_HOTKEY:
            OnHotkey(static_cast<int>(wp));
            return 0;
        case WM_WTSSESSION_CHANGE:
            switch (wp) {
                case WTS_SESSION_LOCK:
                case WTS_CONSOLE_DISCONNECT:
                case WTS_REMOTE_DISCONNECT:
                    SetSessionSuspended(true);
                    break;
                case WTS_SESSION_UNLOCK:
                case WTS_CONSOLE_CONNECT:
                case WTS_REMOTE_CONNECT:
                    SetSessionSuspended(false);
                    break;
                default:
                    break;
            }
            return 0;
        case WM_QUERYENDSESSION:
            RestoreForSessionEnd();
            return TRUE;
        case WM_ENDSESSION:
            if (wp) {
                Cleanup();
                PostQuitMessage(0);
            }
            return 0;
        case WM_CLOSE:
            DestroyWindow(hwnd_);
            return 0;
        case WM_DESTROY:
            Cleanup();
            PostQuitMessage(0);
            return 0;
        default:
            break;
    }
    if (taskbarCreatedMsg_ != 0 && msg == taskbarCreatedMsg_) {
        // Explorer 重启：重建托盘图标并重新同步隐藏状态
        trayAdded_ = false;
        lastTip_.clear();
        if (!noTray_) trayAdded_ = CreateTrayIcon();
        SyncShell();
        UpdateTray();
        return 0;
    }
    return DefWindowProcW(hwnd_, msg, wp, lp);
}

// ---------------- 定时 / 输入 / 热键 ----------------

void App::OnTick() {
    const uint64_t now = GetTickCount64();
    RefreshProtectionState();
    ProcessPendingInput(now);
    // 托盘图标可能因 Explorer 尚未就绪而添加失败，这里补建
    if (!noTray_ && !trayAdded_) {
        trayAdded_ = CreateTrayIcon();
        if (trayAdded_) UpdateTray();
    }
    AfterStateChange();
}

void App::RefreshProtectionState() {
    const shell::ShellCoverage coverage = shell::QueryShellCoverage(hwnd_);
    fullscreenActive_ = coverage.fullscreenOrMaximized;
    screenCoveredActive_ = coverage.screenCovered;
}

void App::SetSessionSuspended(bool suspended) {
    if (sessionSuspended_ == suspended) return;
    sessionSuspended_ = suspended;
    const uint64_t now = GetTickCount64();
    if (suspended) {
        pausedBeforeSession_ = core_.Paused();
        core_.SetPaused(now, true);
    } else {
        core_.SetPaused(now, pausedBeforeSession_);
    }
    AfterStateChange();
}

void App::PrepareAction() {
    RefreshProtectionState();
    ProcessPendingInput(GetTickCount64());
}

void App::ProcessPendingInput(uint64_t now) {
    uint64_t last = hooks::Installed() ? hooks::LastInputTick() : hooks::SystemLastInputTick();
    if (last == 0) last = now;
    // 前台是管理员权限窗口时低级钩子可能漏收输入（UIPI）：隐藏期间用系统最后输入时间兜底唤醒。
    // buttons 模式不认鼠标移动，系统输入时间分不清事件类型，因此该模式不走兜底。
    if (hooks::Installed() && core_.AnyHidden() && hooks::IdleInputAllowsMoveFallback()) {
        const uint64_t systemLast = hooks::SystemLastInputTick();
        if (systemLast > last) last = systemLast;
    }
    core_.Advance(now, last, fullscreenActive_, screenCoveredActive_);
}

void App::AfterStateChange() {
    SyncShell();
    UpdateTray();
    ScheduleNextTick();
}

// 动态定时：平时每 500 ms 巡检一次；距自动隐藏只剩几百毫秒时，把定时器设到那一刻，
// 保证在最后一次真实输入后恰好 N 秒（N = IdleSeconds）触发，误差仅为系统定时器精度（毫秒级）。
void App::ScheduleNextTick() {
    if (!hwnd_) return;
    const uint64_t now = GetTickCount64();
    uint64_t next = kHousekeepingMs;
    const uint64_t due = core_.MsUntilAutoHide(now);
    if (due > 0 && due < next) next = due;
    if (next < 10) next = 10;
    SetTimer(hwnd_, kTimerId, static_cast<UINT>(next), nullptr);
}

void App::OnHotkey(int id) {
    const uint64_t now = GetTickCount64();
    RefreshProtectionState();
    ProcessPendingInput(now);

    if (id == HK_EMERGENCY) {
        core_.RestoreAll();
        // 应急恢复直接恢复系统现场，不依赖 appliedTaskbar_ 推断
        shell::SyncIcons(false);
        shell::ShowTaskbars();
        shell::SetTaskbarAutoHidden(false, origAbsState_);
        shell::ForceRestoreCursor();
        appliedTaskbar_ = kTbVisible;
        AfterStateChange();
        return;
    }
    // 这次按键只是把桌面从“自动隐藏”中唤醒：只唤醒，不再执行切换
    if (core_.AutoRestoredWithin(now, 450)) {
        AfterStateChange();
        return;
    }
    switch (id) {
        case HK_ALL:
            core_.ToggleAll();
            break;
        case HK_ICONS:
            core_.ToggleIcons();
            break;
        case HK_TASKBAR:
            core_.ToggleTaskbar();
            break;
        case HK_TRIGGER:
            ApplyTriggerAction();
            break;
        default:
            break;
    }
    AfterStateChange();
}

void App::OnMouseTrigger(bool woke, bool doubleClick) {
    RefreshProtectionState();
    ProcessPendingInput(GetTickCount64());
    // woke=true 表示这一下只是把桌面从“自动隐藏”中唤醒，不再切换目标
    if (!woke) ApplyTriggerAction(doubleClick);
    AfterStateChange();
}

void App::ApplyTriggerAction(bool doubleClick) {
    core_.ApplyTarget(doubleClick ? cfg_.doubleClickTarget : cfg_.toggleTarget);
}

// ---------------- 同步到系统外壳 ----------------

void App::SyncShell() {
    const bool iconsHidden = core_.IconsHidden();
    shell::SyncIcons(iconsHidden);

    const bool tbHidden = core_.TaskbarHidden();
    const bool wantAuto = (cfg_.taskbarMode == TaskbarMode::AutoHide);

    if (!tbHidden) {
        if (appliedTaskbar_ == kTbFullHidden) {
            shell::ShowTaskbars();
        } else if (appliedTaskbar_ == kTbAutoHidden) {
            shell::SetTaskbarAutoHidden(false, origAbsState_);
        }
        appliedTaskbar_ = kTbVisible;
    } else if (appliedTaskbar_ == kTbVisible) {
        if (wantAuto) {
            shell::SetTaskbarAutoHidden(true, origAbsState_);
            appliedTaskbar_ = kTbAutoHidden;
        } else {
            shell::HideTaskbarsFull();
            appliedTaskbar_ = kTbFullHidden;
        }
    } else if (appliedTaskbar_ == kTbFullHidden && wantAuto) {
        // 彻底隐藏 → 系统自动隐藏：先恢复窗口，再开启系统自动隐藏
        shell::ShowTaskbars();
        shell::SetTaskbarAutoHidden(true, origAbsState_);
        appliedTaskbar_ = kTbAutoHidden;
    } else if (appliedTaskbar_ == kTbAutoHidden && !wantAuto) {
        // 系统自动隐藏 → 彻底隐藏
        shell::SetTaskbarAutoHidden(false, origAbsState_);
        shell::HideTaskbarsFull();
        appliedTaskbar_ = kTbFullHidden;
    } else if (appliedTaskbar_ == kTbFullHidden) {
        // 幂等重试：Explorer 重启、任务栏重建或弹窗漏网时兜底再隐藏
        shell::HideTaskbarsFull();
    }

    shell::SetGuardActive(appliedTaskbar_ == kTbFullHidden);
    SyncHooksState();
}

void App::SyncHooksState() {
    const bool anyAuto =
        (core_.Icons() == Comp::HiddenAuto) || (core_.Taskbar() == Comp::HiddenAuto);
    hooks::SetAutoHidden(anyAuto);
    // 隐藏桌面（自动或手动）期间隐藏鼠标光标，任意真实输入或恢复显示后还原
    shell::SetCursorHidden(cfg_.core.hideCursor && core_.CursorHidden());
    hooks::SetCursorHidden(shell::IsCursorHidden());
    // 暂停或全屏 / 最大化应用暂停期间鼠标触发键（单击与双击）放行给当前应用，不做拦截
    hooks::SetMouseTriggerActive((cfg_.mouseTrigger != MouseTrigger::None ||
                                  cfg_.mouseDoubleTrigger != MouseTrigger::None) &&
                                 !core_.BlockedByApp() && !core_.Paused());
}

// ---------------- 设置 ----------------

void App::OpenSettings() {
    if (settingsOpen_) return;
    settingsOpen_ = true;

    // 打开设置期间冻结自动隐藏，并让自动隐藏的组件先恢复现场
    const uint64_t now = GetTickCount64();
    const bool wasPaused = core_.Paused();
    core_.SetPaused(now, true);
    AfterStateChange();

    AppConfig edited = cfg_;
    SettingsDialogCallbacks callbacks;
    callbacks.checkForUpdates = [this](HWND dialog) { return CheckForUpdates(dialog); };
    callbacks.isUpdateChecking = [this]() { return updateChecking_; };
    callbacks.onDialogCreated = [this](HWND dialog) { settingsDialog_ = dialog; };
    callbacks.isAutoStartEnabled = []() { return shell::AutoStartEnabled(); };
    callbacks.setAutoStart = [](bool enabled) { return shell::AutoStartSet(enabled); };
    callbacks.openLogFolder = [this]() { OpenLogFolder(); };
    callbacks.showAbout = [this](HWND dialog) { ShowAbout(dialog); };
    callbacks.probeHotkeys = [this](const AppConfig& candidate) { return ProbeHotkeys(candidate); };
    const bool ok = ShowSettingsDialog(hInst_, hwnd_, cfg_, edited, callbacks);
    settingsDialog_ = nullptr;
    if (updateDialog_ && !IsWindow(updateDialog_)) updateDialog_ = nullptr;
    if (updateExitPending_) {
        settingsOpen_ = false;
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        return;
    }
    if (ok) {
        cfg_ = edited;
        const bool saved = SaveConfig(cfg_);
        core_.SetConfig(GetTickCount64(), cfg_.core);
        hooks::SetMouseTrigger(cfg_.mouseTrigger);
        hooks::SetMouseDoubleTrigger(cfg_.mouseDoubleTrigger);
        hooks::SetMouseDoubleClickMs(cfg_.mouseDoubleClickMs);
        hooks::SetIdleInputMode(cfg_.idleInput);
        RegisterHotkeys();
        const bool taskOk = watchdog::SyncRecoveryTask(cfg_.recoveryTask);
        if (!saved && !noTray_) NotifyBalloon(L"DeskHider", L"配置保存失败，本次设置仅在当前运行期间生效。");
        if (!saved) logger::Error(L"Failed to save config after settings dialog");
        if (!taskOk) {
            logger::Warn(L"Failed to apply recovery task setting after settings dialog");
            if (!noTray_) NotifyBalloon(L"DeskHider", L"崩溃自动恢复计划任务设置失败，请检查当前用户权限或安全软件拦截。");
        }
    }
    // 恢复调用前的暂停状态；若之前未暂停，会重置空闲基准，避免刚关窗口就立刻隐藏
    core_.SetPaused(GetTickCount64(), wasPaused);
    settingsOpen_ = false;
    AfterStateChange();

    if (ok && !failedHotkeys_.empty() && !noTray_) {
        const std::wstring text =
            L"以下快捷键注册失败（可能被其他程序占用）：\n" + JoinHotkeys(failedHotkeys_);
        NotifyBalloon(L"DeskHider", text.c_str());
    }
}

void App::OpenConfigFile() {
    const std::wstring path = ConfigPath();
    ShellExecuteW(nullptr, L"open", path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void App::RegisterHotkeys() {
    failedHotkeys_.clear();
    auto reg = [this](int id, const HotkeySpec& hk, bool report) -> bool {
        UnregisterHotKey(hwnd_, id);
        if (hk.Empty()) return true;
        if (RegisterHotKey(hwnd_, id, hk.mods | MOD_NOREPEAT, hk.vk)) return true;
        if (report) failedHotkeys_.push_back(FormatHotkey(hk));
        return false;
    };
    // 应急恢复键最先注册，避免被手改配置写成相同组合的可配置热键抢占
    emergencyHotkeyOk_ = reg(HK_EMERGENCY, EmergencyHotkey(), false);
    reg(HK_ALL, cfg_.hkToggleAll, true);
    reg(HK_ICONS, cfg_.hkToggleIcons, true);
    reg(HK_TASKBAR, cfg_.hkToggleTaskbar, true);
    reg(HK_TRIGGER, cfg_.hkTrigger, true);
}

std::vector<std::wstring> App::ProbeHotkeys(const AppConfig& candidate) {
    std::vector<std::wstring> failed;
    if (!hwnd_) return failed;
    // 暂时注销当前热键，按最终配置逐个试注册；无论结果如何都恢复当前生效配置
    UnregisterHotkeys();
    auto probe = [&](int id, const HotkeySpec& hk) {
        if (hk.Empty()) return;
        if (RegisterHotKey(hwnd_, id, hk.mods | MOD_NOREPEAT, hk.vk)) {
            UnregisterHotKey(hwnd_, id);
        } else {
            failed.push_back(FormatHotkey(hk));
        }
    };
    probe(HK_ALL, candidate.hkToggleAll);
    probe(HK_ICONS, candidate.hkToggleIcons);
    probe(HK_TASKBAR, candidate.hkToggleTaskbar);
    probe(HK_TRIGGER, candidate.hkTrigger);
    RegisterHotkeys();
    return failed;
}

void App::UnregisterHotkeys() {
    for (const int id : {HK_ALL, HK_ICONS, HK_TASKBAR, HK_TRIGGER, HK_EMERGENCY}) {
        UnregisterHotKey(hwnd_, id);
    }
}

// ---------------- 托盘 ----------------

std::wstring App::BuildTooltip() const {
    std::wstring s = L"DeskHider v";
    s += deskhider::kVersion;
    if (core_.Paused()) {
        s += L" · 已暂停";
    } else if (!core_.Enabled()) {
        s += L" · 自动隐藏已关闭";
    }
    s += L"｜图标:";
    s += core_.IconsHidden() ? L"隐藏" : L"显示";
    s += L" 任务栏:";
    s += core_.TaskbarHidden() ? L"隐藏" : L"显示";
    if (!failedHotkeys_.empty()) s += L"（部分快捷键注册失败）";
    return s;
}

bool App::CreateTrayIcon() {
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid.uCallbackMessage = WM_APP_TRAY;
    nid.hIcon = icon_;
    lastTip_ = BuildTooltip();
    StringCchCopyW(nid.szTip, ARRAYSIZE(nid.szTip), lastTip_.c_str());
    return Shell_NotifyIconW(NIM_ADD, &nid) != FALSE;
}

void App::RemoveTrayIcon() {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    Shell_NotifyIconW(NIM_DELETE, &nid);
    trayAdded_ = false;
}

void App::UpdateTray() {
    if (!trayAdded_) return;
    std::wstring tip = BuildTooltip();
    if (tip == lastTip_) return;
    lastTip_ = tip;
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_TIP;
    StringCchCopyW(nid.szTip, ARRAYSIZE(nid.szTip), tip.c_str());
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void App::NotifyBalloon(const wchar_t* title, const wchar_t* text) {
    if (!trayAdded_) return;
    NOTIFYICONDATAW nid{sizeof(nid)};
    nid.hWnd = hwnd_;
    nid.uID = kTrayIconId;
    nid.uFlags = NIF_INFO;
    nid.dwInfoFlags = NIIF_INFO;
    StringCchCopyW(nid.szInfoTitle, ARRAYSIZE(nid.szInfoTitle), title);
    StringCchCopyW(nid.szInfo, ARRAYSIZE(nid.szInfo), text);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

void App::ShowTrayMenu() {
    HMENU menu = CreatePopupMenu();
    if (!menu) return;
    const std::wstring versionText = std::wstring(L"DeskHider v") + deskhider::kVersion;
    AppendMenuW(menu, MF_STRING | MF_DISABLED, 0, versionText.c_str());
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING | (core_.Enabled() ? MF_CHECKED : MF_UNCHECKED), IDM_ENABLED,
                L"启用空闲自动隐藏");
    AppendMenuW(menu, MF_STRING | (core_.Paused() ? MF_CHECKED : MF_UNCHECKED), IDM_PAUSE,
                core_.Paused() ? L"继续自动隐藏" : L"暂停自动隐藏");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_ICONS, core_.IconsHidden() ? L"显示桌面图标" : L"隐藏桌面图标");
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_TASKBAR,
                core_.TaskbarHidden() ? L"显示任务栏" : L"隐藏任务栏");
    AppendMenuW(menu, MF_STRING, IDM_TOGGLE_ALL, core_.AnyHidden() ? L"恢复全部" : L"隐藏全部（图标+任务栏）");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_SETTINGS, L"设置...");
    AppendMenuW(menu, MF_STRING | (shell::AutoStartEnabled() ? MF_CHECKED : MF_UNCHECKED), IDM_AUTOSTART,
                L"开机自启");
    AppendMenuW(menu, MF_STRING, IDM_OPEN_CONFIG, L"打开配置文件");
    AppendMenuW(menu, MF_STRING, IDM_OPEN_LOG, L"打开日志目录");
    AppendMenuW(menu, MF_STRING | ((updateChecking_ || updateDownloading_) ? MF_GRAYED : 0), IDM_CHECK_UPDATES,
                updateDownloading_ ? L"正在下载更新..." : (updateChecking_ ? L"正在检查更新..." : L"检查更新..."));
    AppendMenuW(menu, MF_STRING, IDM_ABOUT, L"关于 DeskHider");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, IDM_EXIT, L"退出（恢复全部显示）");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    const int cmd = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd_,
                                   nullptr);
    DestroyMenu(menu);
    PostMessageW(hwnd_, WM_NULL, 0, 0);
    if (cmd) HandleMenuCommand(static_cast<UINT>(cmd));
}

void App::HandleMenuCommand(UINT cmd) {
    switch (cmd) {
        case IDM_ENABLED:
            cfg_.core.enabled = !cfg_.core.enabled;
            core_.SetConfig(GetTickCount64(), cfg_.core);
            if (!SaveConfig(cfg_)) logger::Error(L"Failed to save config after toggling auto-hide");
            AfterStateChange();
            break;
        case IDM_PAUSE:
            core_.SetPaused(GetTickCount64(), !core_.Paused());
            AfterStateChange();
            break;
        case IDM_TOGGLE_ICONS:
            PrepareAction();
            core_.ToggleIcons();
            AfterStateChange();
            break;
        case IDM_TOGGLE_TASKBAR:
            PrepareAction();
            core_.ToggleTaskbar();
            AfterStateChange();
            break;
        case IDM_TOGGLE_ALL:
            PrepareAction();
            core_.ToggleAll();
            AfterStateChange();
            break;
        case IDM_SETTINGS:
            OpenSettings();
            break;
        case IDM_AUTOSTART: {
            const bool enable = !shell::AutoStartEnabled();
            if (!shell::AutoStartSet(enable) && !noTray_) {
                NotifyBalloon(L"DeskHider", enable ? L"设置开机自启失败。" : L"取消开机自启失败。");
            }
            break;
        }
        case IDM_OPEN_CONFIG:
            OpenConfigFile();
            break;
        case IDM_CHECK_UPDATES:
            CheckForUpdates();
            break;
        case IDM_OPEN_LOG:
            OpenLogFolder();
            break;
        case IDM_ABOUT:
            ShowAbout(nullptr);
            break;
        case IDM_EXIT:
            PostMessageW(hwnd_, WM_CLOSE, 0, 0);
            break;
        default:
            break;
    }
}

// ---------------- 检查更新 ----------------

bool App::CheckForUpdates(HWND dialog, bool autoCheck) {
    if (dialog && IsWindow(dialog)) updateDialog_ = dialog;
    if (updateChecking_) return true;
    updateChecking_ = true;
    logger::Info(L"Update check started: automatic=%d", autoCheck ? 1 : 0);
    const HWND hwnd = hwnd_;
    // 由短生命周期辅助进程执行 HTTPS 检查，主进程不加载 WinHTTP 依赖链；结果通过窗口消息回到 UI 线程
    try {
        const std::wstring exePath = CurrentExecutablePath();
        wchar_t tempDir[MAX_PATH] = {};
        const DWORD tempLen = GetTempPathW(MAX_PATH, tempDir);
        if (exePath.empty() || tempLen == 0 || tempLen >= MAX_PATH) {
            updateChecking_ = false;
            if (updateDialog_ == dialog) updateDialog_ = nullptr;
            logger::Error(L"Failed to prepare update check helper");
            return false;
        }
        const std::wstring resultPath = std::wstring(tempDir, tempLen) + L"DeskHider-uc-" +
                                        std::to_wstring(GetCurrentProcessId()) + L"-" +
                                        std::to_wstring(GetTickCount64()) + L".tmp";
        DeleteFileW(resultPath.c_str());
        const std::wstring cmdLine = L"\"" + exePath + L"\" --check-update \"" + resultPath + L"\"";
        std::thread([hwnd, cmdLine, resultPath, exePath, autoCheck]() {
            update::CheckResult* result = nullptr;
            STARTUPINFOW si{sizeof(si)};
            PROCESS_INFORMATION pi{};
            std::vector<wchar_t> mutableCmd(cmdLine.begin(), cmdLine.end());
            mutableCmd.push_back(L'\0');
            const BOOL launched = CreateProcessW(exePath.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE,
                                                 CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
            std::wstring failure;
            if (!launched) {
                failure = L"无法启动更新检查进程（错误码 " + std::to_wstring(GetLastError()) + L"）";
            } else {
                const DWORD wait = WaitForSingleObject(pi.hProcess, 45000);
                if (wait == WAIT_OBJECT_0) {
                    DWORD exitCode = 1;
                    if (GetExitCodeProcess(pi.hProcess, &exitCode) && exitCode == 0) {
                        result = new (std::nothrow) update::CheckResult();
                        if (result && update::ReadCheckResultFile(resultPath, *result)) {
                            // 成功读取结果
                        } else if (result) {
                            failure = L"读取更新检查结果失败";
                        }
                    } else {
                        failure = L"更新检查进程异常退出（错误码 " + std::to_wstring(exitCode) + L"）";
                    }
                } else {
                    TerminateProcess(pi.hProcess, 1);
                    WaitForSingleObject(pi.hProcess, 1000);
                    failure = wait == WAIT_TIMEOUT ? L"检查更新超时" : L"等待更新检查进程失败";
                }
                CloseHandle(pi.hThread);
                CloseHandle(pi.hProcess);
            }
            DeleteFileW(resultPath.c_str());
            if (failure.empty() && !result) failure = L"检查更新时发生内部错误";
            if (!failure.empty()) {
                delete result;
                result = new (std::nothrow) update::CheckResult();
                if (result) {
                    result->currentVersion = deskhider::kVersion;
                    result->error = failure;
                }
            }
            if (!result) return;
            if (!PostMessageW(hwnd, kMsgUpdateResult, autoCheck ? 1 : 0, reinterpret_cast<LPARAM>(result))) {
                delete result;
            }
        }).detach();
    } catch (...) {
        updateChecking_ = false;
        if (updateDialog_ == dialog) updateDialog_ = nullptr;
        logger::Error(L"Failed to start update check thread");
        return false;
    }
    return true;
}

void App::HandleUpdateResult(const update::CheckResult& result, HWND owner, bool autoCheck) {
    const HWND messageOwner = (owner && IsWindow(owner)) ? owner : hwnd_;
    const std::wstring current = std::wstring(L"v") + deskhider::kVersion;
    if (!result.ok) {
        logger::Warn(L"Update check failed: automatic=%d error=%ls", autoCheck ? 1 : 0, result.error.c_str());
        if (autoCheck) return;  // 启动自动检查失败静默处理，只记日志
        const std::wstring text = L"检查更新失败：\n" + result.error + L"\n\n当前版本：" + current;
        MessageBoxW(messageOwner, text.c_str(), L"DeskHider", MB_ICONWARNING | MB_OK);
        return;
    }
    logger::Info(L"Update check completed: current=%ls latest=%ls update=%d source=%ls automatic=%d",
                 current.c_str(), result.latestVersion.c_str(), result.hasUpdate ? 1 : 0,
                 result.usedFallback ? L"release-page" : L"api", autoCheck ? 1 : 0);
    if (!result.hasUpdate) {
        if (autoCheck) return;  // 自动检查仅在有新版本时提示
        const std::wstring text = L"当前已是最新版本：" + current;
        MessageBoxW(messageOwner, text.c_str(), L"检查更新", MB_ICONINFORMATION | MB_OK);
        return;
    }
    std::wstring latest = result.latestVersion;
    if (latest.empty() || (latest[0] != L'v' && latest[0] != L'V')) latest = L"v" + latest;
    if (updateDownloading_) {
        if (!autoCheck) {
            MessageBoxW(messageOwner, L"正在下载更新，请稍候完成后再试。", L"检查更新", MB_ICONINFORMATION | MB_OK);
        }
        return;
    }
    const std::wstring exePath = CurrentExecutablePath();
    if (!IsExecutableDirectoryWritable(exePath)) {
        const std::wstring text = L"发现新版本：" + latest + L"\n当前版本：" + current +
                                  L"\n\n当前程序所在目录不可写（通常位于受保护系统目录），无法自动替换。\n"
                                  L"是否打开 GitHub Release 页面手动下载？";
        if (MessageBoxW(messageOwner, text.c_str(), L"检查更新", MB_ICONINFORMATION | MB_YESNO) == IDYES) {
            OpenReleasePage(result.releaseUrl, messageOwner);
        }
        return;
    }
    const std::wstring text =
        L"发现新版本：" + latest + L"\n当前版本：" + current +
        L"\n\n是否下载并自动更新？\n下载后会校验 SHA256，替换当前程序并自动重启。\n"
        L"选择“否”则打开发布页手动下载。";
    const int choice = MessageBoxW(messageOwner, text.c_str(), L"检查更新", MB_ICONINFORMATION | MB_YESNO);
    if (choice == IDYES) {
        if (!StartUpdateDownload(result.latestVersion, messageOwner)) {
            MessageBoxW(messageOwner, L"无法启动更新下载，请稍后重试。", L"检查更新", MB_ICONWARNING | MB_OK);
        }
    } else {
        OpenReleasePage(result.releaseUrl, messageOwner);
    }
}

bool App::StartUpdateDownload(const std::wstring& tag, HWND owner) {
    if (updateDownloading_) return false;
    auto* out = new (std::nothrow) UpdateDownloadResult();
    if (!out) {
        logger::Error(L"Failed to allocate update download result");
        return false;
    }
    out->tag = tag;
    updateDownloading_ = true;
    updateOwner_ = (owner && IsWindow(owner)) ? owner : nullptr;
    logger::Info(L"Update download started: tag=%ls", tag.c_str());
    const HWND hwnd = hwnd_;
    try {
        std::thread([hwnd, tag, out]() {
            try {
                do {
                    std::string sums;
                    if (!update::FetchChecksums(tag, sums, out->error)) break;
                    const std::wstring asset = update::ExeAssetName(tag);
                    std::wstring expected;
                    if (!sha256::ParseSha256Sums(sums, asset, expected)) {
                        out->error = L"SHA256SUMS.txt 中没有找到 " + asset;
                        break;
                    }
                    const std::wstring dir = UpdateCacheDir(tag);
                    const std::wstring dest = dir + L"\\" + asset;
                    if (!update::DownloadLatestExe(tag, dest, update::kMaxUpdateExeBytes, out->error)) break;
                    std::wstring actual;
                    std::wstring shaErr;
                    if (!sha256::ComputeFileSha256(dest, actual, shaErr)) {
                        DeleteFileW(dest.c_str());
                        out->error = shaErr;
                        break;
                    }
                    if (actual != expected) {
                        DeleteFileW(dest.c_str());
                        out->error = L"下载文件的 SHA256 与 SHA256SUMS.txt 不一致，已删除";
                        break;
                    }
                    out->exePath = dest;
                } while (false);
            } catch (...) {
                out->error = L"下载更新时发生内部错误";
            }
            if (!PostMessageW(hwnd, kMsgUpdateDownloaded, 0, reinterpret_cast<LPARAM>(out))) delete out;
        }).detach();
    } catch (...) {
        delete out;
        updateDownloading_ = false;
        updateOwner_ = nullptr;
        logger::Error(L"Failed to start update download thread");
        return false;
    }
    return true;
}

void App::HandleUpdateDownloaded(const std::wstring& tag, const std::wstring& exePath, const std::wstring& error,
                                 HWND owner) {
    const HWND messageOwner = (owner && IsWindow(owner)) ? owner : hwnd_;
    if (!error.empty()) {
        logger::Warn(L"Update download failed: tag=%ls error=%ls", tag.c_str(), error.c_str());
        const std::wstring text = L"下载更新失败：\n" + error + L"\n\n当前版本保持不变，可稍后重试或到 GitHub Releases 手动下载。";
        MessageBoxW(messageOwner, text.c_str(), L"检查更新", MB_ICONWARNING | MB_OK);
        return;
    }
    logger::Info(L"Update download completed and verified: tag=%ls path=%ls", tag.c_str(), exePath.c_str());
    const std::wstring text = L"新版本 " + tag + L" 已下载并通过 SHA256 校验。\n\n是否立即退出当前程序、替换可执行文件并重启？";
    if (MessageBoxW(messageOwner, text.c_str(), L"更新已就绪", MB_ICONINFORMATION | MB_YESNO) == IDYES) {
        BeginSelfUpdate(exePath, messageOwner);
    }
}

bool App::BeginSelfUpdate(const std::wstring& newExePath, HWND owner) {
    const std::wstring target = CurrentExecutablePath();
    if (target.empty() || newExePath.empty()) return false;
    if (!IsExecutableDirectoryWritable(target)) {
        MessageBoxW(owner, L"当前程序所在目录不可写，无法自动替换。请手动下载新版 exe 覆盖。", L"DeskHider",
                    MB_ICONWARNING | MB_OK);
        return false;
    }
    std::wstring cmd = updater::BuildApplyUpdateCommandLine(GetCurrentProcessId(), target, newExePath);
    STARTUPINFOW si{sizeof(si)};
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(newExePath.c_str(), cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
        const DWORD err = GetLastError();
        logger::Error(L"Failed to launch update helper: error=%lu", err);
        MessageBoxW(owner, (L"启动更新助手失败（错误码 " + std::to_wstring(err) + L"）。").c_str(), L"DeskHider",
                    MB_ICONERROR | MB_OK);
        return false;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    logger::Info(L"Update helper launched: helperPid=%lu target=%ls newExe=%ls", pi.dwProcessId, target.c_str(),
                 newExePath.c_str());
    RequestExitForUpdate();
    return true;
}

void App::RequestExitForUpdate() {
    updateExitPending_ = true;
    if (settingsDialog_ && IsWindow(settingsDialog_)) {
        // 先让设置窗口的模态消息循环退出，避免主窗口先销毁后 OpenSettings 继续执行收尾逻辑
        PostMessageW(settingsDialog_, WM_CLOSE, 0, 0);
    } else {
        PostMessageW(hwnd_, WM_CLOSE, 0, 0);
    }
}

void App::OpenReleasePage(const std::wstring& url, HWND owner) {
    if (url.rfind(L"https://github.com/chenw34/DeskHider/", 0) != 0) {
        logger::Warn(L"Refused to open untrusted release URL: %ls", url.c_str());
        return;
    }
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32) {
        logger::Warn(L"Failed to open release page: %ls", url.c_str());
        const std::wstring fallback = L"无法打开浏览器，请手动访问：\n" + url;
        MessageBoxW(owner, fallback.c_str(), L"DeskHider", MB_ICONWARNING | MB_OK);
    } else {
        logger::Info(L"Opened release page: %ls", url.c_str());
    }
}

void App::OpenLogFolder() {
    const std::wstring dir = logger::LogDir();
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", dir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32) {
        logger::Warn(L"Failed to open log folder: %ls", dir.c_str());
        MessageBoxW(settingsDialog_, (L"无法打开日志目录：\n" + dir).c_str(), L"DeskHider", MB_ICONWARNING | MB_OK);
    }
}

void App::ShowAbout(HWND owner) {
    const std::wstring text = std::wstring(L"DeskHider v") + deskhider::kVersion +
                              L"\n绿色便携版 · MIT License\n\n"
                              L"仓库：https://github.com/chenw34/DeskHider\n"
                              L"发布页：https://github.com/chenw34/DeskHider/releases\n\n"
                              L"配置文件：" + ConfigPath() + L"\n日志文件：" + logger::LogPath() +
                              L"\n崩溃转储：" + logger::LogDir() + L"\\crash" +
                              L"\n\n本程序未进行代码签名，Windows SmartScreen 可能提示未知发布者；"
                              L"发布附件提供 SHA256SUMS.txt 供校验完整性。";
    MessageBoxW(owner && IsWindow(owner) ? owner : hwnd_, text.c_str(), L"关于 DeskHider", MB_ICONINFORMATION | MB_OK);
}

// ---------------- 退出 / 会话结束 ----------------

void App::RestoreForSessionEnd() {
    core_.RestoreAll();
    SyncShell();
}

void App::Cleanup() {
    if (cleaned_) return;
    cleaned_ = true;

    KillTimer(hwnd_, kTimerId);
    WTSUnRegisterSessionNotification(hwnd_);
    UnregisterHotkeys();
    hooks::Uninstall();

    // 先恢复现场，再拆守护钩子与托盘
    shell::SetGuardActive(false);
    shell::SyncIcons(false);
    shell::ShowTaskbars();
    shell::SetTaskbarAutoHidden(false, origAbsState_);
    appliedTaskbar_ = kTbVisible;
    shell::SetCursorHidden(false);
    shell::ForceRestoreCursor();
    shell::ClearShellJournal();
    shell::UninstallTaskbarGuard();

    RemoveTrayIcon();
    if (icon_) {
        DestroyIcon(icon_);
        icon_ = nullptr;
    }
}
