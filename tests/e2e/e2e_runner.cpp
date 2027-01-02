#include "e2e_common.h"

#include <cstdarg>
#include <cstdio>
#include <algorithm>
#include <fstream>
#include <string>
#include <vector>

namespace {

struct ReportEntry {
    std::wstring name;
    bool passed = false;
    DWORD durationMs = 0;
    std::vector<std::wstring> details;
};

struct Runner {
    std::wstring prodExe;
    std::wstring testExe;
    std::wstring fixtureExe;
    std::wstring artifactsDir;
    UINT baselineAutoState = 0;
    bool hadRunning = false;
    std::wstring originalRunningExe;
    std::vector<ReportEntry> reports;
};

std::wstring Fmt(const wchar_t* fmt, ...) {
    wchar_t buf[2048] = {};
    va_list args;
    va_start(args, fmt);
    _vsnwprintf_s(buf, _TRUNCATE, fmt, args);
    va_end(args);
    return buf;
}

void Print(const std::wstring& text) {
    const std::string utf8 = e2e::ToUtf8(text + L"\n");
    fwrite(utf8.data(), 1, utf8.size(), stdout);
    fflush(stdout);
}

std::wstring MakeIni(int idleSeconds, bool enabled = true, bool hideIcons = true, bool hideTaskbar = true,
                     bool skipFullscreen = true, bool skipCovered = true, bool hideCursor = true,
                     const std::wstring& taskbarMode = L"full", const std::wstring& idleInput = L"any",
                     const std::wstring& triggerMouse = L"off", const std::wstring& doubleMouse = L"off",
                     const std::wstring& triggerTarget = L"both", const std::wstring& doubleTarget = L"icons",
                     int doubleClickMs = 250) {
    return Fmt(L"[General]\n"
               L"Enabled=%d\n"
               L"IdleSeconds=%d\n"
               L"HideIconsOnIdle=%d\n"
               L"HideTaskbarOnIdle=%d\n"
               L"SkipFullscreen=%d\n"
               L"SkipWhenScreenCovered=%d\n"
               L"HideCursor=%d\n"
               L"RecoveryTask=0\n"
               L"TaskbarHideMode=%ls\n"
               L"IdleInput=%ls\n"
               L"TriggerTarget=%ls\n"
               L"TriggerCycleOrder=icons,both,taskbar,show\n"
               L"TriggerMouse=%ls\n"
               L"TriggerMouseDouble=%ls\n"
               L"TriggerDoubleTarget=%ls\n"
               L"TriggerDoubleClickMs=%d\n"
               L"[Hotkeys]\n"
               L"Trigger=Ctrl+Alt+X\n"
               L"ToggleAll=Ctrl+Alt+D\n"
               L"ToggleIcons=Ctrl+Alt+I\n"
               L"ToggleTaskbar=Ctrl+Alt+T\n",
               enabled ? 1 : 0, idleSeconds, hideIcons ? 1 : 0, hideTaskbar ? 1 : 0, skipFullscreen ? 1 : 0,
               skipCovered ? 1 : 0, hideCursor ? 1 : 0, taskbarMode.c_str(), idleInput.c_str(),
               triggerTarget.c_str(), triggerMouse.c_str(), doubleMouse.c_str(), doubleTarget.c_str(),
               doubleClickMs);
}

bool HiddenBoth(const e2e::DesktopState& s) {
    return !s.iconsVisible && !s.taskbarsVisible && s.journal.exists && s.journal.cursorHidden;
}

bool VisibleAll(const e2e::DesktopState& s) {
    return s.iconsVisible && s.taskbarsVisible && !s.journal.exists;
}

std::wstring StateText(const e2e::DesktopState& s) {
    LASTINPUTINFO li{sizeof(li)};
    const DWORD idle = GetLastInputInfo(&li) ? static_cast<DWORD>(GetTickCount() - li.dwTime) : 0xFFFFFFFF;
    wchar_t cls[64] = {}, title[64] = {};
    HWND fg = GetForegroundWindow();
    GetClassNameW(fg, cls, 64);
    GetWindowTextW(fg, title, 64);
    return Fmt(L"icons=%d taskbars=%d/%d auto=0x%X journal=%d(iconsHidden=%d taskbar=%ls cursorHidden=%d) sysIdleMs=%lu fg=%ls:%ls",
               s.iconsVisible ? 1 : 0, s.visibleTaskbars, s.totalTaskbars, s.taskbarAutoState,
               s.journal.exists ? 1 : 0, s.journal.iconsHidden ? 1 : 0, s.journal.taskbar.c_str(),
               s.journal.cursorHidden ? 1 : 0, idle, cls, title);
}

struct Scenario {
    Runner& runner;
    std::wstring name;
    std::wstring profile;
    std::wstring exePath;
    e2e::ChildProcess child;
    bool passed = true;
    ULONGLONG startedAt = GetTickCount64();
    std::vector<std::wstring> details;

