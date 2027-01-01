# DeskHider

原生 Win32 C++17 编写的 Windows 10/11 桌面净化工具：**无操作一段时间后自动隐藏桌面图标与任务栏**，也可以用**可配置的快捷切换快捷键 / 全局快捷键**随时隐藏与恢复，完整露出 Wallpaper Engine 等动态壁纸。单文件 exe、静态链接 CRT、零第三方依赖、常驻托盘。

## 功能特性

- **空闲自动隐藏**：鼠标、键盘均无操作达到设定时长后，自动隐藏桌面图标与任务栏。时间在设置窗口按 **分 + 秒** 两个输入框填写（0–1440 分、0–59 秒，总时长 1 秒–24 小时，默认 1 分 0 秒）。空闲计时以最后一次真实输入的毫秒时间戳为准，定时器精确设到到期时刻（平时 500 ms 巡检，临近到期改为按剩余毫秒触发），到期即触发，误差仅为系统定时器精度（实测 < 30 ms），不是靠固定轮询凑秒。
- **隐藏桌面时同时隐藏鼠标光标（可选，默认开启）**：图标或任务栏处于隐藏状态（空闲自动隐藏，或快捷键 / 托盘手动隐藏）期间，把系统光标临时替换为空白光标，画面彻底干净；鼠标移动或按下键盘时立刻还原光标（手动隐藏的图标 / 任务栏不会因此恢复），恢复全部显示、暂停、关闭开关或退出时也会还原。按键抬起和按住不放产生的重复 keydown 不计入输入，松开触发隐藏的快捷键不会把光标带回来；桌面仍处于隐藏状态（例如手动隐藏的图标 / 任务栏）时，光标被唤出后无操作再次达到“无操作时间”，会再次自动隐藏光标，桌面保持隐藏。
- **全屏或最大化应用时暂停所有隐藏**：只要存在任意可见的应用窗口处于最大化状态，或窗口可见边界（DWM 真实边界）铺满所在显示器（F11 全屏、无边框全屏游戏、视频全屏等）——**不要求它是前台窗口，后台挂着的最大化 Edge/IDE 也算**——就暂停一切隐藏操作：空闲计时冻结不累计、自动隐藏不触发、触发快捷键 / 全局快捷键 / 托盘的隐藏与切换都不生效，避免有应用最大化时任务栏被藏掉。应急恢复 `Ctrl+Alt+Shift+D` 仍可用。关闭 / 最小化该窗口后从零重新计时（可在设置里关闭此项）。
- **两种触发方式**
  - **快捷切换触发键**：键盘触发快捷键（默认 `Ctrl+Alt+X`）和鼠标触发按键（不使用 / 中键 / X1 后退 / X2 前进，默认不使用）都在设置窗口或配置文件中修改，两者可同时生效，任一触发即可。按下即切换所选目标——**桌面图标 / 任务栏 / 两者（默认两者）/ 循环隐藏**（默认顺序：仅隐藏图标 → 全部隐藏 → 仅隐藏任务栏 → 全部显示，即「先逐步隐藏、再逐步恢复」；**顺序可在设置窗口或配置文件中自定义**）；自动隐藏时按一下只负责唤醒桌面，不会再次隐藏。选中鼠标按键时按下即由低级鼠标钩子拦截并吞掉对应的抬起消息（中键不再触发自动滚动，X1/X2 不再前进 / 后退）；程序暂停或处于“全屏或最大化应用暂停”期间不再拦截，鼠标按键照常交给当前应用。
  - **全局快捷键**（默认 `Ctrl+Alt+D` 切换全部、`Ctrl+Alt+I` 切换图标、`Ctrl+Alt+T` 切换任务栏），可在设置窗口或配置文件中修改；若快捷键被其他程序占用，托盘气泡会给出提示。
  - **应急恢复**：`Ctrl+Alt+Shift+D` 固定不可改，任意隐藏状态下（包括暂停、手动隐藏）一键恢复全部显示。
  - 托盘左键单击切换桌面图标；右键菜单可启用/暂停、立即隐藏、设置、开机自启、打开配置、退出。
