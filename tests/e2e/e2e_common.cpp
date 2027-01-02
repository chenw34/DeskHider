#include "e2e_common.h"

#include <shellapi.h>

#include <cstdio>
#include <fstream>
#include <sstream>
#include <vector>

namespace e2e {
namespace {

BOOL CALLBACK FindDefViewProc(HWND top, LPARAM lp) {
    HWND defView = FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr);
    if (defView) {
        *reinterpret_cast<HWND*>(lp) = defView;
        return FALSE;
    }
    return TRUE;
}

HWND FindDesktopListView() {
    HWND defView = nullptr;
    if (HWND progman = FindWindowW(L"Progman", nullptr)) {
        defView = FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr);
    }
    if (!defView) EnumWindows(FindDefViewProc, reinterpret_cast<LPARAM>(&defView));
    if (!defView) return nullptr;
    return FindWindowExW(defView, nullptr, L"SysListView32", nullptr);
}

struct TaskbarEnum {
    int total = 0;
    int visible = 0;
};

BOOL CALLBACK EnumSecondaryTaskbars(HWND hwnd, LPARAM lp) {
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) == 0 ||
        wcscmp(cls, L"Shell_SecondaryTrayWnd") != 0) {
        return TRUE;
    }
    auto* info = reinterpret_cast<TaskbarEnum*>(lp);
    ++info->total;
    if (IsWindowVisible(hwnd)) ++info->visible;
    return TRUE;
}

BOOL CALLBACK EnumFixtureWindows(HWND hwnd, LPARAM lp) {
    wchar_t cls[64] = {};
    if (GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls))) > 0 &&
        wcscmp(cls, L"DeskHiderFixtureWnd") == 0) {
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
        *reinterpret_cast<int*>(lp) += 1;
    }
    return TRUE;
}

std::wstring ProfileAppDir(const std::wstring& appDataDir) {
    std::wstring dir = appDataDir;
    if (!dir.empty() && dir.back() != L'\\' && dir.back() != L'/') dir += L'\\';
    return dir + L"DeskHider";
}

std::wstring JournalPath(const std::wstring& appDataDir) {
    return ProfileAppDir(appDataDir) + L"\\shell-state.ini";
}

void SetAppDataEnv(const std::wstring* appDataDir, std::wstring& oldValue, bool& hadOld) {
    wchar_t buf[1024] = {};
    DWORD n = GetEnvironmentVariableW(L"APPDATA", buf, static_cast<DWORD>(std::size(buf)));
    hadOld = n > 0;
    oldValue.assign(buf, n);
    if (appDataDir) SetEnvironmentVariableW(L"APPDATA", appDataDir->c_str());
}

void RestoreAppDataEnv(const std::wstring& oldValue, bool hadOld) {
    SetEnvironmentVariableW(L"APPDATA", hadOld ? oldValue.c_str() : nullptr);
}

}  // namespace

UINT QueryTaskbarAutoState() {
    APPBARDATA abd{sizeof(abd)};
    const UINT_PTR state = SHAppBarMessage(ABM_GETSTATE, &abd);
    return state == 0 ? ABS_ALWAYSONTOP : static_cast<UINT>(state);
}

DesktopState Snapshot(const std::wstring& appDataDir) {
    DesktopState s;
    HWND lv = FindDesktopListView();
    s.iconsVisible = lv && IsWindowVisible(lv);

    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) {
        ++s.totalTaskbars;
        if (IsWindowVisible(tray)) ++s.visibleTaskbars;
    }
    TaskbarEnum secondary;
    EnumWindows(EnumSecondaryTaskbars, reinterpret_cast<LPARAM>(&secondary));
    s.totalTaskbars += secondary.total;
    s.visibleTaskbars += secondary.visible;
    s.taskbarsVisible = s.totalTaskbars > 0 && s.visibleTaskbars == s.totalTaskbars;
    s.taskbarAutoState = QueryTaskbarAutoState();

    const std::wstring journal = JournalPath(appDataDir);
    s.journal.exists = GetFileAttributesW(journal.c_str()) != INVALID_FILE_ATTRIBUTES;
    if (s.journal.exists) {
        s.journal.iconsHidden =
            GetPrivateProfileIntW(L"Shell", L"IconsHidden", 0, journal.c_str()) != 0;
        wchar_t taskbar[32] = {};
        GetPrivateProfileStringW(L"Shell", L"Taskbar", L"none", taskbar,
                                 static_cast<DWORD>(std::size(taskbar)), journal.c_str());
        s.journal.taskbar = taskbar;
        s.journal.cursorHidden =
            GetPrivateProfileIntW(L"Shell", L"CursorHidden", 0, journal.c_str()) != 0;
    }
    return s;
}

