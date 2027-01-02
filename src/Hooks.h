#pragma once

#include <windows.h>

#include <cstdint>
#include <iterator>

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

// 鼠标触发键单击/双击判定参数
constexpr UINT kSameKeyDoubleClickMs = kDefaultMouseDoubleClickMs;  // 同键单击+双击默认判定上限（不超过系统双击时间）
constexpr uint64_t kDeferredFlushGraceMs = 20;    // 判定截止后再等一小段再执行单击，吸收消息调度抖动
constexpr uint64_t kTriggerDebounceMs = 30;       // 同一触发键两次有效按下的最小间隔，过滤按键抖动
constexpr int kTriggerDoubleClickMinHalfPx = 12;  // 侧键双击位置容差下限（系统默认仅约 ±2px）

inline UINT TriggerDoubleClickWindowMs(MouseTrigger single, MouseTrigger dbl, UINT systemDoubleClickMs,
                                       UINT sameKeyDoubleClickMs = kDefaultMouseDoubleClickMs) {
    if (single != MouseTrigger::None && single == dbl) {
        return systemDoubleClickMs < sameKeyDoubleClickMs ? systemDoubleClickMs : sameKeyDoubleClickMs;
    }
    return systemDoubleClickMs;
}

inline int TriggerDoubleClickHalfSlop(int systemPx) {
    const int half = systemPx > 0 ? systemPx / 2 : 0;
    return half < kTriggerDoubleClickMinHalfPx ? kTriggerDoubleClickMinHalfPx : half;
}

inline bool IsTriggerDoubleClickMatch(uint64_t firstTick, int firstX, int firstY, uint64_t secondTick, int secondX,
                                      int secondY, uint64_t maxMs, int halfW, int halfH) {
    if (secondTick < firstTick || secondTick - firstTick > maxMs) return false;
    const long long dx = static_cast<long long>(secondX) - firstX;
    const long long dy = static_cast<long long>(secondY) - firstY;
    return dx >= -halfW && dx <= halfW && dy >= -halfH && dy <= halfH;
}

enum class TriggerAction { None, Single, Double };
struct TriggerOutcome {
    TriggerAction action = TriggerAction::None;
    bool woke = false;
};

// 鼠标触发键单击/双击解析器：纯逻辑，不依赖 Win32 消息，可单元测试。
class TriggerResolver {
public:
    void Reset() {
        pending_ = {};
        lastDouble_ = {};
        for (auto& accepted : hasAcceptedDown_) accepted = false;
        for (auto& tick : lastAcceptedDown_) tick = 0;
    }

    TriggerOutcome OnDown(MouseTrigger button, uint64_t eventTick, int x, int y, bool woke, MouseTrigger single,
                          MouseTrigger dbl, UINT systemDoubleClickMs, int systemDoubleWidth, int systemDoubleHeight,
                          UINT sameKeyDoubleClickMs = kDefaultMouseDoubleClickMs) {
        TriggerOutcome out;
        const int idx = static_cast<int>(button);
        if (button == MouseTrigger::None || idx < 1 || idx >= static_cast<int>(std::size(hasAcceptedDown_))) return out;

        // 极短间隔内的重复按下视为按键抖动：忽略，但不打断已有的双击/待结算状态
        if (hasAcceptedDown_[idx] && eventTick >= lastAcceptedDown_[idx] &&
            eventTick - lastAcceptedDown_[idx] < kTriggerDebounceMs) {
            return out;
        }
        const bool isSingle = button == single;
        const bool isDouble = button == dbl;
        if (!isSingle && !isDouble) return out;
        hasAcceptedDown_[idx] = true;
        lastAcceptedDown_[idx] = eventTick;

        // 换了另一个触发键，不再让之前双击键的第一次按下参与后续匹配
        if (lastDouble_.valid && lastDouble_.button != button) lastDouble_ = {};

        const int halfW = TriggerDoubleClickHalfSlop(systemDoubleWidth);
        const int halfH = TriggerDoubleClickHalfSlop(systemDoubleHeight);
        const UINT windowMs =
            TriggerDoubleClickWindowMs(single, dbl, systemDoubleClickMs, sameKeyDoubleClickMs);

        if (isSingle && isDouble) {
            if (pending_.active) {
                if (pending_.button == button &&
                    IsTriggerDoubleClickMatch(pending_.downTick, pending_.x, pending_.y, eventTick, x, y, windowMs,
                                              halfW, halfH)) {
                    out.action = TriggerAction::Double;
                    out.woke = pending_.woke;
                    pending_ = {};
                    return out;
                }
                // 第二次按下不构成双击：先把上一次按单击结算
                out.action = TriggerAction::Single;
                out.woke = pending_.woke;
                pending_ = {};
            }
            pending_.active = true;
            pending_.button = button;
            pending_.downTick = eventTick;
            pending_.flushAt = eventTick + windowMs + kDeferredFlushGraceMs;
            pending_.x = x;
            pending_.y = y;
            pending_.woke = woke;
            return out;
        }

        if (isSingle) {
            out.action = TriggerAction::Single;
            out.woke = woke;
            return out;
        }

        // 仅双击键：第一次按下静默记录，匹配时立即触发双击
        if (lastDouble_.valid && lastDouble_.button == button &&
            IsTriggerDoubleClickMatch(lastDouble_.tick, lastDouble_.x, lastDouble_.y, eventTick, x, y, windowMs, halfW,
                                      halfH)) {
            out.action = TriggerAction::Double;
            out.woke = lastDouble_.woke;
            lastDouble_ = {};
            return out;
        }
        lastDouble_.valid = true;
        lastDouble_.button = button;
        lastDouble_.tick = eventTick;
        lastDouble_.x = x;
        lastDouble_.y = y;
        lastDouble_.woke = woke;
        return out;
    }

