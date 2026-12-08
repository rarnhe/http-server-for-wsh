#include "HttpSysServer.h"

#include "ComGuids.h"
#include "HttpRequestObject.h"
#include "StaticFileHelper.h"

#include <ws2tcpip.h>
#include <objbase.h>
#include <oleauto.h>
#include <wchar.h>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <vector>

namespace wsh_http {

namespace {

const char* GetReasonPhrase(USHORT statusCode) noexcept {
    switch (statusCode) {
        case 200: return "OK";
        case 201: return "Created";
        case 204: return "No Content";
        case 304: return "Not Modified";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 413: return "Payload Too Large";
        case 500: return "Internal Server Error";
        case 503: return "Service Unavailable";
        default:  return "Status";
    }
}

std::wstring FormatWin32Error(ULONG errorCode, const wchar_t* step) {
    wchar_t* msgBuf = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD len = FormatMessageW(
        flags,
        nullptr,
        errorCode,
        MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        reinterpret_cast<LPWSTR>(&msgBuf),
        0,
        nullptr
    );

    std::wstring result = std::wstring(step) + L" failed (error " + std::to_wstring(errorCode) + L")";
    if (len > 0 && msgBuf != nullptr) {
        std::wstring detail(msgBuf, len);
        while (!detail.empty() && (detail.back() == L'\r' || detail.back() == L'\n' || detail.back() == L' ')) {
            detail.pop_back();
        }
        if (!detail.empty()) {
            result += L": " + detail;
        }
        LocalFree(msgBuf);
    }
    return result;
}

std::wstring NormalizeUrlPrefix(const std::wstring& prefix) {
    std::wstring normalized = prefix;
    while (!normalized.empty() && (normalized.front() == L' ' || normalized.front() == L'\t')) {
        normalized.erase(normalized.begin());
    }
    while (!normalized.empty() && (normalized.back() == L' ' || normalized.back() == L'\t')) {
        normalized.pop_back();
    }
    if (!normalized.empty() && normalized.back() != L'/') {
        normalized.push_back(L'/');
    }
    return normalized;
}

std::wstring FormatRemoteAddress(const SOCKADDR* pAddr) {
    if (pAddr == nullptr) {
        return {};
    }
    if (pAddr->sa_family == AF_INET) {
        const auto* sin = reinterpret_cast<const SOCKADDR_IN*>(pAddr);
        const auto& b = sin->sin_addr.S_un.S_un_b;
        wchar_t buf[32]{};
        std::swprintf(buf, sizeof(buf) / sizeof(buf[0]), L"%u.%u.%u.%u", b.s_b1, b.s_b2, b.s_b3, b.s_b4);
        return buf;
    }
    if (pAddr->sa_family == AF_INET6) {
        const auto* sin6 = reinterpret_cast<const SOCKADDR_IN6*>(pAddr);
        const unsigned char* bytes = sin6->sin6_addr.u.Byte;
        bool isLoopback = true;
        for (int i = 0; i < 15; ++i) {
            if (bytes[i] != 0) {
                isLoopback = false;
                break;
            }
        }
        if (isLoopback && bytes[15] == 1) {
            return L"::1";
        }
        wchar_t buf[64]{};
        std::swprintf(
            buf,
            sizeof(buf) / sizeof(buf[0]),
            L"%x:%x:%x:%x:%x:%x:%x:%x",
            (static_cast<unsigned>(bytes[0]) << 8) | bytes[1],
            (static_cast<unsigned>(bytes[2]) << 8) | bytes[3],
            (static_cast<unsigned>(bytes[4]) << 8) | bytes[5],
            (static_cast<unsigned>(bytes[6]) << 8) | bytes[7],
            (static_cast<unsigned>(bytes[8]) << 8) | bytes[9],
            (static_cast<unsigned>(bytes[10]) << 8) | bytes[11],
            (static_cast<unsigned>(bytes[12]) << 8) | bytes[13],
            (static_cast<unsigned>(bytes[14]) << 8) | bytes[15]
        );
        return buf;
    }
    return {};
}

std::string ExtractKnownRequestHeader(const HTTP_REQUEST* pRequest, HTTP_HEADER_ID id) {
    const auto& hdr = pRequest->Headers.KnownHeaders[id];
    if (hdr.pRawValue != nullptr && hdr.RawValueLength > 0) {
        return std::string(hdr.pRawValue, hdr.RawValueLength);
    }
    return {};
}

void CollectAllRequestHeaders(const HTTP_REQUEST* pRequest, HeaderList& outHeaders) {
    struct KnownHeaderDef {
        HTTP_HEADER_ID id;
        const char* name;
    };
    static constexpr KnownHeaderDef kKnownRequestHeaders[] = {
        { HttpHeaderCacheControl, "Cache-Control" },
        { HttpHeaderConnection, "Connection" },
        { HttpHeaderDate, "Date" },
        { HttpHeaderKeepAlive, "Keep-Alive" },
        { HttpHeaderPragma, "Pragma" },
        { HttpHeaderTrailer, "Trailer" },
        { HttpHeaderTransferEncoding, "Transfer-Encoding" },
        { HttpHeaderUpgrade, "Upgrade" },
        { HttpHeaderVia, "Via" },
        { HttpHeaderWarning, "Warning" },
        { HttpHeaderAllow, "Allow" },
        { HttpHeaderContentLength, "Content-Length" },
        { HttpHeaderContentType, "Content-Type" },
        { HttpHeaderContentEncoding, "Content-Encoding" },
        { HttpHeaderContentLanguage, "Content-Language" },
        { HttpHeaderContentLocation, "Content-Location" },
        { HttpHeaderContentMd5, "Content-MD5" },
        { HttpHeaderContentRange, "Content-Range" },
        { HttpHeaderExpires, "Expires" },
        { HttpHeaderLastModified, "Last-Modified" },
        { HttpHeaderAccept, "Accept" },
        { HttpHeaderAcceptCharset, "Accept-Charset" },
        { HttpHeaderAcceptEncoding, "Accept-Encoding" },
        { HttpHeaderAcceptLanguage, "Accept-Language" },
        { HttpHeaderAuthorization, "Authorization" },
        { HttpHeaderCookie, "Cookie" },
        { HttpHeaderExpect, "Expect" },
        { HttpHeaderFrom, "From" },
        { HttpHeaderHost, "Host" },
        { HttpHeaderIfMatch, "If-Match" },
        { HttpHeaderIfModifiedSince, "If-Modified-Since" },
        { HttpHeaderIfNoneMatch, "If-None-Match" },
        { HttpHeaderIfRange, "If-Range" },
        { HttpHeaderIfUnmodifiedSince, "If-Unmodified-Since" },
        { HttpHeaderMaxForwards, "Max-Forwards" },
        { HttpHeaderProxyAuthorization, "Proxy-Authorization" },
        { HttpHeaderReferer, "Referer" },
        { HttpHeaderRange, "Range" },
        { HttpHeaderTe, "TE" },
        { HttpHeaderTranslate, "Translate" },
        { HttpHeaderUserAgent, "User-Agent" }
    };

    outHeaders.clear();
    for (const auto& def : kKnownRequestHeaders) {
        std::string val = ExtractKnownRequestHeader(pRequest, def.id);
        if (!val.empty()) {
            outHeaders.emplace_back(def.name, std::move(val));
        }
    }

    if (pRequest->Headers.pUnknownHeaders != nullptr) {
        for (USHORT i = 0; i < pRequest->Headers.UnknownHeaderCount; ++i) {
            const auto& u = pRequest->Headers.pUnknownHeaders[i];
            if (u.pName != nullptr && u.NameLength > 0) {
                std::string name(u.pName, u.NameLength);
                std::string val = (u.pRawValue != nullptr && u.RawValueLength > 0)
                    ? std::string(u.pRawValue, u.RawValueLength)
                    : std::string();
                outHeaders.emplace_back(std::move(name), std::move(val));
            }
        }
    }
}

bool TryMapKnownResponseHeader(const std::string& name, HTTP_HEADER_ID& outId) noexcept {
    if (AsciiEqualsIgnoreCase(name, "Cache-Control")) { outId = HttpHeaderCacheControl; return true; }
    if (AsciiEqualsIgnoreCase(name, "Connection")) { outId = HttpHeaderConnection; return true; }
    if (AsciiEqualsIgnoreCase(name, "Pragma")) { outId = HttpHeaderPragma; return true; }
    if (AsciiEqualsIgnoreCase(name, "Allow")) { outId = HttpHeaderAllow; return true; }
    if (AsciiEqualsIgnoreCase(name, "Content-Type")) { outId = HttpHeaderContentType; return true; }
    if (AsciiEqualsIgnoreCase(name, "Content-Encoding")) { outId = HttpHeaderContentEncoding; return true; }
    if (AsciiEqualsIgnoreCase(name, "Content-Language")) { outId = HttpHeaderContentLanguage; return true; }
    if (AsciiEqualsIgnoreCase(name, "Content-Location")) { outId = HttpHeaderContentLocation; return true; }
    if (AsciiEqualsIgnoreCase(name, "Expires")) { outId = HttpHeaderExpires; return true; }
    if (AsciiEqualsIgnoreCase(name, "Last-Modified")) { outId = HttpHeaderLastModified; return true; }
    if (AsciiEqualsIgnoreCase(name, "ETag")) { outId = HttpHeaderEtag; return true; }
    if (AsciiEqualsIgnoreCase(name, "Location")) { outId = HttpHeaderLocation; return true; }
    if (AsciiEqualsIgnoreCase(name, "Vary")) { outId = HttpHeaderVary; return true; }
    if (AsciiEqualsIgnoreCase(name, "Server")) { outId = HttpHeaderServer; return true; }
    if (AsciiEqualsIgnoreCase(name, "WWW-Authenticate")) { outId = HttpHeaderWwwAuthenticate; return true; }
    return false;
}

HeaderList MergeResponseHeaders(const HeaderList& defaults, const HeaderList& overrides) {
    HeaderList merged = defaults;
    for (const auto& kv : overrides) {
        bool found = false;
        for (auto it = merged.begin(); it != merged.end(); ++it) {
            if (AsciiEqualsIgnoreCase(it->first, kv.first)) {
                found = true;
                if (kv.second.empty()) {
                    merged.erase(it);
                } else {
                    it->second = kv.second;
                }
                break;
            }
        }
        if (!found && !kv.second.empty()) {
            merged.push_back(kv);
        }
    }
    return merged;
}

void ApplyResponseHeaders(
    HTTP_RESPONSE& response,
    const HeaderList& mergedHeaders,
    std::vector<HTTP_UNKNOWN_HEADER>& unknownHeaders
) {
    unknownHeaders.clear();
    unknownHeaders.reserve(mergedHeaders.size());

    for (const auto& kv : mergedHeaders) {
        if (kv.first.empty() || kv.second.empty()) {
            continue;
        }
        // Content-Length is always computed from the actual payload size.
        if (AsciiEqualsIgnoreCase(kv.first, "Content-Length")) {
            continue;
        }
        HTTP_HEADER_ID knownId{};
        if (TryMapKnownResponseHeader(kv.first, knownId)) {
            response.Headers.KnownHeaders[knownId].pRawValue = kv.second.c_str();
            response.Headers.KnownHeaders[knownId].RawValueLength = static_cast<USHORT>(kv.second.size());
        } else {
            HTTP_UNKNOWN_HEADER uh{};
            uh.pName = kv.first.c_str();
            uh.NameLength = static_cast<USHORT>(kv.first.size());
            uh.pRawValue = kv.second.c_str();
            uh.RawValueLength = static_cast<USHORT>(kv.second.size());
            unknownHeaders.push_back(uh);
        }
    }

    if (!unknownHeaders.empty()) {
        response.Headers.UnknownHeaderCount = static_cast<USHORT>(unknownHeaders.size());
        response.Headers.pUnknownHeaders = unknownHeaders.data();
    }
}

const VARIANT* GetLogicalArg(const DISPPARAMS* pDispParams, UINT logicalIndex) noexcept {
    if (pDispParams == nullptr || logicalIndex >= pDispParams->cArgs) {
        return nullptr;
    }
    return &pDispParams->rgvarg[pDispParams->cArgs - 1 - logicalIndex];
}

bool IsMissingArg(const VARIANT* v) noexcept {
    if (v == nullptr) return true;
    return v->vt == VT_EMPTY || v->vt == VT_NULL ||
           (v->vt == VT_ERROR && v->scode == DISP_E_PARAMNOTFOUND);
}

HRESULT VariantToWString(const VARIANT& var, std::wstring& out) {
    if (var.vt == VT_EMPTY || var.vt == VT_NULL) {
        out.clear();
        return S_OK;
    }
    VARIANT converted;
    VariantInit(&converted);
    HRESULT hr = VariantChangeType(&converted, const_cast<VARIANT*>(&var), 0, VT_BSTR);
    if (FAILED(hr)) {
        return hr;
    }
    if (converted.bstrVal != nullptr) {
        out.assign(converted.bstrVal, SysStringLen(converted.bstrVal));
    } else {
        out.clear();
    }
    VariantClear(&converted);
    return S_OK;
}

HRESULT VariantToLong(const VARIANT& var, LONG& out) {
    VARIANT converted;
    VariantInit(&converted);
    HRESULT hr = VariantChangeType(&converted, const_cast<VARIANT*>(&var), 0, VT_I4);
    if (FAILED(hr)) {
        return hr;
    }
    out = converted.lVal;
    VariantClear(&converted);
    return S_OK;
}

HRESULT SetException(EXCEPINFO* pExcepInfo, const std::wstring& message, ULONG win32Error) {
    if (pExcepInfo != nullptr) {
        std::memset(pExcepInfo, 0, sizeof(EXCEPINFO));
        pExcepInfo->scode = win32Error != 0 ? HRESULT_FROM_WIN32(win32Error) : E_FAIL;
        pExcepInfo->bstrSource = SysAllocString(kProgId);
        pExcepInfo->bstrDescription = SysAllocString(message.c_str());
        return DISP_E_EXCEPTION;
    }
    return win32Error != 0 ? HRESULT_FROM_WIN32(win32Error) : E_FAIL;
}

} // namespace

HttpServerCore::HttpServerCore()
    : defaultHeaders_{
          { "X-Content-Type-Options", "nosniff" },
          { "X-Frame-Options", "SAMEORIGIN" },
          { "Referrer-Policy", "no-referrer" },
          { "Cache-Control", "no-store" }
      } {}

HttpServerCore::~HttpServerCore() {
    Stop();
}

bool HttpServerCore::Start(const std::wstring& urlPrefix, std::wstring& errorMessage) {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    if (running_.load(std::memory_order_acquire)) {
        lastError_.store(ERROR_ALREADY_INITIALIZED, std::memory_order_release);
        errorMessage = L"Server is already running.";
        return false;
    }

    const std::wstring normalizedPrefix = NormalizeUrlPrefix(urlPrefix);
    if (normalizedPrefix.empty()) {
        lastError_.store(ERROR_INVALID_PARAMETER, std::memory_order_release);
        errorMessage = L"URL prefix must not be empty (example: http://127.0.0.1:18080/).";
        return false;
    }

    const HTTPAPI_VERSION apiVersion = HTTPAPI_VERSION_2;
    ULONG rc = HttpInitialize(apiVersion, HTTP_INITIALIZE_SERVER, nullptr);
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpInitialize");
        return false;
    }
    httpInitialized_ = true;