- **两种任务栏隐藏模式**（设置或配置文件切换）
  - `full` 彻底隐藏：直接隐藏 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd`（主屏 + 所有副屏任务栏，含开始按钮、托盘、时钟），并通过 `SetWinEventHook(EVENT_OBJECT_SHOW)` 守护防止任务栏被系统通知或焦点切换弹回。**不使用任何遮罩**，动态壁纸完整可见。
  - `autohide` 系统自动隐藏：通过 `ABM_SETSTATE` 打开系统“自动隐藏任务栏”，鼠标滑到屏幕边缘仍可唤出；程序退出或恢复时还原启动前的任务栏状态。
- **与 Wallpaper Engine / Lively 等动态壁纸兼容**：只操作 `SysListView32`（桌面图标列表）与任务栏窗口本身；动态壁纸所在的 `WorkerW` / `Progman` 完全不动；图标列表按 `Progman → SHELLDLL_DefView → SysListView32` 与任意顶层窗口下的 `SHELLDLL_DefView` 两级动态发现，兼容壁纸软件把 `SHELLDLL_DefView` 移入 `WorkerW` 的窗口结构。不重启 Explorer、不改注册表壁纸项、不删任何文件。
- **真实输入检测（免疫伪输入）**：`WH_MOUSE_LL` + `WH_KEYBOARD_LL` 只统计**非注入**的键鼠事件（过滤 `LLMHF_INJECTED` / `LLKHF_INJECTED`），加速器 / 网盘的定时保活注入骗不过空闲计时；钩子回调只做原子写与 `PostMessage`，不阻塞系统输入。钩子安装失败时自动回退到 `GetLastInputInfo`。
- **低开销**：无后台线程，空闲时约 9.3 MB 工作集 / 2.2 MB 私有内存、约 130 句柄；500 ms 事件驱动巡检 + 到期精确触发；Explorer 重启后自动重建托盘图标并重新套用隐藏状态。
- **安全恢复**：正常退出、注销、关机时自动恢复图标与任务栏；设置窗口打开期间冻结自动隐藏。

## 行为规则

| 场景 | 行为 |
|---|---|
| 空闲超时自动隐藏（HiddenAuto） | 任意真实键鼠输入到来时立即恢复，并重新开始计时 |
| 快捷键 / 触发快捷键 / 托盘手动隐藏（HiddenManual） | 不受输入影响，再次手动切换才恢复 |
| 空闲超时触发时某组件已被手动隐藏 | 手动隐藏保持原样，只自动隐藏仍可见的组件 |
| 从自动隐藏被输入唤醒的那次按键 / 点击 | 只负责唤醒，**不会**当成快捷键再次把桌面隐藏 |
| 手动暂停 / 关闭自动隐藏 | 立即恢复“自动隐藏”的组件；恢复启用后重置计时基准，不会马上又隐藏 |
| 存在全屏或最大化的可见应用窗口（`SkipFullscreen=1`） | 暂停所有隐藏：空闲计时冻结不累计、自动隐藏不触发、触发快捷键 / 全局快捷键 / 托盘的隐藏与切换全部不生效（应急恢复 `Ctrl+Alt+Shift+D` 与 `--restore` 仍可用）；不要求该窗口在前台。全部退出最大化 / 最小化后从零重新计时。关闭该选项后不受任何限制（此时鼠标触发键也照常拦截） |
| 图标或任务栏处于隐藏状态（自动或手动）且 `HideCursor=1` | 系统光标替换为空白光标；鼠标移动或按下键盘时先还原光标（不改变隐藏状态，手动隐藏仍需再次手动切换恢复）；桌面保持隐藏时，无操作再次达到无操作时间会重新隐藏光标；恢复全部显示、暂停、关闭开关或退出时也还原 |
| 快捷切换循环模式（`TriggerTarget=cycle`） | 按 `TriggerCycleOrder` 配置的顺序推进：每次按下，从“当前可见性对应的步骤”走到顺序中的下一步（循环）。默认顺序 `icons,both,taskbar,show` 即 全部显示 → 仅隐藏图标 → 全部隐藏 → 仅隐藏任务栏 → 全部显示（先逐个隐藏，再逐个恢复；每次实际动作依次为：隐藏图标 → 隐藏任务栏 → 显示图标 → 显示任务栏）；任意排列都构成完整 4 步循环（循环产生的隐藏属于手动隐藏，输入不会恢复；自动隐藏状态按“当前隐藏的组件”对应到同一步骤） |

## 快速使用

从 `dist\DeskHider.exe` 双击运行（首次运行会写出默认配置到 `%APPDATA%\DeskHider\config.ini`），右下角托盘出现图标即开始工作。不想要了：右键托盘 → 退出（恢复全部显示）。

## 托盘菜单

```
启用空闲自动隐藏      [勾选]
暂停自动隐藏          [勾选]
─────────────
隐藏桌面图标 / 显示桌面图标
隐藏任务栏 / 显示任务栏
隐藏全部（图标+任务栏） / 恢复全部
─────────────
设置...
开机自启              [勾选]
打开配置文件
─────────────
退出（恢复全部显示）
```

鼠标悬停托盘图标可见实时状态：`DeskHider｜图标:显示 任务栏:显示`、`已暂停`、`自动隐藏已关闭`、`部分快捷键注册失败` 等。

## 设置窗口

![设置窗口预览（150% 缩放，Windows 10 22H2）](docs/settings-preview.png)

托盘右键 → 设置...：Win32 原生对话框，启用 Common Controls v6 视觉样式（现代主题控件：圆角下拉框、悬停/焦点态复选框与按钮），使用系统消息字体，按所在显示器的 DPI（Per-Monitor V2）等比缩放整个布局，1.5 倍缩放下不再出现文字截断或重叠。分三组：

- **空闲自动隐藏**：总开关、无操作时间（**分 + 秒** 两个右对齐数字框，如 `1 分 0 秒`；上限 `1440 分`，总时长至少 1 秒）、空闲时隐藏桌面图标 / 任务栏、任务栏隐藏方式、`全屏或最大化时暂停所有隐藏`、`隐藏桌面时同时隐藏鼠标光标`（两项与上一行并排；光标开关同时作用于手动隐藏，不随“启用空闲自动隐藏”置灰）。取消勾选“启用空闲自动隐藏”时，该组其余相关控件自动置灰。
- **快捷切换**：“触发快捷键”录制框（默认 `Ctrl+Alt+X`）+ “鼠标按键”下拉框（`不使用` / `中键` / `X1（后退侧键）` / `X2（前进侧键）`，默认不使用），两者可同时生效，任一触发即可；都未设置时下方“按下时切换”下拉框置灰。“按下时切换”下拉框：`隐藏 / 显示桌面图标和任务栏（默认）`、`仅隐藏 / 显示桌面图标`、`仅隐藏 / 显示任务栏`、`循环隐藏：按下方顺序循环切换`。其下方“循环顺序：”一行用 4 个下拉框 + 箭头展示第 1→4 步（`图标` / `任务栏` / `全部隐藏` / `全部显示`），**仅当已设置触发快捷键且目标选择“循环隐藏”时可编辑**，其余情况自动置灰；四步必须各出现一次，重复时点“确定”会提示并聚焦到重复的那一格。
- **全局快捷键**：三个系统热键录制框（在框内直接按下组合键录制，清空即取消绑定；至少需要 Ctrl 或 Alt 之一，Shift 可附加，不支持 Win 键；多个功能（含快捷切换）不能设置相同快捷键，也不能与应急恢复键冲突），下方灰字提示应急恢复 `Ctrl+Alt+Shift+D`。
- 底部按钮：**恢复默认**（一键还原默认配置，点“确定”前不落盘）、**确定**（校验数值与热键，不合法会提示并聚焦到对应输入框）、**取消**。说明文字使用灰色小字并自动换行，与可交互控件区分。

## 配置文件

位置：`%APPDATA%\DeskHider\config.ini`（首次运行自动生成）。

```ini
[General]
Enabled=1              ; 空闲自动隐藏总开关
IdleSeconds=60         ; 无操作多少秒后自动隐藏（1–86400；设置窗口按“分+秒”填写，写盘仍为总秒数）
HideIconsOnIdle=1      ; 空闲时隐藏桌面图标
HideTaskbarOnIdle=1    ; 空闲时隐藏任务栏
SkipFullscreen=1       ; 存在最大化或全屏铺满显示器的可见应用窗口时暂停所有隐藏操作与空闲计时（退出后重新计时）
HideCursor=1           ; 隐藏桌面（自动 / 手动）期间同时隐藏鼠标光标，移动鼠标或按键后还原，桌面保持隐藏时无操作达无操作时间后再次隐藏（兼容旧键名 HideCursorOnIdle）
TaskbarHideMode=full   ; full=彻底隐藏（完全露出壁纸）；autohide=系统自动隐藏（滑边缘唤出）
TriggerTarget=both     ; 快捷切换目标：both=图标+任务栏（默认）；icons=仅图标；taskbar=仅任务栏；cycle=循环隐藏
TriggerMouse=off       ; 快捷切换的鼠标触发键：off=不使用（默认）；middle=中键；x1=后退侧键；x2=前进侧键（与键盘快捷键并存）
TriggerCycleOrder=icons,both,taskbar,show  ; 循环隐藏的执行顺序（四个步骤的排列，逗号分隔）
                       ; 可选步骤：icons=仅隐藏图标；taskbar=仅隐藏任务栏；both=全部隐藏；show=全部显示
                       ; 必须各出现一次，顺序任意（如 icons,taskbar,both,show）；非法或重复时回退默认顺序

