#include "StaticFileHelper.h"

#include <windows.h>
#include <wchar.h>

#include <algorithm>
#include <cwctype>
#include <vector>

namespace wsh_http {

namespace {

int HexDigitValue(char ch) noexcept {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return 10 + (ch - 'a');
    if (ch >= 'A' && ch <= 'F') return 10 + (ch - 'A');
    return -1;
}

bool PercentDecodeUtf8(const std::string& encoded, std::string& out, bool& hasNullByte) {
    out.clear();
    out.reserve(encoded.size());
    hasNullByte = false;

    for (size_t i = 0; i < encoded.size(); ++i) {
        if (encoded[i] == '%') {
            if (i + 2 >= encoded.size()) {
                return false;
            }
            const int hi = HexDigitValue(encoded[i + 1]);
            const int lo = HexDigitValue(encoded[i + 2]);
            if (hi < 0 || lo < 0) {
                return false;
            }
            const char decoded = static_cast<char>((hi << 4) | lo);
            if (decoded == '\0') {
                hasNullByte = true;
                return false;
            }
            out.push_back(decoded);
            i += 2;
        } else {
            if (encoded[i] == '\0') {
                hasNullByte = true;
                return false;
            }
            out.push_back(encoded[i]);
        }
    }
    return true;
}

bool IsRegularFile(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

bool IsDirectory(const std::wstring& path) {
    const DWORD attrs = GetFileAttributesW(path.c_str());
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return false;
    }
    return (attrs & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

bool IsPathInsideRoot(const std::wstring& canonicalRoot, const std::wstring& canonicalPath) {
    if (canonicalRoot.empty() || canonicalPath.size() <= canonicalRoot.size()) {
        return false;
    }
    if (_wcsnicmp(canonicalPath.c_str(), canonicalRoot.c_str(), canonicalRoot.size()) != 0) {
        return false;
    }
    if (canonicalRoot.back() == L'\\') {
        return true;
    }
    return canonicalPath[canonicalRoot.size()] == L'\\';
}

std::wstring GetFullPath(const std::wstring& path) {
    if (path.empty()) {
        return {};
    }
    const DWORD needed = GetFullPathNameW(path.c_str(), 0, nullptr, nullptr);
    if (needed == 0) {
        return {};
    }
    std::wstring result(needed, L'\0');
    const DWORD written = GetFullPathNameW(path.c_str(), needed, result.data(), nullptr);
    if (written == 0 || written >= needed) {
        return {};
    }
    result.resize(written);
    return result;
}

bool IsAbsoluteWindowsPath(const std::wstring& path) {
    if (path.size() >= 3 && std::iswalpha(path[0]) && path[1] == L':' &&
        (path[2] == L'\\' || path[2] == L'/')) {
        return true;
    }
    if (path.size() >= 2 && path[0] == L'\\' && path[1] == L'\\') {
        return true;
    }
    return false;
}

} // namespace

std::string Utf16ToUtf8(const std::wstring& input) {
    if (input.empty()) {
        return {};
    }
    const int needed = WideCharToMultiByte(
        CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
        nullptr, 0, nullptr, nullptr
    );
    if (needed <= 0) {
        return {};
    }
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
        out.data(), needed, nullptr, nullptr
    );
    return out;
}

std::wstring Utf8ToUtf16(const std::string& input) {
    if (input.empty()) {
        return {};
    }
    const int needed = MultiByteToWideChar(
        CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
        nullptr, 0
    );
    if (needed <= 0) {
        return {};
    }
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(
        CP_UTF8, 0, input.data(), static_cast<int>(input.size()),
        out.data(), needed
    );
    return out;
}

bool Base64Decode(const std::string& input, std::string& outBytes) {
    outBytes.clear();

    auto decodeChar = [](unsigned char c) noexcept -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return 26 + (c - 'a');
        if (c >= '0' && c <= '9') return 52 + (c - '0');
        if (c == '+' || c == '-') return 62;
        if (c == '/' || c == '_') return 63;
        return -1;
    };

    std::string cleaned;
    cleaned.reserve(input.size());
    bool seenPadding = false;
    int paddingCount = 0;

