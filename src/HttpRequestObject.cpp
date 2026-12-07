#include "HttpRequestObject.h"

#include "ComGuids.h"
#include "StaticFileHelper.h"

#include <objbase.h>
#include <oleauto.h>
#include <wchar.h>

namespace wsh_http {

namespace {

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

void SetBstrResult(VARIANT* pVarResult, const std::wstring& value) {
    if (pVarResult != nullptr) {
        pVarResult->vt = VT_BSTR;
        pVarResult->bstrVal = SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));
    }
}

} // namespace

HttpRequestObject::HttpRequestObject(std::shared_ptr<HttpServerCore> core, ReceivedRequest request)
    : core_(std::move(core)),
      request_(std::move(request)) {
    DllAddRef();
}

HttpRequestObject::~HttpRequestObject() {
    if (!responded_.exchange(true, std::memory_order_acq_rel) && core_ && core_->IsRunning()) {
        core_->SendTextResponse(
            request_.requestId,
            500,
            "Internal Server Error",
            "text/plain; charset=utf-8"
        );
    }
    DllRelease();
}

HRESULT STDMETHODCALLTYPE HttpRequestObject::QueryInterface(REFIID riid, void** ppvObject) {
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

ULONG STDMETHODCALLTYPE HttpRequestObject::AddRef() {
    return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
}

ULONG STDMETHODCALLTYPE HttpRequestObject::Release() {
    const ULONG count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
    if (count == 0) {
        delete this;
    }
    return count;
}

HRESULT STDMETHODCALLTYPE HttpRequestObject::GetTypeInfoCount(UINT* pctinfo) {
    if (pctinfo == nullptr) {
        return E_POINTER;
    }
    *pctinfo = 0;
    return S_OK;
}

HRESULT STDMETHODCALLTYPE HttpRequestObject::GetTypeInfo(UINT, LCID, ITypeInfo** ppTInfo) {
    if (ppTInfo != nullptr) {
        *ppTInfo = nullptr;
    }
    return E_NOTIMPL;
}

HRESULT STDMETHODCALLTYPE HttpRequestObject::GetIDsOfNames(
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
        { L"Method", kDispIdMethod },
        { L"Path", kDispIdPath },
        { L"Query", kDispIdQuery },
        { L"RawUrl", kDispIdRawUrl },
        { L"ContentType", kDispIdContentType },
        { L"Body", kDispIdBody },
        { L"BodyLength", kDispIdBodyLength },
        { L"Responded", kDispIdResponded },
        { L"SendText", kDispIdSendText },
        { L"SendFile", kDispIdSendFile }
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

HRESULT STDMETHODCALLTYPE HttpRequestObject::Invoke(
    DISPID dispIdMember,
    REFIID riid,
    LCID,
    WORD wFlags,
    DISPPARAMS* pDispParams,
    VARIANT* pVarResult,
    EXCEPINFO*,
    UINT* puArgErr
) {
    if (!IsEqualIID(riid, IID_NULL)) {
        return DISP_E_UNKNOWNINTERFACE;
    }
    if (pVarResult != nullptr) {
        VariantInit(pVarResult);
    }

    switch (dispIdMember) {
        case kDispIdMethod:
            SetBstrResult(pVarResult, request_.method);
            return S_OK;

        case kDispIdPath:
            SetBstrResult(pVarResult, request_.path);
            return S_OK;

        case kDispIdQuery:
            SetBstrResult(pVarResult, request_.query);
            return S_OK;

        case kDispIdRawUrl:
            SetBstrResult(pVarResult, request_.rawUrl);
            return S_OK;

        case kDispIdContentType:
            SetBstrResult(pVarResult, request_.contentType);
            return S_OK;

        case kDispIdBody: {
            const std::wstring bodyWide = Utf8ToUtf16(request_.bodyBytes);
            SetBstrResult(pVarResult, bodyWide);
            return S_OK;
        }

        case kDispIdBodyLength:
            if (pVarResult != nullptr) {
                pVarResult->vt = VT_I4;
                pVarResult->lVal = static_cast<LONG>(request_.bodyBytes.size());
            }
            return S_OK;

        case kDispIdResponded:
            if (pVarResult != nullptr) {
                pVarResult->vt = VT_BOOL;
                pVarResult->boolVal = responded_.load(std::memory_order_acquire) ? VARIANT_TRUE : VARIANT_FALSE;
            }
            return S_OK;

        case kDispIdSendText: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            const VARIANT* statusArg = GetLogicalArg(pDispParams, 0);
            const VARIANT* bodyArg = GetLogicalArg(pDispParams, 1);
            const VARIANT* ctArg = GetLogicalArg(pDispParams, 2);
            if (IsMissingArg(statusArg)) {
                return DISP_E_BADPARAMCOUNT;
            }

            LONG statusCode = 200;
            HRESULT hr = VariantToLong(*statusArg, statusCode);
            if (FAILED(hr) || statusCode < 100 || statusCode > 599) {
                if (puArgErr != nullptr) *puArgErr = 0;
                return DISP_E_TYPEMISMATCH;
            }

            std::wstring bodyWide;
            if (!IsMissingArg(bodyArg)) {
                hr = VariantToWString(*bodyArg, bodyWide);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 1;
                    return DISP_E_TYPEMISMATCH;
                }
            }

            std::string contentType = "text/plain; charset=utf-8";
            if (!IsMissingArg(ctArg)) {
                std::wstring ctWide;
                hr = VariantToWString(*ctArg, ctWide);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 2;
                    return DISP_E_TYPEMISMATCH;
                }
                if (!ctWide.empty()) {
                    contentType = Utf16ToUtf8(ctWide);
                }
            }

            bool ok = false;
            if (!responded_.exchange(true, std::memory_order_acq_rel)) {
                ok = core_->SendTextResponse(
                    request_.requestId,
                    static_cast<USHORT>(statusCode),
                    Utf16ToUtf8(bodyWide),
                    contentType
                );
            }

            if (pVarResult != nullptr) {
                pVarResult->vt = VT_BOOL;
                pVarResult->boolVal = ok ? VARIANT_TRUE : VARIANT_FALSE;
            }
            return S_OK;
        }

        case kDispIdSendFile: {
            if ((wFlags & DISPATCH_METHOD) == 0) {
                return DISP_E_MEMBERNOTFOUND;
            }
            const VARIANT* pathArg = GetLogicalArg(pDispParams, 0);
            const VARIANT* ctArg = GetLogicalArg(pDispParams, 1);
            if (IsMissingArg(pathArg)) {
                return DISP_E_BADPARAMCOUNT;
            }

            std::wstring filePath;
            HRESULT hr = VariantToWString(*pathArg, filePath);
            if (FAILED(hr)) {
                if (puArgErr != nullptr) *puArgErr = 0;
                return DISP_E_TYPEMISMATCH;
            }

            std::string explicitContentType;
            if (!IsMissingArg(ctArg)) {
                std::wstring ctWide;
                hr = VariantToWString(*ctArg, ctWide);
                if (FAILED(hr)) {
                    if (puArgErr != nullptr) *puArgErr = 1;
                    return DISP_E_TYPEMISMATCH;
                }
                explicitContentType = Utf16ToUtf8(ctWide);
            }

            bool ok = false;
            if (!responded_.load(std::memory_order_acquire)) {
                std::wstring resolvedPath;
                bool isTraversal = false;
                if (ResolveExplicitFile(core_->GetStaticRoot(), filePath, resolvedPath, isTraversal)) {
                    if (!responded_.exchange(true, std::memory_order_acq_rel)) {
                        ok = core_->SendFileResponse(
                            request_.requestId,
                            resolvedPath,
                            explicitContentType
                        );
                    }
                }
            }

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
