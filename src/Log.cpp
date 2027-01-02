#include "Log.h"

#include <windows.h>

#include <cstdarg>
#include <cstdio>
#include <string>

namespace {

constexpr DWORD kMaxLogBytes = 1024 * 1024;

std::wstring LogDirectory() {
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
    return dir;
}

std::wstring LogPathInternal() { return LogDirectory() + L"\\DeskHider.log"; }

void WriteLine(const wchar_t* level, const wchar_t* fmt, va_list args) {
    wchar_t message[1024] = {};
    _vsnwprintf_s(message, _TRUNCATE, fmt, args);

    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t line[1400] = {};
    _snwprintf_s(line, _TRUNCATE, L"%04u-%02u-%02u %02u:%02u:%02u.%03u [pid=%lu][%s] %ls\r\n", st.wYear, st.wMonth,
                 st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, GetCurrentProcessId(), level, message);
    char utf8[8192] = {};
    const int bytes =
        WideCharToMultiByte(CP_UTF8, 0, line, -1, utf8, static_cast<int>(sizeof(utf8)), nullptr, nullptr);
    if (bytes <= 1) return;

    const std::wstring path = LogPathInternal();
    // 主进程与 watchdog 可能同时写日志；命名互斥保护轮转与追加，超时后仍然继续写，避免日志阻塞主流程
    HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\DeskHider.LogWrite");
    bool ownsMutex = false;
    if (mutex) {
        const DWORD wait = WaitForSingleObject(mutex, 2000);
        ownsMutex = (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED);
    }
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad) && fad.nFileSizeHigh == 0 &&
        fad.nFileSizeLow > kMaxLogBytes) {
        const std::wstring backup = path + L".1";
        MoveFileExW(path.c_str(), backup.c_str(), MOVEFILE_REPLACE_EXISTING);
    }
    HANDLE h = CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD written = 0;
        WriteFile(h, utf8, static_cast<DWORD>(bytes - 1), &written, nullptr);
        CloseHandle(h);
    }
    if (ownsMutex) ReleaseMutex(mutex);
    if (mutex) CloseHandle(mutex);
}

}  // namespace

std::wstring logger::LogDir() { return LogDirectory(); }
std::wstring logger::LogPath() { return LogPathInternal(); }

void logger::Info(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine(L"INFO", fmt, args);
    va_end(args);
}

void logger::Warn(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine(L"WARN", fmt, args);
    va_end(args);
}

void logger::Error(const wchar_t* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLine(L"ERROR", fmt, args);
    va_end(args);
}
