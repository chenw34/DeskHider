#pragma once

#include <windows.h>

#include <cstdint>

#include "Config.h"

// 主窗口自定义消息
constexpr UINT WM_APP_INPUT = WM_APP + 1;    // 有真实输入（用于立即唤醒）
constexpr UINT WM_APP_TRIGGER = WM_APP + 2;  // 鼠标单击触发键按下，wParam=按下时是否处于自动隐藏(1/0)
constexpr UINT WM_APP_TRIGGER_DOUBLE = WM_APP + 7;  // 鼠标双击触发成立，wParam=首次按下时是否处于自动隐藏(1/0)
constexpr UINT WM_APP_TRAY = WM_APP + 3;             // 托盘图标回调
constexpr UINT WM_APP_CLI = WM_APP + 4;              // 第二实例转发的命令行指令
constexpr UINT_PTR kMouseDeferredTimerId = 2;        // 主窗口上用于延迟判定单击的定时器 ID

namespace hooks {

// 鼠标消息是否计入空闲活动：buttons 模式忽略移动与按键抬起，只认按下和滚轮
inline bool IsMouseActivityMessage(UINT msg, IdleInputMode mode) {
    if (mode != IdleInputMode::Buttons) return true;
    switch (msg) {
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            return true;
        default:
            return false;
    }
}

// 判断两次按下是否构成系统双击：时间不超过区间且第二次位置落在第一次的双击矩形内。
inline bool IsDoubleClickMatch(uint64_t firstTick, int firstX, int firstY, uint64_t secondTick, int secondX,
                               int secondY, UINT doubleClickMs, int doubleClickWidth, int doubleClickHeight) {
    if (secondTick < firstTick || secondTick - firstTick > doubleClickMs) return false;
    const int halfW = doubleClickWidth > 0 ? doubleClickWidth / 2 : 0;
    const int halfH = doubleClickHeight > 0 ? doubleClickHeight / 2 : 0;
    const long long dx = static_cast<long long>(secondX) - firstX;
    const long long dy = static_cast<long long>(secondY) - firstY;
    return dx >= -halfW && dx <= halfW && dy >= -halfH && dy <= halfH;
}

// 在调用线程（需要消息循环）安装 WH_MOUSE_LL + WH_KEYBOARD_LL。
// 钩子回调只做原子写与 PostMessage，绝不阻塞系统输入。
bool Install(HWND notifyWnd);
void Uninstall();
bool Installed();

uint64_t LastInputTick();        // 最近一次真实输入的 tick；未安装时返回 0
uint64_t SystemLastInputTick();  // GetLastInputInfo 兜底（钩子安装失败时使用）

void SetMouseTrigger(MouseTrigger trigger);        // 设置单击鼠标触发键（None 关闭）
void SetMouseDoubleTrigger(MouseTrigger trigger);  // 设置双击鼠标触发键（None 关闭，可与单击同键）
void SetMouseTriggerActive(bool active);           // false 时鼠标触发键原样放行并取消待判定单击
void FlushPendingClick();                          // 处理延迟单击定时器（主窗口 WM_TIMER 调用）
void SetIdleInputMode(IdleInputMode mode);         // 设置空闲检测认哪些真实输入
void SetAutoHidden(bool autoHidden);  // 处于自动隐藏时，首次真实输入会立刻唤醒
void SetCursorHidden(bool hidden);    // 光标隐藏期间，首次真实输入会立刻通知主窗口还原光标
void InputProcessed();                // 唤醒消息已处理完毕，允许下一次输入再次投递

}  // namespace hooks
