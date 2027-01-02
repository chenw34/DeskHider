#pragma once

#include <windows.h>

#include <functional>
#include <string>

namespace e2e {

struct Journal {
    bool exists = false;
    bool iconsHidden = false;
    std::wstring taskbar;
    bool cursorHidden = false;
};

struct DesktopState {
    bool iconsVisible = false;
    bool taskbarsVisible = false;
    int visibleTaskbars = 0;
    int totalTaskbars = 0;
    UINT taskbarAutoState = 0;
    Journal journal;
};

struct ChildProcess {
    PROCESS_INFORMATION pi{};
    bool started = false;
};

DesktopState Snapshot(const std::wstring& appDataDir);
UINT QueryTaskbarAutoState();
bool IsSessionLocked();

bool WaitFor(const std::wstring& appDataDir, DWORD timeoutMs,
             const std::function<bool(const DesktopState&)>& predicate, DesktopState& out, DWORD& elapsedMs);

std::wstring MakeProfileDir(const std::wstring& scenarioName);
void RemoveProfileDir(const std::wstring& appDataDir);
bool WriteConfig(const std::wstring& appDataDir, const std::wstring& ini);

std::wstring ExeDir();
std::wstring RepoRoot();

bool Launch(const std::wstring& exePath, const std::wstring& args, const std::wstring* appDataDir,
            ChildProcess& out);
bool RunAndWait(const std::wstring& exePath, const std::wstring& args, const std::wstring* appDataDir,
                DWORD timeoutMs, DWORD& exitCode);
bool WaitProcessExit(HANDLE process, DWORD timeoutMs);
bool IsProcessAlive(HANDLE process);
void CloseProcess(ChildProcess& process);
bool TerminateAndWait(ChildProcess& process, DWORD timeoutMs);

bool WaitMainWindowGone(DWORD timeoutMs);
bool WaitFixtureClosed(DWORD timeoutMs);
bool CloseFixtureWindows();

bool SendMouseMove(int dx, int dy);
bool SendMouseButton(bool down);
bool SendXButton(WORD button, bool down);

UINT ForceRestoreDesktop(const std::wstring& appDataDir, UINT baselineAutoState);
DWORD CountLogErrors(const std::wstring& appDataDir);
std::wstring ReadLogTail(const std::wstring& appDataDir, size_t maxChars);
std::string ToUtf8(const std::wstring& text);

}  // namespace e2e