    rc = HttpCreateServerSession(apiVersion, &sessionId_, 0);
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpCreateServerSession");
        CleanupHandlesLocked();
        return false;
    }

    rc = HttpCreateUrlGroup(sessionId_, &urlGroupId_, 0);
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpCreateUrlGroup");
        CleanupHandlesLocked();
        return false;
    }

    rc = HttpCreateRequestQueue(apiVersion, nullptr, nullptr, 0, &hReqQueue_);
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpCreateRequestQueue");
        CleanupHandlesLocked();
        return false;
    }

    HTTP_BINDING_INFO binding{};
    binding.Flags.Present = 1;
    binding.RequestQueueHandle = hReqQueue_;
    rc = HttpSetUrlGroupProperty(urlGroupId_, HttpServerBindingProperty, &binding, sizeof(binding));
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpSetUrlGroupProperty");
        CleanupHandlesLocked();
        return false;
    }

    rc = HttpAddUrlToUrlGroup(urlGroupId_, normalizedPrefix.c_str(), 0, 0);
    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        errorMessage = FormatWin32Error(rc, L"HttpAddUrlToUrlGroup");
        CleanupHandlesLocked();
        return false;
    }

    {
        std::lock_guard<std::mutex> cfgLock(configMutex_);
        urlPrefix_ = normalizedPrefix;
    }

    {
        std::lock_guard<std::mutex> qLock(queueMutex_);
        requestQueue_.clear();
    }

    lastError_.store(0, std::memory_order_release);
    running_.store(true, std::memory_order_release);

    workerThread_ = std::thread(&HttpServerCore::WorkerLoop, this);
    return true;
}

