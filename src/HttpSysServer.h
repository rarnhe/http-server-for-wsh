#pragma once

#include <winsock2.h>
#include <windows.h>
#include <http.h>
#include <oaidl.h>

#include <atomic>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace wsh_http {

using HeaderList = std::vector<std::pair<std::string, std::string>>;

struct ReceivedRequest {
    HTTP_REQUEST_ID requestId = HTTP_NULL_ID;
    std::wstring method;
    std::wstring path;
    std::wstring query;
    std::wstring rawUrl;
    std::wstring contentType;
    std::wstring host;
    std::wstring origin;
    std::wstring referer;
    std::wstring userAgent;
    std::wstring remoteAddress;
    HeaderList headers;
    std::string bodyBytes;
};

// Thread-safe HTTP.sys v2 server engine shared by the COM server and active request objects.
class HttpServerCore {
public:
    HttpServerCore();
    ~HttpServerCore();

    HttpServerCore(const HttpServerCore&) = delete;
    HttpServerCore& operator=(const HttpServerCore&) = delete;

    bool Start(const std::wstring& urlPrefix, std::wstring& errorMessage);
    void Stop();

    bool IsRunning() const noexcept;
    void SetStaticRoot(const std::wstring& dirPath);
    std::wstring GetStaticRoot() const;
    std::wstring GetUrlPrefix() const;
    ULONG GetLastErrorCode() const noexcept;

    // Sets or overrides a server-wide default response header.
    // Passing an empty value removes that default header.
    bool SetDefaultHeader(const std::string& name, const std::string& value);
    HeaderList GetDefaultHeadersSnapshot() const;

    // Waits for the next dynamic GET/POST request.
    // timeoutMs < 0: wait indefinitely until a request arrives or Stop() is called.
    // timeoutMs == 0: poll immediately.
    // timeoutMs > 0: wait up to timeoutMs milliseconds.
    bool NextRequest(int timeoutMs, ReceivedRequest& outRequest);

    bool SendBytesResponse(
        HTTP_REQUEST_ID requestId,
        USHORT statusCode,
        const std::string& bodyBytes,
        const std::string& contentType,
        const HeaderList& extraHeaders = {},
        const std::string& allowHeader = {}
    );

    bool SendTextResponse(
        HTTP_REQUEST_ID requestId,
        USHORT statusCode,
        const std::string& bodyUtf8,
        const std::string& contentType,
        const HeaderList& extraHeaders = {},
        const std::string& allowHeader = {}
    );

    bool SendFileResponse(
        HTTP_REQUEST_ID requestId,
        const std::wstring& filePath,
        const std::string& explicitContentType,
        const HeaderList& extraHeaders = {}
    );

private:
    static constexpr size_t kMaxRequestBodyBytes = 10 * 1024 * 1024; // 10 MiB

    void WorkerLoop();
    void HandleIncomingRequest(PHTTP_REQUEST pRequest);
    void CleanupHandlesLocked();

    mutable std::mutex lifecycleMutex_;
    mutable std::mutex configMutex_;
    mutable std::shared_mutex ioMutex_;

    std::mutex queueMutex_;
    std::condition_variable queueCv_;
    std::deque<ReceivedRequest> requestQueue_;

    std::atomic<bool> running_{ false };
    std::atomic<ULONG> lastError_{ 0 };

    std::wstring urlPrefix_;
    std::wstring staticRoot_;
    HeaderList defaultHeaders_;

    bool httpInitialized_ = false;
    HTTP_SERVER_SESSION_ID sessionId_ = 0;
    HTTP_URL_GROUP_ID urlGroupId_ = 0;
    HANDLE hReqQueue_ = nullptr;
    std::thread workerThread_;
};

// COM IDispatch wrapper exposed to WSH JScript as ActiveXObject("WshHttpServer.Server").
class HttpServerObject final : public IDispatch {
public:
    HttpServerObject();
    ~HttpServerObject();

    // IUnknown
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override;
    ULONG STDMETHODCALLTYPE AddRef() override;
    ULONG STDMETHODCALLTYPE Release() override;

    // IDispatch
    HRESULT STDMETHODCALLTYPE GetTypeInfoCount(UINT* pctinfo) override;
    HRESULT STDMETHODCALLTYPE GetTypeInfo(UINT iTInfo, LCID lcid, ITypeInfo** ppTInfo) override;
    HRESULT STDMETHODCALLTYPE GetIDsOfNames(
        REFIID riid,
        LPOLESTR* rgszNames,
        UINT cNames,
        LCID lcid,
        DISPID* rgDispId
    ) override;
    HRESULT STDMETHODCALLTYPE Invoke(
        DISPID dispIdMember,
        REFIID riid,
        LCID lcid,
        WORD wFlags,
        DISPPARAMS* pDispParams,
        VARIANT* pVarResult,
        EXCEPINFO* pExcepInfo,
        UINT* puArgErr
    ) override;

private:
    enum DispId : DISPID {
        kDispIdStart = 1,
        kDispIdStop = 2,
        kDispIdNextRequest = 3,
        kDispIdSetStaticRoot = 4,
        kDispIdStaticRoot = 5,
        kDispIdIsRunning = 6,
        kDispIdUrlPrefix = 7,
        kDispIdLastError = 8,
        kDispIdSetDefaultHeader = 9
    };

    std::atomic<ULONG> refCount_{ 1 };
    std::shared_ptr<HttpServerCore> core_;
};

} // namespace wsh_http
