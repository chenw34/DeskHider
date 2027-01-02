#include "UpdateChecker.h"

#include <windows.h>
#include <winhttp.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr size_t kMaxResponseBytes = 512 * 1024;
constexpr wchar_t kApiHost[] = L"api.github.com";
constexpr wchar_t kApiPath[] = L"/repos/chenw34/DeskHider/releases/latest";
constexpr wchar_t kReleasePageHost[] = L"github.com";
constexpr wchar_t kReleasePageLatestPath[] = L"/chenw34/DeskHider/releases/latest";
constexpr wchar_t kReleaseUrlPrefix[] = L"https://github.com/chenw34/DeskHider/";
constexpr wchar_t kReleaseTagUrlPrefix[] = L"https://github.com/chenw34/DeskHider/releases/tag/";
constexpr wchar_t kReleaseDownloadUrlPrefix[] = L"https://github.com/chenw34/DeskHider/releases/download/";
constexpr wchar_t kReleaseDownloadPathPrefix[] = L"/chenw34/DeskHider/releases/download/";
constexpr wchar_t kChecksumsFileName[] = L"SHA256SUMS.txt";

void SkipWs(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) ++i;
}

int HexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void AppendUtf8(uint32_t cp, std::string& out) {
    if (cp <= 0x7F) {
        out.push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

bool ParseHex4(const std::string& s, size_t& i, uint32_t& value) {
    if (i + 4 > s.size()) return false;
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) {
        const int d = HexDigit(s[i + k]);
        if (d < 0) return false;
        v = (v << 4) | static_cast<uint32_t>(d);
    }
    i += 4;
    value = v;
    return true;
}

bool ParseJsonString(const std::string& s, size_t& i, std::string& out) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    out.clear();
    while (i < s.size()) {
        const unsigned char c = static_cast<unsigned char>(s[i++]);
        if (c == '"') return true;
        if (c < 0x20) return false;
        if (c != '\\') {
            out.push_back(static_cast<char>(c));
            continue;
        }
        if (i >= s.size()) return false;
        const char esc = s[i++];
        switch (esc) {
            case '"':
            case '\\':
            case '/':
                out.push_back(esc);
                break;
            case 'b':
                out.push_back('\b');
                break;
            case 'f':
                out.push_back('\f');
                break;
            case 'n':
                out.push_back('\n');
                break;
            case 'r':
                out.push_back('\r');
                break;
            case 't':
                out.push_back('\t');
                break;
            case 'u': {
                uint32_t cp = 0;
                if (!ParseHex4(s, i, cp)) return false;
                if (cp >= 0xD800 && cp <= 0xDBFF) {
                    // 代理对：合并低代理项
                    if (i + 2 <= s.size() && s[i] == '\\' && s[i + 1] == 'u') {
                        const size_t save = i;
                        i += 2;
                        uint32_t low = 0;
                        if (!ParseHex4(s, i, low)) return false;
                        if (low >= 0xDC00 && low <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                        } else {
                            i = save;
                        }
                    }
                }
                AppendUtf8(cp, out);
                break;
            }
            default:
                return false;
        }
    }
    return false;
}

bool SkipJsonString(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '"') return false;
    ++i;
    while (i < s.size()) {
        const char c = s[i++];
        if (c == '"') return true;
        if (c == '\\') {
            if (i >= s.size()) return false;
            if (s[i++] == 'u') {
                if (i + 4 > s.size()) return false;
                for (int k = 0; k < 4; ++k) {
                    if (HexDigit(s[i + k]) < 0) return false;
                }
                i += 4;
            }
        }
    }
    return false;
}

bool SkipJsonValue(const std::string& s, size_t& i);