[Hotkeys]
Trigger=Ctrl+Alt+X         ; 快捷切换键盘触发快捷键；留空=只靠鼠标按键或完全不启用（旧配置的 MouseX2* 键会在首次加载时自动迁移并删除）
ToggleAll=Ctrl+Alt+D       ; 切换全部（图标 + 任务栏）；留空=不绑定
ToggleIcons=Ctrl+Alt+I     ; 切换桌面图标
ToggleTaskbar=Ctrl+Alt+T   ; 切换任务栏
```

快捷键格式：`Ctrl+Alt+Shift+<键>` 的任意组合，修饰键至少包含 Ctrl 或 Alt 之一，Shift 可附加（不支持 Win 键）；`<键>` 支持 `A-Z`、`0-9`、`F1-F24`、`Space`、`Tab`、`Enter`、`Esc`、`Insert`、`Delete`、`Home`、`End`、`PageUp`、`PageDown`、`Left/Right/Up/Down`、`Pause`、`PrintScreen`、`Backspace`、`` ` `` 等。`Trigger` 值非法时回退默认 `Ctrl+Alt+X`；新配置中删除 `Trigger` 整行按“未绑定”处理（不回退默认）；旧配置（存在 `MouseX2*` 键）缺少 `Trigger` 时按旧 `MouseX2` 开关决定是否启用默认 `Ctrl+Alt+X`。手动改完配置文件后，托盘右键 → 退出再重新运行生效（或通过设置窗口修改即时生效）。

