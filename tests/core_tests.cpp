// DeskHider 核心逻辑单元测试（纯逻辑，不依赖真实桌面）
#include <cstdio>

#include "../src/Config.h"
#include "../src/Core.h"
#include "../src/Coverage.h"
#include "../src/Hooks.h"
#include "../src/SettingsDialog.h"
#include "../src/Sha256.h"
#include "../src/UpdateChecker.h"
#include "../src/Updater.h"

static int g_fail = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        if (!(cond)) {                                                       \
            std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond);      \
            ++g_fail;                                                        \
        }                                                                    \
    } while (0)

static CoreConfig MakeCfg(uint64_t idleMs = 60000) {
    CoreConfig c;
    c.idleMs = idleMs;
    return c;
}

static void TestIdleTimeoutAutoHide() {
    Core c(0, MakeCfg());
    c.Advance(1000, 0, false);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    c.Advance(59999, 0, false);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    CHECK(c.Taskbar() == Comp::HiddenAuto);
    CHECK(c.AnyHidden());
}

static void TestInputRestoresAuto() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    c.Advance(60500, 60500, false);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    CHECK(c.AutoRestoredWithin(60500, 450));
    CHECK(c.AutoRestoredWithin(60950, 450));
    CHECK(!c.AutoRestoredWithin(60951, 450));
}

static void TestNoRehideWithoutNewInput() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    // 输入恢复后：按新基准重新计时
    c.Advance(60500, 60500, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(70000, 60500, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(120499, 60500, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(120500, 60500, false);
    CHECK(c.Icons() == Comp::HiddenAuto && c.Taskbar() == Comp::HiddenAuto);
}

static void TestSecondInputClearsWakeWindow() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    c.Advance(60500, 60500, false);  // 唤醒
    CHECK(c.AutoRestoredWithin(60500, 450));
    c.Advance(60520, 60520, false);  // 新输入但未触发恢复
    CHECK(!c.AutoRestoredWithin(60520, 450));
}

static void TestManualHidePersistsAcrossInput() {
    Core c(0, MakeCfg());
    c.ToggleIcons();
    CHECK(c.Icons() == Comp::HiddenManual);
    CHECK(c.Taskbar() == Comp::Visible);
    c.Advance(1000, 1000, false);
    CHECK(c.Icons() == Comp::HiddenManual);  // 输入不会恢复手动隐藏
    c.ToggleIcons();
    CHECK(c.Icons() == Comp::Visible);
}

static void TestToggleTaskbar() {
    Core c(0, MakeCfg());
    c.ToggleTaskbar();
    CHECK(c.Taskbar() == Comp::HiddenManual && c.Icons() == Comp::Visible);
    c.ToggleTaskbar();
    CHECK(c.Taskbar() == Comp::Visible);
}

static void TestToggleAll() {
    Core c(0, MakeCfg());
    c.ToggleAll();
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::HiddenManual);
    c.ToggleAll();
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    // 只要有一项隐藏，ToggleAll 就是“恢复全部”
    c.ToggleIcons();
    c.ToggleAll();
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
}

static void TestManualAndAutoCoexist() {
    Core c(0, MakeCfg());
    c.ToggleIcons();  // 手动隐藏图标
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenManual);  // 手动隐藏不被自动隐藏覆盖
    CHECK(c.Taskbar() == Comp::HiddenAuto);
    c.Advance(60500, 60500, false);
    CHECK(c.Icons() == Comp::HiddenManual);  // 输入只恢复自动隐藏的部分
    CHECK(c.Taskbar() == Comp::Visible);
}

static void TestScreenCoverage() {
    const RECT target{0, 0, 1920, 1040};
    // 左右两个分屏窗口完整覆盖工作区
    CHECK(coverage::RectsCover(target, {RECT{0, 0, 960, 1040}, RECT{960, 0, 1920, 1040}}, 0));
    // 四宫格 + 重叠窗口
    CHECK(coverage::RectsCover(target,
                               {RECT{0, 0, 960, 520}, RECT{960, 0, 1920, 520}, RECT{0, 520, 960, 1040},
                                RECT{800, 400, 1920, 1040}},
                               0));
    // 中间有 1 像素空隙不算覆盖
    CHECK(!coverage::RectsCover(target, {RECT{0, 0, 960, 1040}, RECT{961, 0, 1920, 1040}}, 0));
    // 只覆盖一半 / 只有部分区域不算覆盖
    CHECK(!coverage::RectsCover(target, {RECT{0, 0, 960, 1040}}, 0));
    // 边缘 2 像素误差在容差内视为覆盖；缩小容差后不再算
    CHECK(coverage::RectsCover(target, {RECT{0, 0, 960, 1040}, RECT{960, 0, 1918, 1040}}, 2));
    CHECK(!coverage::RectsCover(target, {RECT{0, 0, 960, 1040}, RECT{960, 0, 1918, 1040}}, 0));
    // 空输入
    CHECK(!coverage::RectsCover(target, {}, 2));

    // 分屏铺满：暂停空闲计时与手动切换，退出后重新计时
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false, true);
    CHECK(c.BlockedByApp());
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    c.ToggleIcons();
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(119999, 0, false, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(120000, 0, false, false);
    CHECK(c.Icons() == Comp::HiddenAuto && c.Taskbar() == Comp::HiddenAuto);

    // 关闭分屏铺满保护后按正常空闲触发
    CoreConfig noCover = MakeCfg();
    noCover.skipWhenScreenCovered = false;
    Core c2(0, noCover);
    c2.Advance(60000, 0, false, true);
    CHECK(!c2.BlockedByApp());
    CHECK(c2.Icons() == Comp::HiddenAuto);

    // 关闭全屏保护不影响分屏保护，反之亦然
    CoreConfig noFull = MakeCfg();
    noFull.skipFullscreen = false;
    Core c3(0, noFull);
    c3.Advance(1000, 0, true, false);
    CHECK(!c3.BlockedByApp());
    c3.Advance(2000, 0, false, true);
    CHECK(c3.BlockedByApp());
}

static void TestFullscreenSkipsAutoHide() {
    // 全屏应用运行时：暂停空闲计时，退出全屏后重新计时 60 秒
    Core c(0, MakeCfg());
    c.Advance(60000, 0, true);  // 全屏：基准推进到 60000
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    c.Advance(60500, 0, false);  // 退出全屏，从头计时
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    c.Advance(119999, 0, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(120000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto && c.Taskbar() == Comp::HiddenAuto);

    // 关闭“全屏暂停”开关后，全屏下照常自动隐藏
    CoreConfig noSkip = MakeCfg();
    noSkip.skipFullscreen = false;
    Core c2(0, noSkip);
    c2.Advance(60000, 0, true);
    CHECK(c2.Icons() == Comp::HiddenAuto);
}

static void TestFullscreenBlocksHideActions() {
    Core c(0, MakeCfg());
    c.Advance(100, 100, true);  // 有最大化 / 全屏应用
    CHECK(c.BlockedByApp());
    c.ToggleIcons();
    CHECK(c.Icons() == Comp::Visible);
    c.ToggleTaskbar();
    CHECK(c.Taskbar() == Comp::Visible);
    c.ToggleAll();
    CHECK(!c.AnyHidden());
    c.CycleHide();
    CHECK(!c.AnyHidden());

    // 退出全屏后恢复正常
    c.Advance(200, 100, false);
    CHECK(!c.BlockedByApp());
    c.ToggleIcons();
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::Visible);

    // 全屏期间已存在的隐藏状态：切换操作被暂停（不隐藏也不显示），应急恢复仍可用
    c.Advance(300, 100, true);
    c.ToggleIcons();  // 被阻止，不会恢复
    CHECK(c.Icons() == Comp::HiddenManual);
    c.ToggleAll();
    CHECK(c.Icons() == Comp::HiddenManual);
    c.RestoreAll();
    CHECK(!c.AnyHidden());

    // 关闭“全屏暂停”开关后，全屏下操作不受限制
    CoreConfig noSkip = MakeCfg();
    noSkip.skipFullscreen = false;
    Core c2(0, noSkip);
    c2.Advance(100, 100, true);
    c2.ToggleIcons();
    CHECK(c2.Icons() == Comp::HiddenManual);
}