bool SkipJsonObject(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    SkipWs(s, i);
    if (i < s.size() && s[i] == '}') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        SkipWs(s, i);
        if (!SkipJsonString(s, i)) return false;
        SkipWs(s, i);
        if (i >= s.size() || s[i] != ':') return false;
        ++i;
        SkipWs(s, i);
        if (!SkipJsonValue(s, i)) return false;
        SkipWs(s, i);
        if (i >= s.size()) return false;
        if (s[i] == ',') {
            ++i;
            continue;
        }
        if (s[i] == '}') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool SkipJsonArray(const std::string& s, size_t& i) {
    if (i >= s.size() || s[i] != '[') return false;
    ++i;
    SkipWs(s, i);
    if (i < s.size() && s[i] == ']') {
        ++i;
        return true;
    }
    while (i < s.size()) {
        SkipWs(s, i);
        if (!SkipJsonValue(s, i)) return false;
        SkipWs(s, i);
        if (i >= s.size()) return false;
        if (s[i] == ',') {
            ++i;
            continue;
        }
        if (s[i] == ']') {
            ++i;
            return true;
        }
        return false;
    }
    return false;
}

bool SkipJsonValue(const std::string& s, size_t& i) {
    SkipWs(s, i);
    if (i >= s.size()) return false;
    const char c = s[i];
    if (c == '"') return SkipJsonString(s, i);
    if (c == '{') return SkipJsonObject(s, i);
    if (c == '[') return SkipJsonArray(s, i);
    const size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\t' &&
           s[i] != '\r' && s[i] != '\n') {
        ++i;
    }
    return i > start;
}

bool FindTopLevelStringField(const std::string& json, const char* key, std::string& out) {
    size_t i = 0;
    SkipWs(json, i);
    if (i >= json.size() || json[i] != '{') return false;
    ++i;
    SkipWs(json, i);
    if (i < json.size() && json[i] == '}') return false;
    while (i < json.size()) {
        SkipWs(json, i);
        std::string name;
        if (!ParseJsonString(json, i, name)) return false;
        SkipWs(json, i);
        if (i >= json.size() || json[i] != ':') return false;
        ++i;
        SkipWs(json, i);
        if (name == key) {
            return ParseJsonString(json, i, out);
        }
        if (!SkipJsonValue(json, i)) return false;
        SkipWs(json, i);
        if (i >= json.size()) return false;
        if (json[i] == ',') {
            ++i;
            continue;
        }
        if (json[i] == '}') return false;
        return false;
    }
    return false;
}

bool ParseVersion(const std::wstring& text, int parts[3]) {
    size_t i = 0;
    if (i < text.size() && (text[i] == L'v' || text[i] == L'V')) ++i;
    if (i >= text.size()) return false;
    for (int k = 0; k < 3; ++k) {
        const size_t start = i;
        int value = 0;
        while (i < text.size() && text[i] >= L'0' && text[i] <= L'9') {
            if (value > 100000) return false;
            value = value * 10 + (text[i] - L'0');
            ++i;
        }
        if (i == start) return false;
        parts[k] = value;
        if (k < 2) {
            if (i >= text.size() || text[i] != L'.') break;
            ++i;
        }
    }
    return i == text.size();
}

std::wstring WinError(const wchar_t* action, DWORD code) {
    return std::wstring(action) + L"（错误码 " + std::to_wstring(code) + L"）";
}

struct InternetHandle {
    HINTERNET h = nullptr;
    ~InternetHandle() {
        if (h) WinHttpCloseHandle(h);
    }
    InternetHandle() = default;
    InternetHandle(const InternetHandle&) = delete;
    InternetHandle& operator=(const InternetHandle&) = delete;
};

}  // namespace

int update::CompareVersions(const std::wstring& a, const std::wstring& b) {
    int va[3] = {0, 0, 0};
    int vb[3] = {0, 0, 0};
    if (!ParseVersion(a, va) || !ParseVersion(b, vb)) return 0;
    for (int k = 0; k < 3; ++k) {
        if (va[k] < vb[k]) return -1;
        if (va[k] > vb[k]) return 1;
    }
    return 0;
}

bool update::ParseLatestReleaseJson(const std::string& json, ReleaseInfo& out) {
    std::string tag;
    std::string url;
    if (!FindTopLevelStringField(json, "tag_name", tag) || tag.empty()) return false;
    if (!FindTopLevelStringField(json, "html_url", url) || url.empty()) return false;
    out.tagName = std::wstring(tag.begin(), tag.end());
    out.htmlUrl = std::wstring(url.begin(), url.end());
    return true;
}

namespace {

std::string FetchLatestReleaseJsonImpl(const std::wstring& version, std::wstring& error, bool& rateLimited) {
    rateLimited = false;
    error.clear();
    const std::wstring userAgent = L"DeskHider/" + version;
    InternetHandle session;
    session.h = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        error = WinError(L"初始化 WinHTTP 失败", GetLastError());
        return {};
    }
    WinHttpSetTimeouts(session.h, 3000, 3000, 3000, 5000);