## 命令行

```
DeskHider.exe                 启动并常驻托盘
DeskHider.exe --no-tray       不显示托盘图标运行
DeskHider.exe --settings      启动后直接打开设置窗口
DeskHider.exe --restore       恢复图标、任务栏、自动隐藏设置与光标（有运行实例时转发，无实例时直接恢复残留状态）
DeskHider.exe --toggle-icons  切换桌面图标
DeskHider.exe --toggle-taskbar 切换任务栏
DeskHider.exe --toggle-full   切换全部（图标 + 任务栏）
DeskHider.exe --exit          恢复全部显示并退出已运行实例
DeskHider.exe --help          显示帮助
```

命令行指令通过单实例互斥体 + `FindWindow` 转发给已运行实例的隐藏消息窗口；没有运行中的实例时，`--restore` 会直接按状态日志恢复上次被强杀 / 崩溃留下的隐藏任务栏、桌面图标、系统自动隐藏设置与系统光标，其余切换 / 退出类命令直接退出。

## 从源码构建

环境要求：Windows 10/11 x64 + Visual Studio 2022（勾选“使用 C++ 的桌面开发”，含 MSVC v143 与 Windows 10/11 SDK；CMake 用 VS 自带或系统安装均可）。

```powershell
powershell -ExecutionPolicy Bypass -File .\build.ps1
```

