#define OEMRESOURCE  // 启用 OCR_* 光标资源 ID
#include "Shell.h"

#include <dwmapi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <iterator>

#include "Coverage.h"
#include "Log.h"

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

constexpr wchar_t kJournalSection[] = L"Shell";
constexpr wchar_t kTaskbarFull[] = L"full";
constexpr wchar_t kTaskbarAutoHide[] = L"autohide";

std::wstring JournalPath() {
    wchar_t appdata[MAX_PATH] = {};
    const DWORD n = GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
    std::wstring dir;
    if (n > 0 && n < MAX_PATH) {
        dir.assign(appdata, n);
        dir += L"\\DeskHider";
    } else {
        dir = L".";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    return dir + L"\\shell-state.ini";
}

void DeleteJournalFiles(const std::wstring& path) {
    DeleteFileW(path.c_str());
    DeleteFileW((path + L".tmp").c_str());
}

void PutJournalString(const std::wstring& path, const wchar_t* key, const std::wstring& value) {
    WritePrivateProfileStringW(kJournalSection, key, value.c_str(), path.c_str());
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

bool shell::LoadShellJournal(ShellJournal& out) {
    out = ShellJournal{};
    const std::wstring path = JournalPath();
    if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) return false;
    out.iconsHidden = GetPrivateProfileIntW(kJournalSection, L"IconsHidden", 0, path.c_str()) != 0;
    wchar_t taskbar[16] = {};
    GetPrivateProfileStringW(kJournalSection, L"Taskbar", L"", taskbar, static_cast<DWORD>(std::size(taskbar)),
                             path.c_str());
    if (wcscmp(taskbar, kTaskbarFull) == 0) {
        out.taskbar = ShellTaskbarState::Full;
    } else if (wcscmp(taskbar, kTaskbarAutoHide) == 0) {
        out.taskbar = ShellTaskbarState::AutoHide;
    }
    out.autoHideOriginal =
        static_cast<UINT>(GetPrivateProfileIntW(kJournalSection, L"AutoHideOriginal", ABS_ALWAYSONTOP, path.c_str()));
    out.cursorHidden = GetPrivateProfileIntW(kJournalSection, L"CursorHidden", 0, path.c_str()) != 0;
    out.ownerPid = static_cast<DWORD>(GetPrivateProfileIntW(kJournalSection, L"OwnerPid", 0, path.c_str()));
    return out.iconsHidden || out.taskbar != ShellTaskbarState::None || out.cursorHidden;
}

void shell::ClearShellJournal() {
    DeleteJournalFiles(JournalPath());
}

void shell::SaveShellJournal(const ShellJournal& journal) {
    if (!journal.iconsHidden && journal.taskbar == ShellTaskbarState::None && !journal.cursorHidden) {
        ClearShellJournal();
        return;
    }
    const std::wstring path = JournalPath();
    const std::wstring tmp = path + L".tmp";
    DeleteFileW(tmp.c_str());
    PutJournalString(tmp, L"IconsHidden", journal.iconsHidden ? L"1" : L"0");
    const wchar_t* taskbar = L"none";
    if (journal.taskbar == ShellTaskbarState::Full) taskbar = kTaskbarFull;
    else if (journal.taskbar == ShellTaskbarState::AutoHide) taskbar = kTaskbarAutoHide;
    PutJournalString(tmp, L"Taskbar", taskbar);
    PutJournalString(tmp, L"AutoHideOriginal", std::to_wstring(journal.autoHideOriginal));
    PutJournalString(tmp, L"CursorHidden", journal.cursorHidden ? L"1" : L"0");
    PutJournalString(tmp, L"OwnerPid", std::to_wstring(GetCurrentProcessId()));
    // 先写临时文件再整体替换，避免写到一半被强杀留下残缺日志
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        const DWORD moveErr = GetLastError();
        if (!CopyFileW(tmp.c_str(), path.c_str(), FALSE)) {
            const DWORD copyErr = GetLastError();
            logger::Error(L"Failed to save shell journal: moveErr=%lu copyErr=%lu", moveErr, copyErr);
        } else {
            logger::Warn(L"Shell journal atomic replace failed (error=%lu), used copy fallback", moveErr);
        }
        DeleteFileW(tmp.c_str());
    }
}