void HttpServerCore::Stop() {
    std::lock_guard<std::mutex> lock(lifecycleMutex_);

    const bool wasRunning = running_.exchange(false, std::memory_order_acq_rel);
    if (!wasRunning && !httpInitialized_ && hReqQueue_ == nullptr) {
        return;
    }

    queueCv_.notify_all();

    if (hReqQueue_ != nullptr) {
        HttpShutdownRequestQueue(hReqQueue_);
    }

    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    {
        std::unique_lock<std::shared_mutex> ioLock(ioMutex_);
        {
            std::lock_guard<std::mutex> qLock(queueMutex_);
            requestQueue_.clear();
        }
        CleanupHandlesLocked();
    }

    {
        std::lock_guard<std::mutex> cfgLock(configMutex_);
        urlPrefix_.clear();
    }
}

void HttpServerCore::CleanupHandlesLocked() {
    if (urlGroupId_ != 0) {
        std::wstring prefix;
        {
            std::lock_guard<std::mutex> cfgLock(configMutex_);
            prefix = urlPrefix_;
        }
        if (!prefix.empty()) {
            HttpRemoveUrlFromUrlGroup(urlGroupId_, prefix.c_str(), 0);
        }
        HttpCloseUrlGroup(urlGroupId_);
        urlGroupId_ = 0;
    }
    if (sessionId_ != 0) {
        HttpCloseServerSession(sessionId_);
        sessionId_ = 0;
    }
    if (hReqQueue_ != nullptr) {
        HttpCloseRequestQueue(hReqQueue_);
        hReqQueue_ = nullptr;
    }
    if (httpInitialized_) {
        HttpTerminate(HTTP_INITIALIZE_SERVER, nullptr);
        httpInitialized_ = false;
    }
}