    for (unsigned char c : input) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            continue;
        }
        if (c == '=') {
            seenPadding = true;
            ++paddingCount;
            if (paddingCount > 2) {
                return false;
            }
            cleaned.push_back('=');
            continue;
        }
        if (seenPadding) {
            return false;
        }
        if (decodeChar(c) < 0) {
            return false;
        }
        cleaned.push_back(static_cast<char>(c));
    }

    if (cleaned.empty()) {
        return true;
    }

    if (paddingCount > 0 && (cleaned.size() % 4) != 0) {
        return false;
    }
    if ((cleaned.size() % 4) == 1) {
        return false;
    }

    outBytes.reserve((cleaned.size() * 3) / 4);

    size_t i = 0;
    while (i < cleaned.size()) {
        const size_t rem = cleaned.size() - i;
        const int v0 = decodeChar(static_cast<unsigned char>(cleaned[i]));
        const int v1 = decodeChar(static_cast<unsigned char>(cleaned[i + 1]));
        if (v0 < 0 || v1 < 0) {
            outBytes.clear();
            return false;
        }

        if (rem == 2 || (rem >= 4 && cleaned[i + 2] == '=' && cleaned[i + 3] == '=')) {
            outBytes.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
            break;
        }

        const int v2 = decodeChar(static_cast<unsigned char>(cleaned[i + 2]));
        if (v2 < 0) {
            outBytes.clear();
            return false;
        }

        if (rem == 3 || (rem >= 4 && cleaned[i + 3] == '=')) {
            outBytes.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
            outBytes.push_back(static_cast<char>(((v1 & 0x0F) << 4) | (v2 >> 2)));
            break;
        }

        const int v3 = decodeChar(static_cast<unsigned char>(cleaned[i + 3]));
        if (v3 < 0) {
            outBytes.clear();
            return false;
        }

        outBytes.push_back(static_cast<char>((v0 << 2) | (v1 >> 4)));
        outBytes.push_back(static_cast<char>(((v1 & 0x0F) << 4) | (v2 >> 2)));
        outBytes.push_back(static_cast<char>(((v2 & 0x03) << 6) | v3));
        i += 4;
    }

    return true;
}

bool IsValidHeaderName(const std::string& name) noexcept {
    if (name.empty()) {
        return false;
    }
    for (unsigned char c : name) {
        // RFC 7230 token characters (tchar)
        const bool isAlpha = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
        const bool isDigit = (c >= '0' && c <= '9');
        const bool isSymbol =
            c == '!' || c == '#' || c == '$' || c == '%' || c == '&' || c == '\'' ||
            c == '*' || c == '+' || c == '-' || c == '.' || c == '^' || c == '_' ||
            c == '`' || c == '|' || c == '~';
        if (!isAlpha && !isDigit && !isSymbol) {
            return false;
        }
    }
    return true;
}

bool IsValidHeaderValue(const std::string& value) noexcept {
    for (unsigned char c : value) {
        if (c == '\r' || c == '\n' || c == '\0') {
            return false;
        }
    }
    return true;
}