    InternetHandle connect;
    connect.h = WinHttpConnect(session.h, kApiHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect.h) {
        error = WinError(L"连接 GitHub API 失败", GetLastError());
        return {};
    }

    InternetHandle request;
    request.h = WinHttpOpenRequest(connect.h, L"GET", kApiPath, nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.h) {
        error = WinError(L"创建更新请求失败", GetLastError());
        return {};
    }

    const std::wstring headers = L"User-Agent: " + userAgent +
                                 L"\r\nAccept: application/vnd.github+json\r\n"
                                 L"X-GitHub-Api-Version: 2022-11-28\r\n";
    if (!WinHttpAddRequestHeaders(request.h, headers.c_str(), static_cast<DWORD>(-1),
                                  WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
        error = WinError(L"设置请求头失败", GetLastError());
        return {};
    }
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        error = WinError(L"发送请求失败", GetLastError());
        return {};
    }
    if (!WinHttpReceiveResponse(request.h, nullptr)) {
        error = WinError(L"读取响应失败", GetLastError());
        return {};
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        error = WinError(L"读取 HTTP 状态码失败", GetLastError());
        return {};
    }
    if (status != 200) {
        error = L"GitHub API 返回 HTTP " + std::to_wstring(status);
        if (status == 403 || status == 429) {
            rateLimited = true;
            error += L"（可能触发访问频率限制）";
        }
        return {};
    }

    std::string body;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) {
            error = WinError(L"读取响应内容失败", GetLastError());
            return {};
        }
        if (available == 0) break;
        if (body.size() + static_cast<size_t>(available) > kMaxResponseBytes) {
            error = L"GitHub API 响应内容过大";
            return {};
        }
        std::string chunk(available, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request.h, chunk.data(), available, &read)) {
            error = WinError(L"读取响应内容失败", GetLastError());
            return {};
        }
        if (read == 0) break;
        chunk.resize(read);
        body += chunk;
    }
    return body;
}

bool FetchLatestReleaseLocation(const std::wstring& version, std::wstring& location, std::wstring& error) {
    error.clear();
    location.clear();
    const std::wstring userAgent = L"DeskHider/" + version;
    InternetHandle session;
    session.h = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        error = WinError(L"初始化 WinHTTP 失败", GetLastError());
        return false;
    }
    WinHttpSetTimeouts(session.h, 3000, 3000, 3000, 5000);

    InternetHandle connect;
    connect.h = WinHttpConnect(session.h, kReleasePageHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect.h) {
        error = WinError(L"连接 GitHub Release 页面失败", GetLastError());
        return false;
    }

    InternetHandle request;
    request.h = WinHttpOpenRequest(connect.h, L"GET", kReleasePageLatestPath, nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.h) {
        error = WinError(L"创建 Release 页面请求失败", GetLastError());
        return false;
    }
    // 默认策略会自动跟随 302，导致拿不到 Location；禁用重定向后自行解析跳转地址
    DWORD redirectPolicy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    if (!WinHttpSetOption(request.h, WINHTTP_OPTION_REDIRECT_POLICY, &redirectPolicy, sizeof(redirectPolicy))) {
        error = WinError(L"设置 Release 页面重定向策略失败", GetLastError());
        return false;
    }

    const std::wstring headers = L"User-Agent: " + userAgent + L"\r\nAccept: text/html\r\n";
    if (!WinHttpAddRequestHeaders(request.h, headers.c_str(), static_cast<DWORD>(-1),
                                  WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
        error = WinError(L"设置 Release 页面请求头失败", GetLastError());
        return false;
    }
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        error = WinError(L"发送 Release 页面请求失败", GetLastError());
        return false;
    }
    if (!WinHttpReceiveResponse(request.h, nullptr)) {
        error = WinError(L"读取 Release 页面响应失败", GetLastError());
        return false;
    }

    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        error = WinError(L"读取 Release 页面 HTTP 状态码失败", GetLastError());
        return false;
    }
    if (status < 300 || status >= 400) {
        error = L"GitHub Release 页面返回 HTTP " + std::to_wstring(status);
        return false;
    }

    wchar_t buf[1024] = {};
    DWORD size = sizeof(buf);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_LOCATION, WINHTTP_HEADER_NAME_BY_INDEX, buf, &size,
                             WINHTTP_NO_HEADER_INDEX)) {
        error = WinError(L"读取 Release 页面跳转地址失败", GetLastError());
        return false;
    }
    location.assign(buf);
    if (location.empty()) {
        error = L"GitHub Release 页面未返回跳转地址";
        return false;
    }
    return true;
}

