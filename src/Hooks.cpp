#include "Hooks.h"

#include <atomic>
#include <cstring>

namespace {

using hooks::TriggerAction;
using hooks::TriggerOutcome;
using hooks::TriggerResolver;

std::atomic<uint64_t> g_lastInput{0};
std::atomic<HWND> g_hwnd{nullptr};
std::atomic<bool> g_autoHidden{false};
std::atomic<bool> g_cursorHidden{false};
std::atomic<bool> g_wakePosted{false};
std::atomic<int> g_mouseTrigger{static_cast<int>(MouseTrigger::None)};
std::atomic<int> g_mouseDoubleTrigger{static_cast<int>(MouseTrigger::None)};
std::atomic<int> g_sameKeyDoubleClickMs{static_cast<int>(kDefaultMouseDoubleClickMs)};
std::atomic<bool> g_mouseTriggerActive{false};
std::atomic<int> g_idleInputMode{static_cast<int>(IdleInputMode::Any)};

HHOOK g_mouseHook = nullptr;
HHOOK g_keyboardHook = nullptr;

// 以下变量仅由安装钩子的（UI）线程在回调中访问
bool g_keyDown[256] = {};
bool g_swallowedDown[4] = {};  // 按下已被吞掉、等待配套抬起的鼠标按键

TriggerResolver g_triggerResolver;  // 单击/双击状态机，仅在 UI 线程访问

inline uint64_t Now() { return GetTickCount64(); }

// 把钩子事件自带的 32 位时间戳换算到 GetTickCount64 时间轴，避免回调排队延迟影响双击边界判断
inline uint64_t EventTick(DWORD eventTime) {
    const uint64_t now = Now();
    const DWORD elapsed = static_cast<DWORD>(now) - eventTime;
    return now >= elapsed ? now - elapsed : 0;
}

// 自动隐藏或光标隐藏状态下，用一条合并后的消息立即通知主窗口处理输入
inline void WakeOnInput() {
    const bool needWake = g_autoHidden.load(std::memory_order_relaxed) ||
                          g_cursorHidden.load(std::memory_order_relaxed);
    if (needWake && !g_wakePosted.exchange(true, std::memory_order_acq_rel)) {
        HWND h = g_hwnd.load(std::memory_order_relaxed);
        if (!h || !PostMessageW(h, WM_APP_INPUT, 0, 0)) {
            g_wakePosted.store(false, std::memory_order_release);
        }
    }
}

bool ButtonMessage(WPARAM wp, const MSLLHOOKSTRUCT* ms, MouseTrigger& button, bool& down, bool& up) {
    down = false;
    up = false;
    switch (wp) {
        case WM_MBUTTONDOWN:
            button = MouseTrigger::Middle;
            down = true;
            return true;
        case WM_MBUTTONUP:
            button = MouseTrigger::Middle;
            up = true;
            return true;
        case WM_XBUTTONDOWN:
        case WM_XBUTTONUP: {
            const WORD xb = HIWORD(ms->mouseData);
            if (xb == XBUTTON1) button = MouseTrigger::Back;
            else if (xb == XBUTTON2) button = MouseTrigger::Forward;
            else return false;
            down = (wp == WM_XBUTTONDOWN);
            up = (wp == WM_XBUTTONUP);
            return true;
        }
        default:
            return false;
    }
}

void CancelDeferredTimer() {
    if (HWND h = g_hwnd.load(std::memory_order_relaxed)) {
        KillTimer(h, kMouseDeferredTimerId);
    }
}

void ClearPendingClick() {
    g_triggerResolver.Reset();
    std::memset(g_swallowedDown, 0, sizeof(g_swallowedDown));
    CancelDeferredTimer();
}

void ResetTriggerState() {
    g_triggerResolver.Reset();
    std::memset(g_swallowedDown, 0, sizeof(g_swallowedDown));
}

void ArmDeferredTimer(uint64_t delayMs) {
    if (HWND h = g_hwnd.load(std::memory_order_relaxed)) {
        if (delayMs < 1) delayMs = 1;
        SetTimer(h, kMouseDeferredTimerId, static_cast<UINT>(delayMs), nullptr);
    }
}

void SyncDeferredTimer() {
    if (!g_triggerResolver.HasPending()) {
        CancelDeferredTimer();
        return;
    }
    const uint64_t delay = g_triggerResolver.MsUntilFlush(Now());
    ArmDeferredTimer(delay == 0 ? 1 : delay);
}

void PostTrigger(bool doubleClick, bool woke) {
    if (HWND h = g_hwnd.load(std::memory_order_relaxed)) {
        PostMessageW(h, doubleClick ? WM_APP_TRIGGER_DOUBLE : WM_APP_TRIGGER, woke ? 1 : 0, 0);
    }
}

void HandleTriggerDown(MouseTrigger button, MouseTrigger single, MouseTrigger dbl, uint64_t eventTick,
                       const MSLLHOOKSTRUCT* ms, bool woke) {
    const TriggerOutcome out = g_triggerResolver.OnDown(
        button, eventTick, ms->pt.x, ms->pt.y, woke, single, dbl, GetDoubleClickTime(), GetSystemMetrics(SM_CXDOUBLECLK),
        GetSystemMetrics(SM_CYDOUBLECLK), static_cast<UINT>(g_sameKeyDoubleClickMs.load(std::memory_order_relaxed)));
    if (out.action == TriggerAction::Single) PostTrigger(false, out.woke);
    else if (out.action == TriggerAction::Double) PostTrigger(true, out.woke);
    SyncDeferredTimer();
}

LRESULT CALLBACK MouseProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode == HC_ACTION) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        // 忽略软件注入的鼠标事件（加速器 / 网盘保活等）；测试构建允许注入事件走完整钩子链路
#ifdef DESKHIDER_TEST_ACCEPT_INJECTED
        const bool injectedMouse = false;