bool AsciiEqualsIgnoreCase(const std::string& a, const std::string& b) noexcept {
    if (a.size() != b.size()) {
        return false;
    }
    for (size_t i = 0; i < a.size(); ++i) {
        unsigned char ca = static_cast<unsigned char>(a[i]);
        unsigned char cb = static_cast<unsigned char>(b[i]);
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<unsigned char>(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<unsigned char>(cb - 'A' + 'a');
        if (ca != cb) {
            return false;
        }
    }
    return true;
}

std::wstring NormalizeDirectoryPath(const std::wstring& dirPath) {
    if (dirPath.empty()) {
        return {};
    }
    std::wstring full = GetFullPath(dirPath);
    while (full.size() > 3 && (full.back() == L'\\' || full.back() == L'/')) {
        full.pop_back();
    }
    return full;
}

bool ContainsPathTraversal(const std::string& rawUrl) {
    const size_t qPos = rawUrl.find('?');
    const std::string rawPath = (qPos == std::string::npos) ? rawUrl : rawUrl.substr(0, qPos);

    std::string decoded;
    bool hasNullByte = false;
    if (!PercentDecodeUtf8(rawPath, decoded, hasNullByte)) {
        return true;
    }
    if (hasNullByte) {
        return true;
    }

    // Check segments separated by '/' or '\'.
    size_t start = 0;
    while (start <= decoded.size()) {
        size_t end = decoded.find_first_of("/\\", start);
        if (end == std::string::npos) {
            end = decoded.size();
        }
        const std::string seg = decoded.substr(start, end - start);
        if (seg == "..") {
            return true;
        }
        if (seg.find(':') != std::string::npos) {
            return true;
        }
        if (end == decoded.size()) {
            break;
        }
        start = end + 1;
    }
    return false;
}

bool ResolveStaticFile(
    const std::wstring& canonicalRoot,
    const std::wstring& urlPath,
    std::wstring& resolvedPath,
    bool& isTraversal
) {
    resolvedPath.clear();
    isTraversal = false;

    if (canonicalRoot.empty() || urlPath.empty()) {
        return false;
    }

    const std::string utf8Path = Utf16ToUtf8(urlPath);
    std::string decodedUtf8;
    bool hasNullByte = false;
    if (!PercentDecodeUtf8(utf8Path, decodedUtf8, hasNullByte)) {
        isTraversal = true;
        return false;
    }
    if (hasNullByte) {
        isTraversal = true;
        return false;
    }

    const std::wstring decoded = Utf8ToUtf16(decodedUtf8);
    for (wchar_t ch : decoded) {
        if (ch == L'\\' || ch == L':' || ch < 0x20) {
            isTraversal = true;
            return false;
        }
    }

    std::vector<std::wstring> segments;
    size_t start = 0;
    while (start <= decoded.size()) {
        size_t end = decoded.find(L'/', start);
        if (end == std::string::npos) {
            end = decoded.size();
        }
        const std::wstring seg = decoded.substr(start, end - start);
        if (seg == L"..") {
            isTraversal = true;
            return false;
        }
        if (!seg.empty() && seg != L".") {
            segments.push_back(seg);
        }
        if (end == decoded.size()) {
            break;
        }
        start = end + 1;
    }

    if (segments.empty()) {
        segments.push_back(L"index.html");
    }

    std::wstring candidate = canonicalRoot;
    for (const auto& seg : segments) {
        if (!candidate.empty() && candidate.back() != L'\\') {
            candidate.push_back(L'\\');
        }
        candidate += seg;
    }

    std::wstring canonicalCandidate = GetFullPath(candidate);
    if (!IsPathInsideRoot(canonicalRoot, canonicalCandidate)) {
        isTraversal = true;
        return false;
    }

    if (IsDirectory(canonicalCandidate)) {
        std::wstring indexCandidate = canonicalCandidate;
        if (!indexCandidate.empty() && indexCandidate.back() != L'\\') {
            indexCandidate.push_back(L'\\');
        }
        indexCandidate += L"index.html";
        if (IsPathInsideRoot(canonicalRoot, indexCandidate) && IsRegularFile(indexCandidate)) {
            resolvedPath = std::move(indexCandidate);
            return true;
        }
        return false;
    }

    if (IsRegularFile(canonicalCandidate)) {
        resolvedPath = std::move(canonicalCandidate);
        return true;
    }

    return false;
}

bool ResolveExplicitFile(
    const std::wstring& canonicalRoot,
    const std::wstring& inputPath,
    std::wstring& resolvedPath,
    bool& isTraversal
) {
    resolvedPath.clear();
    isTraversal = false;

    if (inputPath.empty()) {
        return false;
    }

    if (IsAbsoluteWindowsPath(inputPath)) {
        std::wstring full = GetFullPath(inputPath);
        if (IsRegularFile(full)) {
            resolvedPath = std::move(full);
            return true;
        }
        return false;
    }

    if (!canonicalRoot.empty()) {
        std::wstring normalized = inputPath;
        std::replace(normalized.begin(), normalized.end(), L'\\', L'/');
        return ResolveStaticFile(canonicalRoot, normalized, resolvedPath, isTraversal);
    }

    std::wstring full = GetFullPath(inputPath);
    if (IsRegularFile(full)) {
        resolvedPath = std::move(full);
        return true;
    }
    return false;
}

std::string GuessMimeType(const std::wstring& filePath) {
    const size_t dot = filePath.find_last_of(L'.');
    const size_t slash = filePath.find_last_of(L"\\/");
    if (dot == std::wstring::npos || (slash != std::wstring::npos && dot < slash)) {
        return "application/octet-stream";
    }

    std::wstring ext = filePath.substr(dot);
    std::transform(ext.begin(), ext.end(), ext.begin(), [](wchar_t ch) {
        return static_cast<wchar_t>(std::towlower(ch));
    });

    if (ext == L".html" || ext == L".htm") return "text/html; charset=utf-8";
    if (ext == L".txt") return "text/plain; charset=utf-8";
    if (ext == L".css") return "text/css; charset=utf-8";
    if (ext == L".js" || ext == L".mjs") return "application/javascript; charset=utf-8";
    if (ext == L".json") return "application/json; charset=utf-8";
    if (ext == L".xml") return "application/xml; charset=utf-8";
    if (ext == L".svg") return "image/svg+xml";
    if (ext == L".png") return "image/png";
    if (ext == L".jpg" || ext == L".jpeg") return "image/jpeg";
    if (ext == L".gif") return "image/gif";
    if (ext == L".ico") return "image/x-icon";
    if (ext == L".wasm") return "application/wasm";
    return "application/octet-stream";
}

} // namespace wsh_http
