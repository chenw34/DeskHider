#include "Config.h"

#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <cwctype>
#include <iterator>
#include <vector>

namespace {

// 读取 INI 时用于区分“键缺失”与“键存在但值为空”的哨兵值，缓冲区必须容纳完整长度
constexpr wchar_t kMissing[] = L"__missing__";

std::wstring Trim(const std::wstring& s) {
    size_t b = 0;
    size_t e = s.size();
    while (b < e && iswspace(s[b])) ++b;
    while (e > b && iswspace(s[e - 1])) --e;
    return s.substr(b, e - b);
}

struct NamedKey {
    const wchar_t* name;
    UINT vk;
};

constexpr NamedKey kNamedKeys[] = {
    {L"space", VK_SPACE},       {L"tab", VK_TAB},         {L"enter", VK_RETURN},
    {L"esc", VK_ESCAPE},        {L"escape", VK_ESCAPE},   {L"backspace", VK_BACK},
    {L"insert", VK_INSERT},     {L"delete", VK_DELETE},   {L"home", VK_HOME},
    {L"end", VK_END},           {L"pageup", VK_PRIOR},    {L"pagedown", VK_NEXT},
    {L"left", VK_LEFT},         {L"right", VK_RIGHT},     {L"up", VK_UP},
    {L"down", VK_DOWN},         {L"pause", VK_PAUSE},     {L"printscreen", VK_SNAPSHOT},
    {L"grave", VK_OEM_3},       {L"`", VK_OEM_3},
};

std::wstring KeyName(UINT vk) {
    if (vk >= 'A' && vk <= 'Z') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= '0' && vk <= '9') return std::wstring(1, static_cast<wchar_t>(vk));
    if (vk >= VK_F1 && vk <= VK_F24) return L"F" + std::to_wstring(vk - VK_F1 + 1);
    for (const auto& nk : kNamedKeys) {
        if (nk.vk == vk) {
            std::wstring s(nk.name);
            if (!s.empty()) s[0] = static_cast<wchar_t>(towupper(s[0]));
            return s;
        }
    }
    return L"";
}

bool ParseKey(const std::wstring& token, UINT& vk) {
    if (token.size() == 1) {
        const wchar_t c = static_cast<wchar_t>(towupper(token[0]));
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')) {
            vk = static_cast<UINT>(c);
            return true;
        }
    }
    const std::wstring low = ToLower(token);
    if (low.size() >= 2 && low[0] == L'f') {
        int n = 0;
        bool digits = true;
        for (size_t i = 1; i < low.size(); ++i) {
            if (low[i] < L'0' || low[i] > L'9') {
                digits = false;
                break;
            }
            n = n * 10 + (low[i] - L'0');
        }
        if (digits && n >= 1 && n <= 24) {
            vk = static_cast<UINT>(VK_F1 + n - 1);
            return true;
        }
    }
    for (const auto& nk : kNamedKeys) {
        if (low == nk.name) {
            vk = nk.vk;
            return true;
        }
    }
    return false;
}

std::wstring ReadString(const std::wstring& path, const wchar_t* section, const wchar_t* key,
                        const wchar_t* def) {
    wchar_t buf[512] = {};
    GetPrivateProfileStringW(section, key, def, buf, static_cast<DWORD>(std::size(buf)), path.c_str());
    return buf;
}

int ReadInt(const std::wstring& path, const wchar_t* section, const wchar_t* key, int def) {
    return static_cast<int>(GetPrivateProfileIntW(section, key, def, path.c_str()));
}

HotkeySpec ReadHotkey(const std::wstring& path, const wchar_t* key, const wchar_t* def) {
    HotkeySpec hk;
    if (!ParseHotkey(ReadString(path, L"Hotkeys", key, def), hk)) {
        ParseHotkey(def, hk);
    }
    return hk;
}

bool StepFromToken(const std::wstring& token, CycleStep& step) {
    if (token == L"icons") {
        step = CycleStep::Icons;
        return true;
    }
    if (token == L"taskbar") {
        step = CycleStep::Taskbar;
        return true;
    }
    if (token == L"both" || token == L"all") {
        step = CycleStep::Both;
        return true;
    }
    if (token == L"show" || token == L"visible" || token == L"none") {
        step = CycleStep::Show;
        return true;
    }
    return false;
}

const wchar_t* StepToken(CycleStep step) {
    switch (step) {
        case CycleStep::Icons:
            return L"icons";
        case CycleStep::Taskbar:
            return L"taskbar";
        case CycleStep::Both:
            return L"both";
        default:
            return L"show";
    }
}

