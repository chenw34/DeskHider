#include "Core.h"

Core::Core(uint64_t now, CoreConfig cfg) : cfg_(cfg), lastInputMs_(now) {}

bool Core::RestoreAuto(uint64_t now) {
    bool changed = false;
    if (icons_ == Comp::HiddenAuto) {
        icons_ = Comp::Visible;
        changed = true;
    }
    if (taskbar_ == Comp::HiddenAuto) {
        taskbar_ = Comp::Visible;
        changed = true;
    }
    if (changed) {
        lastAutoRestoreMs_ = now;
        hasAutoRestore_ = true;
    }
    if (!AnyHidden()) cursorHidden_ = false;
    return changed;
}

void Core::UpdateCursorAfterToggle(bool anyHiddenBefore) {
    if (!AnyHidden()) {
        cursorHidden_ = false;
    } else if (!anyHiddenBefore) {
        cursorHidden_ = true;
    }
}

void Core::SetConfig(uint64_t now, const CoreConfig& cfg) {
    const bool wasEnabled = cfg_.enabled;
    cfg_ = cfg;

    // 关闭“空闲时隐藏某组件”：若该组件当前是自动隐藏的，立即恢复
    if (!cfg_.hideIconsOnIdle && icons_ == Comp::HiddenAuto) icons_ = Comp::Visible;
    if (!cfg_.hideTaskbarOnIdle && taskbar_ == Comp::HiddenAuto) taskbar_ = Comp::Visible;

    if (!cfg_.enabled) {
        RestoreAuto(now);
    } else if (!wasEnabled) {
        // 重新启用：重置空闲基准，避免刚打开就立刻隐藏
        lastInputMs_ = now;
        idleArmed_ = true;
    }
    if (!AnyHidden() || !cfg_.hideCursor) cursorHidden_ = false;
}

void Core::SetPaused(uint64_t now, bool paused) {
    if (paused_ == paused) return;
    paused_ = paused;
    if (paused_) {
        RestoreAuto(now);
    } else {
        lastInputMs_ = now;
        idleArmed_ = true;
    }
}

void Core::Advance(uint64_t now, uint64_t lastInputAt, bool maximizedAppActive) {
    // 关闭“全屏暂停”开关后，全屏 / 最大化应用不再限制任何隐藏操作
    blockedByMaximizedApp_ = maximizedAppActive && cfg_.skipFullscreen;

    if (lastInputAt > lastInputMs_) {
        lastInputMs_ = lastInputAt;
        // 任意新的真实输入都先恢复鼠标光标；手动隐藏的组件保持隐藏
        cursorHidden_ = false;
        if (!paused_) {
            if (RestoreAuto(now)) {
                hasAutoRestore_ = true;
            } else {
                // 新的一次输入没有触发自动恢复：之前记录的唤醒窗口失效
                hasAutoRestore_ = false;
            }
            idleArmed_ = true;
        }
    }

    if (paused_) return;

    // 存在全屏 / 最大化应用（游戏、全屏视频、浏览器最大化等）：暂停空闲计时——不自动隐藏、也不累计空闲时间；
    // 退出后从当前时刻重新开始计时（相当于“暂停”而非“跳过这一次”）。
    if (blockedByMaximizedApp_) {
        if (now > lastInputMs_) lastInputMs_ = now;
        idleArmed_ = true;
        return;
    }

    if (!cfg_.enabled || !idleArmed_) return;
    if (now < lastInputMs_) return;
    if (now - lastInputMs_ < cfg_.idleMs) return;

    bool hid = false;
    if (cfg_.hideIconsOnIdle && icons_ == Comp::Visible) {
        icons_ = Comp::HiddenAuto;
        hid = true;
    }
    if (cfg_.hideTaskbarOnIdle && taskbar_ == Comp::Visible) {
        taskbar_ = Comp::HiddenAuto;
        hid = true;
    }
    // 只在开启光标隐藏时置位；空闲到期后桌面仍隐藏时同样再次隐藏被输入唤出的光标
    if (cfg_.hideCursor && (hid || AnyHidden())) cursorHidden_ = true;
    idleArmed_ = false;
}

