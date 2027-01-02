#pragma once

#include <windows.h>

#include <string>

// 便携版自更新助手：由新下载的 exe 以 --apply-update 启动，等待旧主进程退出后替换目标 exe
namespace updater {

int Run(DWORD oldPid, const std::wstring& targetExe, const std::wstring& newExe);

// 校验更新助手参数：PID 非零、newExe 必须是助手自身 exe、targetExe 是存在且不同的 exe 文件
bool ValidateApplyUpdate(DWORD oldPid, const std::wstring& helperExe, const std::wstring& targetExe,
                         const std::wstring& newExe);

// 构造更新助手命令行：<newExe> --apply-update <oldPid> <targetExe> <newExe>
std::wstring BuildApplyUpdateCommandLine(DWORD oldPid, const std::wstring& targetExe, const std::wstring& newExe);

// 启动时清理上次更新遗留的 DeskHider.exe.old（失败忽略）
void CleanupOldExecutable(const std::wstring& currentExe);

// 清理 %LOCALAPPDATA%\DeskHider\updates 下的旧更新缓存（失败或仍被占用的文件忽略）
void CleanupUpdateCache();

}  // namespace updater