// 解析 "icons,taskbar,both,show" 形式的循环顺序；必须是四个步骤的完整排列
bool ParseCycleOrder(const std::wstring& text, std::array<CycleStep, 4>& out) {
    std::vector<std::wstring> tokens;
    size_t start = 0;
    while (true) {
        const size_t pos = text.find(L',', start);
        if (pos == std::wstring::npos) {
            tokens.push_back(Trim(text.substr(start)));
            break;
        }
        tokens.push_back(Trim(text.substr(start, pos - start)));
        start = pos + 1;
    }
    if (tokens.size() != 4) return false;
    bool seen[4] = {false, false, false, false};
    std::array<CycleStep, 4> result{};
    for (size_t i = 0; i < 4; ++i) {
        CycleStep step{};
        if (!StepFromToken(ToLower(tokens[i]), step)) return false;
        const int idx = static_cast<int>(step);
        if (seen[idx]) return false;
        seen[idx] = true;
        result[i] = step;
    }
    out = result;
    return true;
}

std::wstring FormatCycleOrder(const std::array<CycleStep, 4>& order) {
    std::wstring s;
    for (size_t i = 0; i < order.size(); ++i) {
        if (i) s += L",";
        s += StepToken(order[i]);
    }
    return s;
}

MouseTrigger MouseTriggerFromToken(const std::wstring& text) {
    if (text == L"middle") return MouseTrigger::Middle;
    if (text == L"x1" || text == L"back") return MouseTrigger::Back;
    if (text == L"x2" || text == L"forward") return MouseTrigger::Forward;
    return MouseTrigger::None;
}

const wchar_t* MouseTriggerToken(MouseTrigger trigger) {
    switch (trigger) {
        case MouseTrigger::Middle:
            return L"middle";
        case MouseTrigger::Back:
            return L"x1";
        case MouseTrigger::Forward:
            return L"x2";
        default:
            return L"off";
    }
}

ToggleTarget DoubleClickTargetFromToken(const std::wstring& text) {
    if (text == L"taskbar") return ToggleTarget::Taskbar;
    if (text == L"both" || text == L"all") return ToggleTarget::Both;
    return ToggleTarget::Icons;
}

const wchar_t* DoubleClickTargetToken(ToggleTarget target) {
    switch (target) {
        case ToggleTarget::Taskbar:
            return L"taskbar";
        case ToggleTarget::Both:
            return L"both";
        default:
            return L"icons";
    }
}

}  // namespace

std::wstring ToLower(std::wstring s) {
    for (auto& c : s) c = static_cast<wchar_t>(towlower(c));
    return s;
}

AppConfig DefaultConfig() {
    AppConfig cfg;
    cfg.core = CoreConfig{};
    cfg.taskbarMode = TaskbarMode::Full;
    cfg.toggleTarget = ToggleTarget::Both;
    cfg.mouseDoubleTrigger = MouseTrigger::None;
    cfg.doubleClickTarget = ToggleTarget::Icons;
    cfg.mouseDoubleClickMs = kDefaultMouseDoubleClickMs;
    ParseHotkey(L"Ctrl+Alt+X", cfg.hkTrigger);
    ParseHotkey(L"Ctrl+Alt+D", cfg.hkToggleAll);
    ParseHotkey(L"Ctrl+Alt+I", cfg.hkToggleIcons);
    ParseHotkey(L"Ctrl+Alt+T", cfg.hkToggleTaskbar);
    return cfg;
}

bool ParseHotkey(const std::wstring& text, HotkeySpec& out) {
    out = HotkeySpec{};
    const std::wstring s = Trim(text);
    if (s.empty()) return true;  // 未绑定

    std::vector<std::wstring> tokens;
    size_t start = 0;
    while (true) {
        const size_t pos = s.find(L'+', start);
        if (pos == std::wstring::npos) {
            tokens.push_back(Trim(s.substr(start)));
            break;
        }
        tokens.push_back(Trim(s.substr(start, pos - start)));
        start = pos + 1;
    }
    if (tokens.size() < 2) return false;

    UINT mods = 0;
    for (size_t i = 0; i + 1 < tokens.size(); ++i) {
        const std::wstring t = ToLower(tokens[i]);
        if (t == L"ctrl" || t == L"control") mods |= MOD_CONTROL;
        else if (t == L"alt") mods |= MOD_ALT;
        else if (t == L"shift") mods |= MOD_SHIFT;
        // 不支持 Win：msctls_hotkey32 无法录制 Win 修饰键，允许它会导致设置窗口读回后校验失败
        else return false;
    }
    // 至少需要 Ctrl / Alt 之一，避免把单个普通按键注册成全局热键
    if ((mods & (MOD_CONTROL | MOD_ALT)) == 0) return false;

    UINT vk = 0;
    if (!ParseKey(tokens.back(), vk)) return false;

    out.mods = mods;
    out.vk = vk;
    return true;
}