bool HttpServerCore::IsRunning() const noexcept {
    return running_.load(std::memory_order_acquire);
}

void HttpServerCore::SetStaticRoot(const std::wstring& dirPath) {
    const std::wstring normalized = NormalizeDirectoryPath(dirPath);
    std::lock_guard<std::mutex> cfgLock(configMutex_);
    staticRoot_ = normalized;
}

std::wstring HttpServerCore::GetStaticRoot() const {
    std::lock_guard<std::mutex> cfgLock(configMutex_);
    return staticRoot_;
}

std::wstring HttpServerCore::GetUrlPrefix() const {
    std::lock_guard<std::mutex> cfgLock(configMutex_);
    return urlPrefix_;
}

ULONG HttpServerCore::GetLastErrorCode() const noexcept {
    return lastError_.load(std::memory_order_acquire);
}

bool HttpServerCore::SetDefaultHeader(const std::string& name, const std::string& value) {
    if (!IsValidHeaderName(name) || !IsValidHeaderValue(value)) {
        return false;
    }
    if (AsciiEqualsIgnoreCase(name, "Content-Length")) {
        return false;
    }

    std::lock_guard<std::mutex> cfgLock(configMutex_);
    for (auto it = defaultHeaders_.begin(); it != defaultHeaders_.end(); ++it) {
        if (AsciiEqualsIgnoreCase(it->first, name)) {
            if (value.empty()) {
                defaultHeaders_.erase(it);
            } else {
                it->second = value;
            }
            return true;
        }
    }
    if (!value.empty()) {
        defaultHeaders_.emplace_back(name, value);
    }
    return true;
}

HeaderList HttpServerCore::GetDefaultHeadersSnapshot() const {
    std::lock_guard<std::mutex> cfgLock(configMutex_);
    return defaultHeaders_;
}

bool HttpServerCore::NextRequest(int timeoutMs, ReceivedRequest& outRequest) {
    std::unique_lock<std::mutex> lock(queueMutex_);

    auto ready = [this]() {
        return !requestQueue_.empty() || !running_.load(std::memory_order_acquire);
    };

    if (!ready()) {
        if (timeoutMs == 0) {
            return false;
        }
        if (timeoutMs < 0) {
            queueCv_.wait(lock, ready);
        } else {
            queueCv_.wait_for(lock, std::chrono::milliseconds(timeoutMs), ready);
        }
    }

    if (requestQueue_.empty()) {
        return false;
    }

    outRequest = std::move(requestQueue_.front());
    requestQueue_.pop_front();
    return true;
}

