#include "SettingsDialog.h"

#include <commctrl.h>
#include <shellscalingapi.h>

#include "Version.h"

namespace {

constexpr wchar_t kDlgClass[] = L"DeskHider.SettingsWindow";

enum : int {
    IDC_CHK_ENABLE = 2001,
    IDC_EDIT_IDLE_MIN,
    IDC_CHK_ICONS,
    IDC_CHK_TASKBAR,
    IDC_CMB_MODE,
    IDC_CHK_SKIPFS,
    IDC_CHK_HIDECURSOR = 2007,
    IDC_EDIT_IDLE_SEC = 2008,
    IDC_CHK_SKIPCOVER = 2009,
    IDC_HK_TRIGGER = 2010,
    IDC_CMB_TARGET,
    IDC_CMB_MOUSE,
    IDC_HK_ALL,
    IDC_HK_ICONS,
    IDC_HK_TASKBAR,
    IDC_CMB_IDLEINPUT = 2016,
    IDC_CMB_MOUSE_DOUBLE = 2017,
    IDC_CMB_TARGET_DOUBLE = 2018,
    IDC_CHK_AUTOSTART = 2019,
    IDC_HINT_MODE = 2020,
    IDC_HINT_IDLE,
    IDC_HINT_TRIGGER,
    IDC_HINT_HK,
    IDC_BTN_DEFAULTS = 2030,
    IDC_BTN_CHECK_UPDATES,
    IDC_BTN_OPEN_LOG,
    IDC_BTN_ABOUT,
    IDC_CMB_ORDER1 = 2040,
    IDC_CMB_ORDER2,
    IDC_CMB_ORDER3,
    IDC_CMB_ORDER4,
    IDC_HINT_ORDER = 2050,
    IDC_HINT_SYSTEM,
};

// 96 DPI 下的逻辑尺寸；实际创建时按目标显示器 DPI 等比缩放
constexpr int kClientW = 540;
constexpr int kClientH = 816;

constexpr COLORREF kHintColor = RGB(100, 100, 100);

struct Ctx {
    HINSTANCE hInst = nullptr;
    const AppConfig* in = nullptr;
    AppConfig* out = nullptr;
    const SettingsDialogCallbacks* callbacks = nullptr;
    bool ok = false;
    HWND hwnd = nullptr;
    HFONT font = nullptr;
    HFONT boldFont = nullptr;
    UINT dpi = 96;
    // 随“启用”状态联动的标签
    HWND lblIdle = nullptr;
    HWND lblUnit = nullptr;
    HWND lblSecUnit = nullptr;
    HWND lblHideOnIdle = nullptr;
    HWND lblMode = nullptr;
    HWND lblIdleInput = nullptr;
    HWND lblTarget = nullptr;
    HWND lblDoubleMouse = nullptr;
    HWND lblDoubleTarget = nullptr;
    HWND lblOrder = nullptr;
    HWND arrow1 = nullptr;
    HWND arrow2 = nullptr;
    HWND arrow3 = nullptr;
};

int S(const Ctx& c, int v) { return MulDiv(v, static_cast<int>(c.dpi), 96); }

HWND Add(Ctx& c, const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h,
         bool bold = false) {
    HWND ctl = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(c, x), S(c, y), S(c, w), S(c, h),
                               c.hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), c.hInst, nullptr);
    if (!ctl) return nullptr;
    SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? c.boldFont : c.font), TRUE);
    return ctl;
}

HFONT CreateUiFont(UINT dpi, bool bold) {
    NONCLIENTMETRICSW ncm{sizeof(ncm)};
    if (!SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) return nullptr;
    LOGFONTW lf = ncm.lfMessageFont;
    if (bold) lf.lfWeight = FW_SEMIBOLD;
    const UINT sysDpi = GetDpiForSystem();
    if (sysDpi != 0 && dpi != sysDpi) lf.lfHeight = MulDiv(lf.lfHeight, static_cast<int>(dpi), static_cast<int>(sysDpi));
    return CreateFontIndirectW(&lf);
}

bool IsHintId(int id) {
    return id == IDC_HINT_MODE || id == IDC_HINT_IDLE || id == IDC_HINT_TRIGGER || id == IDC_HINT_HK ||
           id == IDC_HINT_ORDER || id == IDC_HINT_SYSTEM;
}