static void TestPauseRestoresAutoAndFreezes() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    c.SetPaused(60500, true);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    CHECK(c.Paused());
    c.Advance(200000, 100000, false);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    // 继续：重置空闲基准，不会立刻隐藏
    c.SetPaused(200000, false);
    c.Advance(259999, 100000, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(260000, 100000, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
}

static void TestDisableRestoresAuto() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    CoreConfig off = MakeCfg();
    off.enabled = false;
    c.SetConfig(60001, off);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    CHECK(!c.Enabled());
    c.Advance(200000, 0, false);
    CHECK(c.Icons() == Comp::Visible);
    // 重新启用：重置基准，不立刻隐藏
    CoreConfig on = MakeCfg();
    c.SetConfig(300000, on);
    c.Advance(359999, 0, false);
    CHECK(c.Icons() == Comp::Visible);
    c.Advance(360000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
}

static void TestConfigTurnsOffComponentRestoresAuto() {
    Core c(0, MakeCfg());
    c.Advance(60000, 0, false);
    CoreConfig cfg = MakeCfg();
    cfg.hideIconsOnIdle = false;
    c.SetConfig(60001, cfg);
    CHECK(c.Icons() == Comp::Visible);
    CHECK(c.Taskbar() == Comp::HiddenAuto);
    c.SetConfig(60002, MakeCfg());
    c.Advance(60003, 60003, false);
    CoreConfig noTb = MakeCfg();
    noTb.hideTaskbarOnIdle = false;
    c.SetConfig(60004, noTb);
    c.Advance(120004, 60003, false);
    CHECK(c.Icons() == Comp::HiddenAuto);
    CHECK(c.Taskbar() == Comp::Visible);
}

static void TestHideOnlyOneOnIdle() {
    CoreConfig cfg = MakeCfg();
    cfg.hideIconsOnIdle = false;
    Core c(0, cfg);
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::Visible);
    CHECK(c.Taskbar() == Comp::HiddenAuto);
}

static void TestRestoreAllClearsManual() {
    Core c(0, MakeCfg());
    c.ToggleAll();
    CHECK(c.AnyHidden());
    c.RestoreAll();
    CHECK(!c.AnyHidden());
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
}

static void TestHotkeyParse() {
    HotkeySpec hk;
    CHECK(ParseHotkey(L"Ctrl+Alt+D", hk));
    CHECK(hk.mods == (MOD_CONTROL | MOD_ALT) && hk.vk == 'D');
    CHECK(FormatHotkey(hk) == L"Ctrl+Alt+D");

    CHECK(ParseHotkey(L"  ctrl + shift + f5 ", hk));
    CHECK(hk.mods == (MOD_CONTROL | MOD_SHIFT) && hk.vk == VK_F5);
    CHECK(FormatHotkey(hk) == L"Ctrl+Shift+F5");

    CHECK(!ParseHotkey(L"Ctrl+Alt+Win+X", hk));  // msctls_hotkey32 不支持 Win 键，解析阶段拒绝

    CHECK(ParseHotkey(L"Ctrl+Alt+1", hk));
    CHECK(hk.vk == '1');

    CHECK(ParseHotkey(L"", hk));
    CHECK(hk.Empty() && hk.mods == 0);

    CHECK(ParseHotkey(L"Ctrl+Alt+Shift+`", hk));
    CHECK(hk.vk == VK_OEM_3);

    CHECK(!ParseHotkey(L"D", hk));             // 无修饰键
    CHECK(!ParseHotkey(L"Shift+D", hk));       // 仅 Shift 不足以做全局热键
    CHECK(!ParseHotkey(L"Ctrl+Alt+Nope", hk));
    CHECK(!ParseHotkey(L"Ctrl+Alt+", hk));
    CHECK(!ParseHotkey(L"Meta+Alt+D", hk));
    CHECK(!ParseHotkey(L"Ctrl+Alt+F25", hk));

    HotkeySpec hk2{MOD_CONTROL | MOD_ALT | MOD_SHIFT, 'D'};
    CHECK(FormatHotkey(hk2) == L"Ctrl+Alt+Shift+D");
    CHECK(FormatHotkey(HotkeySpec{}) == L"");
}

static void TestMsUntilAutoHide() {
    Core c(0, MakeCfg());
    CHECK(c.MsUntilAutoHide(0) == 60000);
    CHECK(c.MsUntilAutoHide(59999) == 1);
    CHECK(c.MsUntilAutoHide(60000) == 0);
    c.Advance(60000, 0, false);  // 触发自动隐藏后解除武装
    CHECK(c.Icons() == Comp::HiddenAuto);
    CHECK(c.MsUntilAutoHide(60000) == UINT64_MAX);
    c.Advance(60500, 60500, false);  // 输入唤醒并重新武装
    CHECK(c.MsUntilAutoHide(60500) == 60000);
    CHECK(c.MsUntilAutoHide(90000) == 30500);
    c.SetPaused(90000, true);
    CHECK(c.MsUntilAutoHide(90000) == UINT64_MAX);
    c.SetPaused(90000, false);
    CHECK(c.MsUntilAutoHide(90000) == 60000);

    // 全屏期间暂停计时：基准已推进到当前时刻，退出全屏后从头计时
    Core c2(0, MakeCfg());
    c2.Advance(60000, 0, true);
    CHECK(c2.Icons() == Comp::Visible);
    CHECK(c2.MsUntilAutoHide(60000) == 60000);

    // 没有任何可自动隐藏的组件 → 不再计算到点时间
    CoreConfig noneCfg = MakeCfg();
    noneCfg.hideIconsOnIdle = false;
    noneCfg.hideTaskbarOnIdle = false;
    Core c3(0, noneCfg);
    CHECK(c3.MsUntilAutoHide(0) == UINT64_MAX);

    // 两个组件都被手动隐藏 → 无需定时
    Core c4(0, MakeCfg());
    c4.ToggleAll();
    CHECK(c4.MsUntilAutoHide(0) == UINT64_MAX);

    // 关闭总开关
    CoreConfig off = MakeCfg();
    off.enabled = false;
    Core c5(0, off);
    CHECK(c5.MsUntilAutoHide(0) == UINT64_MAX);
}