bool HttpServerCore::SendBytesResponse(
    HTTP_REQUEST_ID requestId,
    USHORT statusCode,
    const std::string& bodyBytes,
    const std::string& contentType,
    const HeaderList& extraHeaders,
    const std::string& allowHeader
) {
    std::shared_lock<std::shared_mutex> ioLock(ioMutex_);
    if (!running_.load(std::memory_order_acquire) || hReqQueue_ == nullptr) {
        return false;
    }

    const char* reason = GetReasonPhrase(statusCode);
    const std::string contentLengthStr = std::to_string(bodyBytes.size());

    HeaderList mergedHeaders = MergeResponseHeaders(GetDefaultHeadersSnapshot(), extraHeaders);
    std::vector<HTTP_UNKNOWN_HEADER> unknownHeaders;

    HTTP_RESPONSE response{};
    response.StatusCode = statusCode;
    response.pReason = reason;
    response.ReasonLength = static_cast<USHORT>(std::strlen(reason));

    ApplyResponseHeaders(response, mergedHeaders, unknownHeaders);

    if (!contentType.empty()) {
        response.Headers.KnownHeaders[HttpHeaderContentType].pRawValue = contentType.c_str();
        response.Headers.KnownHeaders[HttpHeaderContentType].RawValueLength =
            static_cast<USHORT>(contentType.size());
    }

    response.Headers.KnownHeaders[HttpHeaderContentLength].pRawValue = contentLengthStr.c_str();
    response.Headers.KnownHeaders[HttpHeaderContentLength].RawValueLength =
        static_cast<USHORT>(contentLengthStr.size());

    if (!allowHeader.empty()) {
        response.Headers.KnownHeaders[HttpHeaderAllow].pRawValue = allowHeader.c_str();
        response.Headers.KnownHeaders[HttpHeaderAllow].RawValueLength =
            static_cast<USHORT>(allowHeader.size());
    }

    HTTP_DATA_CHUNK dataChunk{};
    if (!bodyBytes.empty() && statusCode != 204 && statusCode != 304) {
        dataChunk.DataChunkType = HttpDataChunkFromMemory;
        dataChunk.FromMemory.pBuffer = const_cast<char*>(bodyBytes.data());
        dataChunk.FromMemory.BufferLength = static_cast<ULONG>(bodyBytes.size());
        response.EntityChunkCount = 1;
        response.pEntityChunks = &dataChunk;
    }

    ULONG bytesSent = 0;
    const ULONG rc = HttpSendHttpResponse(
        hReqQueue_,
        requestId,
        0,
        &response,
        nullptr,
        &bytesSent,
        nullptr,
        0,
        nullptr,
        nullptr
    );

    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        return false;
    }
    return true;
}

bool HttpServerCore::SendTextResponse(
    HTTP_REQUEST_ID requestId,
    USHORT statusCode,
    const std::string& bodyUtf8,
    const std::string& contentType,
    const HeaderList& extraHeaders,
    const std::string& allowHeader
) {
    return SendBytesResponse(requestId, statusCode, bodyUtf8, contentType, extraHeaders, allowHeader);
}

bool HttpServerCore::SendFileResponse(
    HTTP_REQUEST_ID requestId,
    const std::wstring& filePath,
    const std::string& explicitContentType,
    const HeaderList& extraHeaders
) {
    std::shared_lock<std::shared_mutex> ioLock(ioMutex_);
    if (!running_.load(std::memory_order_acquire) || hReqQueue_ == nullptr) {
        return false;
    }

    HANDLE hFile = CreateFileW(
        filePath.c_str(),
        GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr,
        OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL | FILE_FLAG_SEQUENTIAL_SCAN,
        nullptr
    );
    if (hFile == INVALID_HANDLE_VALUE) {
        lastError_.store(GetLastError(), std::memory_order_release);
        return false;
    }

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(hFile, &fileSize)) {
        lastError_.store(GetLastError(), std::memory_order_release);
        CloseHandle(hFile);
        return false;
    }

    const std::string mime = explicitContentType.empty() ? GuessMimeType(filePath) : explicitContentType;
    const std::string contentLengthStr = std::to_string(fileSize.QuadPart);
    const char* reason = GetReasonPhrase(200);

    HeaderList mergedHeaders = MergeResponseHeaders(GetDefaultHeadersSnapshot(), extraHeaders);
    std::vector<HTTP_UNKNOWN_HEADER> unknownHeaders;

    HTTP_RESPONSE response{};
    response.StatusCode = 200;
    response.pReason = reason;
    response.ReasonLength = static_cast<USHORT>(std::strlen(reason));

    ApplyResponseHeaders(response, mergedHeaders, unknownHeaders);

    response.Headers.KnownHeaders[HttpHeaderContentType].pRawValue = mime.c_str();
    response.Headers.KnownHeaders[HttpHeaderContentType].RawValueLength =
        static_cast<USHORT>(mime.size());

    response.Headers.KnownHeaders[HttpHeaderContentLength].pRawValue = contentLengthStr.c_str();
    response.Headers.KnownHeaders[HttpHeaderContentLength].RawValueLength =
        static_cast<USHORT>(contentLengthStr.size());

    HTTP_DATA_CHUNK dataChunk{};
    if (fileSize.QuadPart > 0) {
        dataChunk.DataChunkType = HttpDataChunkFromFileHandle;
        dataChunk.FromFileHandle.ByteRange.StartingOffset.QuadPart = 0;
        dataChunk.FromFileHandle.ByteRange.Length.QuadPart = static_cast<ULONGLONG>(fileSize.QuadPart);
        dataChunk.FromFileHandle.FileHandle = hFile;
        response.EntityChunkCount = 1;
        response.pEntityChunks = &dataChunk;
    }

    ULONG bytesSent = 0;
    const ULONG rc = HttpSendHttpResponse(
        hReqQueue_,
        requestId,
        0,
        &response,
        nullptr,
        &bytesSent,
        nullptr,
        0,
        nullptr,
        nullptr
    );

    CloseHandle(hFile);

    if (rc != NO_ERROR) {
        lastError_.store(rc, std::memory_order_release);
        return false;
    }
    return true;
}

