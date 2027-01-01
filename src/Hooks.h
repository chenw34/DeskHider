#pragma once

#include <windows.h>

#include <cstdint>

#include "Config.h"

// 主窗口自定义消息
constexpr UINT WM_APP_INPUT = WM_APP + 1;    // 有真实输入（用于立即唤醒）
constexpr UINT WM_APP_TRIGGER = WM_APP + 2;  // 鼠标触发键按下，wParam=按下时是否处于自动隐藏(1/0)
constexpr UINT WM_APP_TRAY = WM_APP + 3;     // 托盘图标回调
constexpr UINT WM_APP_CLI = WM_APP + 4;      // 第二实例转发的命令行指令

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

// 在调用线程（需要消息循环）安装 WH_MOUSE_LL + WH_KEYBOARD_LL。
// 钩子回调只做原子写与 PostMessage，绝不阻塞系统输入。
bool Install(HWND notifyWnd);
void Uninstall();
bool Installed();

uint64_t LastInputTick();        // 最近一次真实输入的 tick；未安装时返回 0
uint64_t SystemLastInputTick();  // GetLastInputInfo 兜底（钩子安装失败时使用）

void SetMouseTrigger(MouseTrigger trigger);    // 设置鼠标触发键（None 关闭）
void SetMouseTriggerActive(bool active);      // false 时鼠标触发键原样放行（暂停 / 全屏最大化暂停期间）
void SetIdleInputMode(IdleInputMode mode);     // 设置空闲检测认哪些真实输入
void SetAutoHidden(bool autoHidden);  // 处于自动隐藏时，首次真实输入会立刻唤醒
void SetCursorHidden(bool hidden);    // 光标隐藏期间，首次真实输入会立刻通知主窗口还原光标
void InputProcessed();                // 唤醒消息已处理完毕，允许下一次输入再次投递

}  // namespace hooks