static void TestCycleHide() {
    Core c(0, MakeCfg());
    // 默认顺序 图标 → 全部隐藏 → 任务栏 → 全部显示
    // 全部显示 → 仅图标隐藏
    c.CycleHide();
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::Visible);
    // 仅图标隐藏 → 全部隐藏（再隐藏任务栏）
    c.CycleHide();
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::HiddenManual);
    // 全部隐藏 → 仅任务栏隐藏（图标恢复）
    c.CycleHide();
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::HiddenManual);
    // 仅任务栏隐藏 → 全部显示
    c.CycleHide();
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    // 回到起点，继续循环
    c.CycleHide();
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::Visible);

    // 从自动隐藏状态进入循环时按当前可见性推进
    Core c2(0, MakeCfg());
    c2.Advance(60000, 0, false);
    CHECK(c2.Icons() == Comp::HiddenAuto && c2.Taskbar() == Comp::HiddenAuto);
    c2.CycleHide();  // 全部隐藏（Both，idx1）→ 下一步 Taskbar：仅隐藏任务栏（图标显示）
    CHECK(c2.Icons() == Comp::Visible && c2.Taskbar() == Comp::HiddenManual);

    // 手动隐藏的循环结果不受输入影响
    Core c3(0, MakeCfg());
    c3.CycleHide();  // 仅图标隐藏（手动）
    c3.Advance(1000, 1000, false);
    CHECK(c3.Icons() == Comp::HiddenManual && c3.Taskbar() == Comp::Visible);
}

static void TestCycleHideCustomOrder() {
    // 自定义顺序 1：全部隐藏 → 全部显示 → 仅图标 → 仅任务栏（循环）
    CoreConfig cfg = MakeCfg();
    cfg.cycleOrder = {CycleStep::Both, CycleStep::Show, CycleStep::Icons, CycleStep::Taskbar};
    Core c(0, cfg);
    c.CycleHide();  // 当前 Show(idx1) → 下一步 Icons：仅隐藏图标
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::Visible);
    c.CycleHide();  // Icons(idx2) → 下一步 Taskbar：仅隐藏任务栏
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::HiddenManual);
    c.CycleHide();  // Taskbar(idx3) → 下一步 Both：全部隐藏
    CHECK(c.Icons() == Comp::HiddenManual && c.Taskbar() == Comp::HiddenManual);
    c.CycleHide();  // Both(idx0) → 下一步 Show：全部显示
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);

    // 自定义顺序 2（反向）：全部显示 → 全部隐藏 → 仅任务栏 → 仅图标
    CoreConfig rev = MakeCfg();
    rev.cycleOrder = {CycleStep::Show, CycleStep::Both, CycleStep::Taskbar, CycleStep::Icons};
    Core c2(0, rev);
    c2.CycleHide();  // Show(idx0) → Both：全部隐藏
    CHECK(c2.Icons() == Comp::HiddenManual && c2.Taskbar() == Comp::HiddenManual);
    c2.CycleHide();  // Both(idx1) → Taskbar：仅任务栏隐藏
    CHECK(c2.Icons() == Comp::Visible && c2.Taskbar() == Comp::HiddenManual);
    c2.CycleHide();  // Taskbar(idx2) → Icons：仅图标隐藏
    CHECK(c2.Icons() == Comp::HiddenManual && c2.Taskbar() == Comp::Visible);
    c2.CycleHide();  // Icons(idx3) → Show：全部显示
    CHECK(c2.Icons() == Comp::Visible && c2.Taskbar() == Comp::Visible);

    // 从自动隐藏状态出发同样按配置顺序推进
    CoreConfig cfg3 = MakeCfg();
    cfg3.cycleOrder = {CycleStep::Both, CycleStep::Show, CycleStep::Icons, CycleStep::Taskbar};
    Core c3(0, cfg3);
    c3.Advance(60000, 0, false);  // 自动隐藏：图标+任务栏都隐藏（对应 Both 步骤）
    c3.CycleHide();               // Both(idx0) → 下一步 Show：全部显示
    CHECK(c3.Icons() == Comp::Visible && c3.Taskbar() == Comp::Visible);
}

static void TestCursorHidden() {
    // 自动隐藏：隐藏桌面时隐藏光标，任意真实输入先恢复光标并恢复正常显示
    Core c(0, MakeCfg());
    CHECK(!c.CursorHidden());
    c.Advance(60000, 0, false);
    CHECK(c.Icons() == Comp::HiddenAuto && c.Taskbar() == Comp::HiddenAuto);
    CHECK(c.CursorHidden());
    c.Advance(61000, 61000, false);
    CHECK(c.Icons() == Comp::Visible && c.Taskbar() == Comp::Visible);
    CHECK(!c.CursorHidden());

    // 手动隐藏：同样隐藏光标；输入只恢复光标，手动隐藏保持，直到再次手动切换
    Core m(0, MakeCfg());
    m.ToggleAll();
    CHECK(m.Icons() == Comp::HiddenManual && m.Taskbar() == Comp::HiddenManual);
    CHECK(m.CursorHidden());
    m.Advance(1000, 1000, false);
    CHECK(!m.CursorHidden());
    CHECK(m.Icons() == Comp::HiddenManual && m.Taskbar() == Comp::HiddenManual);
    CHECK(m.MsUntilAutoHide(1000) == 60000);  // 桌面保持隐藏，到期后再次隐藏光标
    m.Advance(60999, 1000, false);
    CHECK(!m.CursorHidden());
    m.Advance(61000, 1000, false);  // 空闲到期：再次隐藏光标，手动隐藏保持
    CHECK(m.CursorHidden());
    CHECK(m.Icons() == Comp::HiddenManual && m.Taskbar() == Comp::HiddenManual);
    CHECK(m.MsUntilAutoHide(61000) == UINT64_MAX);
    m.Advance(61500, 61500, false);  // 新输入再唤醒光标
    CHECK(!m.CursorHidden());
    CHECK(m.Icons() == Comp::HiddenManual && m.Taskbar() == Comp::HiddenManual);
    m.Advance(121500, 61500, false);
    CHECK(m.CursorHidden());
    m.ToggleAll();  // 再次手动切换恢复全部显示
    CHECK(!m.AnyHidden() && !m.CursorHidden());

    // 前台全屏时不会把唤出的光标再次隐藏；关闭光标开关或总开关也不重藏
    Core fsRe(0, MakeCfg());
    fsRe.ToggleAll();
    fsRe.Advance(1000, 1000, false);
    CHECK(!fsRe.CursorHidden());
    fsRe.Advance(61000, 1000, true);
    CHECK(!fsRe.CursorHidden());
    CoreConfig noCur = MakeCfg();
    noCur.hideCursor = false;
    fsRe.SetConfig(61000, noCur);
    fsRe.Advance(200000, 1000, false);
    CHECK(!fsRe.CursorHidden());
    CoreConfig offRe = MakeCfg();
    offRe.enabled = false;
    Core disRe(0, MakeCfg());
    disRe.ToggleAll();
    disRe.Advance(1000, 1000, false);
    disRe.SetConfig(1000, offRe);
    disRe.Advance(200000, 1000, false);
    CHECK(disRe.Icons() == Comp::HiddenManual && !disRe.CursorHidden());

    // 仅手动隐藏图标：隐藏光标；输入恢复光标但图标仍隐藏；随后空闲自动隐藏任务栏时光标再次隐藏
    Core one(0, MakeCfg());
    one.ToggleIcons();
    CHECK(one.CursorHidden());
    one.Advance(1000, 1000, false);
    CHECK(one.Icons() == Comp::HiddenManual && !one.CursorHidden());
    one.Advance(61000, 1000, false);
    CHECK(one.Icons() == Comp::HiddenManual && one.Taskbar() == Comp::HiddenAuto);
    CHECK(one.CursorHidden());
    one.Advance(62000, 62000, false);
    CHECK(one.Icons() == Comp::HiddenManual && one.Taskbar() == Comp::Visible);
    CHECK(!one.CursorHidden());
    one.ToggleIcons();
    CHECK(!one.AnyHidden() && !one.CursorHidden());

    // 循环隐藏：进入隐藏步骤时隐藏光标，隐藏状态之间切换不反复隐藏，回到全部显示时复位
    Core cyc(0, MakeCfg());
    cyc.CycleHide();  // 仅隐藏图标
    CHECK(cyc.CursorHidden());
    cyc.Advance(1000, 1000, false);
    CHECK(cyc.Icons() == Comp::HiddenManual && !cyc.CursorHidden());
    cyc.CycleHide();  // 全部隐藏
    CHECK(cyc.Icons() == Comp::HiddenManual && cyc.Taskbar() == Comp::HiddenManual);
    CHECK(!cyc.CursorHidden());
    cyc.CycleHide();  // 仅隐藏任务栏
    cyc.CycleHide();  // 全部显示
    CHECK(!cyc.AnyHidden() && !cyc.CursorHidden());

    // 应急恢复 RestoreAll 立即恢复光标
    Core r(0, MakeCfg());
    r.ToggleAll();
    CHECK(r.CursorHidden());
    r.RestoreAll();
    CHECK(!r.CursorHidden());

    // 手动隐藏任务栏同样隐藏光标
    Core t(0, MakeCfg());
    t.ToggleTaskbar();
    CHECK(t.CursorHidden());
    t.ToggleTaskbar();
    CHECK(!t.CursorHidden());

    // 全屏中被阻止的切换不会隐藏光标
    Core fs(0, MakeCfg());
    fs.Advance(1000, 0, true);
    fs.ToggleIcons();
    CHECK(!fs.AnyHidden() && !fs.CursorHidden());

    // 自动隐藏期间关闭自动隐藏开关：恢复显示并还原光标
    Core dis(0, MakeCfg());
    dis.Advance(60000, 0, false);
    CHECK(dis.CursorHidden());
    CoreConfig off = MakeCfg();
    off.enabled = false;
    dis.SetConfig(60000, off);
    CHECK(!dis.AnyHidden() && !dis.CursorHidden());
}