    Scenario(Runner& r, std::wstring scenarioName) : runner(r), name(std::move(scenarioName)) {}
    ~Scenario() { Cleanup(); }

    void Detail(const std::wstring& text) { details.push_back(text); }

    bool Check(bool condition, const std::wstring& message) {
        if (!condition) {
            passed = false;
            details.push_back(L"FAIL: " + message);
        } else {
            details.push_back(L"PASS: " + message);
        }
        return condition;
    }

    bool StartApp(const std::wstring& ini, bool testBuild, const std::wstring& args = L"--no-tray",
                  bool expectReady = true) {
        exePath = testBuild ? runner.testExe : runner.prodExe;
        profile = e2e::MakeProfileDir(name);
        if (!e2e::WriteConfig(profile, ini)) {
            Check(false, L"写入临时配置失败");
            return false;
        }
        if (!e2e::Launch(exePath, args, &profile, child)) {
            Check(false, L"启动桌面实例失败");
            return false;
        }
        if (!expectReady) return true;
        e2e::DesktopState st;
        DWORD elapsed = 0;
        const bool ready = e2e::WaitFor(
            profile, 4500,
            [](const e2e::DesktopState& s) {
                return FindWindowW(L"DeskHider.MainWindow", nullptr) != nullptr && s.iconsVisible && s.taskbarsVisible;
            },
            st, elapsed);
        if (!ready) {
            Check(false, Fmt(L"启动后 4.5 秒内未进入桌面可见基线: icons=%d taskbar=%d",
                             st.iconsVisible ? 1 : 0, st.taskbarsVisible ? 1 : 0));
            return false;
        }
        return true;
    }

    bool RunCli(const std::wstring& action, DWORD timeoutMs = 5000) {
        DWORD code = 0;
        const bool ok = e2e::RunAndWait(exePath, action, &profile, timeoutMs, code) && code == 0;
        if (!ok) Check(false, Fmt(L"命令 %ls 执行失败 (code=%lu)", action.c_str(), code));
        return ok;
    }

    bool WaitState(const std::function<bool(const e2e::DesktopState&)>& predicate, DWORD timeoutMs,
                   e2e::DesktopState& out, DWORD& elapsedMs) {
        return e2e::WaitFor(profile, timeoutMs, predicate, out, elapsedMs);
    }

    void Cleanup() {
        if (!profile.empty()) {
            if (child.started) {
                if (e2e::IsProcessAlive(child.pi.hProcess)) {
                    DWORD code = 0;
                    e2e::RunAndWait(exePath, L"--exit", &profile, 2000, code);
                    e2e::WaitProcessExit(child.pi.hProcess, 2500);
                    if (e2e::IsProcessAlive(child.pi.hProcess)) e2e::TerminateAndWait(child, 1500);
                }
                e2e::CloseProcess(child);
            }
            e2e::WaitMainWindowGone(2000);
            e2e::ForceRestoreDesktop(profile, runner.baselineAutoState);
        }
    }

