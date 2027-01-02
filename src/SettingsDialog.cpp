#include "SettingsDialog.h"

#include <commctrl.h>
#include <shellscalingapi.h>
#include <uxtheme.h>

#include <algorithm>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include <gdiplus.h>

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
    IDC_CHK_RECOVERY_TASK,
    IDC_EDIT_DBLCLICK_MS,
};

// 96 DPI 下的逻辑尺寸；实际创建时按目标显示器 DPI 等比缩放
constexpr int kClientW = 640;
constexpr int kClientH = 656;

// 现代化浅色主题配色
constexpr COLORREF kColorPage = RGB(243, 244, 246);
constexpr COLORREF kColorCard = RGB(255, 255, 255);
constexpr COLORREF kColorBorder = RGB(229, 231, 235);
constexpr COLORREF kColorText = RGB(31, 41, 55);
constexpr COLORREF kColorMuted = RGB(107, 114, 128);
constexpr COLORREF kColorDisabled = RGB(156, 163, 175);
constexpr COLORREF kColorAccent = RGB(37, 99, 235);
constexpr COLORREF kColorAccentHover = RGB(29, 78, 216);
constexpr COLORREF kColorNeutral = RGB(209, 213, 219);
constexpr COLORREF kColorControlBg = RGB(249, 250, 251);
constexpr COLORREF kColorTrackOff = RGB(199, 203, 209);
constexpr COLORREF kColorDanger = RGB(185, 28, 28);
constexpr wchar_t kHintTriggerDefault[] =
    L"快捷键与鼠标按键可同时生效（至少 Ctrl 或 Alt）；循环四步须各出现一次。";

bool g_gdiplusActive = false;

struct CardSpec {
    int x, y, w, h;
    const wchar_t* title;
};

constexpr CardSpec kCards[] = {
    {20, 12, 600, 198, L"空闲自动隐藏"},
    {20, 218, 600, 182, L"快捷切换"},
    {20, 408, 600, 112, L"全局快捷键"},
    {20, 528, 600, 80, L"系统与诊断"},
};

struct ButtonHover {
    HWND hwnd = nullptr;
    int id = 0;
    bool hover = false;
};

struct Ctx;

enum class InputKind { Edit, Hotkey, Combo };

struct InputState {
    Ctx* ctx = nullptr;
    HWND hwnd = nullptr;
    int id = 0;
    InputKind kind = InputKind::Edit;
    bool hover = false;
    // 热键框自身窗口向内收缩，原生文本由此获得左右留白；圆角外框按收缩量向外还原
    int padX = 0;
    int padY = 0;
};

struct Ctx {
    HINSTANCE hInst = nullptr;
    const AppConfig* in = nullptr;
    AppConfig* out = nullptr;
    const SettingsDialogCallbacks* callbacks = nullptr;
    bool ok = false;
    bool hotkeyError = false;
    HWND hwnd = nullptr;
    HWND tooltip = nullptr;
    HFONT font = nullptr;
    HFONT boldFont = nullptr;
    HBRUSH pageBrush = nullptr;
    HBRUSH cardBrush = nullptr;
    HBRUSH controlBrush = nullptr;
    UINT dpi = 96;
    std::vector<std::unique_ptr<ButtonHover>> hoverStates;
    std::vector<std::unique_ptr<InputState>> inputStates;
    // 自绘开关 / 复选框自己维护选中状态，不依赖 BS_OWNERDRAW 不可靠的 BM_GETCHECK
    std::unordered_map<int, bool> checked;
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
    HWND lblDoubleMs = nullptr;
    HWND lblOrder = nullptr;
    HWND arrow1 = nullptr;
    HWND arrow2 = nullptr;
    HWND arrow3 = nullptr;
};

int S(const Ctx& c, int v) { return MulDiv(v, static_cast<int>(c.dpi), 96); }

bool IsChecked(const Ctx& c, int id) {
    const auto it = c.checked.find(id);
    return it != c.checked.end() && it->second;
}

void SetChecked(Ctx& c, int id, bool on) { c.checked[id] = on; }

bool IsCheckId(int id) {
    return id == IDC_CHK_ENABLE || id == IDC_CHK_ICONS || id == IDC_CHK_TASKBAR || id == IDC_CHK_SKIPFS ||
           id == IDC_CHK_SKIPCOVER || id == IDC_CHK_HIDECURSOR || id == IDC_CHK_AUTOSTART ||
           id == IDC_CHK_RECOVERY_TASK;
}

bool IsPushButtonId(int id) {
    return id == IDC_BTN_DEFAULTS || id == IDC_BTN_CHECK_UPDATES || id == IDC_BTN_OPEN_LOG || id == IDC_BTN_ABOUT ||
           id == IDOK || id == IDCANCEL;
}

bool IsHintId(int id) {
    return id == IDC_HINT_MODE || id == IDC_HINT_IDLE || id == IDC_HINT_TRIGGER || id == IDC_HINT_HK ||
           id == IDC_HINT_ORDER || id == IDC_HINT_SYSTEM;
}

LRESULT CALLBACK HoverSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    auto* state = reinterpret_cast<ButtonHover*>(ref);
    if (msg == WM_MOUSEMOVE) {
        if (state && !state->hover) {
            state->hover = true;
            TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
            TrackMouseEvent(&tme);
            InvalidateRect(hwnd, nullptr, TRUE);
        }
    } else if (msg == WM_MOUSELEAVE) {
        if (state && state->hover) {
            state->hover = false;
            InvalidateRect(hwnd, nullptr, TRUE);
        }
    } else if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, HoverSubclassProc, 1);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR id, DWORD_PTR ref);
void ApplyInputRegion(const Ctx& c, HWND ctl);
bool IsFrameInputId(int id);

bool IsFrameInputId(int id) {
    return id == IDC_EDIT_IDLE_MIN || id == IDC_EDIT_IDLE_SEC || id == IDC_EDIT_DBLCLICK_MS || id == IDC_HK_TRIGGER ||
           id == IDC_HK_ALL || id == IDC_HK_ICONS || id == IDC_HK_TASKBAR;
}