static void TestIdleInputMode() {
    // any 模式任意真实鼠标消息都算活动
    CHECK(hooks::IsMouseActivityMessage(WM_MOUSEMOVE, IdleInputMode::Any));
    CHECK(hooks::IsMouseActivityMessage(WM_LBUTTONDOWN, IdleInputMode::Any));
    CHECK(hooks::IsMouseActivityMessage(WM_LBUTTONUP, IdleInputMode::Any));

    // buttons 模式只认按下和滚轮，移动与抬起不算
    CHECK(!hooks::IsMouseActivityMessage(WM_MOUSEMOVE, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_LBUTTONDOWN, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_RBUTTONDOWN, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_MBUTTONDOWN, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_XBUTTONDOWN, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_MOUSEWHEEL, IdleInputMode::Buttons));
    CHECK(hooks::IsMouseActivityMessage(WM_MOUSEHWHEEL, IdleInputMode::Buttons));
    CHECK(!hooks::IsMouseActivityMessage(WM_LBUTTONUP, IdleInputMode::Buttons));
    CHECK(!hooks::IsMouseActivityMessage(WM_MBUTTONUP, IdleInputMode::Buttons));
}

static void TestDoubleClickMatch() {
    CHECK(hooks::IsDoubleClickMatch(1000, 100, 100, 1200, 100, 100, 500, 4, 4));
    CHECK(hooks::IsDoubleClickMatch(1000, 100, 100, 1500, 102, 102, 500, 4, 4));
    CHECK(!hooks::IsDoubleClickMatch(1000, 100, 100, 1501, 100, 100, 500, 4, 4));
    CHECK(!hooks::IsDoubleClickMatch(1000, 100, 100, 999, 100, 100, 500, 4, 4));
    CHECK(!hooks::IsDoubleClickMatch(1000, 100, 100, 1200, 103, 100, 500, 4, 4));
    CHECK(!hooks::IsDoubleClickMatch(1000, 100, 100, 1200, 100, 103, 500, 4, 4));
    CHECK(!hooks::IsDoubleClickMatch(1000, 100, 100, 1200, 100, 100, 0, 4, 4));
    // 负坐标 / 副屏鼠标位置同样按距离判定
    CHECK(hooks::IsDoubleClickMatch(10, -1900, -10, 410, -1899, -9, 500, 4, 4));
}