std::wstring FormatHotkey(const HotkeySpec& hk) {
    if (hk.vk == 0) return L"";
    std::wstring s;
    if (hk.mods & MOD_CONTROL) s += L"Ctrl+";
    if (hk.mods & MOD_ALT) s += L"Alt+";
    if (hk.mods & MOD_SHIFT) s += L"Shift+";
    if (hk.mods & MOD_WIN) s += L"Win+";
    const std::wstring key = KeyName(hk.vk);
    if (key.empty()) {
        wchar_t buf[16];
        swprintf_s(buf, L"0x%02X", hk.vk);
        s += buf;
    } else {
        s += key;
    }
    return s;
}

std::wstring ConfigPath() {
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
    return dir + L"\\config.ini";
}

// 配置有效的最低标准：文件非空且包含 [General] 分区；用于读取回退与备份覆盖保护
bool IsValidConfigFile(const std::wstring& path) {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) return false;
    if (fad.nFileSizeHigh != 0 || fad.nFileSizeLow == 0) return false;
    wchar_t names[4096] = {};
    const DWORD n = GetPrivateProfileSectionNamesW(names, static_cast<DWORD>(std::size(names)), path.c_str());
    if (n == 0 || n >= std::size(names) - 1) return false;
    for (const wchar_t* p = names; *p; p += wcslen(p) + 1) {
        if (wcscmp(p, L"General") == 0) return true;
    }
    return false;
}

