#pragma once

#include <windows.h>

#include <functional>
#include <string>
#include <vector>

#include "Config.h"

inline constexpr UINT kSettingsMsgUpdateDone = WM_APP + 6;

struct SettingsDialogCallbacks {
    std::function<bool(HWND dialog)> checkForUpdates;
    std::function<bool()> isUpdateChecking;
    std::function<void(HWND dialog)> onDialogCreated;
    std::function<bool()> isAutoStartEnabled;
    std::function<bool(bool enabled)> setAutoStart;
    std::function<void()> openLogFolder;
    std::function<void(HWND dialog)> showAbout;
    // 在不改变当前生效配置的前提下测试候选快捷键能否注册，返回注册失败的热键文本
    std::function<std::vector<std::wstring>(const AppConfig& candidate)> probeHotkeys;
};

namespace settings_layout {

// 在显示器原生 DPI 与工作区可容纳的 DPI 之间取较小值，保证窗口外框（含原生标题栏 / 边框）不超出工作区。
inline UINT FitDpi(UINT monitorDpi, int workW, int workH, int frameW, int frameH, int logicalW, int logicalH) {
    if (monitorDpi == 0) monitorDpi = 96;
    const int maxClientW = workW - frameW;
    const int maxClientH = workH - frameH;
    if (maxClientW <= 0 || maxClientH <= 0) return 48;
    const UINT fitW = static_cast<UINT>((static_cast<long long>(maxClientW) * 96) / logicalW);
    const UINT fitH = static_cast<UINT>((static_cast<long long>(maxClientH) * 96) / logicalH);
    UINT dpi = monitorDpi;
    if (fitW < dpi) dpi = fitW;
    if (fitH < dpi) dpi = fitH;
    return dpi < 48 ? 48 : dpi;
}

// 在指定工作区内居中并限制边界；保留副屏左上角可能出现的负坐标。
inline void CenterInWorkArea(const RECT& work, int w, int h, int& x, int& y) {
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;
    x = work.left + (workW - w) / 2;
    y = work.top + (workH - h) / 2;
    if (x + w > work.right) x = work.right - w;
    if (y + h > work.bottom) y = work.bottom - h;
    if (x < work.left) x = work.left;
    if (y < work.top) y = work.top;
}

}  // namespace settings_layout

// 打开模态设置窗口；点击“确定”且校验通过时返回 true，并把结果写入 result。
bool ShowSettingsDialog(HINSTANCE hInst, HWND owner, const AppConfig& current, AppConfig& result,
                        const SettingsDialogCallbacks& callbacks = {});