static void TestTriggerResolver() {
    using hooks::TriggerAction;
    using hooks::TriggerResolver;
    constexpr UINT kSysMs = 500;

    // 判定参数：同键默认 250ms，可自定义；其他情况沿用系统时间；位置容差至少 ±12px
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::Forward, MouseTrigger::Forward, kSysMs) == 250);
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::Forward, MouseTrigger::Forward, kSysMs, 320) == 320);
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::Forward, MouseTrigger::Forward, kSysMs, 500) == 500);
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::Back, MouseTrigger::Forward, kSysMs) == kSysMs);
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::None, MouseTrigger::Forward, kSysMs) == kSysMs);
    CHECK(hooks::TriggerDoubleClickWindowMs(MouseTrigger::Forward, MouseTrigger::Forward, 100) == 100);
    CHECK(hooks::TriggerDoubleClickHalfSlop(0) == 12);
    CHECK(hooks::TriggerDoubleClickHalfSlop(4) == 12);
    CHECK(hooks::TriggerDoubleClickHalfSlop(50) == 25);

    TriggerResolver r;
    const auto down = [&r](MouseTrigger button, uint64_t tick, int x, int y, bool woke, MouseTrigger single,
                           MouseTrigger dbl, UINT sysMs = 500, int sysW = 4, int sysH = 4) {
        return r.OnDown(button, tick, x, y, woke, single, dbl, sysMs, sysW, sysH);
    };

    // 仅单击：按下立即触发
    {
        auto out = down(MouseTrigger::Forward, 1000, 100, 100, false, MouseTrigger::Forward, MouseTrigger::None);
        CHECK(out.action == TriggerAction::Single && !out.woke);
        CHECK(!r.HasPending());
    }

    // 仅双击：第二次匹配立即触发，间隔使用系统值
    {
        r.Reset();
        CHECK(down(MouseTrigger::Forward, 2000, 100, 100, true, MouseTrigger::None, MouseTrigger::Forward).action ==
              TriggerAction::None);
        auto out = down(MouseTrigger::Forward, 2400, 106, 100, false, MouseTrigger::None, MouseTrigger::Forward);
        CHECK(out.action == TriggerAction::Double && out.woke);
        CHECK(!r.HasPending());
    }

    // 同键单击：等待 250ms + 20ms 缓冲后结算，超时前不触发
    {
        r.Reset();
        auto out = down(MouseTrigger::Forward, 3000, 100, 100, true, MouseTrigger::Forward, MouseTrigger::Forward);
        CHECK(out.action == TriggerAction::None);
        CHECK(r.HasPending());
        CHECK(r.MsUntilFlush(3000) == 270);
        CHECK(r.OnTimer(3269).action == TriggerAction::None);
        CHECK(r.HasPending());
        CHECK(r.MsUntilFlush(3269) == 1);
        out = r.OnTimer(3270);
        CHECK(out.action == TriggerAction::Single && out.woke);
        CHECK(!r.HasPending());
    }

    // 同键双击：250ms 内且位移在 ±12px 容差内立即触发双击，取消待结算单击
    {
        r.Reset();
        down(MouseTrigger::Forward, 4000, 100, 100, true, MouseTrigger::Forward, MouseTrigger::Forward);
        auto out = down(MouseTrigger::Forward, 4250, 112, 88, false, MouseTrigger::Forward, MouseTrigger::Forward);
        CHECK(out.action == TriggerAction::Double && out.woke);
        CHECK(!r.HasPending());
    }
    {
        r.Reset();
        down(MouseTrigger::Forward, 5000, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward);
        auto out = down(MouseTrigger::Forward, 5000 + 251, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward);
        CHECK(out.action == TriggerAction::Single);  // 上一按不构成双击，先结算单击
        CHECK(r.HasPending());                       // 第二按成为新的待判定单击
    }
    // 自定义同键间隔：320ms 内构成双击，超时不构成
    {
        r.Reset();
        CHECK(r.OnDown(MouseTrigger::Forward, 5500, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward, kSysMs,
                       4, 4, 320)
                  .action == TriggerAction::None);
        auto out = r.OnDown(MouseTrigger::Forward, 5820, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward,
                            kSysMs, 4, 4, 320);
        CHECK(out.action == TriggerAction::Double);
        r.Reset();
        r.OnDown(MouseTrigger::Forward, 6010, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward, kSysMs, 4, 4,
                 320);
        out = r.OnDown(MouseTrigger::Forward, 6331, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward, kSysMs,
                       4, 4, 320);
        CHECK(out.action == TriggerAction::Single);
    }
    {
        r.Reset();
        down(MouseTrigger::Forward, 6000, 100, 100, false, MouseTrigger::Forward, MouseTrigger::Forward);
        auto out = down(MouseTrigger::Forward, 6100, 113, 100, false, MouseTrigger::Forward, MouseTrigger::Forward);
        CHECK(out.action == TriggerAction::Single);
        CHECK(r.HasPending());
    }

    // 三连击：前两次构成双击，第三次重新等待后按单击结算
    {
        r.Reset();
        CHECK(down(MouseTrigger::Forward, 7000, 10, 10, false, MouseTrigger::Forward, MouseTrigger::Forward).action ==
              TriggerAction::None);
        CHECK(down(MouseTrigger::Forward, 7100, 10, 10, false, MouseTrigger::Forward, MouseTrigger::Forward).action ==
              TriggerAction::Double);
        CHECK(down(MouseTrigger::Forward, 7200, 10, 10, false, MouseTrigger::Forward, MouseTrigger::Forward).action ==
              TriggerAction::None);
        CHECK(r.OnTimer(7469).action == TriggerAction::None);
        CHECK(r.OnTimer(7470).action == TriggerAction::Single);
    }

    // 抖动去抖：30ms 内重复按下被忽略，不误判为双击，也不重置第一次的等待状态
    {
        r.Reset();
        down(MouseTrigger::Back, 8000, 50, 50, false, MouseTrigger::Back, MouseTrigger::Back);
        auto out = down(MouseTrigger::Back, 8010, 50, 50, false, MouseTrigger::Back, MouseTrigger::Back);
        CHECK(out.action == TriggerAction::None);
        CHECK(r.MsUntilFlush(8010) == 260);
        CHECK(r.OnTimer(8270).action == TriggerAction::Single);
        CHECK(!r.HasPending());
    }

    // 跨按键：按了其他触发键后，双击键之前的第一次按下失效
    {
        r.Reset();
        down(MouseTrigger::Forward, 9000, 10, 10, false, MouseTrigger::Back, MouseTrigger::Forward);
        auto back = down(MouseTrigger::Back, 9100, 20, 20, false, MouseTrigger::Back, MouseTrigger::Forward);
        CHECK(back.action == TriggerAction::Single);
        auto fwd = down(MouseTrigger::Forward, 9200, 10, 10, false, MouseTrigger::Back, MouseTrigger::Forward);
        CHECK(fwd.action == TriggerAction::None);
        CHECK(!r.HasPending());
    }

    // 配置变化 / 关闭触发时 Reset 清空所有序列与去抖记录
    {
        r.Reset();
        down(MouseTrigger::Forward, 10000, 0, 0, false, MouseTrigger::Forward, MouseTrigger::Forward);
        CHECK(r.HasPending());
        r.Reset();
        CHECK(!r.HasPending());
        CHECK(down(MouseTrigger::Forward, 10010, 0, 0, false, MouseTrigger::Forward, MouseTrigger::Forward).action ==
              TriggerAction::None);
        CHECK(r.HasPending());
    }
}

static void TestSettingsLayout() {
    // 工作区足够大时保持显示器原生 DPI
    CHECK(settings_layout::FitDpi(144, 2560, 1400, 16, 53, 640, 656) == 144);
    CHECK(settings_layout::FitDpi(96, 1366, 728, 16, 39, 640, 656) == 96);
    // 高缩放 / 低分辨率下按可用工作区缩小
    CHECK(settings_layout::FitDpi(120, 1366, 728, 16, 40, 640, 656) == 100);
    CHECK(settings_layout::FitDpi(96, 1280, 680, 16, 39, 640, 656) == 93);
    CHECK(settings_layout::FitDpi(144, 1920, 1040, 16, 53, 640, 656) == 144);
    CHECK(settings_layout::FitDpi(96, 800, 560, 16, 39, 640, 656) == 76);
    // 工作区极小也不返回 0
    CHECK(settings_layout::FitDpi(96, 100, 100, 16, 39, 640, 656) == 48);

    // 计算出的有效 DPI 下，客户区（四舍五入）加原生边框不超过工作区
    const struct {
        UINT monitorDpi;
        int workW, workH, frameW, frameH, logicalW, logicalH;
    } fitCases[] = {
        {144, 2560, 1400, 16, 53, 640, 656}, {96, 1366, 768, 16, 39, 640, 656},
        {120, 1366, 728, 16, 40, 640, 656},  {96, 1280, 680, 16, 39, 640, 656},
        {144, 1920, 1040, 16, 53, 640, 656}, {96, 800, 560, 16, 39, 640, 656},
    };
    for (const auto& fc : fitCases) {
        const UINT d = settings_layout::FitDpi(fc.monitorDpi, fc.workW, fc.workH, fc.frameW, fc.frameH, fc.logicalW,
                                              fc.logicalH);
        const int clientW = MulDiv(fc.logicalW, static_cast<int>(d), 96);
        const int clientH = MulDiv(fc.logicalH, static_cast<int>(d), 96);
        CHECK(clientW + fc.frameW <= fc.workW);
        CHECK(clientH + fc.frameH <= fc.workH);
    }

    int x = 0;
    int y = 0;
    settings_layout::CenterInWorkArea(RECT{0, 0, 2560, 1400}, 832, 1054, x, y);
    CHECK(x == 864 && y == 173);
    // 左侧副屏的负坐标不能被挪回主屏
    settings_layout::CenterInWorkArea(RECT{-1920, 0, 0, 1080}, 832, 1054, x, y);
    CHECK(x == -1376 && y == 13);
    // 窗口略大于工作区时贴紧工作区左上角
    settings_layout::CenterInWorkArea(RECT{0, 0, 500, 500}, 600, 600, x, y);
    CHECK(x == 0 && y == 0);
}