void HttpServerCore::WorkerLoop() {
    std::vector<BYTE> buffer(16384);
    HTTP_REQUEST_ID requestId = HTTP_NULL_ID;

    while (running_.load(std::memory_order_acquire)) {
        ULONG bytesReceived = 0;
        auto* pRequest = reinterpret_cast<PHTTP_REQUEST>(buffer.data());

        const ULONG rc = HttpReceiveHttpRequest(
            hReqQueue_,
            requestId,
            0,
            pRequest,
            static_cast<ULONG>(buffer.size()),
            &bytesReceived,
            nullptr
        );

        if (rc == ERROR_MORE_DATA) {
            requestId = pRequest->RequestId;
            buffer.resize(bytesReceived);
            continue;
        }
        if (rc == ERROR_OPERATION_ABORTED || rc == ERROR_INVALID_HANDLE) {
            break;
        }
        if (rc == ERROR_CONNECTION_INVALID) {
            requestId = HTTP_NULL_ID;
            continue;
        }
        if (rc != NO_ERROR) {
            lastError_.store(rc, std::memory_order_release);
            requestId = HTTP_NULL_ID;
            if (!running_.load(std::memory_order_acquire)) {
                break;
            }
            continue;
        }

        HandleIncomingRequest(pRequest);
        requestId = HTTP_NULL_ID;
    }
}

void HttpServerCore::HandleIncomingRequest(PHTTP_REQUEST pRequest) {
    if (pRequest->Verb != HttpVerbGET && pRequest->Verb != HttpVerbPOST) {
        SendTextResponse(
            pRequest->RequestId,
            405,
            "Method Not Allowed",
            "text/plain; charset=utf-8",
            {},
            "GET, POST"
        );
        return;
    }

    std::string rawUrl;
    if (pRequest->pRawUrl != nullptr && pRequest->RawUrlLength > 0) {
        rawUrl.assign(pRequest->pRawUrl, pRequest->RawUrlLength);
    }

    std::wstring absPath = L"/";
    if (pRequest->CookedUrl.pAbsPath != nullptr && pRequest->CookedUrl.AbsPathLength > 0) {
        absPath.assign(
            pRequest->CookedUrl.pAbsPath,
            pRequest->CookedUrl.AbsPathLength / sizeof(WCHAR)
        );
    }

    std::wstring query;
    if (pRequest->CookedUrl.pQueryString != nullptr && pRequest->CookedUrl.QueryStringLength > 0) {
        query.assign(
            pRequest->CookedUrl.pQueryString,
            pRequest->CookedUrl.QueryStringLength / sizeof(WCHAR)
        );
        if (!query.empty() && query.front() == L'?') {
            query.erase(query.begin());
        }
    }

    // Automatic kernel-mode static file serving for GET when StaticRoot is configured.
    if (pRequest->Verb == HttpVerbGET) {
        const std::wstring staticRoot = GetStaticRoot();
        if (!staticRoot.empty()) {
            if (ContainsPathTraversal(rawUrl)) {
                SendTextResponse(pRequest->RequestId, 403, "Forbidden", "text/plain; charset=utf-8");
                return;
            }

            std::wstring resolvedPath;
            bool isTraversal = false;
            if (ResolveStaticFile(staticRoot, absPath, resolvedPath, isTraversal)) {
                SendFileResponse(pRequest->RequestId, resolvedPath, "");
                return;
            }
            if (isTraversal) {
                SendTextResponse(pRequest->RequestId, 403, "Forbidden", "text/plain; charset=utf-8");
                return;
            }
        }
    }

    ReceivedRequest req;
    req.requestId = pRequest->RequestId;
    req.method = (pRequest->Verb == HttpVerbGET) ? L"GET" : L"POST";
    req.path = std::move(absPath);
    req.query = std::move(query);
    req.rawUrl = Utf8ToUtf16(rawUrl);
    req.contentType = Utf8ToUtf16(ExtractKnownRequestHeader(pRequest, HttpHeaderContentType));
    req.host = Utf8ToUtf16(ExtractKnownRequestHeader(pRequest, HttpHeaderHost));
    req.referer = Utf8ToUtf16(ExtractKnownRequestHeader(pRequest, HttpHeaderReferer));
    req.userAgent = Utf8ToUtf16(ExtractKnownRequestHeader(pRequest, HttpHeaderUserAgent));
    req.remoteAddress = FormatRemoteAddress(pRequest->Address.pRemoteAddress);

    CollectAllRequestHeaders(pRequest, req.headers);
    for (const auto& kv : req.headers) {
        if (AsciiEqualsIgnoreCase(kv.first, "Origin")) {
            req.origin = Utf8ToUtf16(kv.second);
            break;
        }
    }

    if (pRequest->Verb == HttpVerbPOST) {
        // Collect any pre-populated memory chunks first.
        for (USHORT i = 0; i < pRequest->EntityChunkCount; ++i) {
            const HTTP_DATA_CHUNK& chunk = pRequest->pEntityChunks[i];
            if (chunk.DataChunkType == HttpDataChunkFromMemory &&
                chunk.FromMemory.pBuffer != nullptr &&
                chunk.FromMemory.BufferLength > 0) {
                if (req.bodyBytes.size() + chunk.FromMemory.BufferLength > kMaxRequestBodyBytes) {
                    SendTextResponse(
                        pRequest->RequestId,
                        413,
                        "Payload Too Large",
                        "text/plain; charset=utf-8"
                    );
                    return;
                }
                req.bodyBytes.append(
                    static_cast<const char*>(chunk.FromMemory.pBuffer),
                    chunk.FromMemory.BufferLength
                );
            }
        }

        // Read remaining entity body chunks from HTTP.sys.
        if ((pRequest->Flags & HTTP_REQUEST_FLAG_MORE_ENTITY_BODY_EXISTS) != 0) {
            std::vector<char> chunkBuf(8192);
            while (running_.load(std::memory_order_acquire)) {
                ULONG bytesRead = 0;
                const ULONG rc = HttpReceiveRequestEntityBody(
                    hReqQueue_,
                    pRequest->RequestId,
                    0,
                    chunkBuf.data(),
                    static_cast<ULONG>(chunkBuf.size()),
                    &bytesRead,
                    nullptr
                );

                if (rc == NO_ERROR || rc == ERROR_HANDLE_EOF) {
                    if (bytesRead > 0) {
                        if (req.bodyBytes.size() + bytesRead > kMaxRequestBodyBytes) {
                            SendTextResponse(
                                pRequest->RequestId,
                                413,
                                "Payload Too Large",
                                "text/plain; charset=utf-8"
                            );
                            return;
                        }
                        req.bodyBytes.append(chunkBuf.data(), bytesRead);
                    }
                    if (rc == ERROR_HANDLE_EOF) {
                        break;
                    }
                    continue;
                }

                if (rc == ERROR_CONNECTION_INVALID || rc == ERROR_OPERATION_ABORTED) {
                    return;
                }

                lastError_.store(rc, std::memory_order_release);
                SendTextResponse(pRequest->RequestId, 400, "Bad Request", "text/plain; charset=utf-8");
                return;
            }
        }
    }

    {
        std::lock_guard<std::mutex> qLock(queueMutex_);
        if (!running_.load(std::memory_order_acquire)) {
            return;
        }
        requestQueue_.push_back(std::move(req));
    }
    queueCv_.notify_one();
}

