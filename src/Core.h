#pragma once

#include <array>
#include <cstdint>

// 单个组件的显示状态
enum class Comp : uint8_t {
    Visible = 0,       // 正常显示
    HiddenAuto = 1,    // 空闲超时自动隐藏：任意真实输入到来时自动恢复
    HiddenManual = 2,  // 由快捷键 / 触发键 / 托盘手动隐藏：输入不会恢复，直到再次手动切换
};

// 快捷切换动作的目标（对应 X2 时代的 MouseX2Target，INI 键为 TriggerTarget）
enum class ToggleTarget : int {
    Both = 0,     // 桌面图标 + 任务栏（默认）
    Icons = 1,    // 仅桌面图标
    Taskbar = 2,  // 仅任务栏
    Cycle = 3,    // 循环：按 cycleOrder 依次切换
};

// 快捷切换循环模式中的四个步骤（与四种可见性状态一一对应）
enum class CycleStep : uint8_t {
    Icons = 0,    // 仅隐藏桌面图标（任务栏显示）
    Taskbar = 1,  // 仅隐藏任务栏（图标显示）
    Both = 2,     // 全部隐藏（图标 + 任务栏）
    Show = 3,     // 全部显示
};

struct CoreConfig {
    uint64_t idleMs = 60000;   // 无操作多久后自动隐藏
    bool enabled = true;       // 空闲自动隐藏总开关
    bool hideIconsOnIdle = true;
    bool hideTaskbarOnIdle = true;
    bool skipFullscreen = true;    // 存在全屏 / 最大化应用时暂停（INI 键 SkipFullscreen，退出后重新计时）
    bool skipWhenScreenCovered = true;  // 多个普通窗口并排铺满某块显示器工作区时暂停（INI 键 SkipWhenScreenCovered）
    bool hideCursor = true;        // 图标 / 任务栏处于隐藏状态（自动或手动）时同时隐藏鼠标光标
    // 快捷切换循环模式的执行顺序（四个步骤的排列，必须各出现一次）
    // 默认：先逐个隐藏（图标 → 全部隐藏），再逐个恢复（仅任务栏隐藏 → 全部显示），
    // 即状态序列 全部显示 → 仅隐藏图标 → 全部隐藏 → 仅隐藏任务栏 → 全部显示。
    std::array<CycleStep, 4> cycleOrder{CycleStep::Icons, CycleStep::Both, CycleStep::Taskbar, CycleStep::Show};
};

// 纯逻辑状态机，不依赖 Win32，可单元测试。
// 设计要点：
//  - 自动隐藏（HiddenAuto）在第一次真实输入到来时恢复，并重新进入“待命”；
//  - 手动隐藏（HiddenManual）不受输入影响，只能再次手动切换恢复；
//  - 一次空闲周期只自动隐藏一次，输入后才重新武装，避免恢复后立刻又被隐藏。
class Core {
public:
    explicit Core(uint64_t now, CoreConfig cfg = {});

    void SetConfig(uint64_t now, const CoreConfig& cfg);
    void SetPaused(uint64_t now, bool paused);

    // 每次 tick / 输入事件调用。lastInputAt 为最近一次真实输入的 tick 值；
    // fullscreenActive: 是否存在全屏或最大化的可见应用窗口（不限于前台）。
    // screenCovered: 多个普通窗口是否并排铺满某块显示器工作区。
    // 保护生效期间：空闲计时暂停（不累计、不隐藏），且所有手动切换（Toggle*/CycleHide）暂时不生效；
    // 应急恢复 RestoreAll 仍可用。
    void Advance(uint64_t now, uint64_t lastInputAt, bool fullscreenActive, bool screenCovered = false);

    void ToggleIcons();
    void ToggleTaskbar();
    void ToggleAll();
    // 按 TriggerTarget 执行一次快捷切换动作
    void ApplyTarget(ToggleTarget target);
    // 快捷切换循环模式：按 cfg_.cycleOrder 配置的顺序，从当前实际可见性对应的步骤推进到下一步。
    // 四种可见性状态与四个步骤一一对应（仅图标隐藏 / 仅任务栏隐藏 / 全部隐藏 / 全部显示），
    // 因此任意排列都能形成完整循环；默认顺序为 图标 → 全部隐藏 → 任务栏 → 全部显示。
    void CycleHide();
    void RestoreAll();

    // 最近一次“因输入而从自动隐藏恢复”是否发生在 windowMs 之内
    bool AutoRestoredWithin(uint64_t now, uint64_t windowMs) const;

    // 距离下次自动隐藏还有多少毫秒；不会触发时返回 UINT64_MAX。
    // 用于精确定时（精确到秒），而不是靠固定周期轮询。
    uint64_t MsUntilAutoHide(uint64_t now) const;

    Comp Icons() const { return icons_; }
    Comp Taskbar() const { return taskbar_; }
    bool IconsHidden() const { return icons_ != Comp::Visible; }
    bool TaskbarHidden() const { return taskbar_ != Comp::Visible; }
    bool AnyHidden() const { return IconsHidden() || TaskbarHidden(); }
    bool Paused() const { return paused_; }
    bool BlockedByApp() const { return blockedByApp_; }
    // 隐藏桌面（图标或任务栏处于隐藏状态）期间是否应隐藏鼠标光标：
    // 进入隐藏状态时置位；任意新的真实输入到来、或恢复全部显示时复位；
    // 桌面保持隐藏时，无操作再次达到空闲时长会重新置位。
    bool CursorHidden() const { return cursorHidden_ && AnyHidden(); }
    bool Enabled() const { return cfg_.enabled; }
    const CoreConfig& Config() const { return cfg_; }
    uint64_t LastInputAt() const { return lastInputMs_; }

private:
    bool RestoreAuto(uint64_t now);
    // 手动切换后同步光标状态：从全部显示进入隐藏时隐藏光标，回到全部显示时恢复光标，
    // 隐藏状态之间的切换保持现状（避免用户主动操作时把刚唤醒的光标又藏起来）。
    void UpdateCursorAfterToggle(bool anyHiddenBefore);

    CoreConfig cfg_;
    Comp icons_ = Comp::Visible;
    Comp taskbar_ = Comp::Visible;
    uint64_t lastInputMs_ = 0;
    uint64_t lastAutoRestoreMs_ = 0;
    bool hasAutoRestore_ = false;
    bool idleArmed_ = true;
    bool paused_ = false;
    bool blockedByApp_ = false;  // 全屏 / 最大化 / 分屏铺满保护生效（暂停所有隐藏操作与空闲计时）
    bool cursorHidden_ = false;
};