static void TestDefaultConfig() {
    AppConfig cfg = DefaultConfig();
    CHECK(cfg.core.enabled && cfg.core.idleMs == 60000);
    CHECK(cfg.core.hideIconsOnIdle && cfg.core.hideTaskbarOnIdle && cfg.core.skipFullscreen);
    CHECK(cfg.core.skipWhenScreenCovered);
    CHECK(cfg.core.hideCursor);
    CHECK(cfg.taskbarMode == TaskbarMode::Full);
    CHECK(cfg.idleInput == IdleInputMode::Any);
    CHECK(cfg.toggleTarget == ToggleTarget::Both);
    CHECK(cfg.mouseTrigger == MouseTrigger::None);
    CHECK(cfg.mouseDoubleTrigger == MouseTrigger::None);
    CHECK(cfg.doubleClickTarget == ToggleTarget::Icons);
    CHECK(cfg.mouseDoubleClickMs == 250);
    CHECK(FormatHotkey(cfg.hkTrigger) == L"Ctrl+Alt+X");
    const std::array<CycleStep, 4> defOrder{CycleStep::Icons, CycleStep::Both, CycleStep::Taskbar, CycleStep::Show};
    CHECK(cfg.core.cycleOrder == defOrder);
    CHECK(FormatHotkey(cfg.hkToggleAll) == L"Ctrl+Alt+D");
    CHECK(FormatHotkey(cfg.hkToggleIcons) == L"Ctrl+Alt+I");
    CHECK(FormatHotkey(cfg.hkToggleTaskbar) == L"Ctrl+Alt+T");
    CHECK(cfg.recoveryTask);
}

static std::wstring ReadIniRaw(const std::wstring& path, const wchar_t* section, const wchar_t* key) {
    wchar_t buf[256] = {};
    GetPrivateProfileStringW(section, key, L"__missing__", buf, static_cast<DWORD>(std::size(buf)), path.c_str());
    return buf;
}

static void WriteIniRaw(const std::wstring& path, const wchar_t* section, const wchar_t* key, const wchar_t* value) {
    WritePrivateProfileStringW(section, key, value, path.c_str());
}

static void TestConfigIo() {
    // 用临时 APPDATA 隔离读写，避免碰用户真实配置
    wchar_t oldAppData[MAX_PATH] = {};
    const DWORD oldLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, MAX_PATH);
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"deskhider_test_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);
    SetEnvironmentVariableW(L"APPDATA", dir.c_str());
    const std::wstring path = dir + L"\\DeskHider\\config.ini";

    // 1) 往返：SaveConfig 后 LoadConfig 得到同一配置
    AppConfig cfg = DefaultConfig();
    cfg.core.enabled = false;
    cfg.core.idleMs = 15000;
    cfg.core.hideTaskbarOnIdle = false;
    cfg.core.skipFullscreen = false;
    cfg.core.skipWhenScreenCovered = false;
    cfg.core.hideCursor = false;
    cfg.taskbarMode = TaskbarMode::AutoHide;
    cfg.idleInput = IdleInputMode::Buttons;
    cfg.toggleTarget = ToggleTarget::Cycle;
    cfg.mouseTrigger = MouseTrigger::Back;
    cfg.mouseDoubleTrigger = MouseTrigger::Forward;
    cfg.doubleClickTarget = ToggleTarget::Taskbar;
    cfg.mouseDoubleClickMs = 320;
    cfg.recoveryTask = false;
    const std::array<CycleStep, 4> order{CycleStep::Taskbar, CycleStep::Show, CycleStep::Icons, CycleStep::Both};
    cfg.core.cycleOrder = order;
    ParseHotkey(L"Ctrl+Shift+Q", cfg.hkTrigger);
    CHECK(SaveConfig(cfg));
    AppConfig loaded;
    LoadConfig(loaded);
    CHECK(!loaded.core.enabled && loaded.core.idleMs == 15000);
    CHECK(!loaded.core.hideTaskbarOnIdle && !loaded.core.skipFullscreen && !loaded.core.hideCursor);
    CHECK(!loaded.core.skipWhenScreenCovered);
    CHECK(loaded.taskbarMode == TaskbarMode::AutoHide);
    CHECK(loaded.idleInput == IdleInputMode::Buttons);
    CHECK(loaded.toggleTarget == ToggleTarget::Cycle);
    CHECK(loaded.mouseTrigger == MouseTrigger::Back);
    CHECK(loaded.mouseDoubleTrigger == MouseTrigger::Forward);
    CHECK(loaded.doubleClickTarget == ToggleTarget::Taskbar);
    CHECK(loaded.mouseDoubleClickMs == 320);
    CHECK(loaded.core.cycleOrder == order);
    CHECK(loaded.hkTrigger == cfg.hkTrigger);
    CHECK(!loaded.recoveryTask);

    // 2) 旧配置迁移：MouseX2* 存在且无新键，开启 X2 时迁移为 Trigger=Ctrl+Alt+X / TriggerMouse=x2，
    //    保存后旧键被删除
    DeleteFileW(path.c_str());
    WriteIniRaw(path, L"General", L"MouseX2", L"1");
    WriteIniRaw(path, L"General", L"MouseX2Target", L"both");
    WriteIniRaw(path, L"General", L"MouseX2CycleOrder", L"icons,both,taskbar,show");
    LoadConfig(loaded);
    CHECK(loaded.mouseTrigger == MouseTrigger::Forward);
    CHECK(FormatHotkey(loaded.hkTrigger) == L"Ctrl+Alt+X");
    CHECK(ReadIniRaw(path, L"General", L"MouseX2") == L"__missing__");
    CHECK(ReadIniRaw(path, L"General", L"TriggerMouse") == L"x2");
    CHECK(ReadIniRaw(path, L"Hotkeys", L"Trigger") == L"Ctrl+Alt+X");

    // 3) 旧配置关闭过 X2：迁移后不启用鼠标触发，触发快捷键保持未绑定
    DeleteFileW(path.c_str());
    WriteIniRaw(path, L"General", L"MouseX2", L"0");
    WriteIniRaw(path, L"General", L"MouseX2Target", L"both");
    LoadConfig(loaded);
    CHECK(loaded.mouseTrigger == MouseTrigger::None);
    CHECK(loaded.hkTrigger.Empty());

    // 4) 新配置删掉 Trigger 行：按未绑定处理，不回退默认值
    WriteIniRaw(path, L"General", L"TriggerTarget", L"both");
    WriteIniRaw(path, L"General", L"TriggerMouse", L"off");
    WriteIniRaw(path, L"Hotkeys", L"Trigger", nullptr);  // 删除整行
    WriteIniRaw(path, L"Hotkeys", L"ToggleAll", L"Ctrl+Alt+D");
    LoadConfig(loaded);
    CHECK(loaded.hkTrigger.Empty());
    CHECK(FormatHotkey(loaded.hkToggleAll) == L"Ctrl+Alt+D");

    // 5) 非法值：Trigger 非法回退默认，TriggerMouse 非法回退不使用，Win 组合键不再接受
    WriteIniRaw(path, L"General", L"TriggerMouse", L"side9");
    WriteIniRaw(path, L"General", L"TriggerMouseDouble", L"side9");
    WriteIniRaw(path, L"General", L"TriggerDoubleTarget", L"cycle");
    WriteIniRaw(path, L"General", L"IdleInput", L"sideways");
    WriteIniRaw(path, L"General", L"TriggerDoubleClickMs", L"20");
    WriteIniRaw(path, L"Hotkeys", L"Trigger", L"Ctrl+Alt+Nope");
    LoadConfig(loaded);
    CHECK(loaded.mouseDoubleClickMs == 250);
    WriteIniRaw(path, L"General", L"TriggerDoubleClickMs", L"999");
    LoadConfig(loaded);
    CHECK(loaded.mouseDoubleClickMs == 250);
    CHECK(loaded.mouseTrigger == MouseTrigger::None);
    CHECK(loaded.mouseDoubleTrigger == MouseTrigger::None);
    CHECK(loaded.doubleClickTarget == ToggleTarget::Icons);
    CHECK(loaded.idleInput == IdleInputMode::Any);
    CHECK(FormatHotkey(loaded.hkTrigger) == L"Ctrl+Alt+X");
    WriteIniRaw(path, L"Hotkeys", L"Trigger", L"Ctrl+Alt+Win+X");
    LoadConfig(loaded);
    CHECK(FormatHotkey(loaded.hkTrigger) == L"Ctrl+Alt+X");

    // 还原环境并清理临时配置
    if (oldLen > 0 && oldLen < MAX_PATH) SetEnvironmentVariableW(L"APPDATA", oldAppData);
    DeleteFileW(path.c_str());
    DeleteFileW((path + L".bak").c_str());
    DeleteFileW((path + L".tmp").c_str());
    RemoveDirectoryW((dir + L"\\DeskHider").c_str());
    RemoveDirectoryW(dir.c_str());
}

