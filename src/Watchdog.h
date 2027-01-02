#pragma once

#include <windows.h>

// 守护进程：由主进程以 --watchdog <pid> 启动，只等待主进程结束；
// 主进程异常退出留下状态日志时按日志恢复桌面，正常退出（已清理日志）则直接退出。
namespace watchdog {

bool StartForCurrentProcess();
int Run(DWORD parentPid);
// 定时兜底：只在状态日志归属的主进程已退出时恢复桌面，无残留状态时静默返回。
int RecoverIfNeeded();
// 注册 / 移除当前用户的每分钟恢复计划任务；成功或已处于目标状态返回 true。
bool SyncRecoveryTask(bool enabled);

}  // namespace watchdog