#else
        const bool injectedMouse = (ms->flags & LLMHF_INJECTED) != 0;
#endif
        if (!injectedMouse) {
            MouseTrigger button = MouseTrigger::None;
            bool down = false;
            bool up = false;
            const auto single = static_cast<MouseTrigger>(g_mouseTrigger.load(std::memory_order_relaxed));
            const auto dbl = static_cast<MouseTrigger>(g_mouseDoubleTrigger.load(std::memory_order_relaxed));
            if (ButtonMessage(wp, ms, button, down, up) &&
                (button == single || button == dbl)) {
                const int idx = static_cast<int>(button);
                if (down) {
                    if (g_swallowedDown[idx]) return 1;  // 按住产生的重复按下
                    if (g_mouseTriggerActive.load(std::memory_order_relaxed)) {
                        g_swallowedDown[idx] = true;
                        g_lastInput.store(Now(), std::memory_order_relaxed);
                        const bool woke = g_autoHidden.load(std::memory_order_relaxed);
                        WakeOnInput();
                        HandleTriggerDown(button, single, dbl, EventTick(ms->time), ms, woke);
                        return 1;  // 吞掉按下；中键同时避免自动滚动，X1/X2 避免前进后退
                    }
                } else if (up && g_swallowedDown[idx]) {
                    g_swallowedDown[idx] = false;
                    return 1;  // 配套吞掉抬起
                }
            }
            const auto mode = static_cast<IdleInputMode>(g_idleInputMode.load(std::memory_order_relaxed));
            if (hooks::IsMouseActivityMessage(static_cast<UINT>(wp), mode)) {
                g_lastInput.store(Now(), std::memory_order_relaxed);
                WakeOnInput();
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wp, lp);
}

LRESULT CALLBACK KeyboardProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode == HC_ACTION) {
        const auto* kb = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lp);
        const bool keyDown = (wp == WM_KEYDOWN || wp == WM_SYSKEYDOWN);
        const bool keyUp = (wp == WM_KEYUP || wp == WM_SYSKEYUP);
        const DWORD vk = kb->vkCode;
        // 注入的按键事件整体忽略，抬起也不能影响物理按键的按下状态记录；测试构建除外
#ifdef DESKHIDER_TEST_ACCEPT_INJECTED
        const bool injectedKey = false;
#else
        const bool injectedKey = (kb->flags & LLKHF_INJECTED) != 0;
#endif
        if (vk < 256 && !injectedKey) {
            if (keyUp) {
                g_keyDown[vk] = false;
            } else if (keyDown) {
                // 只认真正的按键按下：按键抬起不计入输入。
                // 按住不放产生的重复 keydown 也不计入，避免快捷键触发隐藏后长按又把光标唤醒。
                if (!g_keyDown[vk]) {
                    g_keyDown[vk] = true;
                    g_lastInput.store(Now(), std::memory_order_relaxed);
                    WakeOnInput();
                }
            }
        }
    }
    return CallNextHookEx(nullptr, nCode, wp, lp);
}

}  // namespace