    void Finish(bool failed) {
        if (failed) passed = false;
        Cleanup();
        DWORD errors = 0;
        std::wstring tail;
        if (!profile.empty()) {
            errors = e2e::CountLogErrors(profile);
            if (!passed) tail = e2e::ReadLogTail(profile, 6000);
            if (errors > 0) {
                passed = false;
                details.push_back(Fmt(L"FAIL: 日志包含 %lu 条 ERROR", errors));
            }
            if (!passed) {
                const std::wstring logPath = runner.artifactsDir + L"\\" + name + L".log";
                const std::string utf8 = e2e::ToUtf8(tail);
                std::ofstream f(logPath, std::ios::binary | std::ios::trunc);
                f.write(utf8.data(), static_cast<std::streamsize>(utf8.size()));
            }
            e2e::RemoveProfileDir(profile);
            profile.clear();
        }
        ReportEntry entry;
        entry.name = name;
        entry.passed = passed;
        entry.durationMs = static_cast<DWORD>(GetTickCount64() - startedAt);
        entry.details = details;
        runner.reports.push_back(entry);

        Print((passed ? L"[ PASS     ] " : L"[ FAIL     ] ") +
              Fmt(L"%ls (%lu ms)", name.c_str(), entry.durationMs));
        for (const std::wstring& line : details) Print(L"    " + line);
    }
};

// ---------------- 场景 ----------------

void ScenarioAutoHideWakeByMove(Runner& r) {
    Scenario s(r, L"auto_both_wake_by_mouse_move");
    if (!s.StartApp(MakeIni(2), false)) return s.Finish(true);

    e2e::DesktopState st;
    DWORD ms = 0;
    bool ok = s.Check(s.WaitState(HiddenBoth, 5000, st, ms),
                      Fmt(L"空闲 2 秒后图标、任务栏、光标全部隐藏（耗时 %lu ms）", ms));
    if (ok) {
        const ULONGLONG start = GetTickCount64();
        bool done = false;
        int dx = 2;
        DWORD wakeMs = 0;
        while (GetTickCount64() - start < 1800) {
            e2e::SendMouseMove(dx, 0);
            dx = -dx;
            Sleep(55);
            st = e2e::Snapshot(s.profile);
            if (VisibleAll(st)) {
                done = true;
                wakeMs = static_cast<DWORD>(GetTickCount64() - start);
                break;
            }
        }
        s.Check(done && wakeMs <= 1600,
                Fmt(L"仅移动鼠标即可恢复，不点击（耗时 %lu ms，目标 <= 1600 ms）", wakeMs));
        Sleep(350);
        st = e2e::Snapshot(s.profile);
        s.Check(VisibleAll(st), L"恢复后状态稳定，没有再次隐藏或残留状态记录");
    }
    s.Finish(false);
}

struct FixtureProcess {
    e2e::ChildProcess proc;
    bool started = false;

    bool Start(const std::wstring& exe, const std::wstring& mode) {
        started = e2e::Launch(exe, mode, nullptr, proc);
        return started;
    }

    void Stop() {
        if (!started) return;
        e2e::CloseFixtureWindows();
        e2e::WaitFixtureClosed(1000);
        if (e2e::IsProcessAlive(proc.pi.hProcess)) e2e::TerminateAndWait(proc, 1000);
        e2e::CloseProcess(proc);
        started = false;
    }

    ~FixtureProcess() { Stop(); }
};

bool SessionLocked() {
    if (!e2e::IsSessionLocked()) return false;
    wchar_t cls[64] = {}, title[64] = {};
    HWND fg = GetForegroundWindow();
    GetClassNameW(fg, cls, 64);
    GetWindowTextW(fg, title, 64);
    Print(Fmt(L"会话已锁定（前台 %ls: %ls），无法向桌面注入输入；请先解锁桌面后重试。", cls, title));
    return true;
}

void ScenarioButtonsModeIgnoresMove(Runner& r) {
    Scenario s(r, L"buttons_mode_ignores_move_then_click_wakes");
    // 用全屏夹具窗口承接点击，避免向用户当前前台应用发送真实左键点击。
    FixtureProcess fixture;
    if (!fixture.Start(r.fixtureExe, L"fullscreen")) {
        s.Check(false, L"启动点击夹具窗口失败");
        return s.Finish(true);
    }
    Sleep(400);
    // 夹具全屏覆盖时关闭全屏/覆盖保护，才能验证空闲自动隐藏本身。
    if (!s.StartApp(MakeIni(2, true, true, true, false, false, true, L"full", L"buttons"), true)) {
        return s.Finish(true);
    }
    e2e::DesktopState st;
    DWORD ms = 0;
    if (!s.Check(s.WaitState(HiddenBoth, 5000, st, ms), Fmt(L"buttons 模式空闲后隐藏（%lu ms）", ms))) {
        return s.Finish(true);
    }
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 1000) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
    }
    st = e2e::Snapshot(s.profile);
    s.Check(HiddenBoth(st), L"buttons 模式下仅移动鼠标保持隐藏");

    const int cx = GetSystemMetrics(SM_CXSCREEN) / 2;
    const int cy = GetSystemMetrics(SM_CYSCREEN) / 2;
    SetCursorPos(cx, cy);
    Sleep(30);
    e2e::SendMouseButton(true);
    Sleep(25);
    e2e::SendMouseButton(false);
    const DWORD clickStart = GetTickCount();
    const bool woke = s.WaitState(VisibleAll, 1600, st, ms);
    s.Check(woke, Fmt(L"buttons 模式下按键点击后恢复（%lu ms）", static_cast<DWORD>(GetTickCount() - clickStart)));
    fixture.Stop();
    s.Finish(false);
}

