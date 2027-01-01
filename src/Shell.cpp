#define OEMRESOURCE  // 启用 OCR_* 光标资源 ID
#include "Shell.h"

#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>

namespace {

std::atomic<bool> g_guardActive{false};
HWINEVENTHOOK g_guardHook = nullptr;
std::atomic<bool> g_cursorHidden{false};

// 把系统光标替换为 32x32 全透明空白光标；成功返回 true
bool ReplaceSystemCursorsWithBlank() {
    constexpr int kSize = 32;
    BYTE andMask[kSize * kSize / 8];
    BYTE xorMask[kSize * kSize / 8];
    std::memset(andMask, 0xFF, sizeof(andMask));  // AND=1：保留屏幕像素
    std::memset(xorMask, 0x00, sizeof(xorMask));  // XOR=0：不反色 → 完全不可见
    HCURSOR blank = CreateCursor(GetModuleHandleW(nullptr), 0, 0, kSize, kSize, andMask, xorMask);
    if (!blank) return false;

    static const DWORD kCursorIds[] = {OCR_NORMAL,  OCR_IBEAM,     OCR_WAIT,      OCR_CROSS,
                                       OCR_UP,      OCR_SIZENWSE,  OCR_SIZENESW,  OCR_SIZEWE,
                                       OCR_SIZENS,  OCR_SIZEALL,   OCR_NO,        OCR_HAND,
                                       OCR_APPSTARTING, 32651 /* OCR_HELP */};
    bool replaced = false;
    for (const DWORD id : kCursorIds) {
        HCURSOR copy = CopyIcon(blank);
        if (!copy) continue;
        if (SetSystemCursor(copy, id)) {
            replaced = true;  // 成功后所有权归系统，不能再 DestroyCursor
        } else {
            DestroyCursor(copy);
        }
    }
    DestroyCursor(blank);
    return replaced;
}

void RestoreSystemCursors() {
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
}

BOOL CALLBACK EnumFindDefView(HWND top, LPARAM lp) {
    HWND dv = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
    if (dv) {
        *reinterpret_cast<HWND*>(lp) = dv;
        return FALSE;
    }
    return TRUE;
}

bool IsTaskbarWindow(HWND hwnd) {
    wchar_t cls[64];
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) == 0) return false;
    return shell::IsTaskbarClass(cls);
}

// “彻底隐藏”期间：系统一旦把任务栏窗口重新显示出来（通知、焦点切换、Win 键等），立即再隐藏
void CALLBACK GuardProc(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG idChild, DWORD, DWORD) {
    if (event != EVENT_OBJECT_SHOW || !g_guardActive.load(std::memory_order_relaxed)) return;
    if (!hwnd || idObject != OBJID_WINDOW || idChild != 0) return;
    if (IsTaskbarWindow(hwnd)) ShowWindowAsync(hwnd, SW_HIDE);
}

constexpr wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
constexpr wchar_t kRunValue[] = L"DeskHider";

std::wstring ExePath() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    return std::wstring(buf, n);
}

}  // namespace

HWND shell::FindDesktopListView() {
    HWND defView = nullptr;
    HWND progman = FindWindowW(L"Progman", nullptr);
    if (progman) defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    if (!defView) {
        // Wallpaper Engine / Lively 等动态壁纸会把 SHELLDLL_DefView 挪到某个 WorkerW 下
        HWND found = nullptr;
        EnumWindows(EnumFindDefView, reinterpret_cast<LPARAM>(&found));
        defView = found;
    }
    if (!defView) return nullptr;
    return FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
}

std::vector<HWND> shell::FindTaskbars() {
    std::vector<HWND> bars;
    if (HWND primary = FindWindowW(L"Shell_TrayWnd", nullptr)) bars.push_back(primary);
    for (HWND h = nullptr;;) {
        h = FindWindowExW(nullptr, h, L"Shell_SecondaryTrayWnd", nullptr);
        if (!h) break;
        bars.push_back(h);
    }
    return bars;
}

void shell::SyncIcons(bool hide) {
    HWND lv = FindDesktopListView();
    if (!lv) return;
    const BOOL visible = IsWindowVisible(lv);
    if (hide && visible) {
        ShowWindowAsync(lv, SW_HIDE);
    } else if (!hide && !visible) {
        ShowWindowAsync(lv, SW_SHOWNOACTIVATE);
    }
}

void shell::HideTaskbarsFull() {
    for (HWND h : FindTaskbars()) {
        if (IsWindowVisible(h)) ShowWindowAsync(h, SW_HIDE);
    }
}

void shell::ShowTaskbars() {
    for (HWND h : FindTaskbars()) {
        if (!IsWindowVisible(h)) ShowWindowAsync(h, SW_SHOWNOACTIVATE);
    }
}