void LoadConfig(AppConfig& cfg) {
    cfg = DefaultConfig();
    const std::wstring primary = ConfigPath();
    const std::wstring backup = primary + L".bak";
    std::wstring path;
    if (IsValidConfigFile(primary)) {
        path = primary;
    } else if (IsValidConfigFile(backup)) {
        path = backup;
    } else {
        SaveConfig(cfg);  // 首次运行或主配置与备份均无效时写出默认配置，方便用户直接编辑
        return;
    }

    cfg.core.enabled = ReadInt(path, L"General", L"Enabled", 1) != 0;
    cfg.core.idleMs = static_cast<uint64_t>(ReadInt(path, L"General", L"IdleSeconds", 60)) * 1000ULL;
    if (cfg.core.idleMs < 1000ULL) cfg.core.idleMs = 1000ULL;
    if (cfg.core.idleMs > 86400ULL * 1000ULL) cfg.core.idleMs = 86400ULL * 1000ULL;
    cfg.core.hideIconsOnIdle = ReadInt(path, L"General", L"HideIconsOnIdle", 1) != 0;
    cfg.core.hideTaskbarOnIdle = ReadInt(path, L"General", L"HideTaskbarOnIdle", 1) != 0;
    cfg.core.skipFullscreen = ReadInt(path, L"General", L"SkipFullscreen", 1) != 0;
    cfg.core.skipWhenScreenCovered = ReadInt(path, L"General", L"SkipWhenScreenCovered", 1) != 0;
    // HideCursor 为新键名；旧配置只有 HideCursorOnIdle 时继续沿用
    const std::wstring hideCursor = Trim(ReadString(path, L"General", L"HideCursor", L""));
    if (!hideCursor.empty()) {
        cfg.core.hideCursor = _wtoi(hideCursor.c_str()) != 0;
    } else {
        cfg.core.hideCursor = ReadInt(path, L"General", L"HideCursorOnIdle", 1) != 0;
    }

    const std::wstring mode = ToLower(Trim(ReadString(path, L"General", L"TaskbarHideMode", L"full")));
    cfg.taskbarMode = (mode == L"autohide") ? TaskbarMode::AutoHide : TaskbarMode::Full;

    const std::wstring idleInput = ToLower(Trim(ReadString(path, L"General", L"IdleInput", L"any")));
    cfg.idleInput = (idleInput == L"buttons" || idleInput == L"button") ? IdleInputMode::Buttons : IdleInputMode::Any;

    auto keyExists = [&path](const wchar_t* section, const wchar_t* key) {
        wchar_t buf[32] = {};
        GetPrivateProfileStringW(section, key, kMissing, buf, static_cast<DWORD>(std::size(buf)), path.c_str());
        return wcscmp(buf, kMissing) != 0;
    };
    // 旧配置遗留的鼠标 X2 键（任一存在即视为需要迁移的旧配置）
    const bool hasLegacyMouseKeys = keyExists(L"General", L"MouseX2") || keyExists(L"General", L"MouseX2Target") ||
                                    keyExists(L"General", L"MouseX2CycleOrder");

    // 快捷切换目标与循环顺序：优先新键，兼容旧配置的 MouseX2Target / MouseX2CycleOrder
    std::wstring targetText = ToLower(Trim(ReadString(path, L"General", L"TriggerTarget", L"")));
    if (targetText.empty() && hasLegacyMouseKeys) {
        targetText = ToLower(Trim(ReadString(path, L"General", L"MouseX2Target", L"both")));
    }
    if (targetText == L"icons") {
        cfg.toggleTarget = ToggleTarget::Icons;
    } else if (targetText == L"taskbar") {
        cfg.toggleTarget = ToggleTarget::Taskbar;
    } else if (targetText == L"cycle") {
        cfg.toggleTarget = ToggleTarget::Cycle;
    } else {
        cfg.toggleTarget = ToggleTarget::Both;
    }

    std::wstring order = ReadString(path, L"General", L"TriggerCycleOrder", L"");
    if (Trim(order).empty() && hasLegacyMouseKeys) {
        order = ReadString(path, L"General", L"MouseX2CycleOrder", L"icons,both,taskbar,show");
    }
    std::array<CycleStep, 4> parsedOrder{};
    if (ParseCycleOrder(order, parsedOrder)) cfg.core.cycleOrder = parsedOrder;

    // 鼠标触发键：新键不存在且是旧配置时从 MouseX2 迁移（开 → X2，关 → 不使用），否则不使用
    const std::wstring mouseText = ToLower(Trim(ReadString(path, L"General", L"TriggerMouse", kMissing)));
    if (mouseText == kMissing) {
        cfg.mouseTrigger = (hasLegacyMouseKeys && ReadInt(path, L"General", L"MouseX2", 0) != 0) ? MouseTrigger::Forward
                                                                                                    : MouseTrigger::None;
    } else {
        cfg.mouseTrigger = MouseTriggerFromToken(mouseText);
    }

    const std::wstring doubleMouseText =
        ToLower(Trim(ReadString(path, L"General", L"TriggerMouseDouble", L"off")));
    cfg.mouseDoubleTrigger = MouseTriggerFromToken(doubleMouseText);
    const std::wstring doubleTargetText =
        ToLower(Trim(ReadString(path, L"General", L"TriggerDoubleTarget", L"icons")));
    cfg.doubleClickTarget = DoubleClickTargetFromToken(doubleTargetText);
    const int doubleClickMs = ReadInt(path, L"General", L"TriggerDoubleClickMs",
                                     static_cast<int>(kDefaultMouseDoubleClickMs));
    if (doubleClickMs < static_cast<int>(kMinMouseDoubleClickMs) ||
        doubleClickMs > static_cast<int>(kMaxMouseDoubleClickMs)) {
        cfg.mouseDoubleClickMs = kDefaultMouseDoubleClickMs;
    } else {
        cfg.mouseDoubleClickMs = static_cast<UINT>(doubleClickMs);
    }

    // 触发快捷键：旧配置（存在 MouseX2* 键）缺少 Trigger 时给默认值，旧配置关闭过 X2 的保持不启用；
    // 新配置缺少该键视为用户手动删除了整行，按不绑定处理。值非法时与其他热键一致回退默认值。
    const std::wstring triggerRaw = ReadString(path, L"Hotkeys", L"Trigger", kMissing);
    if (triggerRaw == kMissing) {
        if (hasLegacyMouseKeys && ReadInt(path, L"General", L"MouseX2", 0) != 0) {
            ParseHotkey(L"Ctrl+Alt+X", cfg.hkTrigger);
        } else {
            cfg.hkTrigger = HotkeySpec{};
        }
    } else if (!ParseHotkey(triggerRaw, cfg.hkTrigger)) {
        ParseHotkey(L"Ctrl+Alt+X", cfg.hkTrigger);
    }

    cfg.hkToggleAll = ReadHotkey(path, L"ToggleAll", L"Ctrl+Alt+D");
    cfg.hkToggleIcons = ReadHotkey(path, L"ToggleIcons", L"Ctrl+Alt+I");
    cfg.hkToggleTaskbar = ReadHotkey(path, L"ToggleTaskbar", L"Ctrl+Alt+T");
    cfg.recoveryTask = ReadInt(path, L"General", L"RecoveryTask", 1) != 0;

    // 旧配置：立即按新键名重写一次完成迁移
    if (hasLegacyMouseKeys) SaveConfig(cfg);
}

