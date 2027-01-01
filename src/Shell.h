#pragma once

#include <windows.h>

#include <string>
#include <vector>

// 对系统外壳（桌面图标 / 任务栏）的实际操作层。
// 只改窗口可见性或系统“自动隐藏”状态，不重启 Explorer、不改壁纸层（WorkerW）。
namespace shell {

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

// 是否存在最大化或全屏铺满所在显示器的可见应用窗口（包括后台窗口，不只前台）
bool IsFullscreenOrMaximizedAppActive(HWND selfWindow);
bool IsTaskbarClass(const wchar_t* cls);

bool AutoStartEnabled();
bool AutoStartSet(bool enabled);  // 写入 / 删除开机自启项，失败返回 false

// 桌面隐藏（图标 / 任务栏，自动或手动）期间全局隐藏鼠标光标（把系统光标临时替换为空白光标）
void SetCursorHidden(bool hidden);
bool IsCursorHidden();
// 异常退出时的兜底恢复：还原系统光标（无副作用，可随时调用）
void ForceRestoreCursor();

}  // namespace shell