void shell::SetTaskbarAutoHidden(bool hide, UINT restoreState) {
    APPBARDATA abd{sizeof(abd)};
    for (HWND h : FindTaskbars()) {
        abd.hWnd = h;
        abd.lParam = hide ? ABS_AUTOHIDE : restoreState;
        SHAppBarMessage(ABM_SETSTATE, &abd);
    }
}

UINT shell::QueryTaskbarAutoState() {
    APPBARDATA abd{sizeof(abd)};
    const UINT_PTR state = SHAppBarMessage(ABM_GETSTATE, &abd);
    if (state == 0) return ABS_ALWAYSONTOP;
    return static_cast<UINT>(state);
}

bool shell::InstallTaskbarGuard() {
    if (!g_guardHook) {
        g_guardHook = SetWinEventHook(EVENT_OBJECT_SHOW, EVENT_OBJECT_SHOW, nullptr, GuardProc, 0, 0,
                                      WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    }
    return g_guardHook != nullptr;
}

void shell::UninstallTaskbarGuard() {
    if (g_guardHook) {
        UnhookWinEvent(g_guardHook);
        g_guardHook = nullptr;
    }
    g_guardActive.store(false);
}

void shell::SetGuardActive(bool active) {
    g_guardActive.store(active, std::memory_order_relaxed);
}

bool shell::IsTaskbarClass(const wchar_t* cls) {
    return cls && (wcscmp(cls, L"Shell_TrayWnd") == 0 || wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0);
}

namespace {

// 单个窗口是否处于最大化或全屏铺满所在显示器
bool IsWindowMaximizedOrFullscreen(HWND hwnd) {
    if (IsZoomed(hwnd)) return true;
    RECT r{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if (!GetWindowRect(hwnd, &r)) return false;
    }
    if (r.right <= r.left || r.bottom <= r.top) return false;
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    constexpr LONG kTolerance = 2;  // 像素容差，吸收不同 DPI / 取整误差
    const RECT& m = mi.rcMonitor;
    return r.left <= m.left + kTolerance && r.top <= m.top + kTolerance &&
           r.right >= m.right - kTolerance && r.bottom >= m.bottom - kTolerance;
}

struct AppWindowSearch {
    HWND self = nullptr;
    bool found = false;
};

BOOL CALLBACK EnumAppWindowProc(HWND hwnd, LPARAM lp) {
    auto* s = reinterpret_cast<AppWindowSearch*>(lp);
    if (hwnd == s->self || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;

    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) == 0) return TRUE;
    if (wcscmp(cls, L"Progman") == 0 || wcscmp(cls, L"WorkerW") == 0 || shell::IsTaskbarClass(cls)) return TRUE;

    // 其他虚拟桌面或 DWM 隐藏的窗口不算
    DWORD cloaked = 0;
    if (SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) {
        return TRUE;
    }
    // 透明点击覆盖层一类的工具窗口不算应用
    if ((GetWindowLongPtrW(hwnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW) != 0) return TRUE;

    if (IsWindowMaximizedOrFullscreen(hwnd)) {
        s->found = true;
        return FALSE;
    }
    return TRUE;
}

}  // namespace

bool shell::IsFullscreenOrMaximizedAppActive(HWND selfWindow) {
    AppWindowSearch s;
    s.self = selfWindow;
    EnumWindows(EnumAppWindowProc, reinterpret_cast<LPARAM>(&s));
    return s.found;
}

bool shell::AutoStartEnabled() {
    wchar_t buf[1024];
    DWORD cb = sizeof(buf);
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunValue, RRF_RT_REG_SZ, nullptr, buf, &cb) ==
           ERROR_SUCCESS;
}

bool shell::AutoStartSet(bool enabled) {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) != ERROR_SUCCESS) return false;
    LONG rc = ERROR_SUCCESS;
    if (enabled) {
        const std::wstring exe = ExePath();
        if (exe.empty()) {
            rc = ERROR_FILE_NOT_FOUND;
        } else {
            const std::wstring cmd = L"\"" + exe + L"\"";
            rc = RegSetValueExW(key, kRunValue, 0, REG_SZ, reinterpret_cast<const BYTE*>(cmd.c_str()),
                                static_cast<DWORD>((cmd.size() + 1) * sizeof(wchar_t)));
        }
    } else {
        rc = RegDeleteValueW(key, kRunValue);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;  // 本来就没有该项
    }
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

void shell::SetCursorHidden(bool hidden) {
    if (hidden == g_cursorHidden.load()) return;
    if (hidden) {
        if (ReplaceSystemCursorsWithBlank()) g_cursorHidden.store(true);
    } else {
        g_cursorHidden.store(false);
        RestoreSystemCursors();
    }
}

bool shell::IsCursorHidden() {
    return g_cursorHidden.load();
}

void shell::ForceRestoreCursor() {
    if (g_cursorHidden.exchange(false)) RestoreSystemCursors();
}