void ScenarioOnlyIconsAutoHide(Runner& r) {
    Scenario s(r, L"idle_only_icons_hides_cursor");
    if (!s.StartApp(MakeIni(2, true, true, false), false)) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    const bool hidden = s.WaitState(
        [](const e2e::DesktopState& v) {
            return !v.iconsVisible && v.taskbarsVisible && v.journal.exists && v.journal.cursorHidden;
        },
        5000, st, ms);
    s.Check(hidden, Fmt(L"仅图标隐藏：图标隐藏、任务栏保持显示、光标隐藏（%lu ms，taskbarVisible=%d cursorHidden=%d）",
                        ms, st.taskbarsVisible ? 1 : 0, st.journal.cursorHidden ? 1 : 0));
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 1500 && !s.WaitState(VisibleAll, 50, st, ms)) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
    }
    st = e2e::Snapshot(s.profile);
    s.Check(VisibleAll(st), L"移动鼠标后图标与状态记录恢复: " + StateText(st));
    s.Finish(false);
}

void ScenarioOnlyTaskbarAutoHide(Runner& r) {
    Scenario s(r, L"idle_only_taskbar_hides_cursor");
    if (!s.StartApp(MakeIni(2, true, false, true), false)) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    const bool hidden = s.WaitState(
        [](const e2e::DesktopState& v) {
            return v.iconsVisible && !v.taskbarsVisible && v.journal.exists && v.journal.cursorHidden;
        },
        5000, st, ms);
    s.Check(hidden, Fmt(L"仅任务栏隐藏：图标保持显示、任务栏隐藏、光标隐藏（%lu ms，iconsVisible=%d cursorHidden=%d）",
                        ms, st.iconsVisible ? 1 : 0, st.journal.cursorHidden ? 1 : 0));
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 1500 && !s.WaitState(VisibleAll, 50, st, ms)) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
    }
    st = e2e::Snapshot(s.profile);
    s.Check(VisibleAll(st), L"移动鼠标后任务栏与状态记录恢复: " + StateText(st));
    s.Finish(false);
}

void ScenarioCursorDisabled(Runner& r) {
    Scenario s(r, L"idle_cursor_disabled");
    if (!s.StartApp(MakeIni(2, true, true, true, true, true, false), false)) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    const bool hidden = s.WaitState(
        [](const e2e::DesktopState& v) {
            return !v.iconsVisible && !v.taskbarsVisible && v.journal.exists && !v.journal.cursorHidden;
        },
        5000, st, ms);
    s.Check(hidden, Fmt(L"关闭 HideCursor 后图标和任务栏隐藏，但 cursorHidden=0（%lu ms）", ms));
    s.Check(e2e::ForceRestoreDesktop(s.profile, r.baselineAutoState) == r.baselineAutoState,
            L"测试清理能恢复任务栏自动隐藏状态");
    s.Finish(false);
}

void ScenarioManualToggleAndCursorRehide(Runner& r) {
    Scenario s(r, L"manual_toggle_input_keeps_hidden_then_cursor_rehide");
    // 关闭“空闲时隐藏任务栏”，只让手动隐藏的图标触发“游标空闲后再次隐藏”，避免后台自动把任务栏也隐藏。
    if (!s.StartApp(MakeIni(2, true, true, false), false)) return s.Finish(true);
    if (!s.RunCli(L"--toggle-icons")) return s.Finish(true);

    e2e::DesktopState st;
    DWORD ms = 0;
    bool ok = s.Check(s.WaitState(
                          [](const e2e::DesktopState& v) {
                              return !v.iconsVisible && v.taskbarsVisible && v.journal.exists &&
                                     v.journal.cursorHidden;
                          },
                          1200, st, ms),
                      L"手动切换隐藏图标：任务栏保持显示，光标隐藏");

    const ULONGLONG start = GetTickCount64();
    while (ok && GetTickCount64() - start < 1200) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
        st = e2e::Snapshot(s.profile);
        if (!st.iconsVisible && st.taskbarsVisible && st.journal.exists && !st.journal.cursorHidden) break;
    }
    s.Check(!st.iconsVisible && st.taskbarsVisible && st.journal.exists && !st.journal.cursorHidden,
            L"手动隐藏后输入只唤醒光标，不恢复被手动隐藏的图标: " + StateText(st));

    if (ok) {
        const bool rehidden = s.WaitState(
            [](const e2e::DesktopState& v) {
                return !v.iconsVisible && v.taskbarsVisible && v.journal.exists && v.journal.cursorHidden;
            },
            4500, st, ms);
        s.Check(rehidden, Fmt(L"桌面仍隐藏时再次空闲，光标重新隐藏而图标仍保持隐藏（%lu ms）", ms));
    }
    s.RunCli(L"--restore");
    s.Check(s.WaitState(VisibleAll, 1500, st, ms), L"--restore 恢复图标并清理状态记录");
    s.Finish(false);
}