static void TestConfigBackupRecovery() {
    wchar_t oldAppData[MAX_PATH] = {};
    const DWORD oldLen = GetEnvironmentVariableW(L"APPDATA", oldAppData, MAX_PATH);
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"deskhider_cfg_bak_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);
    SetEnvironmentVariableW(L"APPDATA", dir.c_str());

    const std::wstring path = ConfigPath();
    const std::wstring backup = path + L".bak";
    AppConfig a = DefaultConfig();
    a.core.idleMs = 12000;
    a.core.enabled = true;
    CHECK(SaveConfig(a));
    AppConfig b = DefaultConfig();
    b.core.idleMs = 34000;
    b.core.enabled = false;
    CHECK(SaveConfig(b));
    CHECK(GetFileAttributesW(backup.c_str()) != INVALID_FILE_ATTRIBUTES);

    // 1) 主文件被截断为 0 字节：回退有效备份
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    AppConfig loaded;
    LoadConfig(loaded);
    CHECK(loaded.core.idleMs == 12000 && loaded.core.enabled);

    // 2) 保存回退得到的配置时，不能把有效备份覆盖成 0 字节
    CHECK(SaveConfig(loaded));
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    CHECK(GetFileAttributesExW(backup.c_str(), GetFileExInfoStandard, &fad));
    CHECK(fad.nFileSizeLow > 0);
    h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    LoadConfig(loaded);
    CHECK(loaded.core.idleMs == 12000 && loaded.core.enabled);

    // 3) 主文件非空但缺少 [General]：同样回退有效备份
    h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, "garbage", 7, &written, nullptr);
        CloseHandle(h);
    }
    LoadConfig(loaded);
    CHECK(loaded.core.idleMs == 12000 && loaded.core.enabled);

    // 4) 主文件与备份均无效：写出默认配置
    DeleteFileW(backup.c_str());
    LoadConfig(loaded);
    CHECK(loaded.core.idleMs == DefaultConfig().core.idleMs);
    CHECK(GetFileAttributesW(path.c_str()) != INVALID_FILE_ATTRIBUTES);

    if (oldLen > 0 && oldLen < MAX_PATH) SetEnvironmentVariableW(L"APPDATA", oldAppData);
    DeleteFileW(path.c_str());
    DeleteFileW(backup.c_str());
    DeleteFileW((path + L".tmp").c_str());
    RemoveDirectoryW((dir + L"\\DeskHider").c_str());
    RemoveDirectoryW(dir.c_str());
}