脚本自动完成：CMake 配置 → Release 编译（`/MT` 静态 CRT，单文件 exe）→ 运行 `core_tests.exe` → 复制到 `dist\DeskHider.exe`。也可以直接执行：

```
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --parallel
build\Release\core_tests.exe
```

## 版本发布（CI / Release）

- 版本号在 `CMakeLists.txt` 的 `project(DeskHider VERSION x.y.z ...)` 中维护，`resource.rc.in` 会把它写入 exe 的版本资源（文件属性 → 详细信息可见）。
- `.github/workflows/ci.yml`：推送 `master` 和提交 PR 时在 `windows-latest` 上执行 `build.ps1`（CMake Release 编译 + `core_tests` 单测）。
- `.github/workflows/release.yml`：推送 `v*` 标签（如 `v0.1.0`）时自动构建、跑单测、打包 `DeskHider-v0.1.0-win64.zip`（含 `DeskHider.exe`、`README.md`、`LICENSE`、`docs/settings-preview.png`）并创建 GitHub Release。
- 发版步骤：修改 `CMakeLists.txt` 的版本号并提交 → 创建并推送标签：
  ```powershell
  git tag -a v0.1.0 -m "v0.1.0"
  git push origin master --tags
  ```
  随后在仓库 Actions 页面查看 Release 工作流运行结果，Release 页面会生成对应版本和 zip 附件。

## 项目结构

```
DeskHider/
├─ .github/workflows/
│  ├─ ci.yml               # 推送 / PR：构建 + 单元测试
│  └─ release.yml          # 推送 v* 标签：构建、打包并创建 GitHub Release
├─ CMakeLists.txt          # 构建定义（主程序 + 单元测试，含版本号）
├─ build.ps1               # 一键构建脚本
├─ DeskHider.manifest      # 应用清单：Common Controls v6 视觉样式、Per-Monitor V2 DPI、asInvoker
├─ resource.rc.in          # 资源模板（图标 + 清单 + 版本信息）
├─ assets/icon.ico         # 程序图标（tools/gen_icon.py 生成）
├─ docs/settings-preview.png # 设置窗口预览图
├─ tools/gen_icon.py       # 图标生成脚本（纯标准库）
├─ src/
│  ├─ main.cpp             # 入口：DPI、命令行解析、单实例与指令转发
│  ├─ App.h/.cpp           # 编排：隐藏消息窗口、托盘、菜单、热键、动态定时器与状态同步
│  ├─ Core.h/.cpp          # 纯逻辑状态机（Visible / HiddenAuto / HiddenManual，可单测）
│  ├─ Config.h/.cpp        # 配置结构、INI 读写、热键字符串解析与格式化
│  ├─ Hooks.h/.cpp         # WH_MOUSE_LL / WH_KEYBOARD_LL、注入事件过滤、按键重复过滤
│  ├─ Shell.h/.cpp         # 桌面图标 / 任务栏 / 自动隐藏 / 状态日志与恢复 / 事件守护 / 全屏判定 / 开机自启
│  └─ SettingsDialog.h/.cpp# Win32 设置窗口（DPI 缩放、主题控件、热键录制）
└─ tests/core_tests.cpp    # 状态机 + 热键解析 + 精确定时单元测试
```

## 测试