// 普通按钮、复选框与开关用 BS_OWNERDRAW 自绘；输入类控件保留原生编辑/下拉行为，外框另行绘制
HWND Add(Ctx& c, const wchar_t* cls, const wchar_t* text, DWORD style, int id, int x, int y, int w, int h,
         bool bold = false) {
    const bool isEdit = wcscmp(cls, L"EDIT") == 0;
    const bool isHotkey = wcscmp(cls, L"msctls_hotkey32") == 0;
    const bool isCombo = wcscmp(cls, L"COMBOBOX") == 0;
    // 编辑框与热键框的圆角外框由父窗口绘制，创建前就不带系统方角边框，避免残留边框盖住圆角
    if (isEdit || isHotkey) style &= ~static_cast<DWORD>(WS_BORDER);
    const int padX = isHotkey ? S(c, 9) : (isEdit ? S(c, 7) : 0);
    const int padY = (isHotkey || isEdit) ? S(c, 3) : 0;
    HWND ctl = CreateWindowExW(0, cls, text, WS_CHILD | WS_VISIBLE | style, S(c, x) + padX, S(c, y) + padY,
                               S(c, w) - padX * 2, S(c, h) - padY * 2, c.hwnd,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), c.hInst, nullptr);
    if (!ctl) return nullptr;
    SendMessageW(ctl, WM_SETFONT, reinterpret_cast<WPARAM>(bold ? c.boldFont : c.font), TRUE);

    InputKind kind = InputKind::Edit;
    const bool isInput = isEdit || isHotkey || isCombo;
    if (isEdit) {
        kind = InputKind::Edit;
    } else if (isHotkey) {
        kind = InputKind::Hotkey;
    } else if (isCombo) {
        kind = InputKind::Combo;
    }

    if (isInput) {
        // 去掉系统主题绘制的外框，统一由父窗口绘制圆角边框；内容排版仍用原生控件处理
        SetWindowTheme(ctl, L"", L"");
        if (!isCombo) {
            const int margin = S(c, 2);
            SendMessageW(ctl, EM_SETMARGINS, EC_LEFTMARGIN | EC_RIGHTMARGIN, MAKELPARAM(margin, margin));
            // 热键框即使没有 WS_BORDER 也会在客户区画一圈原生边框，用圆角区域裁掉
            if (isHotkey) ApplyInputRegion(c, ctl);
        }
        auto state = std::make_unique<InputState>();
        state->ctx = &c;
        state->hwnd = ctl;
        state->id = id;
        state->kind = kind;
        state->padX = padX;
        state->padY = padY;
        SetWindowSubclass(ctl, InputSubclassProc, 2, reinterpret_cast<DWORD_PTR>(state.get()));
        c.inputStates.push_back(std::move(state));
    }

    if (IsPushButtonId(id)) {
        auto state = std::make_unique<ButtonHover>();
        state->hwnd = ctl;
        state->id = id;
        SetWindowSubclass(ctl, HoverSubclassProc, 1, reinterpret_cast<DWORD_PTR>(state.get()));
        c.hoverStates.push_back(std::move(state));
    }
    return ctl;
}

// 控件窗口本身裁成圆角，保留父窗口绘制的 1px 外框可见
void ApplyInputRegion(const Ctx& c, HWND ctl) {
    RECT r{};
    if (!GetWindowRect(ctl, &r)) return;
    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    const int inset = (std::max)(2, S(c, 1));
    if (w <= inset * 2 + 2 || h <= inset * 2 + 2) return;
    const int radius = (std::max)(1, S(c, 5) - inset);
    HRGN rgn = CreateRoundRectRgn(inset, inset, w - inset, h - inset, radius * 2, radius * 2);
    if (rgn && !SetWindowRgn(ctl, rgn, TRUE)) DeleteObject(rgn);
}

// 下拉框关闭态高度由系统主题决定，按实际高度重新定位，保证与左侧标签垂直居中对齐
void AlignCombo(Ctx& c, int id, int centerY) {
    HWND ctl = GetDlgItem(c.hwnd, id);
    if (!ctl) return;
    RECT r{};
    if (!GetWindowRect(ctl, &r)) return;
    POINT origin{0, 0};
    ClientToScreen(c.hwnd, &origin);
    const int x = r.left - origin.x;
    const int w = r.right - r.left;
    const int h = r.bottom - r.top;
    MoveWindow(ctl, x, S(c, centerY) - h / 2, w, h, TRUE);
}