void BuildControls(Ctx& c) {
    // ---- 空闲自动隐藏 ----
    Add(c, L"BUTTON", L"空闲自动隐藏", BS_GROUPBOX, 0, 16, 10, 508, 260, true);
    Add(c, L"BUTTON", L"启用空闲自动隐藏（鼠标、键盘无操作超过设定时间后自动隐藏）",
        BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_ENABLE, 28, 32, 484, 22);
    c.lblIdle = Add(c, L"STATIC", L"无操作时间：", 0, 0, 46, 60, 110, 18);
    Add(c, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_NUMBER | ES_RIGHT, IDC_EDIT_IDLE_MIN, 160, 56, 52, 24);
    c.lblUnit = Add(c, L"STATIC", L"分", 0, 0, 216, 60, 20, 18);
    Add(c, L"EDIT", L"", WS_BORDER | WS_TABSTOP | ES_NUMBER | ES_RIGHT, IDC_EDIT_IDLE_SEC, 248, 56, 52, 24);
    c.lblSecUnit = Add(c, L"STATIC", L"秒", 0, 0, 304, 60, 20, 18);
    c.lblHideOnIdle = Add(c, L"STATIC", L"空闲时隐藏：", 0, 0, 46, 92, 110, 18);
    Add(c, L"BUTTON", L"桌面图标", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_ICONS, 160, 88, 110, 22);
    Add(c, L"BUTTON", L"任务栏", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_TASKBAR, 276, 88, 100, 22);
    c.lblMode = Add(c, L"STATIC", L"任务栏隐藏方式：", 0, 0, 46, 124, 116, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MODE, 160, 120, 342, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MODE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"彻底隐藏（完全露出壁纸）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MODE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"系统自动隐藏（鼠标滑到屏幕边缘唤出）"));
    Add(c, L"STATIC", L"彻底隐藏＝完全露出壁纸；自动隐藏＝鼠标滑到屏幕边缘可唤出。", 0, IDC_HINT_MODE, 46, 150,
        466, 18);
    Add(c, L"BUTTON", L"全屏或最大化时暂停所有隐藏", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_SKIPFS, 46, 176, 200,
        22);
    Add(c, L"BUTTON", L"隐藏桌面时同时隐藏鼠标光标", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_HIDECURSOR, 252, 176,
        240, 22);
    Add(c, L"BUTTON", L"分屏铺满时暂停所有隐藏", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_SKIPCOVER, 46, 200, 158,
        22);
    c.lblIdleInput = Add(c, L"STATIC", L"空闲输入：", 0, 0, 210, 203, 66, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_IDLEINPUT, 278, 199, 224, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_IDLEINPUT, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"鼠标移动、按键、滚轮与键盘"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_IDLEINPUT, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"仅鼠标按键、滚轮与键盘按下"));
    Add(c, L"STATIC", L"自动隐藏后，有输入即恢复；手动隐藏需再次手动切换恢复。隐藏期间光标同时隐藏，桌面仍隐藏时无操作达设定时间后再次隐藏。", 0,
        IDC_HINT_IDLE, 46, 228, 466, 36);

    // ---- 快捷切换（可配置触发快捷键） ----
    Add(c, L"BUTTON", L"快捷切换", BS_GROUPBOX, 0, 16, 280, 508, 230, true);
    Add(c, L"STATIC", L"触发快捷键：", 0, 0, 46, 306, 90, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_TRIGGER, 138, 302, 160, 24);
    Add(c, L"STATIC", L"鼠标按键：", 0, 0, 310, 306, 64, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MOUSE, 378, 302, 130, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"不使用"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"中键"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X1（后退侧键）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X2（前进侧键）"));
    c.lblTarget = Add(c, L"STATIC", L"按下时切换：", 0, 0, 46, 336, 110, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_TARGET, 160, 332, 330, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"隐藏 / 显示桌面图标和任务栏（默认）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"仅隐藏 / 显示桌面图标"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"仅隐藏 / 显示任务栏"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"循环隐藏：按下方顺序循环切换"));
    c.lblDoubleMouse = Add(c, L"STATIC", L"双击按键：", 0, 0, 46, 366, 86, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MOUSE_DOUBLE, 138, 362, 130, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"不使用"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"中键"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X1（后退侧键）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X2（前进侧键）"));
    c.lblDoubleTarget = Add(c, L"STATIC", L"双击时切换：", 0, 0, 286, 366, 100, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_TARGET_DOUBLE, 390, 362, 118, 140);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"仅隐藏 / 显示桌面图标"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"仅隐藏 / 显示任务栏"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"隐藏 / 显示图标和任务栏"));
    Add(c, L"STATIC",
        L"键盘快捷键在框内直接录制，鼠标按键在下拉中选择，两者可同时生效，任一触发即可（均不设置则不启用）；键盘快捷键至少含 Ctrl 或 Alt 之一（Shift 可附加）。自动隐藏时按一下只唤醒桌面，不会再次隐藏。双击按系统双击间隔与距离判定；同键同时设置单击和双击时，单击会等待双击判定后执行，双击按键的单击不会传给其他应用。",
        0, IDC_HINT_TRIGGER, 46, 388, 466, 60);
    // 循环顺序（仅当“按下时切换”选择“循环隐藏”时可用）
    c.lblOrder = Add(c, L"STATIC", L"循环顺序：", 0, 0, 46, 457, 66, 18);
    {
        static const wchar_t* const kOrderItems[4] = {L"图标", L"任务栏", L"全部隐藏", L"全部显示"};
        const int orderX[4] = {112, 214, 316, 418};
        for (int i = 0; i < 4; ++i) {
            const int id = IDC_CMB_ORDER1 + i;
            Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, id, orderX[i], 452, 86, 140);
            for (const wchar_t* item : kOrderItems) {
                SendDlgItemMessageW(c.hwnd, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
            }
        }
        c.arrow1 = Add(c, L"STATIC", L"→", 0, 0, 199, 456, 14, 18);
        c.arrow2 = Add(c, L"STATIC", L"→", 0, 0, 301, 456, 14, 18);
        c.arrow3 = Add(c, L"STATIC", L"→", 0, 0, 403, 456, 14, 18);
        Add(c, L"STATIC", L"每次按下按此顺序循环切换；四个步骤须各出现一次（不能重复）。", 0, IDC_HINT_ORDER, 46,
            482, 466, 18);
    }

    // ---- 全局快捷键 ----
    Add(c, L"BUTTON", L"全局快捷键", BS_GROUPBOX, 0, 16, 520, 508, 152, true);
    Add(c, L"STATIC", L"隐藏 / 恢复全部（图标+任务栏）：", 0, 0, 46, 544, 244, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_ALL, 300, 540, 180, 24);
    Add(c, L"STATIC", L"隐藏 / 显示桌面图标：", 0, 0, 46, 574, 244, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_ICONS, 300, 570, 180, 24);
    Add(c, L"STATIC", L"隐藏 / 显示任务栏：", 0, 0, 46, 604, 244, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_TASKBAR, 300, 600, 180, 24);
    Add(c, L"STATIC",
        L"在热键框内直接按组合键录制，清空即取消绑定（至少含 Ctrl 或 Alt 之一，Shift 可附加）。应急恢复："
        L"Ctrl+Alt+Shift+D（固定）。",
        0, IDC_HINT_HK, 46, 632, 466, 32);

    // ---- 系统与诊断 ----
    Add(c, L"BUTTON", L"系统与诊断", BS_GROUPBOX, 0, 16, 680, 508, 88, true);
    Add(c, L"BUTTON", L"开机自动启动（当前用户）", BS_AUTOCHECKBOX | WS_TABSTOP, IDC_CHK_AUTOSTART, 46, 698, 220, 22);
    Add(c, L"BUTTON", L"打开日志目录", BS_PUSHBUTTON | WS_TABSTOP, IDC_BTN_OPEN_LOG, 280, 694, 110, 28);
    Add(c, L"BUTTON", L"关于", BS_PUSHBUTTON | WS_TABSTOP, IDC_BTN_ABOUT, 400, 694, 80, 28);
    Add(c, L"STATIC", L"配置、日志与崩溃转储位于 %APPDATA%\\DeskHider；GitHub Release 附件可核对 SHA256。", 0,
        IDC_HINT_SYSTEM, 46, 732, 466, 18);

    // ---- 按钮 ----
    Add(c, L"BUTTON", L"恢复默认", BS_PUSHBUTTON | WS_TABSTOP, IDC_BTN_DEFAULTS, 16, 776, 96, 30);
    Add(c, L"BUTTON", L"检查更新", BS_PUSHBUTTON | WS_TABSTOP, IDC_BTN_CHECK_UPDATES, 124, 776, 96, 30);
    Add(c, L"BUTTON", L"确定", BS_DEFPUSHBUTTON | WS_TABSTOP, IDOK, 352, 776, 80, 30);
    Add(c, L"BUTTON", L"取消", BS_PUSHBUTTON | WS_TABSTOP, IDCANCEL, 444, 776, 80, 30);
}

HotkeySpec ReadHotkeyControl(HWND hHot) {
    HotkeySpec hk;
    const WORD w = static_cast<WORD>(SendMessageW(hHot, HKM_GETHOTKEY, 0, 0));
    const BYTE vk = LOBYTE(w);
    const BYTE flags = HIBYTE(w);
    if (vk == 0) return hk;
    hk.vk = vk;
    if (flags & HOTKEYF_CONTROL) hk.mods |= MOD_CONTROL;
    if (flags & HOTKEYF_ALT) hk.mods |= MOD_ALT;
    if (flags & HOTKEYF_SHIFT) hk.mods |= MOD_SHIFT;
    return hk;
}

void WriteHotkeyControl(HWND parent, int id, const HotkeySpec& hk) {
    BYTE flags = 0;
    if (hk.mods & MOD_CONTROL) flags |= HOTKEYF_CONTROL;
    if (hk.mods & MOD_ALT) flags |= HOTKEYF_ALT;
    if (hk.mods & MOD_SHIFT) flags |= HOTKEYF_SHIFT;
    const WORD w = MAKEWORD(static_cast<BYTE>(hk.vk), flags);
    SendDlgItemMessageW(parent, id, HKM_SETHOTKEY, w, 0);
}

// 与 ParseHotkey 的校验规则保持一致：至少含 Ctrl 或 Alt，Shift 只能作为附加修饰键
bool ValidHotkey(const HotkeySpec& hk) {
    if (hk.Empty()) return true;
    return (hk.mods & (MOD_CONTROL | MOD_ALT)) != 0;
}

void LoadValues(const Ctx& c, const AppConfig& cfg) {
    const HWND h = c.hwnd;
    CheckDlgButton(h, IDC_CHK_ENABLE, cfg.core.enabled ? BST_CHECKED : BST_UNCHECKED);
    const uint64_t totalSec = cfg.core.idleMs / 1000ULL;
    SetDlgItemInt(h, IDC_EDIT_IDLE_MIN, static_cast<UINT>(totalSec / 60ULL), FALSE);
    SetDlgItemInt(h, IDC_EDIT_IDLE_SEC, static_cast<UINT>(totalSec % 60ULL), FALSE);
    CheckDlgButton(h, IDC_CHK_ICONS, cfg.core.hideIconsOnIdle ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(h, IDC_CHK_TASKBAR, cfg.core.hideTaskbarOnIdle ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(h, IDC_CHK_SKIPFS, cfg.core.skipFullscreen ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(h, IDC_CHK_SKIPCOVER, cfg.core.skipWhenScreenCovered ? BST_CHECKED : BST_UNCHECKED);
    CheckDlgButton(h, IDC_CHK_HIDECURSOR, cfg.core.hideCursor ? BST_CHECKED : BST_UNCHECKED);
    SendDlgItemMessageW(h, IDC_CMB_IDLEINPUT, CB_SETCURSEL,
                        cfg.idleInput == IdleInputMode::Buttons ? 1 : 0, 0);
    SendDlgItemMessageW(h, IDC_CMB_MODE, CB_SETCURSEL, cfg.taskbarMode == TaskbarMode::AutoHide ? 1 : 0, 0);
    WriteHotkeyControl(h, IDC_HK_TRIGGER, cfg.hkTrigger);
    SendDlgItemMessageW(h, IDC_CMB_MOUSE, CB_SETCURSEL, static_cast<WPARAM>(cfg.mouseTrigger), 0);
    SendDlgItemMessageW(h, IDC_CMB_TARGET, CB_SETCURSEL, static_cast<WPARAM>(cfg.toggleTarget), 0);
    SendDlgItemMessageW(h, IDC_CMB_MOUSE_DOUBLE, CB_SETCURSEL, static_cast<WPARAM>(cfg.mouseDoubleTrigger), 0);
    int doubleTargetSel = 0;
    if (cfg.doubleClickTarget == ToggleTarget::Taskbar) doubleTargetSel = 1;
    else if (cfg.doubleClickTarget == ToggleTarget::Both) doubleTargetSel = 2;
    SendDlgItemMessageW(h, IDC_CMB_TARGET_DOUBLE, CB_SETCURSEL, static_cast<WPARAM>(doubleTargetSel), 0);
    for (int i = 0; i < 4; ++i) {
        SendDlgItemMessageW(h, IDC_CMB_ORDER1 + i, CB_SETCURSEL,
                            static_cast<WPARAM>(cfg.core.cycleOrder[static_cast<size_t>(i)]), 0);
    }
    WriteHotkeyControl(h, IDC_HK_ALL, cfg.hkToggleAll);
    WriteHotkeyControl(h, IDC_HK_ICONS, cfg.hkToggleIcons);
    WriteHotkeyControl(h, IDC_HK_TASKBAR, cfg.hkToggleTaskbar);
    const bool autoStart = c.callbacks && c.callbacks->isAutoStartEnabled && c.callbacks->isAutoStartEnabled();
    CheckDlgButton(h, IDC_CHK_AUTOSTART, autoStart ? BST_CHECKED : BST_UNCHECKED);
}

// 未启用对应功能时，把依赖它的控件置灰，避免误以为设置生效
void UpdateEnabled(const Ctx& c) {
    const HWND h = c.hwnd;
    const BOOL autoOn = IsDlgButtonChecked(h, IDC_CHK_ENABLE) == BST_CHECKED;
    for (const int id : {IDC_EDIT_IDLE_MIN, IDC_EDIT_IDLE_SEC, IDC_CHK_ICONS, IDC_CHK_TASKBAR, IDC_CMB_MODE,
                         IDC_CHK_SKIPFS, IDC_CHK_SKIPCOVER, IDC_CMB_IDLEINPUT}) {
        EnableWindow(GetDlgItem(h, id), autoOn);
    }
    EnableWindow(c.lblIdle, autoOn);
    EnableWindow(c.lblUnit, autoOn);
    EnableWindow(c.lblSecUnit, autoOn);
    EnableWindow(c.lblHideOnIdle, autoOn);
    EnableWindow(c.lblMode, autoOn);
    EnableWindow(c.lblIdleInput, autoOn);

    // 键盘快捷键与鼠标按键都未设置时，目标与循环顺序置灰
    const BOOL keyOn = !ReadHotkeyControl(GetDlgItem(h, IDC_HK_TRIGGER)).Empty();
    const LRESULT mouseSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE, CB_GETCURSEL, 0, 0);
    const BOOL triggerOn = keyOn || mouseSel > 0;
    EnableWindow(GetDlgItem(h, IDC_CMB_TARGET), triggerOn);
    EnableWindow(c.lblTarget, triggerOn);

    // 循环顺序仅在“已设置触发键且目标为循环隐藏”时可编辑
    const LRESULT targetSel = SendDlgItemMessageW(h, IDC_CMB_TARGET, CB_GETCURSEL, 0, 0);
    const BOOL cycleOn = triggerOn && targetSel == static_cast<LRESULT>(ToggleTarget::Cycle);
    for (int i = 0; i < 4; ++i) EnableWindow(GetDlgItem(h, IDC_CMB_ORDER1 + i), cycleOn);
    EnableWindow(c.lblOrder, cycleOn);
    EnableWindow(c.arrow1, cycleOn);
    EnableWindow(c.arrow2, cycleOn);
    EnableWindow(c.arrow3, cycleOn);

    const LRESULT doubleSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE_DOUBLE, CB_GETCURSEL, 0, 0);
    const BOOL doubleOn = doubleSel > 0;
    EnableWindow(GetDlgItem(h, IDC_CMB_TARGET_DOUBLE), doubleOn);
    EnableWindow(c.lblDoubleTarget, doubleOn);
}

bool ReadAndValidate(Ctx& c) {
    const HWND h = c.hwnd;
    // 读取数字输入框；留空按 0 处理
    auto readNum = [h](int id, UINT& out) -> bool {
        wchar_t buf[16] = {};
        const UINT len = GetDlgItemTextW(h, id, buf, static_cast<int>(sizeof(buf) / sizeof(buf[0])));
        if (len == 0) {
            out = 0;
            return true;
        }
        BOOL ok = FALSE;
        const UINT v = GetDlgItemInt(h, id, &ok, FALSE);
        if (!ok) return false;
        out = v;
        return true;
    };
    UINT idleMin = 0;
    UINT idleSec = 0;
    if (!readNum(IDC_EDIT_IDLE_MIN, idleMin) || !readNum(IDC_EDIT_IDLE_SEC, idleSec) || idleMin > 1440 ||
        idleSec > 59 || idleMin * 60 + idleSec < 1) {
        MessageBoxW(h, L"“无操作时间”请填写 0–1440 分、0–59 秒，且总时长至少 1 秒。", L"DeskHider",
                    MB_ICONWARNING | MB_OK);
        SetFocus(GetDlgItem(h, IDC_EDIT_IDLE_MIN));
        return false;
    }

    const HotkeySpec hkTrigger = ReadHotkeyControl(GetDlgItem(h, IDC_HK_TRIGGER));
    const HotkeySpec hkAll = ReadHotkeyControl(GetDlgItem(h, IDC_HK_ALL));
    const HotkeySpec hkIcons = ReadHotkeyControl(GetDlgItem(h, IDC_HK_ICONS));
    const HotkeySpec hkTaskbar = ReadHotkeyControl(GetDlgItem(h, IDC_HK_TASKBAR));
    if (!ValidHotkey(hkTrigger) || !ValidHotkey(hkAll) || !ValidHotkey(hkIcons) || !ValidHotkey(hkTaskbar)) {
        MessageBoxW(h, L"快捷键至少需要包含 Ctrl 或 Alt 之一（Shift 可同时使用），避免占用普通按键。", L"DeskHider",
                    MB_ICONWARNING | MB_OK);
        return false;
    }
    const HotkeySpec emergency = EmergencyHotkey();
    const HotkeySpec hotkeys[4] = {hkTrigger, hkAll, hkIcons, hkTaskbar};
    for (int i = 0; i < 4; ++i) {
        if (!hotkeys[i].Empty() && hotkeys[i] == emergency) {
            MessageBoxW(h, L"该快捷键与应急恢复键 Ctrl+Alt+Shift+D 冲突，请更换。", L"DeskHider",
                        MB_ICONWARNING | MB_OK);
            return false;
        }
        for (int j = i + 1; j < 4; ++j) {
            if (!hotkeys[i].Empty() && hotkeys[i] == hotkeys[j]) {
                MessageBoxW(h, L"多个功能设置了相同的快捷键，请修改后再保存。", L"DeskHider",
                            MB_ICONWARNING | MB_OK);
                return false;
            }
        }
    }

    AppConfig cfg = *c.in;
    cfg.core.enabled = IsDlgButtonChecked(h, IDC_CHK_ENABLE) == BST_CHECKED;
    cfg.core.idleMs = static_cast<uint64_t>(idleMin * 60 + idleSec) * 1000ULL;
    cfg.core.hideIconsOnIdle = IsDlgButtonChecked(h, IDC_CHK_ICONS) == BST_CHECKED;
    cfg.core.hideTaskbarOnIdle = IsDlgButtonChecked(h, IDC_CHK_TASKBAR) == BST_CHECKED;
    cfg.core.skipFullscreen = IsDlgButtonChecked(h, IDC_CHK_SKIPFS) == BST_CHECKED;
    cfg.core.skipWhenScreenCovered = IsDlgButtonChecked(h, IDC_CHK_SKIPCOVER) == BST_CHECKED;
    cfg.core.hideCursor = IsDlgButtonChecked(h, IDC_CHK_HIDECURSOR) == BST_CHECKED;
    const LRESULT idleInputSel = SendDlgItemMessageW(h, IDC_CMB_IDLEINPUT, CB_GETCURSEL, 0, 0);
    cfg.idleInput = (idleInputSel == 1) ? IdleInputMode::Buttons : IdleInputMode::Any;
    const LRESULT modeSel = SendDlgItemMessageW(h, IDC_CMB_MODE, CB_GETCURSEL, 0, 0);
    cfg.taskbarMode = (modeSel == 1) ? TaskbarMode::AutoHide : TaskbarMode::Full;
    cfg.hkTrigger = hkTrigger;
    const LRESULT mouseSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE, CB_GETCURSEL, 0, 0);
    if (mouseSel == 1) cfg.mouseTrigger = MouseTrigger::Middle;
    else if (mouseSel == 2) cfg.mouseTrigger = MouseTrigger::Back;
    else if (mouseSel == 3) cfg.mouseTrigger = MouseTrigger::Forward;
    else cfg.mouseTrigger = MouseTrigger::None;
    const LRESULT doubleMouseSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE_DOUBLE, CB_GETCURSEL, 0, 0);
    if (doubleMouseSel == 1) cfg.mouseDoubleTrigger = MouseTrigger::Middle;
    else if (doubleMouseSel == 2) cfg.mouseDoubleTrigger = MouseTrigger::Back;
    else if (doubleMouseSel == 3) cfg.mouseDoubleTrigger = MouseTrigger::Forward;
    else cfg.mouseDoubleTrigger = MouseTrigger::None;
    const LRESULT doubleTargetSel = SendDlgItemMessageW(h, IDC_CMB_TARGET_DOUBLE, CB_GETCURSEL, 0, 0);
    if (doubleTargetSel == 1) cfg.doubleClickTarget = ToggleTarget::Taskbar;
    else if (doubleTargetSel == 2) cfg.doubleClickTarget = ToggleTarget::Both;
    else cfg.doubleClickTarget = ToggleTarget::Icons;
    const LRESULT targetSel = SendDlgItemMessageW(h, IDC_CMB_TARGET, CB_GETCURSEL, 0, 0);
    if (targetSel == 1) cfg.toggleTarget = ToggleTarget::Icons;
    else if (targetSel == 2) cfg.toggleTarget = ToggleTarget::Taskbar;
    else if (targetSel == 3) cfg.toggleTarget = ToggleTarget::Cycle;
    else cfg.toggleTarget = ToggleTarget::Both;

    // 循环顺序：第 1→4 步，必须是四个步骤的完整排列
    bool seenStep[4] = {false, false, false, false};
    std::array<CycleStep, 4> order{};
    for (int i = 0; i < 4; ++i) {
        const LRESULT sel = SendDlgItemMessageW(h, IDC_CMB_ORDER1 + i, CB_GETCURSEL, 0, 0);
        const int stepIdx = (sel >= 0 && sel <= 3) ? static_cast<int>(sel) : 0;
        if (seenStep[stepIdx]) {
            MessageBoxW(h, L"循环顺序中的四个步骤须各出现一次，不能重复，请调整后再确定。", L"DeskHider",
                        MB_ICONWARNING | MB_OK);
            SetFocus(GetDlgItem(h, IDC_CMB_ORDER1 + i));
            return false;
        }
        seenStep[stepIdx] = true;
        order[static_cast<size_t>(i)] = static_cast<CycleStep>(stepIdx);
    }
    cfg.core.cycleOrder = order;

    cfg.hkToggleAll = hkAll;
    cfg.hkToggleIcons = hkIcons;
    cfg.hkToggleTaskbar = hkTaskbar;

    *c.out = cfg;
    return true;
}