- `tests/core_tests.cpp`：22 组用例，覆盖空闲超时边界、输入唤醒与唤醒窗口、手动/自动隐藏共存、隐藏期间光标状态（自动与手动隐藏均隐藏光标、输入只还原光标不改变隐藏状态、恢复全部显示后复位）、全屏暂停计时与全屏期间屏蔽所有隐藏操作（应急恢复除外）、暂停/禁用恢复、配置热切换、热键解析与格式化（含拒绝 Win 组合键）、精确定时到点计算（`MsUntilAutoHide`）、快捷切换循环隐藏（默认顺序 + 两种自定义顺序 + 自动隐藏态接入）、默认配置（含默认触发快捷键 Ctrl+Alt+X、默认鼠标触发键不使用、默认目标为两者、默认循环顺序、光标隐藏默认开启）、配置读写往返 / 旧 MouseX2 迁移 / 删除 Trigger 行 / 非法值回退（使用临时 APPDATA 目录，不触碰真实配置）等。
- `build.ps1` 会在编译与单测通过后检查是否有运行中的 DeskHider，若 `dist\DeskHider.exe` 被占用会提示先执行 `DeskHider.exe --exit` 再重试，不会静默失败。
- 手工集成验证（已在 Windows 10 22H2 build 19045 x64 上实测通过，显示器 150% 缩放）：`--toggle-icons` / `--toggle-taskbar` / `--toggle-full` / `--restore` / `--exit` 的图标与任务栏可见性变化；1–2 秒空闲自动隐藏（临时打点日志确认在最后一次真实输入后整点触发，定时误差 < 30 ms）；注入的鼠标移动不会唤醒（免疫伪输入）；空闲自动隐藏时光标隐藏——`GetIconInfo` 核对光标由 32×32 彩色箭头变为无彩色掩码的空白光标，`--restore` 与 `--exit` 后恢复 32×32 彩色箭头；`autohide` 模式下系统自动隐藏生效并在恢复后还原；设置窗口截图核对：150% 缩放下布局按 DPI 等比放大、微软雅黑 UI 字体清晰、控件为 Common Controls v6 主题样式、文字无截断，“无操作时间”显示为 `1 分 0 秒`、循环顺序默认读数为 `0,2,1,3`（图标、全部隐藏、任务栏、全部显示），控件数量为 3 热键 / 6 下拉框 / 2 编辑框 / 12 按钮；退出后图标、任务栏与光标均恢复、进程退出。
- 内存实测（Windows 10 19045，与改版前对比）：改版前空闲工作集 14,320 KB / 私有 2,392 KB；启用清单 + 主题控件 + 新设置窗口后空闲工作集 9,476 KB / 私有 2,256 KB / 句柄 132（不升反降）；打开设置窗口时工作集约 13,980 KB / 私有 3,060 KB（临时 +4.5 MB 工作集 / +0.8 MB 私有，主要是窗口控件与主题绘制资源），关闭后大部分保留在进程堆中。
- 全局热键、真实键鼠唤醒、托盘菜单、真实全屏应用下的暂停行为（仅单测覆盖核心逻辑）与设置窗口内的点击/录制交互未纳入自动化验证，需手工确认。

## 已知限制