namespace {

void RawSyncIcons(bool hide) {
    HWND lv = shell::FindDesktopListView();
    if (!lv) return;
    const BOOL visible = IsWindowVisible(lv);
    if (hide && visible) {
        ShowWindowAsync(lv, SW_HIDE);
    } else if (!hide && !visible) {
        ShowWindowAsync(lv, SW_SHOWNOACTIVATE);
    }
}

void RawHideTaskbarsFull() {
    for (HWND h : shell::FindTaskbars()) {
        if (IsWindowVisible(h)) ShowWindowAsync(h, SW_HIDE);
    }
}

void RawShowTaskbars() {
    for (HWND h : shell::FindTaskbars()) {
        if (!IsWindowVisible(h)) ShowWindowAsync(h, SW_SHOWNOACTIVATE);
    }
}

void RawSetTaskbarAutoHidden(bool hide, UINT restoreState) {
    APPBARDATA abd{sizeof(abd)};
    for (HWND h : shell::FindTaskbars()) {
        abd.hWnd = h;
        abd.lParam = hide ? ABS_AUTOHIDE : restoreState;
        SHAppBarMessage(ABM_SETSTATE, &abd);
    }
}

}  // namespace

bool shell::RecoverFromJournal(DWORD expectedOwnerPid) {
    ShellJournal journal;
    if (!LoadShellJournal(journal)) {
        ClearShellJournal();
        return false;
    }
    if (expectedOwnerPid != 0 && journal.ownerPid != expectedOwnerPid) return false;
    logger::Info(L"Recovering shell state: ownerPid=%lu iconsHidden=%d taskbar=%d autoHideOriginal=%u cursorHidden=%d",
                 journal.ownerPid, journal.iconsHidden ? 1 : 0, static_cast<int>(journal.taskbar),
                 journal.autoHideOriginal, journal.cursorHidden ? 1 : 0);
    if (journal.iconsHidden) RawSyncIcons(false);
    if (journal.taskbar == ShellTaskbarState::Full) {
        RawShowTaskbars();
    } else if (journal.taskbar == ShellTaskbarState::AutoHide) {
        RawSetTaskbarAutoHidden(false, journal.autoHideOriginal);
    }
    if (journal.cursorHidden) {
        g_cursorHidden.store(false);
        RestoreSystemCursors();
    }
    ClearShellJournal();
    return true;
}

void shell::SyncIcons(bool hide) {
    HWND lv = FindDesktopListView();
    if (!lv) return;
    const BOOL visible = IsWindowVisible(lv);
    if (hide && visible) {
        ShellJournal journal;
        if (!LoadShellJournal(journal) || !journal.iconsHidden) {
            journal.iconsHidden = true;
            SaveShellJournal(journal);
        }
        ShowWindowAsync(lv, SW_HIDE);
    } else if (!hide && !visible) {
        ShowWindowAsync(lv, SW_SHOWNOACTIVATE);
        ShellJournal journal;
        if (LoadShellJournal(journal) && journal.iconsHidden) {
            journal.iconsHidden = false;
            SaveShellJournal(journal);
        }
    }
}

void shell::HideTaskbarsFull() {
    bool anyVisible = false;
    for (HWND h : FindTaskbars()) {
        if (IsWindowVisible(h)) {
            anyVisible = true;
            break;
        }
    }
    if (!anyVisible) return;
    ShellJournal journal;
    LoadShellJournal(journal);
    if (journal.taskbar != ShellTaskbarState::Full) {
        journal.taskbar = ShellTaskbarState::Full;
        SaveShellJournal(journal);
    }
    RawHideTaskbarsFull();
}

void shell::ShowTaskbars() {
    const std::vector<HWND> bars = FindTaskbars();
    bool anyHidden = false;
    for (HWND h : bars) {
        if (!IsWindowVisible(h)) {
            anyHidden = true;
            break;
        }
    }
    if (!anyHidden) return;
    RawShowTaskbars();
    ShellJournal journal;
    if (LoadShellJournal(journal) && journal.taskbar == ShellTaskbarState::Full) {
        journal.taskbar = ShellTaskbarState::None;
        SaveShellJournal(journal);
    }
}

void shell::SetTaskbarAutoHidden(bool hide, UINT restoreState) {
    if (hide) {
        ShellJournal journal;
        LoadShellJournal(journal);
        if (journal.taskbar != ShellTaskbarState::AutoHide || journal.autoHideOriginal != restoreState) {
            journal.taskbar = ShellTaskbarState::AutoHide;
            journal.autoHideOriginal = restoreState;
            SaveShellJournal(journal);
        }
        RawSetTaskbarAutoHidden(true, restoreState);
    } else {
        RawSetTaskbarAutoHidden(false, restoreState);
        ShellJournal journal;
        if (LoadShellJournal(journal) && journal.taskbar == ShellTaskbarState::AutoHide) {
            journal.taskbar = ShellTaskbarState::None;
            SaveShellJournal(journal);
        }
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

constexpr LONG kCoverageTolerance = 2;  // 像素容差，吸收不同 DPI / 取整误差

bool GetWindowFrameBounds(HWND hwnd, RECT& r) {
    r = RECT{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &r, sizeof(r)))) {
        if (!GetWindowRect(hwnd, &r)) return false;
    }
    return r.right > r.left && r.bottom > r.top;
}