static void TestUpdaterArguments() {
    CHECK(updater::BuildApplyUpdateCommandLine(1234, L"C:\\a b\\DeskHider.exe", L"C:\\up\\new.exe") ==
          L"\"C:\\up\\new.exe\" --apply-update 1234 \"C:\\a b\\DeskHider.exe\" \"C:\\up\\new.exe\"");

    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring dir = std::wstring(tmp) + L"deskhider_upd_" + std::to_wstring(GetCurrentProcessId());
    CreateDirectoryW(dir.c_str(), nullptr);
    const std::wstring helper = dir + L"\\helper.exe";
    const std::wstring target = dir + L"\\target.exe";
    const std::wstring missing = dir + L"\\missing.exe";
    auto touch = [](const std::wstring& p) {
        HANDLE h = CreateFileW(p.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    };
    touch(helper);
    touch(target);

    CHECK(updater::ValidateApplyUpdate(1, helper, target, helper));
    CHECK(!updater::ValidateApplyUpdate(1, target, target, helper));  // 助手自身路径必须与新 exe 一致
    CHECK(!updater::ValidateApplyUpdate(0, helper, target, helper));
    CHECK(!updater::ValidateApplyUpdate(1, helper, target, target));  // 新 exe 必须是助手自身
    CHECK(!updater::ValidateApplyUpdate(1, helper, missing, helper));  // 目标必须存在
    CHECK(!updater::ValidateApplyUpdate(1, helper, helper, helper));   // 目标与新版本不能相同
    CHECK(!updater::ValidateApplyUpdate(1, helper, dir, helper));      // 目标不能是目录

    DeleteFileW(helper.c_str());
    DeleteFileW(target.c_str());
    RemoveDirectoryW(dir.c_str());
}

static void TestSha256AndUpdateAssets() {
    using namespace update;
    CHECK(ExeAssetName(L"v0.4.1") == L"DeskHider-v0.4.1-win64.exe");
    CHECK(ExeDownloadUrl(L"v0.4.1") ==
          L"https://github.com/chenw34/DeskHider/releases/download/v0.4.1/DeskHider-v0.4.1-win64.exe");
    CHECK(ChecksumsDownloadUrl(L"v0.4.1") ==
          L"https://github.com/chenw34/DeskHider/releases/download/v0.4.1/SHA256SUMS.txt");

    // SHA256("abc") 标准向量
    const std::string sums =
        "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa  other.exe\r\n"
        "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad  *DeskHider-v0.4.1-win64.exe\r\n";
    std::wstring hex;
    CHECK(sha256::ParseSha256Sums(sums, L"DeskHider-v0.4.1-win64.exe", hex));
    CHECK(hex == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(!sha256::ParseSha256Sums(sums, L"DeskHider-v0.4.2-win64.exe", hex));
    CHECK(!sha256::ParseSha256Sums("not-a-valid-file\n", L"other.exe", hex));

    // 文件摘要与标准向量一致
    wchar_t tmp[MAX_PATH] = {};
    GetTempPathW(MAX_PATH, tmp);
    const std::wstring file = std::wstring(tmp) + L"deskhider_sha_" + std::to_wstring(GetCurrentProcessId()) + L".bin";
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, "abc", 3, &written, nullptr);
        CloseHandle(h);
    }
    std::wstring fileHex;
    std::wstring err;
    CHECK(sha256::ComputeFileSha256(file, fileHex, err));
    CHECK(fileHex == L"ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    DeleteFileW(file.c_str());
    CHECK(!sha256::ComputeFileSha256(file, fileHex, err));
    CHECK(!err.empty());
}

static void TestUpdateResultFile() {
    using namespace update;
    const std::wstring path = L"core_tests_update_result.tmp";
    CheckResult in;
    in.ok = true;
    in.hasUpdate = true;
    in.usedFallback = true;
    in.currentVersion = L"0.5.3";
    in.latestVersion = L"v0.6.0";
    in.releaseUrl = L"https://github.com/chenw34/DeskHider/releases/tag/v0.6.0";
    in.error = L"多行\n错误";
    CHECK(WriteCheckResultFile(path, in));
    CheckResult out;
    CHECK(ReadCheckResultFile(path, out));
    CHECK(out.ok == in.ok);
    CHECK(out.hasUpdate == in.hasUpdate);
    CHECK(out.usedFallback == in.usedFallback);
    CHECK(out.currentVersion == in.currentVersion);
    CHECK(out.latestVersion == in.latestVersion);
    CHECK(out.releaseUrl == in.releaseUrl);
    CHECK(out.error == in.error);
    std::remove("core_tests_update_result.tmp");
    out.ok = true;
    out.error = L"stale";
    CHECK(!ReadCheckResultFile(path, out));
    CHECK(!out.ok && out.error.empty());
}

static void TestUpdateLogic() {
    using namespace update;
    CHECK(CompareVersions(L"0.3.0", L"v0.3.0") == 0);
    CHECK(CompareVersions(L"0.3.0", L"0.10.0") == -1);
    CHECK(CompareVersions(L"v1.0", L"1.0.0") == 0);
    CHECK(CompareVersions(L"1.2.3", L"1.2.2") == 1);
    CHECK(CompareVersions(L"0.3.0-beta", L"0.3.0") == 0);  // 非法格式按无效处理，不视为新版本

    ReleaseInfo info;
    const std::string json =
        "{ \"url\": \"https://api.github.com/x\", \"assets\": [{\"tag_name\":\"nested\"}], "
        "\"html_url\": \"https://github.com/chenw34/DeskHider/releases/tag/v0.3.0\", "
        "\"tag_name\": \"v0.3.0\" }";
    CHECK(ParseLatestReleaseJson(json, info));
    CHECK(info.tagName == L"v0.3.0");
    CHECK(info.htmlUrl == L"https://github.com/chenw34/DeskHider/releases/tag/v0.3.0");

    ReleaseInfo escaped;
    const std::string escapedJson =
        "{\"tag_name\":\"v0.4.0\",\"html_url\":"
        "\"https:\\/\\/github.com\\/chenw34\\/DeskHider\\/releases\\/tag\\/v0.4.0\"}";
    CHECK(ParseLatestReleaseJson(escapedJson, escaped));
    CHECK(escaped.tagName == L"v0.4.0");
    CHECK(escaped.htmlUrl == L"https://github.com/chenw34/DeskHider/releases/tag/v0.4.0");
    CHECK(!ParseLatestReleaseJson("{\"tag_name\":\"v0.4.0\"}", escaped));
    CHECK(!ParseLatestReleaseJson("not json", escaped));

    ReleaseInfo loc;
    CHECK(ParseLatestReleaseLocation(L"https://github.com/chenw34/DeskHider/releases/tag/v0.4.1", loc));
    CHECK(loc.tagName == L"v0.4.1");
    CHECK(loc.htmlUrl == L"https://github.com/chenw34/DeskHider/releases/tag/v0.4.1");
    CHECK(ParseLatestReleaseLocation(L"https://github.com/chenw34/DeskHider/releases/tag/v0.4.1?x=1#top\r\n", loc));
    CHECK(loc.tagName == L"v0.4.1");
    CHECK(!ParseLatestReleaseLocation(L"https://evil.example/chenw34/DeskHider/releases/tag/v0.4.1", loc));
    CHECK(!ParseLatestReleaseLocation(L"https://github.com/other/DeskHider/releases/tag/v0.4.1", loc));
    CHECK(!ParseLatestReleaseLocation(L"https://github.com/chenw34/DeskHider/releases/tag/", loc));
    CHECK(!ParseLatestReleaseLocation(L"https://github.com/chenw34/DeskHider/releases/tag/v0.4.1/extra", loc));
}

int main() {
    TestIdleTimeoutAutoHide();
    TestInputRestoresAuto();
    TestNoRehideWithoutNewInput();
    TestSecondInputClearsWakeWindow();
    TestManualHidePersistsAcrossInput();
    TestToggleTaskbar();
    TestToggleAll();
    TestManualAndAutoCoexist();
    TestScreenCoverage();
    TestFullscreenSkipsAutoHide();
    TestFullscreenBlocksHideActions();
    TestPauseRestoresAutoAndFreezes();
    TestDisableRestoresAuto();
    TestConfigTurnsOffComponentRestoresAuto();
    TestHideOnlyOneOnIdle();
    TestRestoreAllClearsManual();
    TestHotkeyParse();
    TestMsUntilAutoHide();
    TestCycleHide();
    TestCycleHideCustomOrder();
    TestCursorHidden();
    TestIdleInputMode();
    TestDoubleClickMatch();
    TestTriggerResolver();
    TestSettingsLayout();
    TestDefaultConfig();
    TestConfigIo();
    TestConfigBackupRecovery();
    TestUpdateLogic();
    TestUpdateResultFile();
    TestSha256AndUpdateAssets();
    TestUpdaterArguments();

    if (g_fail == 0) {
        std::printf("core_tests: ALL PASSED\n");
        return 0;
    }
    std::printf("core_tests: %d FAILED\n", g_fail);
    return 1;
}