bool WaitFor(const std::wstring& appDataDir, DWORD timeoutMs,
             const std::function<bool(const DesktopState&)>& predicate, DesktopState& out, DWORD& elapsedMs) {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        out = Snapshot(appDataDir);
        const ULONGLONG elapsed = GetTickCount64() - start;
        if (predicate(out)) {
            elapsedMs = static_cast<DWORD>(elapsed);
            return true;
        }
        if (elapsed >= timeoutMs) {
            elapsedMs = static_cast<DWORD>(elapsed);
            return false;
        }
        Sleep(50);
    }
}

std::wstring MakeProfileDir(const std::wstring& scenarioName) {
    wchar_t temp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, temp);
    const std::wstring base = std::wstring(temp) + L"DeskHiderE2E-" + std::to_wstring(GetCurrentProcessId()) +
                              L"-" + scenarioName;
    std::wstring profile = base;
    for (int i = 1; i < 100; ++i) {
        if (GetFileAttributesW(profile.c_str()) == INVALID_FILE_ATTRIBUTES) break;
        profile = base + L"-" + std::to_wstring(i);
    }
    const std::wstring appDir = ProfileAppDir(profile);
    CreateDirectoryW(profile.c_str(), nullptr);
    CreateDirectoryW(appDir.c_str(), nullptr);
    return profile;
}

void RemoveProfileDir(const std::wstring& appDataDir) {
    const std::wstring appDir = ProfileAppDir(appDataDir);
    for (const wchar_t* name : {L"config.ini", L"config.ini.bak", L"config.ini.tmp", L"DeskHider.log",
                                L"shell-state.ini", L"shell-state.ini.tmp"}) {
        DeleteFileW((appDir + L"\\" + name).c_str());
    }
    RemoveDirectoryW(appDir.c_str());
    RemoveDirectoryW(appDataDir.c_str());
}

bool WriteConfig(const std::wstring& appDataDir, const std::wstring& ini) {
    const std::wstring dir = ProfileAppDir(appDataDir);
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring path = dir + L"\\config.ini";
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) return false;
    const unsigned char bom[2] = {0xFF, 0xFE};
    file.write(reinterpret_cast<const char*>(bom), 2);
    file.write(reinterpret_cast<const char*>(ini.data()), static_cast<std::streamsize>(ini.size() * sizeof(wchar_t)));
    return file.good();
}

std::wstring ExeDir() {
    wchar_t path[MAX_PATH] = {};
    const DWORD n = GetModuleFileNameW(nullptr, path, MAX_PATH);
    std::wstring s(path, n);
    const size_t slash = s.find_last_of(L"\\/");
    return slash == std::wstring::npos ? L"." : s.substr(0, slash);
}

std::wstring RepoRoot() {
    std::wstring dir = ExeDir();
    for (int i = 0; i < 2; ++i) {
        const size_t slash = dir.find_last_of(L"\\/");
        if (slash != std::wstring::npos) dir.resize(slash);
    }
    return dir;
}

bool Launch(const std::wstring& exePath, const std::wstring& args, const std::wstring* appDataDir,
            ChildProcess& out) {
    out = ChildProcess{};
    std::wstring oldValue;
    bool hadOld = false;
    SetAppDataEnv(appDataDir, oldValue, hadOld);

    std::wstring cmd = L"\"" + exePath + L"\"";
    if (!args.empty()) cmd += L" " + args;
    std::vector<wchar_t> mutableCmd(cmd.begin(), cmd.end());
    mutableCmd.push_back(L'\0');

    STARTUPINFOW si{sizeof(si)};
    BOOL ok = CreateProcessW(exePath.c_str(), mutableCmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si,
                             &out.pi);
    RestoreAppDataEnv(oldValue, hadOld);
    out.started = ok != FALSE;
    return out.started;
}

bool WaitProcessExit(HANDLE process, DWORD timeoutMs) {
    if (!process) return true;
    return WaitForSingleObject(process, timeoutMs) == WAIT_OBJECT_0;
}

bool IsProcessAlive(HANDLE process) {
    return process && WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
}

void CloseProcess(ChildProcess& process) {
    if (process.pi.hThread) CloseHandle(process.pi.hThread);
    if (process.pi.hProcess) CloseHandle(process.pi.hProcess);
    process = ChildProcess{};
}

bool TerminateAndWait(ChildProcess& process, DWORD timeoutMs) {
    if (!process.started) return true;
    if (IsProcessAlive(process.pi.hProcess)) TerminateProcess(process.pi.hProcess, 1);
    return WaitProcessExit(process.pi.hProcess, timeoutMs);
}

bool RunAndWait(const std::wstring& exePath, const std::wstring& args, const std::wstring* appDataDir,
                DWORD timeoutMs, DWORD& exitCode) {
    ChildProcess p;
    if (!Launch(exePath, args, appDataDir, p)) return false;
    const bool exited = WaitProcessExit(p.pi.hProcess, timeoutMs);
    if (exited) {
        GetExitCodeProcess(p.pi.hProcess, &exitCode);
    } else {
        exitCode = 0xFFFFFFFF;
        TerminateProcess(p.pi.hProcess, 1);
    }
    CloseProcess(p);
    return exited;
}