// 单个窗口的可见边界是否铺满所在显示器（或处于最大化）
bool IsWindowMaximizedOrFullscreen(HWND hwnd, const RECT& frame) {
    if (IsZoomed(hwnd)) return true;
    const HMONITOR mon = MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return false;
    const RECT& m = mi.rcMonitor;
    return frame.left <= m.left + kCoverageTolerance && frame.top <= m.top + kCoverageTolerance &&
           frame.right >= m.right - kCoverageTolerance && frame.bottom >= m.bottom - kCoverageTolerance;
}

struct MonitorArea {
    RECT work{};
    std::vector<RECT> windows;
};

struct ShellCoverageSearch {
    HWND self = nullptr;
    bool fullscreenOrMaximized = false;
    std::vector<MonitorArea> monitors;
};

BOOL CALLBACK EnumMonitorProc(HMONITOR mon, HDC, RECT*, LPARAM lp) {
    auto* s = reinterpret_cast<ShellCoverageSearch*>(lp);
    MONITORINFO mi{sizeof(mi)};
    if (!GetMonitorInfoW(mon, &mi)) return TRUE;
    s->monitors.push_back(MonitorArea{mi.rcWork, {}});
    return TRUE;
}

BOOL CALLBACK EnumAppWindowProc(HWND hwnd, LPARAM lp) {
    auto* s = reinterpret_cast<ShellCoverageSearch*>(lp);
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

    RECT frame{};
    if (!GetWindowFrameBounds(hwnd, frame)) return TRUE;
    if (IsWindowMaximizedOrFullscreen(hwnd, frame)) {
        s->fullscreenOrMaximized = true;
        return FALSE;  // 已命中全屏/最大化，无需继续枚举剩余窗口（此时也不会计算分屏并集覆盖）
    }
    // 普通窗口按各显示器工作区裁剪后收集，后续计算矩形并集覆盖
    for (MonitorArea& m : s->monitors) {
        const RECT c = coverage::ClampRect(frame, m.work);
        if (c.right > c.left && c.bottom > c.top) m.windows.push_back(c);
    }
    return TRUE;
}

}  // namespace

shell::ShellCoverage shell::QueryShellCoverage(HWND selfWindow) {
    ShellCoverageSearch s;
    s.self = selfWindow;
    EnumDisplayMonitors(nullptr, nullptr, EnumMonitorProc, reinterpret_cast<LPARAM>(&s));
    EnumWindows(EnumAppWindowProc, reinterpret_cast<LPARAM>(&s));
    ShellCoverage result;
    result.fullscreenOrMaximized = s.fullscreenOrMaximized;
    if (!result.fullscreenOrMaximized) {
        for (const MonitorArea& m : s.monitors) {
            if (coverage::RectsCover(m.work, m.windows, kCoverageTolerance)) {
                result.screenCovered = true;
                break;
            }
        }
    }
    return result;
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
        ShellJournal journal;
        LoadShellJournal(journal);
        journal.cursorHidden = true;
        SaveShellJournal(journal);
        if (ReplaceSystemCursorsWithBlank()) {
            g_cursorHidden.store(true);
        } else {
            logger::Warn(L"Failed to replace system cursors with blank cursor");
            LoadShellJournal(journal);
            journal.cursorHidden = false;
            SaveShellJournal(journal);
        }
    } else {
        g_cursorHidden.store(false);
        RestoreSystemCursors();
        ShellJournal journal;
        if (LoadShellJournal(journal) && journal.cursorHidden) {
            journal.cursorHidden = false;
            SaveShellJournal(journal);
        }
    }
}

bool shell::IsCursorHidden() {
    return g_cursorHidden.load();
}

void shell::ForceRestoreCursor() {
    g_cursorHidden.store(false);
    RestoreSystemCursors();
    ShellJournal journal;
    if (LoadShellJournal(journal) && journal.cursorHidden) {
        journal.cursorHidden = false;
        SaveShellJournal(journal);
    }
}
