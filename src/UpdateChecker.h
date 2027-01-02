#pragma once

#include <cstdint>
#include <string>

namespace update {

struct ReleaseInfo {
    std::wstring tagName;
    std::wstring htmlUrl;
};

struct CheckResult {
    bool ok = false;
    bool hasUpdate = false;
    bool usedFallback = false;  // API 被限流时通过 Releases 页面跳转获取版本
    std::wstring currentVersion;
    std::wstring latestVersion;
    std::wstring releaseUrl;
    std::wstring error;
};

// 返回 -1 / 0 / 1；忽略前导 v，按主.次.修订比较，缺失段按 0 处理
int CompareVersions(const std::wstring& a, const std::wstring& b);

// 解析 GitHub releases/latest 返回的 JSON 顶层 tag_name / html_url
bool ParseLatestReleaseJson(const std::string& json, ReleaseInfo& out);

// 解析 Releases 页面 releases/latest 的 302 Location，仅接受本仓库的 Release 标签地址
bool ParseLatestReleaseLocation(const std::wstring& location, ReleaseInfo& out);

// 同步 HTTPS 请求，必须在后台线程调用；失败返回空字符串并写入 error
std::string FetchLatestReleaseJson(const std::wstring& version, std::wstring& error);

CheckResult CheckLatestRelease(const std::wstring& currentVersion);

// 主进程与 --check-update 轻量辅助进程之间传递检查结果，避免主进程加载 WinHTTP 依赖链
bool WriteCheckResultFile(const std::wstring& path, const CheckResult& result);
bool ReadCheckResultFile(const std::wstring& path, CheckResult& result);
// 辅助进程入口：执行一次检查并写入结果文件，成功返回 0
int RunCheckHelper(const std::wstring& currentVersion, const std::wstring& resultPath);

// Release 下载附件名 / 地址（固定命名：DeskHider-<tag>-win64.exe、SHA256SUMS.txt）
constexpr uint64_t kMaxUpdateExeBytes = 20ULL * 1024ULL * 1024ULL;
std::wstring ExeAssetName(const std::wstring& tag);
std::wstring ExeDownloadUrl(const std::wstring& tag);
std::wstring ChecksumsDownloadUrl(const std::wstring& tag);

// 下载独立 exe 与校验文件；失败时删除半成品并写入 error
bool DownloadLatestExe(const std::wstring& tag, const std::wstring& destPath, uint64_t maxBytes, std::wstring& error);
bool FetchChecksums(const std::wstring& tag, std::string& out, std::wstring& error);

}  // namespace update