bool ValidTag(const std::wstring& tag) {
    int parts[3] = {0, 0, 0};
    return ParseVersion(tag, parts);
}

std::wstring BuildDownloadUrl(const std::wstring& tag, const std::wstring& asset) {
    return kReleaseDownloadUrlPrefix + tag + L"/" + asset;
}

std::wstring BuildDownloadPath(const std::wstring& tag, const std::wstring& asset) {
    return kReleaseDownloadPathPrefix + tag + L"/" + asset;
}

bool OpenGithubGet(const std::wstring& userAgent, const std::wstring& path, InternetHandle& session, InternetHandle& connect,
                   InternetHandle& request, std::wstring& error) {
    session.h = WinHttpOpen(userAgent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME,
                            WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session.h) {
        error = WinError(L"初始化 WinHTTP 失败", GetLastError());
        return false;
    }
    WinHttpSetTimeouts(session.h, 3000, 3000, 3000, 15000);
    connect.h = WinHttpConnect(session.h, kReleasePageHost, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!connect.h) {
        error = WinError(L"连接 GitHub 失败", GetLastError());
        return false;
    }
    request.h = WinHttpOpenRequest(connect.h, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                   WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!request.h) {
        error = WinError(L"创建下载请求失败", GetLastError());
        return false;
    }
    const std::wstring headers = L"User-Agent: " + userAgent + L"\r\nAccept: */*\r\n";
    if (!WinHttpAddRequestHeaders(request.h, headers.c_str(), static_cast<DWORD>(-1),
                                  WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
        error = WinError(L"设置下载请求头失败", GetLastError());
        return false;
    }
    if (!WinHttpSendRequest(request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
        error = WinError(L"发送下载请求失败", GetLastError());
        return false;
    }
    if (!WinHttpReceiveResponse(request.h, nullptr)) {
        error = WinError(L"读取下载响应失败", GetLastError());
        return false;
    }
    DWORD status = 0;
    DWORD statusSize = sizeof(status);
    if (!WinHttpQueryHeaders(request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX)) {
        error = WinError(L"读取下载 HTTP 状态码失败", GetLastError());
        return false;
    }
    if (status != 200) {
        error = L"GitHub Release 下载返回 HTTP " + std::to_wstring(status);
        return false;
    }
    return true;
}

}  // namespace

std::string update::FetchLatestReleaseJson(const std::wstring& version, std::wstring& error) {
    bool rateLimited = false;
    return FetchLatestReleaseJsonImpl(version, error, rateLimited);
}

bool update::ParseLatestReleaseLocation(const std::wstring& location, ReleaseInfo& out) {
    std::wstring url = location;
    while (!url.empty() && (url.back() == L'\r' || url.back() == L'\n' || url.back() == L' ' || url.back() == L'\t')) {
        url.pop_back();
    }
    if (url.rfind(kReleaseTagUrlPrefix, 0) != 0) return false;
    std::wstring tag = url.substr(std::wcslen(kReleaseTagUrlPrefix));
    const size_t cut = tag.find_first_of(L"?#");
    if (cut != std::wstring::npos) tag.resize(cut);
    if (tag.empty() || tag.find(L'/') != std::wstring::npos) return false;
    out.tagName = tag;
    out.htmlUrl = kReleaseTagUrlPrefix + tag;
    return true;
}

bool update::WriteCheckResultFile(const std::wstring& path, const CheckResult& result) {
    if (path.empty()) return false;
    std::string bytes;
    auto appendU32 = [&bytes](uint32_t v) {
        for (int i = 0; i < 4; ++i) bytes.push_back(static_cast<char>((v >> (i * 8)) & 0xFF));
    };
    auto appendString = [&appendU32, &bytes](const std::wstring& s) {
        if (s.size() > 65536) return false;
        appendU32(static_cast<uint32_t>(s.size()));
        const size_t offset = bytes.size();
        bytes.resize(offset + s.size() * sizeof(wchar_t));
        if (!s.empty()) std::memcpy(bytes.data() + offset, s.data(), s.size() * sizeof(wchar_t));
        return true;
    };
    bytes.append("DHUC1\0\0\0", 8);
    uint32_t flags = (result.ok ? 1u : 0u) | (result.hasUpdate ? 2u : 0u) | (result.usedFallback ? 4u : 0u);
    appendU32(flags);
    if (!appendString(result.currentVersion) || !appendString(result.latestVersion) ||
        !appendString(result.releaseUrl) || !appendString(result.error)) {
        return false;
    }
    HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    const BOOL ok = WriteFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    CloseHandle(file);
    if (!ok || written != bytes.size()) {
        DeleteFileW(path.c_str());
        return false;
    }
    return true;
}

bool update::ReadCheckResultFile(const std::wstring& path, CheckResult& result) {
    result = CheckResult{};
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart <= 0 || size.QuadPart > 256 * 1024) {
        CloseHandle(file);
        return false;
    }
    std::string bytes(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    const BOOL ok = ReadFile(file, bytes.data(), static_cast<DWORD>(bytes.size()), &read, nullptr);
    CloseHandle(file);
    if (!ok || read != bytes.size()) return false;

    size_t pos = 0;
    auto readU32 = [&bytes, &pos](uint32_t& v) {
        if (pos + 4 > bytes.size()) return false;
        v = 0;
        for (int i = 0; i < 4; ++i) v |= static_cast<uint32_t>(static_cast<unsigned char>(bytes[pos + i])) << (i * 8);
        pos += 4;
        return true;
    };
    auto readString = [&bytes, &pos, &readU32](std::wstring& s) {
        uint32_t chars = 0;
        if (!readU32(chars) || chars > 65536 || pos + static_cast<size_t>(chars) * sizeof(wchar_t) > bytes.size()) {
            return false;
        }
        s.resize(chars);
        if (chars) std::memcpy(s.data(), bytes.data() + pos, static_cast<size_t>(chars) * sizeof(wchar_t));
        pos += static_cast<size_t>(chars) * sizeof(wchar_t);
        return true;
    };
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "DHUC1\0\0\0", 8) != 0) return false;
    pos = 8;
    uint32_t flags = 0;
    if (!readU32(flags) || (flags & ~7u) != 0) return false;
    CheckResult parsed;
    parsed.ok = (flags & 1u) != 0;
    parsed.hasUpdate = (flags & 2u) != 0;
    parsed.usedFallback = (flags & 4u) != 0;
    if (!readString(parsed.currentVersion) || !readString(parsed.latestVersion) ||
        !readString(parsed.releaseUrl) || !readString(parsed.error) || pos != bytes.size()) {
        return false;
    }
    result = std::move(parsed);
    return true;
}