LRESULT CALLBACK DlgProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    Ctx* ctx = reinterpret_cast<Ctx*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        ctx = static_cast<Ctx*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(ctx));
        if (ctx) ctx->hwnd = hwnd;
        return DefWindowProcW(hwnd, msg, wp, lp);
    }
    if (ctx) {
        switch (msg) {
            case WM_COMMAND: {
                const int id = LOWORD(wp);
                const int code = HIWORD(wp);
                if (id == IDOK && code == BN_CLICKED) {
                    if (ReadAndValidate(*ctx)) {
                        if (ctx->callbacks && ctx->callbacks->setAutoStart) {
                            const bool want = IsDlgButtonChecked(hwnd, IDC_CHK_AUTOSTART) == BST_CHECKED;
                            if (!ctx->callbacks->setAutoStart(want)) {
                                MessageBoxW(hwnd, L"设置开机自动启动失败，请检查当前用户权限或安全软件拦截。", L"DeskHider",
                                            MB_ICONWARNING | MB_OK);
                                return 0;
                            }
                        }
                        ctx->ok = true;
                        DestroyWindow(hwnd);
                    }
                    return 0;
                }
                if (id == IDCANCEL) {
                    DestroyWindow(hwnd);
                    return 0;
                }
                if (id == IDC_BTN_DEFAULTS && code == BN_CLICKED) {
                    LoadValues(*ctx, DefaultConfig());
                    UpdateEnabled(*ctx);
                    return 0;
                }
                if (id == IDC_BTN_CHECK_UPDATES && code == BN_CLICKED) {
                    if (ctx->callbacks && ctx->callbacks->checkForUpdates &&
                        ctx->callbacks->checkForUpdates(hwnd)) {
                        SetDlgItemTextW(hwnd, IDC_BTN_CHECK_UPDATES, L"正在检查更新...");
                        EnableWindow(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), FALSE);
                    }
                    return 0;
                }
                if (id == IDC_BTN_OPEN_LOG && code == BN_CLICKED) {
                    if (ctx->callbacks && ctx->callbacks->openLogFolder) ctx->callbacks->openLogFolder();
                    return 0;
                }
                if (id == IDC_BTN_ABOUT && code == BN_CLICKED) {
                    if (ctx->callbacks && ctx->callbacks->showAbout) ctx->callbacks->showAbout(hwnd);
                    return 0;
                }
                if (id == IDC_CHK_ENABLE && code == BN_CLICKED) {
                    UpdateEnabled(*ctx);
                    return 0;
                }
                if ((id == IDC_CMB_TARGET || id == IDC_CMB_MOUSE || id == IDC_CMB_MOUSE_DOUBLE) &&
                    code == CBN_SELCHANGE) {
                    UpdateEnabled(*ctx);
                    return 0;
                }
                if (id == IDC_HK_TRIGGER && (code == EN_CHANGE || code == EN_KILLFOCUS)) {
                    UpdateEnabled(*ctx);
                    return 0;
                }
                break;
            }
            case WM_CTLCOLORSTATIC: {
                const HDC hdc = reinterpret_cast<HDC>(wp);
                const HWND ctl = reinterpret_cast<HWND>(lp);
                const int id = GetDlgCtrlID(ctl);
                if (IsHintId(id)) {
                    SetTextColor(hdc, kHintColor);
                    SetBkMode(hdc, TRANSPARENT);
                    return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_BTNFACE));
                }
                break;
            }
            case kSettingsMsgUpdateDone:
                SetDlgItemTextW(hwnd, IDC_BTN_CHECK_UPDATES, L"检查更新");
                EnableWindow(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), TRUE);
                return 0;
            case WM_CLOSE:
                DestroyWindow(hwnd);
                return 0;
            default:
                break;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