// 让编辑框外框与同排下拉框上下边缘完全一致，避免不同 DPI 下高度观感不协调
void AlignEditToCombo(const Ctx& c, int editId, int comboId) {
    HWND edit = GetDlgItem(c.hwnd, editId);
    HWND combo = GetDlgItem(c.hwnd, comboId);
    if (!edit || !combo) return;
    RECT re{}, rc{};
    if (!GetWindowRect(edit, &re) || !GetWindowRect(combo, &rc)) return;
    POINT origin{0, 0};
    ClientToScreen(c.hwnd, &origin);
    const int padY = S(c, 3);
    const int x = re.left - origin.x;
    const int w = re.right - re.left;
    const int top = rc.top - origin.y;
    const int h = rc.bottom - rc.top;
    if (h <= padY * 2 + 2) return;
    MoveWindow(edit, x, top + padY, w, h - padY * 2, TRUE);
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

void AddCheck(Ctx& c, int id, const wchar_t* text, int x, int y, int w, int h) {
    Add(c, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id, x, y, w, h);
}

void AddPush(Ctx& c, int id, const wchar_t* text, int x, int y, int w, int h) {
    Add(c, L"BUTTON", text, BS_OWNERDRAW | WS_TABSTOP, id, x, y, w, h);
}

void BuildControls(Ctx& c) {
    // ---- 空闲自动隐藏 ----
    AddCheck(c, IDC_CHK_ENABLE, L"启用空闲自动隐藏（无操作超过设定时间后自动隐藏）", 40, 48, 560, 26);
    c.lblIdle = Add(c, L"STATIC", L"无操作时间：", 0, 0, 40, 88, 80, 18);
    Add(c, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_CENTER, IDC_EDIT_IDLE_MIN, 136, 84, 56, 26);
    c.lblUnit = Add(c, L"STATIC", L"分", 0, 0, 198, 88, 18, 18);
    Add(c, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_CENTER, IDC_EDIT_IDLE_SEC, 224, 84, 56, 26);
    c.lblSecUnit = Add(c, L"STATIC", L"秒", 0, 0, 286, 88, 18, 18);
    c.lblIdleInput = Add(c, L"STATIC", L"空闲输入：", 0, 0, 330, 88, 62, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_IDLEINPUT, 400, 82, 200, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_IDLEINPUT, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"鼠标移动、按键、滚轮与键盘"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_IDLEINPUT, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"仅鼠标按键、滚轮与键盘按下"));
    c.lblHideOnIdle = Add(c, L"STATIC", L"空闲时隐藏：", 0, 0, 40, 124, 80, 18);
    AddCheck(c, IDC_CHK_ICONS, L"桌面图标", 132, 121, 78, 24);
    AddCheck(c, IDC_CHK_TASKBAR, L"任务栏", 216, 121, 74, 24);
    AddCheck(c, IDC_CHK_HIDECURSOR, L"隐藏桌面时同时隐藏鼠标光标", 330, 121, 250, 24);
    c.lblMode = Add(c, L"STATIC", L"任务栏隐藏方式：", 0, 0, 40, 156, 108, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MODE, 156, 150, 200, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MODE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"彻底隐藏（完全露出壁纸）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MODE, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"系统自动隐藏（鼠标滑到屏幕边缘唤出）"));
    AddCheck(c, IDC_CHK_SKIPFS, L"全屏或最大化时暂停", 372, 153, 218, 24);
    AddCheck(c, IDC_CHK_SKIPCOVER, L"分屏铺满时暂停", 40, 181, 190, 24);
    Add(c, L"STATIC", L"彻底隐藏=完全露出壁纸；自动隐藏=鼠标滑到屏幕边缘唤出。", 0, IDC_HINT_MODE, 240, 184,
        360, 18);
    // ---- 快捷切换 ----
    Add(c, L"STATIC", L"触发快捷键：", 0, 0, 40, 263, 80, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_TRIGGER, 132, 258, 160, 28);
    Add(c, L"STATIC", L"鼠标按键：", 0, 0, 310, 263, 64, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MOUSE, 384, 252, 180, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"不使用"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"中键"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X1（后退侧键）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X2（前进侧键）"));
    c.lblTarget = Add(c, L"STATIC", L"按下时切换：", 0, 0, 40, 294, 86, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_TARGET, 138, 284, 462, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"隐藏 / 显示桌面图标和任务栏（默认）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"仅隐藏 / 显示桌面图标"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"仅隐藏 / 显示任务栏"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET, CB_ADDSTRING, 0,
                        reinterpret_cast<LPARAM>(L"循环隐藏：按下方顺序循环切换"));
    c.lblDoubleMouse = Add(c, L"STATIC", L"双击按键：", 0, 0, 40, 324, 68, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_MOUSE_DOUBLE, 112, 314, 144, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"不使用"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"中键"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X1（后退侧键）"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_MOUSE_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"X2（前进侧键）"));
    c.lblDoubleTarget = Add(c, L"STATIC", L"双击时切换：", 0, 0, 264, 324, 80, 18);
    Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, IDC_CMB_TARGET_DOUBLE, 350, 314, 126, 200);
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"桌面图标"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"任务栏"));
    SendDlgItemMessageW(c.hwnd, IDC_CMB_TARGET_DOUBLE, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"图标和任务栏"));
    c.lblDoubleMs = Add(c, L"STATIC", L"间隔：", 0, 0, 486, 324, 42, 18);
    Add(c, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_CENTER, IDC_EDIT_DBLCLICK_MS, 534, 319, 50, 28);
    Add(c, L"STATIC", L"ms", 0, 0, 590, 324, 24, 18);
    c.lblOrder = Add(c, L"STATIC", L"循环顺序：", 0, 0, 40, 352, 64, 18);
    {
        static const wchar_t* const kOrderItems[4] = {L"图标", L"任务栏", L"全部隐藏", L"全部显示"};
        const int orderX[4] = {112, 240, 368, 496};
        for (int i = 0; i < 4; ++i) {
            const int id = IDC_CMB_ORDER1 + i;
            Add(c, L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_VSCROLL | WS_TABSTOP, id, orderX[i], 344, 104, 200);
            for (const wchar_t* item : kOrderItems) {
                SendDlgItemMessageW(c.hwnd, id, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(item));
            }
        }
        c.arrow1 = Add(c, L"STATIC", L"→", 0, 0, 220, 352, 16, 18);
        c.arrow2 = Add(c, L"STATIC", L"→", 0, 0, 348, 352, 16, 18);
        c.arrow3 = Add(c, L"STATIC", L"→", 0, 0, 476, 352, 16, 18);
    }
    Add(c, L"STATIC", kHintTriggerDefault, SS_NOTIFY, IDC_HINT_TRIGGER, 40, 376, 560, 16);

    // ---- 全局快捷键 ----
    Add(c, L"STATIC", L"隐藏 / 恢复全部：", 0, 0, 40, 447, 120, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_ALL, 172, 442, 180, 28);
    Add(c, L"STATIC", L"桌面图标：", 0, 0, 372, 447, 76, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_ICONS, 452, 442, 148, 28);
    Add(c, L"STATIC", L"隐藏 / 显示任务栏：", 0, 0, 40, 479, 120, 18);
    Add(c, L"msctls_hotkey32", L"", WS_BORDER | WS_TABSTOP, IDC_HK_TASKBAR, 172, 474, 180, 28);
    Add(c, L"STATIC", L"应急恢复：Ctrl+Alt+Shift+D（固定）", SS_NOTIFY, IDC_HINT_HK, 372, 479, 228, 18);

    // ---- 系统与诊断 ----
    AddCheck(c, IDC_CHK_AUTOSTART, L"开机自动启动（当前用户）", 40, 573, 220, 24);
    AddPush(c, IDC_BTN_OPEN_LOG, L"打开日志目录", 288, 571, 112, 28);
    AddPush(c, IDC_BTN_ABOUT, L"关于", 408, 571, 72, 28);
    AddPush(c, IDC_BTN_CHECK_UPDATES, L"检查更新", 488, 571, 112, 28);
    Add(c, L"STATIC", L"数据目录：%APPDATA%\\DeskHider", SS_RIGHT | SS_NOTIFY, IDC_HINT_SYSTEM, 280, 541, 320, 18);

    // ---- 底部操作栏 ----
    AddPush(c, IDC_BTN_DEFAULTS, L"恢复默认", 20, 614, 100, 32);
    AddCheck(c, IDC_CHK_RECOVERY_TASK, L"崩溃自动恢复（每分钟计划任务）", 132, 618, 280, 24);
    AddPush(c, IDCANCEL, L"取消", 424, 614, 88, 32);
    AddPush(c, IDOK, L"确定", 524, 614, 96, 32);

    // 下拉框按系统实际高度垂直居中到对应行
    AlignCombo(c, IDC_CMB_IDLEINPUT, 97);
    AlignCombo(c, IDC_CMB_MODE, 165);
    AlignCombo(c, IDC_CMB_MOUSE, 272);
    AlignCombo(c, IDC_CMB_TARGET, 303);
    AlignCombo(c, IDC_CMB_MOUSE_DOUBLE, 333);
    AlignCombo(c, IDC_CMB_TARGET_DOUBLE, 333);
    AlignEditToCombo(c, IDC_EDIT_DBLCLICK_MS, IDC_CMB_MOUSE_DOUBLE);
    for (int i = 0; i < 4; ++i) AlignCombo(c, IDC_CMB_ORDER1 + i, 361);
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

void LoadValues(Ctx& c, const AppConfig& cfg) {
    const HWND h = c.hwnd;
    SetChecked(c, IDC_CHK_ENABLE, cfg.core.enabled);
    const uint64_t totalSec = cfg.core.idleMs / 1000ULL;
    SetDlgItemInt(h, IDC_EDIT_IDLE_MIN, static_cast<UINT>(totalSec / 60ULL), FALSE);
    SetDlgItemInt(h, IDC_EDIT_IDLE_SEC, static_cast<UINT>(totalSec % 60ULL), FALSE);
    SetChecked(c, IDC_CHK_ICONS, cfg.core.hideIconsOnIdle);
    SetChecked(c, IDC_CHK_TASKBAR, cfg.core.hideTaskbarOnIdle);
    SetChecked(c, IDC_CHK_SKIPFS, cfg.core.skipFullscreen);
    SetChecked(c, IDC_CHK_SKIPCOVER, cfg.core.skipWhenScreenCovered);
    SetChecked(c, IDC_CHK_HIDECURSOR, cfg.core.hideCursor);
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
    SetDlgItemInt(h, IDC_EDIT_DBLCLICK_MS, cfg.mouseDoubleClickMs, FALSE);
    for (int i = 0; i < 4; ++i) {
        SendDlgItemMessageW(h, IDC_CMB_ORDER1 + i, CB_SETCURSEL,
                            static_cast<WPARAM>(cfg.core.cycleOrder[static_cast<size_t>(i)]), 0);
    }
    WriteHotkeyControl(h, IDC_HK_ALL, cfg.hkToggleAll);
    WriteHotkeyControl(h, IDC_HK_ICONS, cfg.hkToggleIcons);
    WriteHotkeyControl(h, IDC_HK_TASKBAR, cfg.hkToggleTaskbar);
    const bool autoStart = c.callbacks && c.callbacks->isAutoStartEnabled && c.callbacks->isAutoStartEnabled();
    SetChecked(c, IDC_CHK_AUTOSTART, autoStart);
    SetChecked(c, IDC_CHK_RECOVERY_TASK, cfg.recoveryTask);
}

