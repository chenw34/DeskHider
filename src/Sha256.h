#pragma once

#include <string>

// SHA256 文件校验与 SHA256SUMS.txt 解析
namespace sha256 {

// 流式计算文件 SHA256，返回小写十六进制字符串（64 字符）
bool ComputeFileSha256(const std::wstring& path, std::wstring& hex, std::wstring& error);

// 从 "hash  filename" 形式的 SHA256SUMS 文本中查找指定文件名对应的哈希
bool ParseSha256Sums(const std::string& text, const std::wstring& fileName, std::wstring& hex);

}  // namespace sha256