    bool HasPending() const { return pending_.active; }

    uint64_t MsUntilFlush(uint64_t now) const {
        if (!pending_.active) return 0;
        return now >= pending_.flushAt ? 0 : pending_.flushAt - now;
    }

    TriggerOutcome OnTimer(uint64_t now) {
        TriggerOutcome out;
        if (!pending_.active || now < pending_.flushAt) return out;
        out.action = TriggerAction::Single;
        out.woke = pending_.woke;
        pending_ = {};
        return out;
    }

private:
    struct PendingClick {
        bool active = false;
        MouseTrigger button = MouseTrigger::None;
        uint64_t downTick = 0;
        uint64_t flushAt = 0;
        int x = 0;
        int y = 0;
        bool woke = false;
    };
    struct LastDoubleTap {
        bool valid = false;
        MouseTrigger button = MouseTrigger::None;
        uint64_t tick = 0;
        int x = 0;
        int y = 0;
        bool woke = false;
    };

    PendingClick pending_;
    LastDoubleTap lastDouble_;
    bool hasAcceptedDown_[4] = {};
    uint64_t lastAcceptedDown_[4] = {};
};

// 在调用线程（需要消息循环）安装 WH_MOUSE_LL + WH_KEYBOARD_LL。
// 钩子回调只做原子写与 PostMessage，绝不阻塞系统输入。
bool Install(HWND notifyWnd);
void Uninstall();
bool Installed();

uint64_t LastInputTick();        // 最近一次真实输入的 tick；未安装时返回 0
uint64_t SystemLastInputTick();  // GetLastInputInfo 兜底（钩子安装失败时使用）

void SetMouseTrigger(MouseTrigger trigger);        // 设置单击鼠标触发键（None 关闭）
void SetMouseDoubleTrigger(MouseTrigger trigger);  // 设置双击鼠标触发键（None 关闭，可与单击同键）
void SetMouseDoubleClickMs(UINT ms);               // 设置同键单击+双击判定间隔（毫秒，自动限制到有效范围）
void SetMouseTriggerActive(bool active);           // false 时鼠标触发键原样放行并取消待判定单击
void FlushPendingClick();                          // 处理延迟单击定时器（主窗口 WM_TIMER 调用）
void SetIdleInputMode(IdleInputMode mode);         // 设置空闲检测认哪些真实输入
bool IdleInputAllowsMoveFallback();                // buttons 模式不能用系统输入时间兜底，否则鼠标移动也会唤醒
void SetAutoHidden(bool autoHidden);  // 处于自动隐藏时，首次真实输入会立刻唤醒
void SetCursorHidden(bool hidden);    // 光标隐藏期间，首次真实输入会立刻通知主窗口还原光标
void InputProcessed();                // 唤醒消息已处理完毕，允许下一次输入再次投递

}  // namespace hooks
