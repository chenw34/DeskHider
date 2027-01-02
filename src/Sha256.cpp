#include "Sha256.h"

#include <windows.h>
#include <bcrypt.h>

#include <cwctype>
#include <vector>

namespace {

bool IsHexString(const std::string& s) {
    if (s.size() != 64) return false;
    for (const char c : s) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
    }
    return true;
}

std::string LowerAscii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

}  // namespace

bool sha256::ComputeFileSha256(const std::wstring& path, std::wstring& hex, std::wstring& error) {
    error.clear();
    hex.clear();
    HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        error = L"无法打开文件进行 SHA256 校验（错误码 " + std::to_wstring(GetLastError()) + L"）";
        return false;
    }

    BCRYPT_ALG_HANDLE alg = nullptr;
    BCRYPT_HASH_HANDLE hash = nullptr;
    std::vector<UCHAR> hashObject;
    bool ok = false;
    do {
        if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
            error = L"初始化 SHA256 算法失败";
            break;
        }
        DWORD objectSize = 0;
        DWORD resultSize = 0;
        if (BCryptGetProperty(alg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objectSize), sizeof(objectSize),
                             &resultSize, 0) != 0 ||
            objectSize == 0) {
            error = L"读取 SHA256 参数失败";
            break;
        }
        hashObject.resize(objectSize);
        if (BCryptCreateHash(alg, &hash, hashObject.data(), objectSize, nullptr, 0, 0) != 0) {
            error = L"创建 SHA256 上下文失败";
            break;
        }

        std::vector<UCHAR> buffer(64 * 1024);
        bool readOk = true;
        for (;;) {
            DWORD read = 0;
            if (!ReadFile(file, buffer.data(), static_cast<DWORD>(buffer.size()), &read, nullptr)) {
                error = L"读取文件进行 SHA256 校验失败（错误码 " + std::to_wstring(GetLastError()) + L"）";
                readOk = false;
                break;
            }
            if (read == 0) break;
            if (BCryptHashData(hash, buffer.data(), read, 0) != 0) {
                error = L"计算 SHA256 失败";
                readOk = false;
                break;
            }
        }
        if (!readOk) break;

        UCHAR digest[32] = {};
        if (BCryptFinishHash(hash, digest, sizeof(digest), 0) != 0) {
            error = L"完成 SHA256 计算失败";
            break;
        }
        static constexpr wchar_t kHexDigits[] = L"0123456789abcdef";
        hex.reserve(64);
        for (const UCHAR byte : digest) {
            hex.push_back(kHexDigits[byte >> 4]);
            hex.push_back(kHexDigits[byte & 0x0F]);
        }
        ok = true;
    } while (false);

    if (hash) BCryptDestroyHash(hash);
    if (alg) BCryptCloseAlgorithmProvider(alg, 0);
    CloseHandle(file);
    return ok;
}

bool sha256::ParseSha256Sums(const std::string& text, const std::wstring& fileName, std::wstring& hex) {
    const std::wstring wanted = fileName;
    size_t start = 0;
    while (start <= text.size()) {
        size_t end = text.find('\n', start);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(start, end - start);
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t pos = 0;
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        if (pos + 64 <= line.size()) {
            const std::string hash = line.substr(pos, 64);
            size_t namePos = pos + 64;
            if (IsHexString(hash)) {
                while (namePos < line.size() && (line[namePos] == ' ' || line[namePos] == '\t')) ++namePos;
                if (namePos < line.size() && line[namePos] == '*') ++namePos;
                if (namePos < line.size() && Utf8ToWide(line.substr(namePos)) == wanted) {
                    hex = Utf8ToWide(LowerAscii(hash));
                    return true;
                }
            }
        }
        if (end == text.size()) break;
        start = end + 1;
    }
    return false;
}