void ScenarioManualFullInputKeepsHidden(Runner& r) {
    Scenario s(r, L"manual_full_input_keeps_hidden");
    if (!s.StartApp(MakeIni(2, false), false)) return s.Finish(true);
    if (!s.RunCli(L"--toggle-full")) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    s.Check(s.WaitState(HiddenBoth, 1200, st, ms), L"--toggle-full 后图标、任务栏、光标全部隐藏");

    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 700) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
        st = e2e::Snapshot(s.profile);
        if (st.journal.exists && !st.journal.cursorHidden) break;
    }
    s.Check(!st.iconsVisible && !st.taskbarsVisible && st.journal.exists && !st.journal.cursorHidden,
            L"手动全部隐藏后移动鼠标：图标和任务栏保持隐藏，仅光标恢复: " + StateText(st));
    s.RunCli(L"--restore");
    s.Check(s.WaitState(VisibleAll, 1500, st, ms), L"--restore 后全部显示且无状态残留");
    s.Finish(false);
}

void ScenarioRestoreOnExit(Runner& r) {
    Scenario s(r, L"exit_restores_desktop");
    if (!s.StartApp(MakeIni(2, false), false)) return s.Finish(true);
    if (!s.RunCli(L"--toggle-full")) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    if (!s.Check(s.WaitState(HiddenBoth, 1200, st, ms), L"退出前已全部隐藏")) return s.Finish(true);

    DWORD code = 0;
    const bool cliOk = e2e::RunAndWait(s.exePath, L"--exit", &s.profile, 2500, code);
    const bool exited = e2e::WaitProcessExit(s.child.pi.hProcess, 3000);
    const bool gone = e2e::WaitMainWindowGone(2000);
    const bool restored = s.WaitState(VisibleAll, 2000, st, ms);
    s.Check(cliOk && exited && gone, L"--exit 结束实例并关闭主窗口");
    s.Check(restored, L"退出时恢复图标、任务栏并清理状态记录");
    s.Finish(false);
}

void ScenarioTaskbarAutoHide(Runner& r) {
    Scenario s(r, L"taskbar_autohide_mode");
    if (!s.StartApp(MakeIni(2, true, true, true, true, true, true, L"autohide"), false)) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    const bool hidden = s.WaitState(
        [](const e2e::DesktopState& v) {
            return !v.iconsVisible && v.journal.exists && v.journal.taskbar == L"autohide" &&
                   v.journal.cursorHidden && (v.taskbarAutoState & ABS_AUTOHIDE) != 0;
        },
        5000, st, ms);
    s.Check(hidden, Fmt(L"autohide 模式：图标隐藏、系统任务栏自动隐藏生效、记录 Taskbar=autohide（%lu ms）", ms));
    // 系统自动隐藏模式下，任务栏窗口会随 Explorer 自动收起而不可见，不能像完全隐藏模式那样要求窗口保持可见。
    // 用 journal 模式和 ABM_GETSTATE 的 ABS_AUTOHIDE 位确认走的是系统自动隐藏而不是完全隐藏窗口。
    s.Check(st.journal.taskbar == L"autohide" && (st.taskbarAutoState & ABS_AUTOHIDE) != 0,
            L"autohide 模式使用系统自动隐藏而非完全隐藏窗口: " + StateText(st));

    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 1600) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
        st = e2e::Snapshot(s.profile);
        if (st.iconsVisible && !st.journal.exists && st.taskbarAutoState == r.baselineAutoState) break;
    }
    s.Check(st.iconsVisible && !st.journal.exists, L"移动鼠标后图标恢复并清理状态记录: " + StateText(st));
    s.Check(st.taskbarAutoState == r.baselineAutoState,
            Fmt(L"移动鼠标后任务栏自动隐藏状态还原（当前=0x%X 基线=0x%X）", st.taskbarAutoState,
                r.baselineAutoState));
    s.Finish(false);
}