bool SaveConfig(const AppConfig& cfg) {
    const std::wstring path = ConfigPath();
    const std::wstring tmp = path + L".tmp";
    const std::wstring backup = path + L".bak";
    DeleteFileW(tmp.c_str());
    bool ok = true;
    auto put = [&](const wchar_t* section, const wchar_t* key, const std::wstring& value) {
        if (!WritePrivateProfileStringW(section, key, value.c_str(), tmp.c_str())) ok = false;
    };
    auto putInt = [&](const wchar_t* section, const wchar_t* key, int value) {
        put(section, key, std::to_wstring(value));
    };

    putInt(L"General", L"Enabled", cfg.core.enabled ? 1 : 0);
    putInt(L"General", L"IdleSeconds", static_cast<int>(cfg.core.idleMs / 1000ULL));
    putInt(L"General", L"HideIconsOnIdle", cfg.core.hideIconsOnIdle ? 1 : 0);
    putInt(L"General", L"HideTaskbarOnIdle", cfg.core.hideTaskbarOnIdle ? 1 : 0);
    putInt(L"General", L"SkipFullscreen", cfg.core.skipFullscreen ? 1 : 0);
    putInt(L"General", L"SkipWhenScreenCovered", cfg.core.skipWhenScreenCovered ? 1 : 0);
    putInt(L"General", L"HideCursor", cfg.core.hideCursor ? 1 : 0);
    putInt(L"General", L"RecoveryTask", cfg.recoveryTask ? 1 : 0);
    // 迁移到新键名后删除旧键，避免两处取值不一致
    WritePrivateProfileStringW(L"General", L"HideCursorOnIdle", nullptr, tmp.c_str());
    put(L"General", L"TaskbarHideMode", cfg.taskbarMode == TaskbarMode::AutoHide ? L"autohide" : L"full");
    put(L"General", L"IdleInput", cfg.idleInput == IdleInputMode::Buttons ? L"buttons" : L"any");
    const wchar_t* target = L"both";
    if (cfg.toggleTarget == ToggleTarget::Icons) target = L"icons";
    else if (cfg.toggleTarget == ToggleTarget::Taskbar) target = L"taskbar";
    else if (cfg.toggleTarget == ToggleTarget::Cycle) target = L"cycle";
    put(L"General", L"TriggerTarget", target);
    put(L"General", L"TriggerCycleOrder", FormatCycleOrder(cfg.core.cycleOrder));
    put(L"General", L"TriggerMouse", MouseTriggerToken(cfg.mouseTrigger));
    put(L"General", L"TriggerMouseDouble", MouseTriggerToken(cfg.mouseDoubleTrigger));
    put(L"General", L"TriggerDoubleTarget", DoubleClickTargetToken(cfg.doubleClickTarget));
    putInt(L"General", L"TriggerDoubleClickMs", static_cast<int>(cfg.mouseDoubleClickMs));
    WritePrivateProfileStringW(L"General", L"MouseX2", nullptr, tmp.c_str());
    WritePrivateProfileStringW(L"General", L"MouseX2Target", nullptr, tmp.c_str());
    WritePrivateProfileStringW(L"General", L"MouseX2CycleOrder", nullptr, tmp.c_str());

    put(L"Hotkeys", L"Trigger", FormatHotkey(cfg.hkTrigger));
    put(L"Hotkeys", L"ToggleAll", FormatHotkey(cfg.hkToggleAll));
    put(L"Hotkeys", L"ToggleIcons", FormatHotkey(cfg.hkToggleIcons));
    put(L"Hotkeys", L"ToggleTaskbar", FormatHotkey(cfg.hkToggleTaskbar));
    if (!ok) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    // 保留上一份有效配置作为备份，再用同目录临时文件原子替换主配置
    if (IsValidConfigFile(path)) {
        CopyFileW(path.c_str(), backup.c_str(), FALSE);
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}