// ============================================================================
// HttpServerObject (COM IDispatch)
// ============================================================================

HttpServerObject::HttpServerObject()
    : core_(std::make_shared<HttpServerCore>()) {
    DllAddRef();
}

HttpServerObject::~HttpServerObject() {
    if (core_) {
        core_->Stop();
    }
    DllRelease();
}

HRESULT STDMETHODCALLTYPE HttpServerObject::QueryInterface(REFIID riid, void** ppvObject) {
    if (ppvObject == nullptr) {
        return E_POINTER;
    }
    *ppvObject = nullptr;
    if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IDispatch)) {
        *ppvObject = static_cast<IDispatch*>(this);
        AddRef();
        return S_OK;
    }
    return E_NOINTERFACE;
}

ULONG STDMETHODCALLTYPE HttpServerObject::AddRef() {
    return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE HttpServerObject::Release() {
    const ULONG count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (count == 0) {
        delete this;
    }
    return count;
}

HRESULT STDMETHODCALLTYPE HttpServerObject::GetTypeInfoCount(UINT* pctinfo) {
    if (pctinfo == nullptr) {
        return E_POINTER;
    }
    *pctinfo = 0;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE HttpServerObject::GetTypeInfo(UINT, LCID, ITypeInfo** ppTInfo) {
    if (ppTInfo != nullptr) {
        *ppTInfo = nullptr;
    }
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE HttpServerObject::GetIDsOfNames(
    REFIID riid,
    LPOLESTR* rgszNames,
    UINT cNames,
    LCID,
    DISPID* rgDispId
) {
    if (!IsEqualIID(riid, IID_NULL)) {
        return DISP_E_UNKNOWNINTERFACE;
    }
    if (rgszNames == nullptr || rgDispId == nullptr || cNames == 0) {
        return E_INVALIDARG;
    }

    struct NameMapEntry {
        const wchar_t* name;
        DISPID id;
    };
    static constexpr NameMapEntry kNames[] = {
        { L"Start", kDispIdStart },
        { L"Stop", kDispIdStop },
        { L"NextRequest", kDispIdNextRequest },
        { L"SetStaticRoot", kDispIdSetStaticRoot },
        { L"StaticRoot", kDispIdStaticRoot },
        { L"IsRunning", kDispIdIsRunning },
        { L"UrlPrefix", kDispIdUrlPrefix },
        { L"LastError", kDispIdLastError },
        { L"SetDefaultHeader", kDispIdSetDefaultHeader }
    };

    HRESULT hr = S_OK;
    for (UINT i = 0; i < cNames; ++i) {
        rgDispId[i] = DISPID_UNKNOWN;
        for (const auto& entry : kNames) {
            if (_wcsicmp(rgszNames[i], entry.name) == 0) {
                rgDispId[i] = entry.id;
                break;
            }
        }
        if (rgDispId[i] == DISPID_UNKNOWN) {
            hr = DISP_E_UNKNOWNNAME;
        }
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE HttpServerObject::Invoke(
    DISPID dispIdMember,
    REFIID riid,
    LCID,
    WORD wFlags,
    DISPPARAMS* pDispParams,
    VARIANT* pVarResult,
    EXCEPINFO* pExcepInfo,
    UINT* puArgErr
) {
    if (!IsEqualIID(riid, IID_NULL)) {
        return DISP_E_UNKNOWNINTERFACE;
    }
    if (pVarResult != nullptr) {
        VariantInit(pVarResult);
    }

    switch (dispIdMember) {
        case kDispIdStart: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            const VARIANT* prefixArg = GetLogicalArg(pDispParams, 0);
            if (IsMissingArg(prefixArg)) {
                return DISP_E_BADPARAMCOUNT;
            }
            std::wstring prefix;
            HRESULT hr = VariantToWString(*prefixArg, prefix);
            if (FAILED(hr)) {
                if (puArgErr != nullptr) *puArgErr = 0;
                return DISP_E_TYPEMISMATCH;
            }

            std::wstring errMsg;
            if (!core_->Start(prefix, errMsg)) {
                return SetException(pExcepInfo, errMsg, core_->GetLastErrorCode());
            }

            if (pVarResult != nullptr) {
                pVarResult->vt = VT_BOOL;
                pVarResult->boolVal = VARIANT_TRUE;
            }
            return S_OK;
        }

        case kDispIdStop: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            core_->Stop();
            return S_OK;
        }

        case kDispIdNextRequest: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            LONG timeoutMs = -1;
            const VARIANT* timeoutArg = GetLogicalArg(pDispParams, 0);
            if (!IsMissingArg(timeoutArg)) {
                HRESULT hr = VariantToLong(*timeoutArg, timeoutMs);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 0;
                    return DISP_E_TYPEMISMATCH;
                }
            }

            ReceivedRequest req;
            const bool gotRequest = core_->NextRequest(static_cast<int>(timeoutMs), req);
            if (pVarResult != nullptr) {
                if (!gotRequest) {
                    pVarResult->vt = VT_NULL;
                } else {
                    auto* reqObj = new HttpRequestObject(core_, std::move(req));
                    pVarResult->vt = VT_DISPATCH;
                    pVarResult->pdispVal = static_cast<IDispatch*>(reqObj);
                }
            }
            return S_OK;
        }

        case kDispIdSetStaticRoot: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            const VARIANT* dirArg = GetLogicalArg(pDispParams, 0);
            if (dirArg == nullptr) {
                return DISP_E_BADPARAMCOUNT;
            }
            std::wstring dirPath;
            HRESULT hr = VariantToWString(*dirArg, dirPath);
            if (FAILED(hr)) {
                if (puArgErr != nullptr) *puArgErr = 0;
                return DISP_E_TYPEMISMATCH;
            }
            core_->SetStaticRoot(dirPath);
            return S_OK;
        }

        case kDispIdStaticRoot: {
            if ((wFlags & DISPATCH_PROPERTYPUT) != 0) {
                if (pDispParams == nullptr || pDispParams->cArgs < 1) {
                    return DISP_E_BADPARAMCOUNT;
                }
                std::wstring dirPath;
                HRESULT hr = VariantToWString(pDispParams->rgvarg[0], dirPath);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 0;
                    return DISP_E_TYPEMISMATCH;
                }
                core_->SetStaticRoot(dirPath);
                return S_OK;
            }
            if ((wFlags & DISPATCH_PROPERTYGET) != 0) {
                if (pVarResult != nullptr) {
                    const std::wstring root = core_->GetStaticRoot();
                    pVarResult->vt = VT_BSTR;
                    pVarResult->bstrVal = SysAllocStringLen(root.data(), static_cast<UINT>(root.size()));
                }
                return S_OK;
            }
            return DISP_E_MEMBERNOTFOUND;
        }

        case kDispIdIsRunning: {
            if ((wFlags & (DISPATCH_PROPERTYGET | DISPATCH_METHOD)) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            if (pVarResult != nullptr) {
                pVarResult->vt = VT_BOOL;
                pVarResult->boolVal = core_->IsRunning() ? VARIANT_TRUE : VARIANT_FALSE;
            }
            return S_OK;
        }

        case kDispIdUrlPrefix: {
            if ((wFlags & (DISPATCH_PROPERTYGET | DISPATCH_METHOD)) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            if (pVarResult != nullptr) {
                const std::wstring prefix = core_->GetUrlPrefix();
                pVarResult->vt = VT_BSTR;
                pVarResult->bstrVal = SysAllocStringLen(prefix.data(), static_cast<UINT>(prefix.size()));
            }
            return S_OK;
        }

        case kDispIdLastError: {
            if ((wFlags & (DISPATCH_PROPERTYGET | DISPATCH_METHOD)) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            if (pVarResult != nullptr) {
                pVarResult->vt = VT_I4;
                pVarResult->lVal = static_cast<LONG>(core_->GetLastErrorCode());
            }
            return S_OK;
        }

        case kDispIdSetDefaultHeader: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            const VARIANT* nameArg = GetLogicalArg(pDispParams, 0);
            const VARIANT* valArg = GetLogicalArg(pDispParams, 1);
            if (IsMissingArg(nameArg)) {
                return DISP_E_BADPARAMCOUNT;
            }
            std::wstring nameWide;
            HRESULT hr = VariantToWString(*nameArg, nameWide);
            if (FAILED(hr)) {
                if (puArgErr != nullptr) *puArgErr = 0;
                return DISP_E_TYPEMISMATCH;
            }
            std::wstring valWide;
            if (!IsMissingArg(valArg)) {
                hr = VariantToWString(*valArg, valWide);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 1;
                    return DISP_E_TYPEMISMATCH;
                }
            }
            const bool ok = core_->SetDefaultHeader(Utf16ToUtf8(nameWide), Utf16ToUtf8(valWide));
            if (pVarResult != nullptr) {
                pVarResult->vt = VT_BOOL;
                pVarResult->boolVal = ok ? VARIANT_TRUE : VARIANT_FALSE;
            }
            return S_OK;
        }

        default:
            return DISP_E_MEMBERNOTFOUND;
    }
}

} // namespace wsh_http