void ScenarioProtectionFixture(Runner& r, const wchar_t* scenarioName, const wchar_t* fixtureMode, int idleSeconds,
                               bool covered) {
    Scenario s(r, scenarioName);
    e2e::ChildProcess fixture;
    if (!e2e::Launch(r.fixtureExe, fixtureMode, nullptr, fixture)) {
        s.Check(false, L"启动测试窗口夹具失败");
        return s.Finish(true);
    }
    Sleep(500);
    const bool fixtureVisible = FindWindowW(L"DeskHiderFixtureWnd", nullptr) != nullptr;
    if (!fixtureVisible) {
        s.Check(false, L"测试窗口夹具未出现");
        e2e::TerminateAndWait(fixture, 1000);
        return s.Finish(true);
    }

    const std::wstring ini = MakeIni(idleSeconds, true, true, true, true, covered);
    if (!s.StartApp(ini, false)) {
        e2e::CloseFixtureWindows();
        e2e::CloseProcess(fixture);
        return s.Finish(true);
    }

    Sleep(static_cast<DWORD>(idleSeconds) * 1000 + 800);
    e2e::DesktopState st = e2e::Snapshot(s.profile);
    s.Check(st.iconsVisible && st.taskbarsVisible && !st.journal.exists,
            Fmt(L"保护窗口存在时超过空闲时间仍不隐藏（%ls）", fixtureMode));

    e2e::CloseFixtureWindows();
    const bool closed = e2e::WaitFixtureClosed(2000);
    e2e::CloseProcess(fixture);
    s.Check(closed, L"测试窗口夹具已关闭");

    DWORD ms = 0;
    s.Check(s.WaitState(HiddenBoth, static_cast<DWORD>(idleSeconds) * 1000 + 3000, st, ms),
            Fmt(L"保护解除后重新计时并自动隐藏（%lu ms）", ms));
    s.Finish(false);
}

void ScenarioCrashRecovery(Runner& r) {
    Scenario s(r, L"crash_watchdog_restores_desktop");
    if (!s.StartApp(MakeIni(2, false), false)) return s.Finish(true);
    if (!s.RunCli(L"--toggle-full")) return s.Finish(true);
    e2e::DesktopState st;
    DWORD ms = 0;
    if (!s.Check(s.WaitState(HiddenBoth, 1200, st, ms), L"强杀前桌面已隐藏")) return s.Finish(true);

    TerminateProcess(s.child.pi.hProcess, 1);
    const bool dead = e2e::WaitProcessExit(s.child.pi.hProcess, 2000);
    s.Check(dead, L"模拟主进程异常终止");
    const bool restored = s.WaitState(VisibleAll, 6000, st, ms);
    s.Check(restored, Fmt(L"守护进程自动恢复图标、任务栏、光标并清理记录（%lu ms）", ms));
    s.Finish(false);
}

void ScenarioDuplicateInstance(Runner& r) {
    Scenario s(r, L"single_instance");
    if (!s.StartApp(MakeIni(2, false), false)) return s.Finish(true);
    e2e::ChildProcess second;
    const bool launched = e2e::Launch(s.exePath, L"--no-tray", &s.profile, second);
    const bool exited = launched && e2e::WaitProcessExit(second.pi.hProcess, 2000);
    DWORD code = 1;
    if (exited) GetExitCodeProcess(second.pi.hProcess, &code);
    s.Check(launched && exited && code == 0, Fmt(L"第二实例立即退出（code=%lu）", code));
    e2e::CloseProcess(second);
    e2e::DesktopState st = e2e::Snapshot(s.profile);
    s.Check(e2e::IsProcessAlive(s.child.pi.hProcess) && FindWindowW(L"DeskHider.MainWindow", nullptr) != nullptr,
            L"首个实例保持运行");
    s.Finish(false);
}

void ScenarioMouseTrigger(Runner& r) {
    Scenario s(r, L"mouse_x2_single_double");
    const std::wstring ini = MakeIni(2, false, true, true, true, true, true, L"full", L"any", L"x2", L"x2", L"icons",
                                     L"taskbar", 180);
    if (!s.StartApp(ini, true)) return s.Finish(true);
    Sleep(300);  // 等待启动初始化和钩子激活完成

    e2e::DesktopState st;
    DWORD ms = 0;
    // 单击 X2：延迟判定后按单击目标隐藏图标
    e2e::SendXButton(2, true);
    Sleep(30);
    e2e::SendXButton(2, false);
    const bool single = s.WaitState(
        [](const e2e::DesktopState& v) {
            return !v.iconsVisible && v.taskbarsVisible && v.journal.exists && v.journal.cursorHidden;
        },
        1200, st, ms);
    s.Check(single, Fmt(L"X2 单击执行单击目标：仅隐藏图标，任务栏保持: %ls", StateText(st).c_str()));

    s.RunCli(L"--restore");
    s.Check(s.WaitState(VisibleAll, 1200, st, ms), L"恢复基线状态");

    // 快速双击 X2：执行双击目标隐藏任务栏，图标保持显示
    e2e::SendXButton(2, true);
    Sleep(20);
    e2e::SendXButton(2, false);
    Sleep(60);
    e2e::SendXButton(2, true);
    Sleep(20);
    e2e::SendXButton(2, false);
    const bool dbl = s.WaitState(
        [](const e2e::DesktopState& v) {
            return v.iconsVisible && !v.taskbarsVisible && v.journal.exists && v.journal.cursorHidden;
        },
        1200, st, ms);
    s.Check(dbl, Fmt(L"X2 双击只执行双击目标：隐藏任务栏、不误触发单击目标（%lu ms）", ms));

    // 触发键之后鼠标移动仍能唤醒光标，没有吞键状态残留
    const ULONGLONG start = GetTickCount64();
    while (GetTickCount64() - start < 900) {
        e2e::SendMouseMove(3, 0);
        Sleep(60);
        st = e2e::Snapshot(s.profile);
        if (st.journal.exists && !st.journal.cursorHidden) break;
    }
    s.Check(st.iconsVisible && !st.taskbarsVisible && st.journal.exists && !st.journal.cursorHidden,
            L"X2 操作后移动鼠标能正常唤醒光标，图标仍显示、任务栏保持手动隐藏: " + StateText(st));
    s.RunCli(L"--restore");
    s.Finish(false);
}

