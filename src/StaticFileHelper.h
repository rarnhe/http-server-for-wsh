#pragma once

#include <string>

namespace wsh_http {

std::string Utf16ToUtf8(const std::wstring& input);
std::wstring Utf8ToUtf16(const std::string& input);

// Canonicalizes a directory path and removes trailing backslashes (except drive root).
std::wstring NormalizeDirectoryPath(const std::wstring& dirPath);

// Checks raw request URL path (before '?') for path traversal sequences like ".." or null bytes.
bool ContainsPathTraversal(const std::string& rawUrl);

// Resolves a URL path (e.g. "/index.html") safely inside canonicalRoot.
// Sets isTraversal=true if traversal is attempted.
// Returns true iff a regular file exists inside canonicalRoot.
bool ResolveStaticFile(
    const std::wstring& canonicalRoot,
    const std::wstring& urlPath,
    std::wstring& resolvedPath,
    bool& isTraversal
);

// Resolves an explicit file path passed to SendFile().
// Absolute paths are validated as existing regular files; relative paths are resolved inside canonicalRoot.
bool ResolveExplicitFile(
    const std::wstring& canonicalRoot,
    const std::wstring& inputPath,
    std::wstring& resolvedPath,
    bool& isTraversal
);

// Maps file extension to HTTP Content-Type header value.
std::string GuessMimeType(const std::wstring& filePath);

} // namespace wsh_http
