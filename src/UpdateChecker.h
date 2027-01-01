#pragma once

#include <string>

namespace update {

struct ReleaseInfo {
    std::wstring tagName;
    std::wstring htmlUrl;
};

struct CheckResult {
    bool ok = false;
    bool hasUpdate = false;
    std::wstring currentVersion;
    std::wstring latestVersion;
    std::wstring releaseUrl;
    std::wstring error;
};

// 返回 -1 / 0 / 1；忽略前导 v，按主.次.修订比较，缺失段按 0 处理
int CompareVersions(const std::wstring& a, const std::wstring& b);

// 解析 GitHub releases/latest 返回的 JSON 顶层 tag_name / html_url
bool ParseLatestReleaseJson(const std::string& json, ReleaseInfo& out);

// 同步 HTTPS 请求，必须在后台线程调用；失败返回空字符串并写入 error
std::string FetchLatestReleaseJson(const std::wstring& version, std::wstring& error);

CheckResult CheckLatestRelease(const std::wstring& currentVersion);

}  // namespace update