// 未启用对应功能时，把依赖它的控件置灰，避免误以为设置生效
void UpdateEnabled(const Ctx& c) {
    const HWND h = c.hwnd;
    const BOOL autoOn = IsChecked(c, IDC_CHK_ENABLE);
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

    const LRESULT singleSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE, CB_GETCURSEL, 0, 0);
    const LRESULT doubleSel = SendDlgItemMessageW(h, IDC_CMB_MOUSE_DOUBLE, CB_GETCURSEL, 0, 0);
    const BOOL doubleOn = doubleSel > 0;
    EnableWindow(GetDlgItem(h, IDC_CMB_TARGET_DOUBLE), doubleOn);
    EnableWindow(c.lblDoubleTarget, doubleOn);
    const BOOL sameKeyOn = doubleOn && singleSel == doubleSel;
    EnableWindow(GetDlgItem(h, IDC_EDIT_DBLCLICK_MS), sameKeyOn);
    EnableWindow(c.lblDoubleMs, sameKeyOn);
    RedrawWindow(h, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void ShowHotkeyHint(Ctx& c, const std::wstring& text, bool error) {
    c.hotkeyError = error;
    SetDlgItemTextW(c.hwnd, IDC_HINT_TRIGGER, text.c_str());
    InvalidateRect(GetDlgItem(c.hwnd, IDC_HINT_TRIGGER), nullptr, TRUE);
}

bool IsHotkeyEditId(int id) {
    return id == IDC_HK_TRIGGER || id == IDC_HK_ALL || id == IDC_HK_ICONS || id == IDC_HK_TASKBAR;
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
    UINT doubleClickMs = 0;
    if (!readNum(IDC_EDIT_DBLCLICK_MS, doubleClickMs) || doubleClickMs < kMinMouseDoubleClickMs ||
        doubleClickMs > kMaxMouseDoubleClickMs) {
        MessageBoxW(h, L"“双击判定间隔”请填写 50–500 毫秒。", L"DeskHider", MB_ICONWARNING | MB_OK);
        SetFocus(GetDlgItem(h, IDC_EDIT_DBLCLICK_MS));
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
    cfg.core.enabled = IsChecked(c, IDC_CHK_ENABLE);
    cfg.core.idleMs = static_cast<uint64_t>(idleMin * 60 + idleSec) * 1000ULL;
    cfg.core.hideIconsOnIdle = IsChecked(c, IDC_CHK_ICONS);
    cfg.core.hideTaskbarOnIdle = IsChecked(c, IDC_CHK_TASKBAR);
    cfg.core.skipFullscreen = IsChecked(c, IDC_CHK_SKIPFS);
    cfg.core.skipWhenScreenCovered = IsChecked(c, IDC_CHK_SKIPCOVER);
    cfg.core.hideCursor = IsChecked(c, IDC_CHK_HIDECURSOR);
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
    cfg.mouseDoubleClickMs = doubleClickMs;
    cfg.recoveryTask = IsChecked(c, IDC_CHK_RECOVERY_TASK);

    *c.out = cfg;
    return true;
}

bool IsHovered(const Ctx& c, HWND hwnd) {
    for (const auto& st : c.hoverStates) {
        if (st->hwnd == hwnd) return st->hover;
    }
    return false;
}

void BuildRoundPath(Gdiplus::GraphicsPath& path, const RECT& rc, int radius) {
    const Gdiplus::REAL x = static_cast<Gdiplus::REAL>(rc.left);
    const Gdiplus::REAL y = static_cast<Gdiplus::REAL>(rc.top);
    const Gdiplus::REAL w = static_cast<Gdiplus::REAL>(rc.right - rc.left);
    const Gdiplus::REAL h = static_cast<Gdiplus::REAL>(rc.bottom - rc.top);
    const Gdiplus::REAL d = static_cast<Gdiplus::REAL>(radius) * 2.0f;
    if (d <= 0.0f || d > w || d > h) {
        path.AddRectangle(Gdiplus::RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void DrawRoundRectOutline(HDC dc, const RECT& rc, int radius, COLORREF border) {
    if (g_gdiplusActive) {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        RECT inset = rc;
        InflateRect(&inset, -1, -1);
        Gdiplus::GraphicsPath path;
        BuildRoundPath(path, inset, radius > 1 ? radius - 1 : radius);
        Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(border), GetGValue(border), GetBValue(border)), 1.6f);
        g.DrawPath(&pen, &path);
        return;
    }
    HPEN pen = CreatePen(PS_SOLID, 1, border);
    const HGDIOBJ oldPen = SelectObject(dc, pen);
    const HGDIOBJ oldBrush = SelectObject(dc, GetStockObject(NULL_BRUSH));
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

void DrawRoundRect(HDC dc, const RECT& rc, int radius, COLORREF fill, COLORREF border, bool drawBorder = true) {
    if (g_gdiplusActive) {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::GraphicsPath path;
        BuildRoundPath(path, rc, radius);
        Gdiplus::SolidBrush brush(Gdiplus::Color(255, GetRValue(fill), GetGValue(fill), GetBValue(fill)));
        g.FillPath(&brush, &path);
        if (drawBorder) {
            RECT inset = rc;
            InflateRect(&inset, -1, -1);
            Gdiplus::GraphicsPath borderPath;
            BuildRoundPath(borderPath, inset, radius > 1 ? radius - 1 : radius);
            Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(border), GetGValue(border), GetBValue(border)), 1.0f);
            g.DrawPath(&pen, &borderPath);
        }
        return;
    }
    HBRUSH brush = CreateSolidBrush(fill);
    HPEN pen = drawBorder ? CreatePen(PS_SOLID, 1, border) : static_cast<HPEN>(GetStockObject(NULL_PEN));
    const HGDIOBJ oldBrush = SelectObject(dc, brush);
    const HGDIOBJ oldPen = SelectObject(dc, pen);
    RoundRect(dc, rc.left, rc.top, rc.right, rc.bottom, radius * 2, radius * 2);
    SelectObject(dc, oldBrush);
    SelectObject(dc, oldPen);
    DeleteObject(brush);
    if (drawBorder) DeleteObject(pen);
}

void DrawUiText(Ctx& c, HDC dc, const std::wstring& text, RECT rc, COLORREF color, UINT format, HFONT font = nullptr) {
    HGDIOBJ oldFont = SelectObject(dc, font ? font : c.font);
    SetTextColor(dc, color);
    SetBkMode(dc, TRANSPARENT);
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &rc, format | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, oldFont);
}

const InputState* FindInputState(const Ctx& c, HWND hwnd) {
    for (const auto& st : c.inputStates) {
        if (st->hwnd == hwnd) return st.get();
    }
    return nullptr;
}

void InvalidateInputFrame(const InputState& st) {
    if (!st.ctx) return;
    const Ctx& c = *st.ctx;
    if (st.kind == InputKind::Combo) {
        InvalidateRect(st.hwnd, nullptr, TRUE);
        return;
    }
    if (!c.hwnd || !IsWindow(st.hwnd)) return;
    RECT r{};
    if (!GetWindowRect(st.hwnd, &r)) return;
    MapWindowPoints(HWND_DESKTOP, c.hwnd, reinterpret_cast<POINT*>(&r), 2);
    InflateRect(&r, S(c, 2) + st.padX, S(c, 2) + st.padY);
    InvalidateRect(c.hwnd, &r, FALSE);
}

void DrawChevron(HDC dc, int cx, int cy, int halfW, int halfH, COLORREF color, UINT dpi) {
    if (g_gdiplusActive) {
        Gdiplus::Graphics g(dc);
        g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        g.SetPixelOffsetMode(Gdiplus::PixelOffsetModeHalf);
        Gdiplus::Pen pen(Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color)),
                         (std::max)(1.4f, 1.0f * static_cast<float>(dpi) / 96.0f));
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        const Gdiplus::PointF pts[3] = {
            {static_cast<Gdiplus::REAL>(cx - halfW), static_cast<Gdiplus::REAL>(cy - halfH)},
            {static_cast<Gdiplus::REAL>(cx), static_cast<Gdiplus::REAL>(cy + halfH)},
            {static_cast<Gdiplus::REAL>(cx + halfW), static_cast<Gdiplus::REAL>(cy - halfH)},
        };
        g.DrawLines(&pen, pts, 3);
        return;
    }
    HPEN pen = CreatePen(PS_SOLID, (std::max)(1, static_cast<int>(dpi / 96)), color);
    const HGDIOBJ oldPen = SelectObject(dc, pen);
    POINT pts[3] = {{cx - halfW, cy - halfH}, {cx, cy + halfH}, {cx + halfW, cy - halfH}};
    Polyline(dc, pts, 3);
    SelectObject(dc, oldPen);
    DeleteObject(pen);
}