UINT DpiForMonitor(HMONITOR mon) {
    UINT dpiX = 96;
    UINT dpiY = 96;
    if (SUCCEEDED(GetDpiForMonitor(mon, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX != 0) return dpiX;
    return 96;
}

}  // namespace

bool ShowSettingsDialog(HINSTANCE hInst, HWND owner, const AppConfig& current, AppConfig& result,
                        const SettingsDialogCallbacks& callbacks) {
    // Common Controls 只用于设置窗口，延迟到打开设置时再初始化/加载 comctl32
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_HOTKEY_CLASS};
    InitCommonControlsEx(&icc);

    Ctx ctx;
    ctx.hInst = hInst;
    ctx.in = &current;
    ctx.out = &result;
    ctx.callbacks = &callbacks;

    WNDCLASSEXW wc{sizeof(wc)};
    wc.lpfnWndProc = DlgProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hIconSm = static_cast<HICON>(LoadImageW(hInst, MAKEINTRESOURCEW(101), IMAGE_ICON,
                                               GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON),
                                               LR_DEFAULTCOLOR));
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kDlgClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) return false;

    // 居中到鼠标所在的显示器工作区；空间不足时按有效 DPI 等比缩小，避免窗口 / 按钮超出屏幕
    POINT pt{};
    GetCursorPos(&pt);
    const HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    const UINT monitorDpi = DpiForMonitor(mon);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
    // 显式加入任务栏：窗口 owner 是隐藏的主消息窗口，默认不会生成任务栏按钮
    const DWORD exStyle = WS_EX_DLGMODALFRAME | WS_EX_APPWINDOW;
    RECT work{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    MONITORINFO mi{sizeof(mi)};
    if (GetMonitorInfoW(mon, &mi)) work = mi.rcWork;

    // 标题栏和边框按显示器原生 DPI 绘制，先取得它们占用的外框尺寸
    RECT frame{0, 0, 0, 0};
    AdjustWindowRectExForDpi(&frame, style, FALSE, exStyle, monitorDpi);
    const int frameW = frame.right - frame.left;
    const int frameH = frame.bottom - frame.top;
    const int workW = work.right - work.left;
    const int workH = work.bottom - work.top;
    ctx.dpi = settings_layout::FitDpi(monitorDpi, workW, workH, frameW, frameH, kClientW, kClientH);

    RECT rc{0, 0, S(ctx, kClientW), S(ctx, kClientH)};
    AdjustWindowRectExForDpi(&rc, style, FALSE, exStyle, monitorDpi);
    const int wndW = rc.right - rc.left;
    const int wndH = rc.bottom - rc.top;
    int x = 0;
    int y = 0;
    settings_layout::CenterInWorkArea(work, wndW, wndH, x, y);

    const std::wstring title = std::wstring(L"DeskHider v") + deskhider::kVersion + L" 设置";
    HWND hwnd = CreateWindowExW(exStyle, kDlgClass, title.c_str(), style, x, y, wndW, wndH, owner, nullptr,
                                hInst, &ctx);
    if (!hwnd) return false;
    if (callbacks.onDialogCreated) callbacks.onDialogCreated(hwnd);

    const HFONT stockFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    ctx.font = CreateUiFont(ctx.dpi, false);
    ctx.boldFont = CreateUiFont(ctx.dpi, true);
    if (!ctx.font) ctx.font = stockFont;
    if (!ctx.boldFont) ctx.boldFont = ctx.font;

    BuildControls(ctx);
    LoadValues(ctx, current);
    UpdateEnabled(ctx);
    if (callbacks.isUpdateChecking && callbacks.isUpdateChecking()) {
        SetDlgItemTextW(hwnd, IDC_BTN_CHECK_UPDATES, L"正在检查更新...");
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), FALSE);
    }

    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    SetFocus(GetDlgItem(hwnd, IDC_CHK_ENABLE));

    bool quit = false;
    WPARAM quitCode = 0;
    while (IsWindow(hwnd)) {
        MSG msg;
        const BOOL r = GetMessageW(&msg, nullptr, 0, 0);
        if (r <= 0) {
            quit = (r == 0);
            quitCode = msg.wParam;
            break;
        }
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (ctx.font && ctx.font != stockFont) DeleteObject(ctx.font);
    if (ctx.boldFont && ctx.boldFont != stockFont && ctx.boldFont != ctx.font) DeleteObject(ctx.boldFont);
    if (quit) PostQuitMessage(static_cast<int>(quitCode));
    return ctx.ok;
}
