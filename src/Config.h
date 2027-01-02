#pragma once

#include <windows.h>

#include <string>

#include "Core.h"

struct HotkeySpec {
    UINT mods = 0;  // MOD_CONTROL | MOD_ALT | MOD_SHIFT（msctls_hotkey32 不支持 Win 键）
    UINT vk = 0;    // 0 表示未绑定
    bool Empty() const { return vk == 0; }
    bool operator==(const HotkeySpec& o) const { return vk == o.vk && mods == o.mods; }
};

// 固定应急恢复键（不可配置；主程序注册与设置窗口冲突校验共用同一来源）
inline HotkeySpec EmergencyHotkey() {
    return HotkeySpec{MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'D'};
}

enum class TaskbarMode : int {
    Full = 0,      // 彻底隐藏任务栏窗口（完全露出壁纸）
    AutoHide = 1,  // 系统“自动隐藏任务栏”，鼠标滑到屏幕边缘可唤出
};

// 快捷切换的鼠标触发键（与键盘触发快捷键并存，任一触发即可）
enum class MouseTrigger : int {
    None = 0,     // 不使用鼠标触发
    Middle = 1,   // 鼠标中键（滚轮按下）
    Back = 2,     // X1（后退侧键）
    Forward = 3,  // X2（前进侧键）
};

// 空闲计时认哪些真实输入
enum class IdleInputMode : int {
    Any = 0,      // 任意真实鼠标移动 / 按键 / 滚轮与键盘按下
    Buttons = 1,  // 仅鼠标按键、滚轮与键盘按下，忽略鼠标移动
};

inline constexpr UINT kDefaultMouseDoubleClickMs = 250;
inline constexpr UINT kMinMouseDoubleClickMs = 50;
inline constexpr UINT kMaxMouseDoubleClickMs = 500;

struct AppConfig {
    CoreConfig core;
    TaskbarMode taskbarMode = TaskbarMode::Full;
    IdleInputMode idleInput = IdleInputMode::Any;
    HotkeySpec hkTrigger;  // 快捷切换键盘触发快捷键（默认 Ctrl+Alt+X，留空则不启用）
    MouseTrigger mouseTrigger = MouseTrigger::None;
    ToggleTarget toggleTarget = ToggleTarget::Both;
    MouseTrigger mouseDoubleTrigger = MouseTrigger::None;  // 双击鼠标触发键（与单击可同键，默认不使用）
    ToggleTarget doubleClickTarget = ToggleTarget::Icons;   // 双击目标仅 Icons / Taskbar / Both
    UINT mouseDoubleClickMs = kDefaultMouseDoubleClickMs;  // 同键单击+双击判定间隔（毫秒）
    HotkeySpec hkToggleAll;
    HotkeySpec hkToggleIcons;
    HotkeySpec hkToggleTaskbar;
    bool recoveryTask = true;  // 注册当前用户每分钟计划任务，主进程与守护进程同时退出时兜底恢复
    bool noTray = false;  // 仅命令行，不写盘
};

AppConfig DefaultConfig();

// 解析 / 格式化形如 "Ctrl+Alt+D"、"Ctrl+Shift+F5" 的热键字符串。
// 空字符串表示不绑定；修饰键仅支持 Ctrl / Alt / Shift（msctls_hotkey32 也不支持 Win），且至少需要 Ctrl / Alt 之一。
bool ParseHotkey(const std::wstring& text, HotkeySpec& out);
std::wstring FormatHotkey(const HotkeySpec& hk);
std::wstring ToLower(std::wstring s);

// %APPDATA%\DeskHider\config.ini（必要时创建目录）
std::wstring ConfigPath();
// 读取配置；文件不存在时写出一份默认配置
void LoadConfig(AppConfig& cfg);
bool SaveConfig(const AppConfig& cfg);
