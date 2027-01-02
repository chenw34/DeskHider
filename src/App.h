#pragma once

#include <windows.h>

#include <string>
#include <vector>

#include "Config.h"
#include "Core.h"
#include "UpdateChecker.h"

inline constexpr wchar_t kMainWindowClass[] = L"DeskHider.MainWindow";

// 命令行指令（同时用于第二实例通过 WM_APP_CLI 转发给已运行的实例）
enum CliAction : int {
    kCliNone = 0,
    kCliRestore,
    kCliToggleIcons,
    kCliToggleTaskbar,
    kCliToggleFull,
    kCliSettings,
    kCliExit,
};

class App {
public:
    bool Init(HINSTANCE hInst, const AppConfig& cfg, bool noTray);
    int Run();
    void RequestCliAction(int action);  // 启动后转发给主窗口（例如 --settings）

private:
    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT OnMessage(UINT msg, WPARAM wp, LPARAM lp);

    // 托盘
    bool CreateTrayIcon();
    void RemoveTrayIcon();
    void UpdateTray();
    std::wstring BuildTooltip() const;
    void ShowTrayMenu();
    void HandleMenuCommand(UINT cmd);
    void NotifyBalloon(const wchar_t* title, const wchar_t* text);
    bool CheckForUpdates(HWND dialog = nullptr, bool autoCheck = false);
    void HandleUpdateResult(const update::CheckResult& result, HWND owner, bool autoCheck);
    bool StartUpdateDownload(const std::wstring& tag, HWND owner);
    void HandleUpdateDownloaded(const std::wstring& tag, const std::wstring& exePath, const std::wstring& error,
                                HWND owner);
    bool BeginSelfUpdate(const std::wstring& newExePath, HWND owner);
    void RequestExitForUpdate();
    void OpenReleasePage(const std::wstring& url, HWND owner);
    void OpenLogFolder();
    void ShowAbout(HWND owner);

    // 事件
    void OnTick();
    void ScheduleNextTick();
    void OnHotkey(int id);
    void OnMouseTrigger(bool woke, bool doubleClick);
    void ApplyTriggerAction(bool doubleClick = false);
    void RefreshProtectionState();  // 重新枚举全屏 / 最大化与分屏铺满状态并更新缓存
    void SetSessionSuspended(bool suspended);  // 锁屏 / 会话切换期间暂停并取消自动隐藏
    void PrepareAction();           // 用户主动操作前：刷新全屏状态并推进输入
    void ProcessPendingInput(uint64_t now);
    void AfterStateChange();

    // 动作
    void SyncShell();
    void SyncHooksState();
    void OpenSettings();
    void OpenConfigFile();
    void RegisterHotkeys();
    std::vector<std::wstring> ProbeHotkeys(const AppConfig& candidate);
    void UnregisterHotkeys();
    void RestoreForSessionEnd();
    void Cleanup();

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HICON icon_ = nullptr;
    AppConfig cfg_;
    Core core_{0};
    UINT origAbsState_ = ABS_ALWAYSONTOP;  // 启动时系统原本的任务栏自动隐藏状态
    int appliedTaskbar_ = 0;                   // 0=Visible 1=FullHidden 2=AutoHidden
    UINT taskbarCreatedMsg_ = 0;
    bool noTray_ = false;
    bool trayAdded_ = false;
    bool cleaned_ = false;
    bool settingsOpen_ = false;
    bool updateChecking_ = false;
    bool updateDownloading_ = false;
    bool updateExitPending_ = false;
    HWND updateOwner_ = nullptr;
    HWND updateDialog_ = nullptr;   // 由设置窗口发起检查时用于回传完成状态并作为弹窗 owner
    HWND settingsDialog_ = nullptr;  // 当前设置窗口；自动检查完成时也需要恢复其按钮状态
    bool guardFailed_ = false;
    bool sessionSuspended_ = false;      // 锁屏 / 会话断开期间为 true
    bool pausedBeforeSession_ = false;   // 进入锁屏前的暂停状态，解锁后恢复
    bool fullscreenActive_ = false;      // 全屏 / 最大化应用检测缓存：巡检与用户操作前刷新，输入唤醒路径复用
    bool screenCoveredActive_ = false;   // 分屏 / 多窗口铺满显示器工作区检测缓存
    std::wstring lastTip_;
    std::vector<std::wstring> failedHotkeys_;
    bool emergencyHotkeyOk_ = true;
};