void PrepareGlobal(Runner& r) {
    e2e::CloseFixtureWindows();
    e2e::WaitFixtureClosed(1000);

    HWND hwnd = FindWindowW(L"DeskHider.MainWindow", nullptr);
    if (hwnd) {
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        HANDLE ph = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (ph) {
            wchar_t exe[MAX_PATH] = {};
            DWORD size = MAX_PATH;
            if (QueryFullProcessImageNameW(ph, 0, exe, &size)) {
                r.hadRunning = true;
                r.originalRunningExe = exe;
            }
            CloseHandle(ph);
        }
        const std::wstring exitExe = r.hadRunning ? r.originalRunningExe : r.prodExe;
        DWORD code = 0;
        e2e::RunAndWait(exitExe, L"--exit", nullptr, 2500, code);
        e2e::WaitMainWindowGone(3000);
    }
    // 必须先让正常实例恢复桌面，再读取任务栏自动隐藏基线；隐藏期间 ABM_GETSTATE 会返回不准确的状态。
    Sleep(900);
    r.baselineAutoState = e2e::QueryTaskbarAutoState();
    const UINT afterRestore = e2e::ForceRestoreDesktop(L"", r.baselineAutoState);
    const e2e::DesktopState base = e2e::Snapshot(L"");
    Print(Fmt(L"准备完成: 基线自动隐藏=0x%X 恢复后=0x%X 图标=%d 任务栏=%d", r.baselineAutoState, afterRestore,
              base.iconsVisible ? 1 : 0, base.taskbarsVisible ? 1 : 0));
    Sleep(250);
}

void RestoreGlobal(Runner& r) {
    e2e::CloseFixtureWindows();
    e2e::WaitFixtureClosed(1000);
    e2e::ForceRestoreDesktop(L"", r.baselineAutoState);
    if (r.hadRunning && !r.originalRunningExe.empty()) {
        e2e::ChildProcess p;
        if (e2e::Launch(r.originalRunningExe, L"", nullptr, p)) e2e::CloseProcess(p);
    }
}

