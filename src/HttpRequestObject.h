#pragma once

#include "HttpSysServer.h"

#include <atomic>
#include <memory>

namespace wsh_http {

// COM IDispatch object representing a single incoming GET or POST HTTP request.
class HttpRequestObject final : public IDispatch {
public:
    HttpRequestObject(std::shared_ptr<HttpServerCore> core, ReceivedRequest request);
    ~HttpRequestObject();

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
        kDispIdMethod = 1,
        kDispIdPath = 2,
        kDispIdQuery = 3,
        kDispIdRawUrl = 4,
        kDispIdContentType = 5,
        kDispIdBody = 6,
        kDispIdBodyLength = 7,
        kDispIdResponded = 8,
        kDispIdSendText = 9,
        kDispIdSendFile = 10,
        kDispIdHost = 11,
        kDispIdOrigin = 12,
        kDispIdReferer = 13,
        kDispIdUserAgent = 14,
        kDispIdRemoteAddress = 15,
        kDispIdHeaders = 16,
        kDispIdGetHeader = 17,
        kDispIdSetHeader = 18,
        kDispIdSendBase64 = 19
    };

    std::atomic<ULONG> refCount_{ 1 };
    std::shared_ptr<HttpServerCore> core_;
    ReceivedRequest request_;
    HeaderList responseHeaders_;
    std::atomic<bool> responded_{ false };
};

} // namespace wsh_http