// 下拉框关闭态整体自绘，圆角外框、文字与箭头都用抗锯齿绘制；下拉列表仍由系统原生弹出
void PaintComboControl(const Ctx& c, const InputState& st, HWND hwnd, HDC dc) {
    RECT rc{};
    GetClientRect(hwnd, &rc);
    const int w = rc.right - rc.left;
    const int h = rc.bottom - rc.top;
    if (w <= 0 || h <= 0) return;
    HBRUSH card = c.cardBrush ? c.cardBrush : GetSysColorBrush(COLOR_WINDOW);
    FillRect(dc, &rc, card);

    const bool enabled = IsWindowEnabled(hwnd) != FALSE;
    const bool focused = GetFocus() == hwnd;
    const COLORREF fill = enabled ? kColorCard : kColorControlBg;
    COLORREF border = !enabled ? kColorBorder : (st.hover ? RGB(156, 163, 175) : kColorNeutral);
    if (enabled && focused) border = kColorAccent;
    RECT box = rc;
    InflateRect(&box, 0, 0);
    DrawRoundRect(dc, box, S(c, 5), fill, border);
    if (enabled && focused) DrawRoundRectOutline(dc, box, S(c, 5), kColorAccent);

    wchar_t text[256] = {};
    const LRESULT sel = SendMessageW(hwnd, CB_GETCURSEL, 0, 0);
    if (sel >= 0) SendMessageW(hwnd, CB_GETLBTEXT, static_cast<WPARAM>(sel), reinterpret_cast<LPARAM>(text));
    RECT textRc = rc;
    textRc.left += S(c, 10);
    textRc.right -= S(c, 28);
    DrawUiText(const_cast<Ctx&>(c), dc, text, textRc, enabled ? kColorText : kColorDisabled,
               DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS);

    const int cx = w - S(c, 15);
    const int cy = h / 2;
    const COLORREF arrow = !enabled ? kColorDisabled : (focused ? kColorText : kColorMuted);
    DrawChevron(dc, cx, cy, S(c, 4), S(c, 2), arrow, c.dpi);
}

// 编辑框与热键框的圆角底框：画在父窗口客户区内、控件窗口下方，控件自身用圆角区域裁掉方角
void PaintInputFrames(const Ctx& c, HDC mem) {
    static const int kInputIds[] = {IDC_EDIT_IDLE_MIN, IDC_EDIT_IDLE_SEC, IDC_EDIT_DBLCLICK_MS, IDC_HK_TRIGGER,
                                    IDC_HK_ALL,         IDC_HK_ICONS,      IDC_HK_TASKBAR};
    for (const int id : kInputIds) {
        const HWND ctl = GetDlgItem(c.hwnd, id);
        if (!ctl || !IsWindowVisible(ctl)) continue;
        RECT r{};
        if (!GetWindowRect(ctl, &r)) continue;
        MapWindowPoints(HWND_DESKTOP, c.hwnd, reinterpret_cast<POINT*>(&r), 2);
        const bool enabled = IsWindowEnabled(ctl) != FALSE;
        const bool focused = GetFocus() == ctl;
        const InputState* st = FindInputState(c, ctl);
        const bool hover = st && st->hover;
        if (st && (st->padX != 0 || st->padY != 0)) InflateRect(&r, st->padX, st->padY);
        const COLORREF fill = enabled ? kColorCard : kColorControlBg;
        const COLORREF border =
            !enabled ? kColorBorder : (focused ? kColorAccent : (hover ? RGB(156, 163, 175) : kColorNeutral));
        DrawRoundRect(mem, r, S(c, 5), fill, border);
        if (enabled && focused) DrawRoundRectOutline(mem, r, S(c, 5), kColorAccent);
    }
}

