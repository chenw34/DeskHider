#pragma once

#include <windows.h>

// 守护进程：由主进程以 --watchdog <pid> 启动，只等待主进程结束；
// 主进程异常退出留下状态日志时按日志恢复桌面，正常退出（已清理日志）则直接退出。
namespace watchdog {

bool StartForCurrentProcess();
int Run(DWORD parentPid);

}  // namespace watchdog