bool WaitMainWindowGone(DWORD timeoutMs) {
    const ULONGLONG start = GetTickCount64();
    while (FindWindowW(L"DeskHider.MainWindow", nullptr)) {
        if (GetTickCount64() - start >= timeoutMs) return false;
        Sleep(50);
    }
    return true;
}

bool WaitFixtureClosed(DWORD timeoutMs) {
    const ULONGLONG start = GetTickCount64();
    for (;;) {
        if (!FindWindowW(L"DeskHiderFixtureWnd", nullptr)) return true;
        if (GetTickCount64() - start >= timeoutMs) return false;
        Sleep(50);
    }
}

bool CloseFixtureWindows() {
    int closed = 0;
    EnumWindows(EnumFixtureWindows, reinterpret_cast<LPARAM>(&closed));
    return closed > 0;
}

bool SendMouseMove(int dx, int dy) {
    static int direction = 1;
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dx = dx * direction;
    input.mi.dy = dy;
    input.mi.dwFlags = MOUSEEVENTF_MOVE;
    direction = -direction;
    return SendInput(1, &input, sizeof(input)) == 1;
}

bool SendMouseButton(bool down) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = down ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
    return SendInput(1, &input, sizeof(input)) == 1;
}

bool SendXButton(WORD button, bool down) {
    INPUT input{};
    input.type = INPUT_MOUSE;
    // INPUT.mouseData 的低字直接指定 XBUTTON1/XBUTTON2，系统转发到低级钩子时才放到 HIWORD。
    input.mi.mouseData = button;
    input.mi.dwFlags = down ? MOUSEEVENTF_XDOWN : MOUSEEVENTF_XUP;
    return SendInput(1, &input, sizeof(input)) == 1;
}

bool IsSessionLocked() {
    HDESK desktop = OpenInputDesktop(0, FALSE, DESKTOP_READOBJECTS);
    if (!desktop) return true;
    CloseDesktop(desktop);
    return false;
}

UINT ForceRestoreDesktop(const std::wstring& appDataDir, UINT baselineAutoState) {
    // 先还原任务栏自动隐藏模式，再强制显示任务栏窗口；反过来时隐藏中的任务栏可能被自动隐藏策略再次收走。
    APPBARDATA abd{sizeof(abd)};
    abd.lParam = baselineAutoState;
    SHAppBarMessage(ABM_SETSTATE, &abd);
    Sleep(80);
    if (HWND tray = FindWindowW(L"Shell_TrayWnd", nullptr)) ShowWindowAsync(tray, SW_SHOWNOACTIVATE);
    struct RestoreData {
        int count;
    } data{0};
    EnumWindows(
        [](HWND hwnd, LPARAM lp) -> BOOL {
            wchar_t cls[64] = {};
            GetClassNameW(hwnd, cls, static_cast<int>(std::size(cls)));
            if (wcscmp(cls, L"Shell_SecondaryTrayWnd") == 0) {
                ShowWindowAsync(hwnd, SW_SHOWNOACTIVATE);
                reinterpret_cast<RestoreData*>(lp)->count++;
            }
            return TRUE;
        },
        reinterpret_cast<LPARAM>(&data));
    if (HWND lv = FindDesktopListView()) ShowWindowAsync(lv, SW_SHOWNOACTIVATE);
    SystemParametersInfoW(SPI_SETCURSORS, 0, nullptr, 0);
    if (!appDataDir.empty()) DeleteFileW(JournalPath(appDataDir).c_str());
    Sleep(120);
    return QueryTaskbarAutoState();
}

std::string ToUtf8(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr,
                                      nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n, nullptr, nullptr);
    return out;
}

static std::wstring FromUtf8(const std::string& text) {
    if (text.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), n);
    return out;
}

DWORD CountLogErrors(const std::wstring& appDataDir) {
    std::ifstream file(ProfileAppDir(appDataDir) + L"\\DeskHider.log", std::ios::binary);
    DWORD count = 0;
    std::string line;
    while (std::getline(file, line)) {
        if (line.find("[ERROR]") != std::string::npos) ++count;
    }
    return count;
}

std::wstring ReadLogTail(const std::wstring& appDataDir, size_t maxChars) {
    std::ifstream file(ProfileAppDir(appDataDir) + L"\\DeskHider.log", std::ios::binary);
    std::ostringstream ss;
    ss << file.rdbuf();
    std::string text = ss.str();
    if (text.size() > maxChars) text = text.substr(text.size() - maxChars);
    return FromUtf8(text);
}

}  // namespace e2e