int update::RunCheckHelper(const std::wstring& currentVersion, const std::wstring& resultPath) {
    CheckResult result;
    result.currentVersion = currentVersion;
    try {
        result = CheckLatestRelease(currentVersion);
    } catch (...) {
        result = CheckResult{};
        result.currentVersion = currentVersion;
        result.error = L"检查更新时发生内部错误";
    }
    return WriteCheckResultFile(resultPath, result) ? 0 : 1;
}

update::CheckResult update::CheckLatestRelease(const std::wstring& currentVersion) {
    CheckResult result;
    result.currentVersion = currentVersion;
    int currentParts[3] = {0, 0, 0};
    if (!ParseVersion(currentVersion, currentParts)) {
        result.error = L"当前版本号无效";
        return result;
    }

    std::wstring fetchError;
    bool rateLimited = false;
    const std::string json = FetchLatestReleaseJsonImpl(currentVersion, fetchError, rateLimited);
    ReleaseInfo info;
    if (!fetchError.empty()) {
        if (!rateLimited) {
            result.error = fetchError;
            return result;
        }
        // API 配额耗尽：回退到 Releases 页面 302 跳转，不消耗 API 配额
        std::wstring location;
        std::wstring fallbackError;
        if (!FetchLatestReleaseLocation(currentVersion, location, fallbackError)) {
            result.error = fetchError + L"；" + fallbackError;
            return result;
        }
        if (!ParseLatestReleaseLocation(location, info)) {
            result.error = L"Release 页面跳转地址无法识别";
            return result;
        }
        result.usedFallback = true;
    } else {
        if (!ParseLatestReleaseJson(json, info)) {
            result.error = L"无法解析更新信息";
            return result;
        }
        if (info.htmlUrl.rfind(kReleaseUrlPrefix, 0) != 0) {
            result.error = L"更新链接不是本仓库的 GitHub Release 地址";
            return result;
        }
    }
    int latestParts[3] = {0, 0, 0};
    if (!ParseVersion(info.tagName, latestParts)) {
        result.error = L"无法识别最新版本号";
        return result;
    }
    result.ok = true;
    result.latestVersion = info.tagName;
    result.releaseUrl = info.htmlUrl;
    result.hasUpdate = CompareVersions(currentVersion, info.tagName) < 0;
    return result;
}