std::wstring JsonEscape(const std::wstring& text) {
    std::wstring out;
    for (wchar_t c : text) {
        switch (c) {
            case L'\\': out += L"\\\\"; break;
            case L'"': out += L"\\\""; break;
            case L'\n': out += L"\\n"; break;
            case L'\r': break;
            case L'\t': out += L"\\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    Runner runner;
    const std::wstring dir = e2e::ExeDir();
    runner.prodExe = dir + L"\\DeskHider.exe";
    runner.testExe = dir + L"\\DeskHiderTest.exe";
    runner.fixtureExe = dir + L"\\window_fixture.exe";
    runner.artifactsDir = e2e::RepoRoot() + L"\\tests\\artifacts";

    std::wstring filter;
    for (int i = 1; i < argc; ++i) {
        const std::wstring a = argv[i];
        if (a == L"--filter" && i + 1 < argc) filter = argv[++i];
        else if (a == L"--artifacts" && i + 1 < argc) runner.artifactsDir = argv[++i];
    }
    SYSTEMTIME now{};
    GetLocalTime(&now);
    runner.artifactsDir += Fmt(L"\\%04u%02u%02u-%02u%02u%02u", now.wYear, now.wMonth, now.wDay, now.wHour,
                               now.wMinute, now.wSecond);
    CreateDirectoryW((e2e::RepoRoot() + L"\\tests\\artifacts").c_str(), nullptr);
    CreateDirectoryW(runner.artifactsDir.c_str(), nullptr);

    for (const std::wstring& exe : {runner.prodExe, runner.testExe, runner.fixtureExe}) {
        if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) {
            Print(L"缺少测试依赖: " + exe);
            return 2;
        }
    }

    Print(L"DeskHider E2E 测试开始");
    if (SessionLocked()) return 2;
    PrepareGlobal(runner);
    Print(Fmt(L"基线任务栏自动隐藏状态: 0x%X%s", runner.baselineAutoState,
              runner.hadRunning ? L"（已暂时退出原运行实例）" : L""));

    bool aborted = false;
    auto canRun = [&](const std::wstring& name) { return filter.empty() || name.find(filter) != std::wstring::npos; };
    auto execute = [&](const std::wstring& name, auto&& body) {
        if (aborted || !canRun(name)) return;
        if (SessionLocked()) {
            aborted = true;
            return;
        }
        Print(L"[ RUN      ] " + name);
        body();
    };

    execute(L"auto_both_wake_by_mouse_move", [&] { ScenarioAutoHideWakeByMove(runner); });
    execute(L"buttons_mode_ignores_move_then_click_wakes", [&] { ScenarioButtonsModeIgnoresMove(runner); });
    execute(L"idle_only_icons_hides_cursor", [&] { ScenarioOnlyIconsAutoHide(runner); });
    execute(L"idle_only_taskbar_hides_cursor", [&] { ScenarioOnlyTaskbarAutoHide(runner); });
    execute(L"idle_cursor_disabled", [&] { ScenarioCursorDisabled(runner); });
    execute(L"manual_toggle_input_keeps_hidden_then_cursor_rehide",
            [&] { ScenarioManualToggleAndCursorRehide(runner); });
    execute(L"manual_full_input_keeps_hidden", [&] { ScenarioManualFullInputKeepsHidden(runner); });
    execute(L"exit_restores_desktop", [&] { ScenarioRestoreOnExit(runner); });
    execute(L"taskbar_autohide_mode", [&] { ScenarioTaskbarAutoHide(runner); });
    execute(L"protect_fullscreen", [&] {
        ScenarioProtectionFixture(runner, L"protect_fullscreen", L"fullscreen", 2, false);
    });
    execute(L"protect_covered", [&] {
        ScenarioProtectionFixture(runner, L"protect_covered", L"covered", 2, true);
    });
    execute(L"crash_watchdog_restores_desktop", [&] { ScenarioCrashRecovery(runner); });
    execute(L"single_instance", [&] { ScenarioDuplicateInstance(runner); });
    execute(L"mouse_x2_single_double", [&] { ScenarioMouseTrigger(runner); });

    RestoreGlobal(runner);

    int failed = 0;
    for (const ReportEntry& entry : runner.reports) {
        if (!entry.passed) ++failed;
    }
    const int passed = static_cast<int>(runner.reports.size()) - failed;

    std::wstring txt;
    std::wstring json = L"[\n";
    for (size_t i = 0; i < runner.reports.size(); ++i) {
        const ReportEntry& e = runner.reports[i];
        txt += Fmt(L"%ls %ls (%lu ms)\n", e.passed ? L"PASS" : L"FAIL", e.name.c_str(), e.durationMs);
        for (const std::wstring& d : e.details) txt += L"  " + d + L"\n";
        json += L"  {\"name\":\"" + JsonEscape(e.name) + L"\",\"passed\":" + (e.passed ? L"true" : L"false") +
                Fmt(L",\"durationMs\":%lu,\"details\":[", e.durationMs);
        for (size_t j = 0; j < e.details.size(); ++j) {
            if (j) json += L",";
            json += L"\"" + JsonEscape(e.details[j]) + L"\"";
        }
        json += L"]}";
        if (i + 1 < runner.reports.size()) json += L",";
        json += L"\n";
    }
    json += L"]\n";

    const std::string txtUtf8 = e2e::ToUtf8(txt);
    const std::string jsonUtf8 = e2e::ToUtf8(json);
    std::ofstream((runner.artifactsDir + L"\\summary.txt").c_str(), std::ios::binary | std::ios::trunc)
        .write(txtUtf8.data(), static_cast<std::streamsize>(txtUtf8.size()));
    std::ofstream((runner.artifactsDir + L"\\summary.json").c_str(), std::ios::binary | std::ios::trunc)
        .write(jsonUtf8.data(), static_cast<std::streamsize>(jsonUtf8.size()));

    Print(Fmt(L"测试汇总: %d 通过, %d 失败, 共 %d 项", passed, failed, static_cast<int>(runner.reports.size())));
    if (aborted) Print(L"测试中止: 桌面会话被锁定。");
    Print(L"测试报告: " + runner.artifactsDir + L"\\summary.txt");
    if (aborted) return 2;
    return failed == 0 ? 0 : 1;
}