LRESULT CALLBACK InputSubclassProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, UINT_PTR, DWORD_PTR ref) {
    auto* st = reinterpret_cast<InputState*>(ref);
    switch (msg) {
        case WM_MOUSEMOVE:
            if (st && !st->hover) {
                st->hover = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
                InvalidateInputFrame(*st);
            }
            break;
        case WM_MOUSELEAVE:
            if (st && st->hover) {
                st->hover = false;
                InvalidateInputFrame(*st);
            }
            break;
        case WM_SETFOCUS:
        case WM_KILLFOCUS:
        case WM_ENABLE:
            if (st) InvalidateInputFrame(*st);
            break;
        case WM_PAINT:
            if (st && st->kind == InputKind::Combo && st->ctx) {
                PAINTSTRUCT ps{};
                const HDC dc = BeginPaint(hwnd, &ps);
                if (dc) PaintComboControl(*st->ctx, *st, hwnd, dc);
                EndPaint(hwnd, &ps);
                return 0;
            }
            break;
        case WM_ERASEBKGND:
            if (st && st->kind == InputKind::Combo) return 1;
            break;
        case WM_NCDESTROY:
            RemoveWindowSubclass(hwnd, InputSubclassProc, 2);
            break;
        default:
            break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void DrawPushButton(const Ctx& c, const DRAWITEMSTRUCT& dis) {
    if (!c.font) return;
    const bool primary = dis.CtlID == IDOK;
    const bool disabled = (dis.itemState & ODS_DISABLED) != 0;
    const bool pressed = (dis.itemState & ODS_SELECTED) != 0;
    const bool hovered = !disabled && IsHovered(c, dis.hwndItem);
    COLORREF fill = kColorControlBg;
    COLORREF border = kColorNeutral;
    COLORREF text = kColorText;
    if (primary) {
        fill = disabled ? kColorDisabled : (hovered || pressed ? kColorAccentHover : kColorAccent);
        border = fill;
        text = RGB(255, 255, 255);
    } else if (disabled) {
        fill = kColorPage;
        border = kColorBorder;
        text = kColorDisabled;
    } else if (pressed) {
        fill = RGB(229, 231, 235);
    } else if (hovered) {
        fill = RGB(243, 244, 246);
    }
    if ((dis.itemState & ODS_FOCUS) && !primary) border = kColorAccent;
    RECT rc = dis.rcItem;
    DrawRoundRect(dis.hDC, rc, S(c, 6), fill, border);
    wchar_t label[128] = {};
    GetWindowTextW(dis.hwndItem, label, static_cast<int>(std::size(label)));
    if (pressed) OffsetRect(&rc, 0, S(c, 1));
    DrawUiText(const_cast<Ctx&>(c), dis.hDC, label, rc, text, DT_CENTER | DT_VCENTER);
    if (dis.itemState & ODS_FOCUS) {
        if (primary) {
            RECT focus = dis.rcItem;
            InflateRect(&focus, -S(c, 3), -S(c, 3));
            DrawRoundRectOutline(dis.hDC, focus, S(c, 4), RGB(255, 255, 255));
        } else {
            RECT focus = dis.rcItem;
            InflateRect(&focus, -1, -1);
            DrawRoundRectOutline(dis.hDC, focus, S(c, 6), kColorAccent);
        }
    }
}

void DrawCheckLike(const Ctx& c, const DRAWITEMSTRUCT& dis, bool toggle) {
    if (!c.font) return;
    const bool checked = IsChecked(c, static_cast<int>(dis.CtlID));
    const bool disabled = (dis.itemState & ODS_DISABLED) != 0;
    const COLORREF textColor = disabled ? kColorDisabled : kColorText;
    RECT rc = dis.rcItem;
    HBRUSH card = (dis.CtlID == IDC_CHK_RECOVERY_TASK && c.pageBrush) ? c.pageBrush
                                                                       : (c.cardBrush ? c.cardBrush : GetSysColorBrush(COLOR_WINDOW));
    FillRect(dis.hDC, &rc, card);

    int textOffset = 0;
    if (toggle) {
        const int trackW = S(c, 38);
        const int trackH = S(c, 22);
        RECT track{rc.left, rc.top + (rc.bottom - rc.top - trackH) / 2, rc.left + trackW,
                   rc.top + (rc.bottom - rc.top - trackH) / 2 + trackH};
        const COLORREF trackFill = checked ? (disabled ? kColorDisabled : kColorAccent) : kColorTrackOff;
        DrawRoundRect(dis.hDC, track, trackH / 2, trackFill, trackFill, false);
        const int knob = S(c, 18);
        const int knobX = checked ? track.right - S(c, 2) - knob : track.left + S(c, 2);
        RECT knobRc{knobX, track.top + S(c, 2), knobX + knob, track.top + S(c, 2) + knob};
        HBRUSH knobBrush = CreateSolidBrush(RGB(255, 255, 255));
        HPEN knobPen = CreatePen(PS_SOLID, 1, kColorBorder);
        const HGDIOBJ ob = SelectObject(dis.hDC, knobBrush);
        const HGDIOBJ op = SelectObject(dis.hDC, knobPen);
        Ellipse(dis.hDC, knobRc.left, knobRc.top, knobRc.right, knobRc.bottom);
        SelectObject(dis.hDC, ob);
        SelectObject(dis.hDC, op);
        DeleteObject(knobBrush);
        DeleteObject(knobPen);
        textOffset = trackW + S(c, 12);
    } else {
        const int box = S(c, 18);
        const int boxTop = rc.top + (rc.bottom - rc.top - box) / 2;
        RECT boxRc{rc.left, boxTop, rc.left + box, boxTop + box};
        const COLORREF fill = checked ? (disabled ? kColorDisabled : kColorAccent) : RGB(255, 255, 255);
        const COLORREF border = checked ? fill : (disabled ? kColorBorder : kColorNeutral);
        DrawRoundRect(dis.hDC, boxRc, S(c, 4), fill, border);
        if (checked) {
            HPEN pen = CreatePen(PS_SOLID, S(c, 2), RGB(255, 255, 255));
            const HGDIOBJ oldPen = SelectObject(dis.hDC, pen);
            POINT pts[3] = {
                {boxRc.left + S(c, 4), boxTop + S(c, 9)},
                {boxRc.left + S(c, 7), boxTop + S(c, 12)},
                {boxRc.left + S(c, 13), boxTop + S(c, 6)},
            };
            Polyline(dis.hDC, pts, 3);
            SelectObject(dis.hDC, oldPen);
            DeleteObject(pen);
        }
        textOffset = box + S(c, 10);
    }
    wchar_t label[256] = {};
    GetWindowTextW(dis.hwndItem, label, static_cast<int>(std::size(label)));
    RECT textRc = rc;
    textRc.left += textOffset;
    DrawUiText(const_cast<Ctx&>(c), dis.hDC, label, textRc, textColor, DT_LEFT | DT_VCENTER);
    if (dis.itemState & ODS_FOCUS) {
        // 焦点圈只包住控件实际占用区域，避免横跨整行
        SIZE textSize{};
        const HGDIOBJ oldFont = SelectObject(dis.hDC, c.font);
        GetTextExtentPoint32W(dis.hDC, label, static_cast<int>(wcslen(label)), &textSize);
        SelectObject(dis.hDC, oldFont);
        RECT ring = rc;
        ring.top += S(c, 1);
        ring.bottom -= S(c, 1);
        ring.right = rc.left + textOffset + textSize.cx + S(c, 8);
        DrawRoundRectOutline(dis.hDC, ring, S(c, 6), kColorAccent);
    }
}

void PaintDialog(const Ctx& c) {
    PAINTSTRUCT ps{};
    const HDC dc = BeginPaint(c.hwnd, &ps);
    RECT client{};
    GetClientRect(c.hwnd, &client);
    const int w = client.right;
    const int h = client.bottom;
    if (w <= 0 || h <= 0) {
        EndPaint(c.hwnd, &ps);
        return;
    }
    const HDC mem = CreateCompatibleDC(dc);
    const HBITMAP bmp = mem ? CreateCompatibleBitmap(dc, w, h) : nullptr;
    if (!mem || !bmp) {
        if (bmp) DeleteObject(bmp);
        if (mem) DeleteDC(mem);
        EndPaint(c.hwnd, &ps);
        return;
    }
    const HGDIOBJ oldBmp = SelectObject(mem, bmp);
    FillRect(mem, &client, c.pageBrush ? c.pageBrush : GetSysColorBrush(COLOR_BTNFACE));
    for (const auto& card : kCards) {
        RECT rc{S(c, card.x), S(c, card.y), S(c, card.x + card.w), S(c, card.y + card.h)};
        DrawRoundRect(mem, rc, S(c, 8), kColorCard, kColorBorder);
        RECT titleRc{rc.left + S(c, 20), rc.top + S(c, 10), rc.right - S(c, 20), rc.top + S(c, 30)};
        DrawUiText(const_cast<Ctx&>(c), mem, card.title, titleRc, kColorText, DT_LEFT | DT_VCENTER | DT_END_ELLIPSIS,
                   c.boldFont);
    }
    PaintInputFrames(c, mem);
    BitBlt(dc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
    SelectObject(mem, oldBmp);
    DeleteObject(bmp);
    DeleteDC(mem);
    EndPaint(c.hwnd, &ps);
}

void AddTooltip(Ctx& c, int id, const wchar_t* text) {
    if (!c.tooltip) return;
    const HWND ctl = GetDlgItem(c.hwnd, id);
    if (!ctl) return;
    TOOLINFOW ti{};
    ti.cbSize = sizeof(ti);
    ti.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    ti.hwnd = c.hwnd;
    ti.uId = reinterpret_cast<UINT_PTR>(ctl);
    ti.lpszText = const_cast<LPWSTR>(text);
    SendMessageW(c.tooltip, TTM_ADDTOOLW, 0, reinterpret_cast<LPARAM>(&ti));
}

void CreateTooltips(Ctx& c) {
    c.tooltip = CreateWindowExW(WS_EX_TOPMOST, TOOLTIPS_CLASSW, nullptr, WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX,
                                CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, CW_USEDEFAULT, c.hwnd, nullptr, c.hInst,
                                nullptr);
    if (!c.tooltip) return;
    SetWindowPos(c.tooltip, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
    AddTooltip(c, IDC_CHK_ENABLE,
               L"鼠标、键盘无操作超过设定时间后自动隐藏选中的桌面元素。自动隐藏后有输入即恢复；手动隐藏需再次手动切换恢复。");
    AddTooltip(c, IDC_CMB_IDLEINPUT,
               L"决定哪些输入会重置空闲计时：任意鼠标移动、按键、滚轮与键盘，或仅鼠标按键、滚轮与键盘按下。");
    AddTooltip(c, IDC_CMB_MODE, L"彻底隐藏：完全露出壁纸；系统自动隐藏：鼠标滑到屏幕边缘可唤出任务栏。");
    AddTooltip(c, IDC_HK_TRIGGER,
               L"在框内直接录制键盘快捷键，清空即取消绑定；快捷键至少包含 Ctrl 或 Alt，Shift 可附加。可与鼠标按键同时生效。");
    AddTooltip(c, IDC_CMB_MOUSE, L"按下一次触发切换；可与键盘快捷键同时生效，也可与双击按键组合使用。");
    AddTooltip(c, IDC_CMB_MOUSE_DOUBLE,
               L"双击按两次按下间隔判定：同键同时设置单击和双击时使用右侧“间隔”设置值（默认 250ms，范围 50–500ms，实际不超过系统双击时间，另留 20ms 调度缓冲）；仅双击键沿用系统双击时间；位置容差至少 ±12 像素。同键单击会等待双击判定后执行，双击按键的单击不会传给其他应用。");
    AddTooltip(c, IDC_EDIT_DBLCLICK_MS,
               L"同键同时设置单击和双击时的双击判定间隔，单位毫秒；默认 250ms，范围 50–500ms，实际判定不超过系统双击时间。待结算单击会在此间隔后再加 20ms 调度缓冲后执行。");
    AddTooltip(c, IDC_HINT_TRIGGER, L"每次按下按循环顺序切换；四个步骤须各出现一次（不能重复）。");
    AddTooltip(c, IDC_HINT_HK, L"应急恢复快捷键固定为 Ctrl+Alt+Shift+D，不可修改，用于主程序异常或被强杀后恢复桌面。");
    AddTooltip(c, IDC_HINT_SYSTEM, L"配置、日志与崩溃转储位于 %APPDATA%\\DeskHider；GitHub Release 附件可核对 SHA256。");
    AddTooltip(c, IDC_CHK_RECOVERY_TASK,
               L"开启后注册当前用户计划任务，每分钟检查一次残留状态日志；若主进程与守护进程已退出且桌面仍被隐藏，将自动恢复图标、任务栏和鼠标光标。");
}

void ClearDialogFocus(HWND hwnd) {
    SetFocus(hwnd);
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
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
                // 带 SS_NOTIFY 的提示标签自己接收点击，点击时同样取消控件焦点
                if (code == STN_CLICKED && IsHintId(id)) {
                    ClearDialogFocus(hwnd);
                    return 0;
                }
                // 自绘开关 / 复选框不会自动切换选中态，这里统一维护选中状态并重绘
                if (code == BN_CLICKED && IsCheckId(id)) {
                    SetChecked(*ctx, id, !IsChecked(*ctx, id));
                    InvalidateRect(GetDlgItem(hwnd, id), nullptr, TRUE);
                }
                if (id == IDOK && code == BN_CLICKED) {
                    if (ReadAndValidate(*ctx)) {
                        if (ctx->callbacks && ctx->callbacks->probeHotkeys) {
                            const std::vector<std::wstring> failed = ctx->callbacks->probeHotkeys(*ctx->out);
                            if (!failed.empty()) {
                                std::wstring names;
                                for (size_t i = 0; i < failed.size(); ++i) {
                                    if (i > 0) names += L"、";
                                    names += failed[i];
                                }
                                ShowHotkeyHint(*ctx, L"快捷键注册失败（可能已被其他程序占用）：" + names + L"，请修改后重试。",
                                               true);
                                return 0;
                            }
                        }
                        if (ctx->callbacks && ctx->callbacks->setAutoStart) {
                            const bool want = IsChecked(*ctx, IDC_CHK_AUTOSTART);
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
                        InvalidateRect(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), nullptr, TRUE);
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
                if (IsHotkeyEditId(id) && code == EN_CHANGE) {
                    if (ctx->hotkeyError) ShowHotkeyHint(*ctx, kHintTriggerDefault, false);
                    if (id == IDC_HK_TRIGGER) UpdateEnabled(*ctx);
                    return 0;
                }
                if (id == IDC_HK_TRIGGER && code == EN_KILLFOCUS) {
                    UpdateEnabled(*ctx);
                    return 0;
                }
                break;
            }
            case WM_ERASEBKGND:
                return 1;
            case WM_LBUTTONDOWN: {
                // 热键框 / 输入框外围留白属于父窗口，点击留白时把焦点交给对应输入控件
                const POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                for (const auto& st : ctx->inputStates) {
                    if (st->padX == 0 && st->padY == 0) continue;
                    if (!IsWindowEnabled(st->hwnd)) continue;
                    RECT cr{};
                    if (!GetWindowRect(st->hwnd, &cr)) continue;
                    MapWindowPoints(HWND_DESKTOP, hwnd, reinterpret_cast<POINT*>(&cr), 2);
                    RECT outer = cr;
                    InflateRect(&outer, st->padX, st->padY);
                    if (PtInRect(&outer, pt) && !PtInRect(&cr, pt)) {
                        SetFocus(st->hwnd);
                        return 0;
                    }
                }
                // 点击卡片、标签等非操作区域时取消控件焦点，隐藏焦点蓝框
                ClearDialogFocus(hwnd);
                return 0;
            }
            case WM_SETFOCUS:
                RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
                return 0;
            case WM_PAINT:
                PaintDialog(*ctx);
                return 0;
            case WM_DRAWITEM: {
                const auto* dis = reinterpret_cast<const DRAWITEMSTRUCT*>(lp);
                if (!dis || dis->CtlType != ODT_BUTTON) break;
                const int id = static_cast<int>(dis->CtlID);
                if (id == IDC_CHK_ENABLE) {
                    DrawCheckLike(*ctx, *dis, true);
                    return TRUE;
                }
                if (IsCheckId(id)) {
                    DrawCheckLike(*ctx, *dis, false);
                    return TRUE;
                }
                if (IsPushButtonId(id)) {
                    DrawPushButton(*ctx, *dis);
                    return TRUE;
                }
                break;
            }
            case WM_CTLCOLOREDIT: {
                const HDC hdc = reinterpret_cast<HDC>(wp);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, kColorCard);
                SetTextColor(hdc, kColorText);
                return reinterpret_cast<LRESULT>(ctx->cardBrush ? ctx->cardBrush
                                                                 : GetSysColorBrush(COLOR_WINDOW));
            }
            case WM_CTLCOLORSTATIC: {
                const HDC hdc = reinterpret_cast<HDC>(wp);
                const HWND ctl = reinterpret_cast<HWND>(lp);
                const int id = GetDlgCtrlID(ctl);
                if (IsFrameInputId(id)) {
                    const bool enabled = IsWindowEnabled(ctl) != FALSE;
                    SetBkMode(hdc, OPAQUE);
                    SetBkColor(hdc, enabled ? kColorCard : kColorControlBg);
                    SetTextColor(hdc, enabled ? kColorText : kColorDisabled);
                    if (enabled) {
                        return reinterpret_cast<LRESULT>(ctx->cardBrush ? ctx->cardBrush
                                                                         : GetSysColorBrush(COLOR_WINDOW));
                    }
                    return reinterpret_cast<LRESULT>(ctx->controlBrush ? ctx->controlBrush
                                                                        : GetSysColorBrush(COLOR_BTNFACE));
                }
                SetBkMode(hdc, TRANSPARENT);
                if (id == IDC_HINT_TRIGGER && ctx->hotkeyError) {
                    SetTextColor(hdc, kColorDanger);
                } else if (!IsWindowEnabled(ctl)) {
                    SetTextColor(hdc, kColorDisabled);
                } else if (IsHintId(id)) {
                    SetTextColor(hdc, kColorMuted);
                } else {
                    SetTextColor(hdc, kColorText);
                }
                return reinterpret_cast<LRESULT>(ctx->cardBrush ? ctx->cardBrush
                                                                 : GetSysColorBrush(COLOR_BTNFACE));
            }
            case kSettingsMsgUpdateDone:
                SetDlgItemTextW(hwnd, IDC_BTN_CHECK_UPDATES, L"检查更新");
                EnableWindow(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), TRUE);
                InvalidateRect(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), nullptr, TRUE);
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
    INITCOMMONCONTROLSEX icc{sizeof(icc), ICC_STANDARD_CLASSES | ICC_HOTKEY_CLASS | ICC_WIN95_CLASSES};
    InitCommonControlsEx(&icc);

    Gdiplus::GdiplusStartupInput gdiplusInput;
    ULONG_PTR gdiplusToken = 0;
    g_gdiplusActive = Gdiplus::GdiplusStartup(&gdiplusToken, &gdiplusInput, nullptr) == Gdiplus::Ok;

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
    wc.hbrBackground = nullptr;  // 背景由 WM_PAINT 双缓冲自绘
    wc.lpszClassName = kDlgClass;
    if (!RegisterClassExW(&wc) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) {
        if (g_gdiplusActive) Gdiplus::GdiplusShutdown(gdiplusToken);
        g_gdiplusActive = false;
        return false;
    }

    // 居中到鼠标所在的显示器工作区；空间不足时按有效 DPI 等比缩小，避免窗口 / 按钮超出屏幕
    POINT pt{};
    GetCursorPos(&pt);
    const HMONITOR mon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    const UINT monitorDpi = DpiForMonitor(mon);

    const DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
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
    if (!hwnd) {
        if (g_gdiplusActive) Gdiplus::GdiplusShutdown(gdiplusToken);
        g_gdiplusActive = false;
        return false;
    }
    if (callbacks.onDialogCreated) callbacks.onDialogCreated(hwnd);

    const HFONT stockFont = static_cast<HFONT>(GetStockObject(DEFAULT_GUI_FONT));
    ctx.font = CreateUiFont(ctx.dpi, false);
    ctx.boldFont = CreateUiFont(ctx.dpi, true);
    if (!ctx.font) ctx.font = stockFont;
    if (!ctx.boldFont) ctx.boldFont = ctx.font;
    ctx.pageBrush = CreateSolidBrush(kColorPage);
    ctx.cardBrush = CreateSolidBrush(kColorCard);
    ctx.controlBrush = CreateSolidBrush(kColorControlBg);

    BuildControls(ctx);
    CreateTooltips(ctx);
    LoadValues(ctx, current);
    UpdateEnabled(ctx);
    if (callbacks.isUpdateChecking && callbacks.isUpdateChecking()) {
        SetDlgItemTextW(hwnd, IDC_BTN_CHECK_UPDATES, L"正在检查更新...");
        EnableWindow(GetDlgItem(hwnd, IDC_BTN_CHECK_UPDATES), FALSE);
    }

    ShowWindow(hwnd, SW_SHOW);
    SetForegroundWindow(hwnd);
    // 启动时不默认聚焦任何控件，避免一打开就出现焦点蓝框；按 Tab 后才进入控件
    SetFocus(hwnd);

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
        // 自绘按钮不再带 BS_DEFPUSHBUTTON，这里补回 Enter 确认 / Esc 取消，但保留下拉框和普通按钮自己的按键语义
        if (msg.message == WM_KEYDOWN && (msg.wParam == VK_RETURN || msg.wParam == VK_ESCAPE)) {
            const HWND focus = GetFocus();
            wchar_t cls[32] = {};
            if (focus) GetClassNameW(focus, cls, static_cast<int>(std::size(cls)));
            const bool isCombo = _wcsicmp(cls, L"ComboBox") == 0;
            const bool isComboList = _wcsicmp(cls, L"ComboLBox") == 0;
            const bool comboDropped = isCombo && SendMessageW(focus, CB_GETDROPPEDSTATE, 0, 0) != 0;
            if (isComboList || comboDropped) {
                if (isCombo && msg.wParam == VK_ESCAPE) {
                    SendMessageW(focus, CB_SHOWDROPDOWN, FALSE, 0);
                    continue;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
                continue;
            }
            if (msg.wParam == VK_ESCAPE) {
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDCANCEL, BN_CLICKED), 0);
                continue;
            }
            if (isCombo) {
                // 收起状态的下拉框继续交给 IsDialogMessageW 处理
            } else if (focus && _wcsicmp(cls, L"Button") == 0 && IsWindowEnabled(focus) &&
                       IsPushButtonId(GetDlgCtrlID(focus))) {
                // 焦点在普通按钮上时，Enter 激活该按钮，而不是一律触发“确定”
                const int id = GetDlgCtrlID(focus);
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(id, BN_CLICKED), reinterpret_cast<LPARAM>(focus));
                continue;
            } else {
                SendMessageW(hwnd, WM_COMMAND, MAKEWPARAM(IDOK, BN_CLICKED), 0);
                continue;
            }
        }
        if (IsDialogMessageW(hwnd, &msg)) continue;
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (ctx.tooltip) DestroyWindow(ctx.tooltip);
    if (ctx.pageBrush) DeleteObject(ctx.pageBrush);
    if (ctx.cardBrush) DeleteObject(ctx.cardBrush);
    if (ctx.controlBrush) DeleteObject(ctx.controlBrush);
    if (ctx.font && ctx.font != stockFont) DeleteObject(ctx.font);
    if (ctx.boldFont && ctx.boldFont != stockFont && ctx.boldFont != ctx.font) DeleteObject(ctx.boldFont);
    if (g_gdiplusActive) Gdiplus::GdiplusShutdown(gdiplusToken);
    g_gdiplusActive = false;
    if (quit) PostQuitMessage(static_cast<int>(quitCode));
    return ctx.ok;
}
