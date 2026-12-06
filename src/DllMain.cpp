#include "ComGuids.h"
#include "HttpSysServer.h"

#include <windows.h>
#include <olectl.h>

#include <atomic>
#include <iterator>
#include <new>
#include <string>

namespace wsh_http {

std::atomic<long> g_dllRefCount{ 0 };

namespace {

HINSTANCE g_hModule = nullptr;

class ServerClassFactory final : public IClassFactory {
public:
    ServerClassFactory() {
        DllAddRef();
    }

    ~ServerClassFactory() {
        DllRelease();
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) {
            return E_POINTER;
        }
        *ppvObject = nullptr;
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, IID_IClassFactory)) {
            *ppvObject = static_cast<IClassFactory*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return refCount_.fetch_add(1, std::memory_order_relaxed) + 1;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = refCount_.fetch_sub(1, std::memory_order_acq_rel) - 1;
        if (count == 0) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* pUnkOuter, REFIID riid, void** ppvObject) override {
        if (ppvObject == nullptr) {
            return E_POINTER;
        }
        *ppvObject = nullptr;
        if (pUnkOuter != nullptr) {
            return CLASS_E_NOAGGREGATION;
        }

        auto* server = new (std::nothrow) HttpServerObject();
        if (server == nullptr) {
            return E_OUTOFMEMORY;
        }

        const HRESULT hr = server->QueryInterface(riid, ppvObject);
        server->Release();
        return hr;
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL fLock) override {
        if (fLock) {
            DllAddRef();
        } else {
            DllRelease();
        }
        return S_OK;
    }

private:
    std::atomic<ULONG> refCount_{ 1 };
};

LSTATUS SetRegString(HKEY root, const std::wstring& subKey, const wchar_t* valueName, const std::wstring& value) {
    HKEY hKey = nullptr;
    LSTATUS st = RegCreateKeyExW(
        root,
        subKey.c_str(),
        0,
        nullptr,
        REG_OPTION_NON_VOLATILE,
        KEY_WRITE,
        nullptr,
        &hKey,
        nullptr
    );
    if (st != ERROR_SUCCESS) {
        return st;
    }
    st = RegSetValueExW(
        hKey,
        valueName,
        0,
        REG_SZ,
        reinterpret_cast<const BYTE*>(value.c_str()),
        static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))
    );
    RegCloseKey(hKey);
    return st;
}

LSTATUS RegisterUnderRoot(HKEY root, const std::wstring& classesPrefix, const std::wstring& dllPath) {
    const std::wstring progIdKey = classesPrefix + kProgId;
    const std::wstring progIdClsidKey = progIdKey + L"\\CLSID";
    const std::wstring clsidKey = classesPrefix + L"CLSID\\" + kClsidString;
    const std::wstring inprocKey = clsidKey + L"\\InprocServer32";
    const std::wstring clsidProgIdKey = clsidKey + L"\\ProgID";

    LSTATUS st = SetRegString(root, progIdKey, nullptr, kFriendlyName);
    if (st != ERROR_SUCCESS) return st;

    st = SetRegString(root, progIdClsidKey, nullptr, kClsidString);
    if (st != ERROR_SUCCESS) return st;

    st = SetRegString(root, clsidKey, nullptr, kFriendlyName);
    if (st != ERROR_SUCCESS) return st;

    st = SetRegString(root, inprocKey, nullptr, dllPath);
    if (st != ERROR_SUCCESS) return st;

    st = SetRegString(root, inprocKey, L"ThreadingModel", L"Both");
    if (st != ERROR_SUCCESS) return st;

    st = SetRegString(root, clsidProgIdKey, nullptr, kProgId);
    return st;
}

void UnregisterUnderRoot(HKEY root, const std::wstring& classesPrefix) {
    const std::wstring progIdKey = classesPrefix + kProgId;
    const std::wstring clsidKey = classesPrefix + L"CLSID\\" + kClsidString;
    RegDeleteTreeW(root, progIdKey.c_str());
    RegDeleteTreeW(root, clsidKey.c_str());
}

} // namespace

} // namespace wsh_http

BOOL WINAPI DllMain(HINSTANCE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        wsh_http::g_hModule = hinstDLL;
        DisableThreadLibraryCalls(hinstDLL);
    }
    return TRUE;
}

STDAPI DllCanUnloadNow() {
    return (wsh_http::g_dllRefCount.load(std::memory_order_acquire) == 0) ? S_OK : S_FALSE;
}

STDAPI DllGetClassObject(REFCLSID rclsid, REFIID riid, void** ppv) {
    if (ppv == nullptr) {
        return E_POINTER;
    }
    *ppv = nullptr;
    if (!IsEqualCLSID(rclsid, wsh_http::CLSID_WshHttpServer)) {
        return CLASS_E_CLASSNOTAVAILABLE;
    }

    auto* factory = new (std::nothrow) wsh_http::ServerClassFactory();
    if (factory == nullptr) {
        return E_OUTOFMEMORY;
    }

    const HRESULT hr = factory->QueryInterface(riid, ppv);
    factory->Release();
    return hr;
}

STDAPI DllRegisterServer() {
    wchar_t modulePath[MAX_PATH * 4]{};
    const DWORD len = GetModuleFileNameW(
        wsh_http::g_hModule,
        modulePath,
        static_cast<DWORD>(std::size(modulePath))
    );
    if (len == 0 || len >= std::size(modulePath)) {
        return HRESULT_FROM_WIN32(GetLastError());
    }

    const std::wstring dllPath(modulePath, len);
    LSTATUS st = wsh_http::RegisterUnderRoot(HKEY_LOCAL_MACHINE, L"Software\\Classes\\", dllPath);
    if (st == ERROR_ACCESS_DENIED) {
        // Fallback to per-user registration when regsvr32 is invoked without elevation.
        st = wsh_http::RegisterUnderRoot(HKEY_CURRENT_USER, L"Software\\Classes\\", dllPath);
    }
    return (st == ERROR_SUCCESS) ? S_OK : HRESULT_FROM_WIN32(st);
}

STDAPI DllUnregisterServer() {
    wsh_http::UnregisterUnderRoot(HKEY_LOCAL_MACHINE, L"Software\\Classes\\");
    wsh_http::UnregisterUnderRoot(HKEY_CURRENT_USER, L"Software\\Classes\\");
    return S_OK;
}
