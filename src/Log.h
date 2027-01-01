#pragma once

// 轻量文本日志：%APPDATA%\DeskHider\DeskHider.log，UTF-8，追加写入，超过 1 MB 轮转到 .log.1。
// 仅在启动、退出、异常、恢复等低频事件调用，不在输入钩子或定时巡检路径写日志。
namespace logger {

void Info(const wchar_t* fmt, ...);
void Warn(const wchar_t* fmt, ...);
void Error(const wchar_t* fmt, ...);

}  // namespace logger