void Core::ApplyTarget(ToggleTarget target) {
    switch (target) {
        case ToggleTarget::Icons:
            ToggleIcons();
            break;
        case ToggleTarget::Taskbar:
            ToggleTaskbar();
            break;
        case ToggleTarget::Cycle:
            CycleHide();
            break;
        default:
            ToggleAll();
            break;
    }
}

void Core::ToggleIcons() {
    if (blockedByMaximizedApp_) return;  // 全屏 / 最大化应用运行中：暂停隐藏/切换操作
    const bool wasHidden = AnyHidden();
    icons_ = (icons_ == Comp::Visible) ? Comp::HiddenManual : Comp::Visible;
    UpdateCursorAfterToggle(wasHidden);
}

void Core::ToggleTaskbar() {
    if (blockedByMaximizedApp_) return;
    const bool wasHidden = AnyHidden();
    taskbar_ = (taskbar_ == Comp::Visible) ? Comp::HiddenManual : Comp::Visible;
    UpdateCursorAfterToggle(wasHidden);
}

void Core::ToggleAll() {
    if (blockedByMaximizedApp_) return;
    if (AnyHidden()) {
        RestoreAll();
    } else {
        icons_ = Comp::HiddenManual;
        taskbar_ = Comp::HiddenManual;
        cursorHidden_ = true;
    }
}

void Core::RestoreAll() {
    icons_ = Comp::Visible;
    taskbar_ = Comp::Visible;
    cursorHidden_ = false;
}

void Core::CycleHide() {
    if (blockedByMaximizedApp_) return;
    const bool iconsHidden = IconsHidden();
    const bool taskbarHidden = TaskbarHidden();
    // 当前状态对应的步骤
    CycleStep cur = CycleStep::Show;
    if (iconsHidden && taskbarHidden) cur = CycleStep::Both;
    else if (iconsHidden) cur = CycleStep::Icons;
    else if (taskbarHidden) cur = CycleStep::Taskbar;

    // 在配置的顺序中找到当前步骤，执行它的下一步
    int idx = 0;
    for (int k = 0; k < 4; ++k) {
        if (cfg_.cycleOrder[static_cast<size_t>(k)] == cur) {
            idx = k;
            break;
        }
    }
    const CycleStep next = cfg_.cycleOrder[static_cast<size_t>((idx + 1) % 4)];
    const bool wasHidden = AnyHidden();
    switch (next) {
        case CycleStep::Icons:  // 仅隐藏图标
            icons_ = Comp::HiddenManual;
            taskbar_ = Comp::Visible;
            break;
        case CycleStep::Taskbar:  // 仅隐藏任务栏
            icons_ = Comp::Visible;
            taskbar_ = Comp::HiddenManual;
            break;
        case CycleStep::Both:  // 全部隐藏
            icons_ = Comp::HiddenManual;
            taskbar_ = Comp::HiddenManual;
            break;
        case CycleStep::Show:  // 全部显示
        default:
            icons_ = Comp::Visible;
            taskbar_ = Comp::Visible;
            break;
    }
    UpdateCursorAfterToggle(wasHidden);
}

bool Core::AutoRestoredWithin(uint64_t now, uint64_t windowMs) const {
    return hasAutoRestore_ && now >= lastAutoRestoreMs_ && now - lastAutoRestoreMs_ <= windowMs;
}

uint64_t Core::MsUntilAutoHide(uint64_t now) const {
    if (paused_ || !cfg_.enabled) return UINT64_MAX;
    const bool canHideDesktop = idleArmed_ && ((cfg_.hideIconsOnIdle && icons_ == Comp::Visible) ||
                                               (cfg_.hideTaskbarOnIdle && taskbar_ == Comp::Visible));
    // 桌面已隐藏但光标被输入唤出：空闲到期后需要再次隐藏光标
    const bool canRehideCursor = idleArmed_ && cfg_.hideCursor && AnyHidden() && !cursorHidden_;
    if (!canHideDesktop && !canRehideCursor) return UINT64_MAX;
    const uint64_t due = lastInputMs_ + cfg_.idleMs;
    return due > now ? due - now : 0;
}