std::wstring update::ExeAssetName(const std::wstring& tag) {
    return L"DeskHider-" + tag + L"-win64.exe";
}

std::wstring update::ExeDownloadUrl(const std::wstring& tag) {
    return BuildDownloadUrl(tag, ExeAssetName(tag));
}

std::wstring update::ChecksumsDownloadUrl(const std::wstring& tag) {
    return BuildDownloadUrl(tag, kChecksumsFileName);
}

bool update::DownloadLatestExe(const std::wstring& tag, const std::wstring& destPath, uint64_t maxBytes,
                               std::wstring& error) {
    error.clear();
    if (!ValidTag(tag)) {
        error = L"版本标签无效";
        return false;
    }
    if (maxBytes == 0) maxBytes = kMaxUpdateExeBytes;
    InternetHandle session, connect, request;
    const std::wstring asset = ExeAssetName(tag);
    if (!OpenGithubGet(L"DeskHider", BuildDownloadPath(tag, asset), session, connect, request, error)) return false;

    HANDLE file = CreateFileW(destPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = WinError(L"创建更新文件失败", GetLastError());
        return false;
    }
    bool ok = false;
    do {
        uint64_t total = 0;
        for (;;) {
            DWORD available = 0;
            if (!WinHttpQueryDataAvailable(request.h, &available)) {
                error = WinError(L"读取更新文件数据失败", GetLastError());
                break;
            }
            if (available == 0) {
                ok = true;
                break;
            }
            if (total + available > maxBytes) {
                error = L"更新文件超过允许大小";
                break;
            }
            std::vector<char> chunk(available);
            DWORD read = 0;
            if (!WinHttpReadData(request.h, chunk.data(), available, &read)) {
                error = WinError(L"下载更新文件失败", GetLastError());
                break;
            }
            if (read == 0) {
                ok = true;
                break;
            }
            DWORD written = 0;
            if (!WriteFile(file, chunk.data(), read, &written, nullptr) || written != read) {
                error = WinError(L"写入更新文件失败", GetLastError());
                break;
            }
            total += read;
        }
    } while (false);
    CloseHandle(file);
    if (!ok) DeleteFileW(destPath.c_str());
    return ok;
}

bool update::FetchChecksums(const std::wstring& tag, std::string& out, std::wstring& error) {
    out.clear();
    error.clear();
    if (!ValidTag(tag)) {
        error = L"版本标签无效";
        return false;
    }
    InternetHandle session, connect, request;
    if (!OpenGithubGet(L"DeskHider", BuildDownloadPath(tag, kChecksumsFileName), session, connect, request, error)) {
        return false;
    }
    constexpr size_t kMaxChecksumBytes = 64 * 1024;
    std::string body;
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.h, &available)) {
            error = WinError(L"读取 SHA256SUMS 失败", GetLastError());
            return false;
        }
        if (available == 0) break;
        if (body.size() + available > kMaxChecksumBytes) {
            error = L"SHA256SUMS.txt 内容过大";
            return false;
        }
        std::vector<char> chunk(available);
        DWORD read = 0;
        if (!WinHttpReadData(request.h, chunk.data(), available, &read)) {
            error = WinError(L"读取 SHA256SUMS 失败", GetLastError());
            return false;
        }
        if (read == 0) break;
        body.append(chunk.data(), read);
    }
    out = std::move(body);
    return true;
}