bool hooks::Install(HWND notifyWnd) {
    if (HWND old = g_hwnd.exchange(notifyWnd)) KillTimer(old, kMouseDeferredTimerId);
    g_lastInput.store(Now());
    g_wakePosted.store(false);
    g_cursorHidden.store(false);
    g_mouseDoubleTrigger.store(static_cast<int>(MouseTrigger::None));
    g_sameKeyDoubleClickMs.store(static_cast<int>(kDefaultMouseDoubleClickMs), std::memory_order_relaxed);
    ResetTriggerState();
    // 安装钩子时已在按下的键标记为已按下，避免长按中的按键被当作一次新输入
    for (int vk = 1; vk < 256; ++vk) {
        g_keyDown[vk] = (GetAsyncKeyState(vk) & 0x8000) != 0;
    }

    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!g_mouseHook) g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, MouseProc, inst, 0);
    if (!g_keyboardHook) g_keyboardHook = SetWindowsHookExW(WH_KEYBOARD_LL, KeyboardProc, inst, 0);
    return g_mouseHook != nullptr && g_keyboardHook != nullptr;
}

void hooks::Uninstall() {
    if (HWND h = g_hwnd.load(std::memory_order_relaxed)) KillTimer(h, kMouseDeferredTimerId);
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    if (g_keyboardHook) {
        UnhookWindowsHookEx(g_keyboardHook);
        g_keyboardHook = nullptr;
    }
    g_hwnd.store(nullptr);
    g_autoHidden.store(false);
    g_cursorHidden.store(false);
    g_wakePosted.store(false);
    g_mouseTrigger.store(static_cast<int>(MouseTrigger::None));
    g_mouseDoubleTrigger.store(static_cast<int>(MouseTrigger::None));
    g_sameKeyDoubleClickMs.store(static_cast<int>(kDefaultMouseDoubleClickMs), std::memory_order_relaxed);
    g_mouseTriggerActive.store(false);
    ResetTriggerState();
    std::memset(g_keyDown, 0, sizeof(g_keyDown));
}

bool hooks::Installed() {
    return g_mouseHook != nullptr && g_keyboardHook != nullptr;
}

uint64_t hooks::LastInputTick() {
    return g_lastInput.load(std::memory_order_relaxed);
}

uint64_t hooks::SystemLastInputTick() {
    LASTINPUTINFO li{sizeof(li)};
    if (!GetLastInputInfo(&li)) return Now();
    const uint64_t now = Now();
    const uint32_t elapsed = static_cast<uint32_t>(GetTickCount()) - li.dwTime;
    return now > elapsed ? now - elapsed : 0;
}

void hooks::SetMouseTrigger(MouseTrigger trigger) {
    const int old = g_mouseTrigger.exchange(static_cast<int>(trigger), std::memory_order_relaxed);
    if (old != static_cast<int>(trigger)) ClearPendingClick();
}

void hooks::SetMouseDoubleTrigger(MouseTrigger trigger) {
    const int old = g_mouseDoubleTrigger.exchange(static_cast<int>(trigger), std::memory_order_relaxed);
    if (old != static_cast<int>(trigger)) ClearPendingClick();
}

void hooks::SetMouseDoubleClickMs(UINT ms) {
    if (ms < kMinMouseDoubleClickMs) ms = kMinMouseDoubleClickMs;
    if (ms > kMaxMouseDoubleClickMs) ms = kMaxMouseDoubleClickMs;
    const int old = g_sameKeyDoubleClickMs.exchange(static_cast<int>(ms), std::memory_order_relaxed);
    if (old != static_cast<int>(ms)) ClearPendingClick();
}

void hooks::SetMouseTriggerActive(bool active) {
    g_mouseTriggerActive.store(active, std::memory_order_relaxed);
    if (!active) ClearPendingClick();
}

void hooks::FlushPendingClick() {
    const TriggerOutcome out = g_triggerResolver.OnTimer(Now());
    if (out.action == TriggerAction::Single) PostTrigger(false, out.woke);
    SyncDeferredTimer();
}

void hooks::SetIdleInputMode(IdleInputMode mode) {
    g_idleInputMode.store(static_cast<int>(mode), std::memory_order_relaxed);
}

bool hooks::IdleInputAllowsMoveFallback() {
    return static_cast<IdleInputMode>(g_idleInputMode.load(std::memory_order_relaxed)) == IdleInputMode::Any;
}

void hooks::SetAutoHidden(bool autoHidden) {
    g_autoHidden.store(autoHidden, std::memory_order_relaxed);
}

void hooks::SetCursorHidden(bool hidden) {
    g_cursorHidden.store(hidden, std::memory_order_relaxed);
}

void hooks::InputProcessed() {
    g_wakePosted.store(false, std::memory_order_relaxed);
}
