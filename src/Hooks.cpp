#include "Hooks.h"

#include <atomic>
#include <cstring>

namespace {

std::atomic<uint64_t> g_lastInput{0};
std::atomic<HWND> g_hwnd{nullptr};
std::atomic<bool> g_autoHidden{false};
std::atomic<bool> g_cursorHidden{false};
std::atomic<bool> g_wakePosted{false};
std::atomic<int> g_mouseTrigger{static_cast<int>(MouseTrigger::None)};
std::atomic<bool> g_mouseTriggerActive{false};
std::atomic<int> g_idleInputMode{static_cast<int>(IdleInputMode::Any)};

HHOOK g_mouseHook = nullptr;
HHOOK g_keyboardHook = nullptr;

// 以下变量仅由安装钩子的（UI）线程在回调中访问
bool g_keyDown[256] = {};
bool g_triggerMouseDown = false;  // 鼠标触发键从按下到抬起期间为 true

inline uint64_t Now() { return GetTickCount64(); }

// 自动隐藏或光标隐藏状态下，用一条合并后的消息立即通知主窗口处理输入
inline void WakeOnInput() {
    const bool needWake = g_autoHidden.load(std::memory_order_relaxed) ||
                          g_cursorHidden.load(std::memory_order_relaxed);
    if (needWake && !g_wakePosted.exchange(true, std::memory_order_acq_rel)) {
        if (HWND h = g_hwnd.load(std::memory_order_relaxed)) {
            PostMessageW(h, WM_APP_INPUT, 0, 0);
        }
    }
}

bool IsTriggerMouseMessage(WPARAM wp, const MSLLHOOKSTRUCT* ms, bool& down, bool& up) {
    const auto trigger = static_cast<MouseTrigger>(g_mouseTrigger.load(std::memory_order_relaxed));
    down = false;
    up = false;
    switch (trigger) {
        case MouseTrigger::Middle:
            down = (wp == WM_MBUTTONDOWN);
            up = (wp == WM_MBUTTONUP);
            break;
        case MouseTrigger::Back:
            down = (wp == WM_XBUTTONDOWN && HIWORD(ms->mouseData) == XBUTTON1);
            up = (wp == WM_XBUTTONUP && HIWORD(ms->mouseData) == XBUTTON1);
            break;
        case MouseTrigger::Forward:
            down = (wp == WM_XBUTTONDOWN && HIWORD(ms->mouseData) == XBUTTON2);
            up = (wp == WM_XBUTTONUP && HIWORD(ms->mouseData) == XBUTTON2);
            break;
        default:
            break;
    }
    return down || up;
}

LRESULT CALLBACK MouseProc(int nCode, WPARAM wp, LPARAM lp) {
    if (nCode == HC_ACTION) {
        const auto* ms = reinterpret_cast<const MSLLHOOKSTRUCT*>(lp);
        // 忽略软件注入的鼠标事件（加速器 / 网盘保活等）
        if ((ms->flags & LLMHF_INJECTED) == 0) {
            bool down = false;
            bool up = false;
            if (IsTriggerMouseMessage(wp, ms, down, up)) {
                if (down && g_mouseTriggerActive.load(std::memory_order_relaxed)) {
                    g_lastInput.store(Now(), std::memory_order_relaxed);
                    g_triggerMouseDown = true;
                    const bool woke = g_autoHidden.load(std::memory_order_relaxed);
                    WakeOnInput();
                    if (HWND h = g_hwnd.load(std::memory_order_relaxed)) {
                        PostMessageW(h, WM_APP_TRIGGER, woke ? 1 : 0, 0);
                    }
                    return 1;  // 吞掉按下消息；中键同时避免触发系统的自动滚动等默认动作
                }
                if (up && g_triggerMouseDown) {
                    g_triggerMouseDown = false;
                    return 1;  // 抬起不计入输入，并配套吞掉
                }
            }
            // 鼠标触发键按住期间的指针位移属于这次按压动作，不唤醒光标
            if (wp == WM_MOUSEMOVE && g_triggerMouseDown && g_cursorHidden.load(std::memory_order_relaxed)) {
                return CallNextHookEx(nullptr, nCode, wp, lp);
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
        // 注入的按键事件整体忽略，抬起也不能影响物理按键的按下状态记录
        if (vk < 256 && (kb->flags & LLKHF_INJECTED) == 0) {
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
    g_hwnd.store(notifyWnd);
    g_lastInput.store(Now());
    g_wakePosted.store(false);
    g_cursorHidden.store(false);
    g_triggerMouseDown = false;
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
    g_triggerMouseDown = false;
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
    if (old != static_cast<int>(trigger)) g_triggerMouseDown = false;
}

void hooks::SetMouseTriggerActive(bool active) {
    g_mouseTriggerActive.store(active, std::memory_order_relaxed);
}

void hooks::SetIdleInputMode(IdleInputMode mode) {
    g_idleInputMode.store(static_cast<int>(mode), std::memory_order_relaxed);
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
