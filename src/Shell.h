#pragma once

#include <windows.h>
#include <shellapi.h>

#include <string>
#include <vector>

// 对系统外壳（桌面图标 / 任务栏）的实际操作层。
// 只改窗口可见性或系统“自动隐藏”状态，不重启 Explorer、不改壁纸层（WorkerW）。
namespace shell {

enum class ShellTaskbarState : int {
    None = 0,  // 未修改任务栏
    Full = 1,  // 彻底隐藏任务栏窗口
    AutoHide = 2,  // 开启了系统自动隐藏
};

// 外壳状态日志：每次修改系统外壳前写入，正常恢复后清除；
// 进程被强杀 / 崩溃后由 RecoverFromJournal() 按日志还原。
struct ShellJournal {
    bool iconsHidden = false;
    ShellTaskbarState taskbar = ShellTaskbarState::None;
    UINT autoHideOriginal = ABS_ALWAYSONTOP;
    bool cursorHidden = false;
    DWORD ownerPid = 0;  // 写入该日志的主进程 PID，供守护进程确认日志归属
};

bool LoadShellJournal(ShellJournal& out);            // 读取状态日志；文件不存在或内容为空返回 false
void SaveShellJournal(const ShellJournal& journal);  // 写入状态日志；内容为空时删除文件
void ClearShellJournal();
// 按状态日志恢复桌面图标、任务栏、自动隐藏原始设置与系统光标，并清除日志；无可恢复内容返回 false。
// expectedOwnerPid 非 0 时只恢复归属于该进程的日志，避免旧守护进程误恢复新实例刚写入的状态。
bool RecoverFromJournal(DWORD expectedOwnerPid = 0);

HWND FindDesktopListView();         // 动态发现桌面 SysListView32（兼容 WorkerW 结构）
std::vector<HWND> FindTaskbars();   // 主任务栏 + 所有副屏任务栏

void SyncIcons(bool hide);                  // 幂等：按期望状态同步桌面图标可见性
void HideTaskbarsFull();                    // 幂等：完全隐藏所有任务栏窗口
void ShowTaskbars();                        // 幂等：显示所有任务栏窗口
void SetTaskbarAutoHidden(bool hide, UINT restoreState);  // 系统“自动隐藏任务栏”开关
UINT QueryTaskbarAutoState();               // ABS_AUTOHIDE / ABS_ALWAYSONTOP

// 为防止“完全隐藏”期间系统通知 / 焦点切换把任务栏弹回而安装的事件守护；安装失败返回 false
bool InstallTaskbarGuard();
void UninstallTaskbarGuard();
void SetGuardActive(bool active);

// 应用窗口占用状态：全屏 / 最大化（单窗口）与分屏铺满（多窗口并集）
struct ShellCoverage {
    bool fullscreenOrMaximized = false;
    bool screenCovered = false;
};
ShellCoverage QueryShellCoverage(HWND selfWindow);
bool IsTaskbarClass(const wchar_t* cls);

bool AutoStartEnabled();
bool AutoStartSet(bool enabled);  // 写入 / 删除开机自启项，失败返回 false

// 桌面隐藏（图标 / 任务栏，自动或手动）期间全局隐藏鼠标光标（把系统光标临时替换为空白光标）
void SetCursorHidden(bool hidden);
bool IsCursorHidden();
// 异常退出时的兜底恢复：无条件还原系统光标（幂等，可随时调用）
void ForceRestoreCursor();

}  // namespace shell