- **UIPI**：当前台焦点在管理员权限（提权）窗口时，非提权的低级钩子收不到键鼠事件，空闲计时与光标唤醒不会更新（`RegisterHotKey` 全局热键不受影响）。需要时可让 DeskHider 以管理员身份运行。
- **进程被强杀**：任务管理器“结束进程” / `taskkill /F` / 未处理崩溃不会运行正常清理逻辑；DeskHider 在每次修改系统外壳前先写入状态日志 `%APPDATA%\DeskHider\shell-state.ini`（隐藏图标 / 任务栏、开启系统自动隐藏及其原始状态、替换系统光标），下次启动 DeskHider 时会自动恢复任务栏、图标、系统自动隐藏原始设置与系统光标并删除日志；也可以不启动托盘程序，直接运行 `DeskHider.exe --restore` 立即恢复残留状态。若强杀后两者都不执行，仍可手动重启 `explorer.exe` 恢复。正常退出、注销、关机仍由清理流程即时恢复。
- **彻底隐藏模式下**桌面右键菜单不可用（图标列表被隐藏），用快捷键 / 触发快捷键 / 托盘恢复即可；`autohide` 模式无此问题。
- `autohide` 模式会临时修改系统“自动隐藏任务栏”设置，恢复 / 退出时还原启动前状态。
- 设置窗口为原生浅色主题（跟随系统缩放与字体，Common Controls v6 主题控件），未适配 Windows 深色模式；托盘菜单仍为系统原生菜单样式。
- 光标隐藏通过临时替换系统光标（`SetSystemCursor` 空白光标）实现：唤醒、暂停、恢复、正常退出、注销/关机与未处理异常都会自动还原；若在“光标已隐藏”状态下被任务管理器强杀，系统光标可能暂时保持空白——重新运行 DeskHider 会自动按状态日志恢复（或执行 `DeskHider.exe --restore`），也可注销或在“鼠标属性 → 指针”里重新应用方案。
- 全屏 / 最大化判定为：枚举所有可见的顶层应用窗口（跳过桌面 / 任务栏窗口、最小化窗口、其他虚拟桌面 / 被 DWM 隐藏（cloaked）的窗口、`WS_EX_TOOLWINDOW` 透明覆盖层类工具窗口），只要其中任意一个处于最大化状态（`IsZoomed`，不区分是否保留标题栏），或其 DWM 可见边界覆盖所在显示器整个区域（含 2px 容差），即视为“有全屏 / 最大化应用”。因此后台挂着的最大化浏览器、无边框全屏游戏、F11 全屏都会暂停隐藏；只铺满屏幕一部分的窗口（普通窗口、网页全屏 / 剧场模式但窗口未最大化）不算。只要还有最大化窗口开着（即使被其他小窗口挡住或最小化前未还原），所有隐藏都会暂停，不需要时可在设置里关闭“全屏或最大化时暂停所有隐藏”。
- 仅验证 Windows 10/11 x64（Windows 10 22H2 实测；Windows 11 未实机验证，使用的均为两系统共有的 Win32 接口）；暂未提供安装包与开机自启安装向导（开机自启为托盘菜单开关，写入 `HKCU\...\Run`）。

## 参考项目

本项目的交互与实现参考了以下开源仓库，感谢作者们分享思路：

- [shoudao879/hiddeer](https://github.com/shoudao879/hiddeer)：X2 短按/长按、`ShowWindowAsync` 隐藏桌面 `SysListView32` 与任务栏、`SetWinEventHook` 防弹出守护、`Ctrl+Alt+Shift+D` 应急恢复、WorkerW 兼容的图标查找、命令行维护。
- [CmeiLYL/desktop_focus](https://github.com/CmeiLYL/desktop_focus)：`WH_MOUSE_LL` + 注入事件过滤的空闲检测思路、三态状态机（ACTIVE/IDLE/HIDDEN）、`ABM_SETSTATE` 系统自动隐藏模式、全屏与运行中窗口排除。
- [Londopy/HideDesktopApps](https://github.com/Londopy/HideDesktopApps)：可配置全局热键、托盘左键切换图标、隐藏状态托盘提示。
- [MaximKiselev/TaskbarHider](https://github.com/MaximKiselev/TaskbarHider)：只针对 Explorer 的 `Shell_TrayWnd` / `Shell_SecondaryTrayWnd`（不影响 YASB 等第三方任务栏）、不修改工作区、退出恢复。
- [13376449/DeskToggle](https://github.com/13376449/DeskToggle)：低级钩子回调极简化的双线程防阻塞思路、Explorer 重启自愈、高 DPI 感知。
- [LegendaryB/Kirei](https://github.com/LegendaryB/Kirei)：空闲超时后隐藏图标/任务栏以配合 Wallpaper Engine 的产品思路。

## License

MIT，见 [LICENSE](LICENSE)。
