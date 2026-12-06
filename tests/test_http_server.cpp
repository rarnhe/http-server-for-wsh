#include <windows.h>
#include <objbase.h>
#include <oleauto.h>
#include <winhttp.h>

#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "ComGuids.h"

namespace {

using DllGetClassObjectFn = HRESULT(STDAPICALLTYPE*)(REFCLSID, REFIID, void**);
using DllCanUnloadNowFn = HRESULT(STDAPICALLTYPE*)();

struct HttpClientResponse {
    bool connected = false;
    DWORD statusCode = 0;
    std::wstring contentType;
    std::wstring allowHeader;
    std::string body;
};

HttpClientResponse SendWinHttpRequest(
    const std::wstring& host,
    INTERNET_PORT port,
    const std::wstring& method,
    const std::wstring& path,
    const std::string& body = {},
    const std::wstring& contentType = {}
) {
    HttpClientResponse resp;
    HINTERNET hSession = WinHttpOpen(
        L"WshHttpServerTest/1.0",
        WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME,
        WINHTTP_NO_PROXY_BYPASS,
        0
    );
    if (!hSession) return resp;

    WinHttpSetTimeouts(hSession, 2000, 2000, 3000, 3000);

    HINTERNET hConnect = WinHttpConnect(hSession, host.c_str(), port, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        return resp;
    }

    HINTERNET hRequest = WinHttpOpenRequest(
        hConnect,
        method.c_str(),
        path.c_str(),
        nullptr,
        WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,
        0
    );
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        return resp;
    }

    std::wstring headers;
    if (!contentType.empty()) {
        headers = L"Content-Type: " + contentType + L"\r\n";
    }

    BOOL ok = WinHttpSendRequest(
        hRequest,
        headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
        headers.empty() ? 0 : static_cast<DWORD>(headers.size()),
        body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(body.data()),
        static_cast<DWORD>(body.size()),
        static_cast<DWORD>(body.size()),
        0
    );

    if (ok && WinHttpReceiveResponse(hRequest, nullptr)) {
        resp.connected = true;

        DWORD statusSize = sizeof(resp.statusCode);
        WinHttpQueryHeaders(
            hRequest,
            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
            WINHTTP_HEADER_NAME_BY_INDEX,
            &resp.statusCode,
            &statusSize,
            WINHTTP_NO_HEADER_INDEX
        );

        auto queryHeader = [&](DWORD infoLevel) -> std::wstring {
            DWORD len = 0;
            WinHttpQueryHeaders(
                hRequest, infoLevel, WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &len, WINHTTP_NO_HEADER_INDEX
            );
            if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || len == 0) {
                return {};
            }
            std::wstring val(len / sizeof(wchar_t), L'\0');
            if (WinHttpQueryHeaders(
                    hRequest, infoLevel, WINHTTP_HEADER_NAME_BY_INDEX, val.data(), &len, WINHTTP_NO_HEADER_INDEX)) {
                val.resize(len / sizeof(wchar_t));
                while (!val.empty() && val.back() == L'\0') val.pop_back();
                return val;
            }
            return {};
        };

        resp.contentType = queryHeader(WINHTTP_QUERY_CONTENT_TYPE);
        resp.allowHeader = queryHeader(WINHTTP_QUERY_ALLOW);

        for (;;) {
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) {
                break;
            }
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (!WinHttpReadData(hRequest, chunk.data(), avail, &read) || read == 0) {
                break;
            }
            resp.body.append(chunk.data(), read);
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return resp;
}

DISPID GetDispId(IDispatch* disp, const wchar_t* name) {
    LPOLESTR names[1] = { const_cast<LPOLESTR>(name) };
    DISPID dispId = DISPID_UNKNOWN;
    HRESULT hr = disp->GetIDsOfNames(IID_NULL, names, 1, LOCALE_USER_DEFAULT, &dispId);
    if (FAILED(hr)) {
        throw std::runtime_error("GetIDsOfNames failed");
    }
    return dispId;
}

VARIANT InvokeMethod(IDispatch* disp, const wchar_t* name, std::vector<VARIANT> argsLogicalOrder = {}) {
    DISPID id = GetDispId(disp, name);
    std::vector<VARIANT> revArgs(argsLogicalOrder.rbegin(), argsLogicalOrder.rend());

    DISPPARAMS params{};
    params.cArgs = static_cast<UINT>(revArgs.size());
    params.rgvarg = revArgs.empty() ? nullptr : revArgs.data();

    VARIANT result;
    VariantInit(&result);
    EXCEPINFO excep{};
    HRESULT hr = disp->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_METHOD, &params, &result, &excep, nullptr);
    if (FAILED(hr)) {
        if (excep.bstrDescription) SysFreeString(excep.bstrDescription);
        if (excep.bstrSource) SysFreeString(excep.bstrSource);
        throw std::runtime_error("IDispatch::Invoke method failed");
    }
    return result;
}

VARIANT GetProperty(IDispatch* disp, const wchar_t* name) {
    DISPID id = GetDispId(disp, name);
    DISPPARAMS params{};
    VARIANT result;
    VariantInit(&result);
    HRESULT hr = disp->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYGET, &params, &result, nullptr, nullptr);
    if (FAILED(hr)) {
        throw std::runtime_error("IDispatch::Invoke property get failed");
    }
    return result;
}

void PutPropertyBstr(IDispatch* disp, const wchar_t* name, const std::wstring& value) {
    DISPID id = GetDispId(disp, name);
    DISPID putId = DISPID_PROPERTYPUT;
    VARIANT arg;
    VariantInit(&arg);
    arg.vt = VT_BSTR;
    arg.bstrVal = SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));

    DISPPARAMS params{};
    params.cArgs = 1;
    params.rgvarg = &arg;
    params.cNamedArgs = 1;
    params.rgdispidNamedArgs = &putId;

    HRESULT hr = disp->Invoke(id, IID_NULL, LOCALE_USER_DEFAULT, DISPATCH_PROPERTYPUT, &params, nullptr, nullptr, nullptr);
    VariantClear(&arg);
    if (FAILED(hr)) {
        throw std::runtime_error("IDispatch::Invoke property put failed");
    }
}

VARIANT MakeBstrVar(const std::wstring& value) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_BSTR;
    v.bstrVal = SysAllocStringLen(value.data(), static_cast<UINT>(value.size()));
    return v;
}

VARIANT MakeIntVar(LONG value) {
    VARIANT v;
    VariantInit(&v);
    v.vt = VT_I4;
    v.lVal = value;
    return v;
}

std::wstring TakeBstr(VARIANT& v) {
    if (v.vt != VT_BSTR) {
        VariantClear(&v);
        throw std::runtime_error("Expected VT_BSTR");
    }
    std::wstring out;
    if (v.bstrVal != nullptr) {
        out.assign(v.bstrVal, SysStringLen(v.bstrVal));
    }
    VariantClear(&v);
    return out;
}

bool TakeBool(VARIANT& v) {
    if (v.vt != VT_BOOL) {
        VariantClear(&v);
        throw std::runtime_error("Expected VT_BOOL");
    }
    const bool out = (v.boolVal != VARIANT_FALSE);
    VariantClear(&v);
    return out;
}

LONG TakeLong(VARIANT& v) {
    if (v.vt != VT_I4) {
        VariantClear(&v);
        throw std::runtime_error("Expected VT_I4");
    }
    const LONG out = v.lVal;
    VariantClear(&v);
    return out;
}

void AssertTrue(bool cond, const char* msg) {
    if (!cond) {
        throw std::runtime_error(std::string("ASSERTION FAILED: ") + msg);
    }
}

} // namespace

int wmain(int argc, wchar_t* argv[]) {
    if (argc < 3) {
        std::cerr << "Usage: test_http_server <path-to-WshHttpServer.dll> <path-to-www-dir>\n";
        return 2;
    }

    const std::wstring dllPath = argv[1];
    const std::wstring wwwDir = argv[2];
    const INTERNET_PORT port = 18181;
    const std::wstring urlPrefix = L"http://127.0.0.1:18181/";

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    if (FAILED(hr)) {
        std::cerr << "CoInitializeEx failed\n";
        return 1;
    }

    HMODULE hDll = LoadLibraryW(dllPath.c_str());
    if (!hDll) {
        std::cerr << "LoadLibraryW failed for DLL\n";
        CoUninitialize();
        return 1;
    }

    int exitCode = 0;
    try {
        auto getClassObject = reinterpret_cast<DllGetClassObjectFn>(GetProcAddress(hDll, "DllGetClassObject"));
        auto canUnloadNow = reinterpret_cast<DllCanUnloadNowFn>(GetProcAddress(hDll, "DllCanUnloadNow"));
        AssertTrue(getClassObject != nullptr, "DllGetClassObject export missing");
        AssertTrue(canUnloadNow != nullptr, "DllCanUnloadNow export missing");

        IClassFactory* factory = nullptr;
        hr = getClassObject(wsh_http::CLSID_WshHttpServer, IID_IClassFactory, reinterpret_cast<void**>(&factory));
        AssertTrue(SUCCEEDED(hr) && factory != nullptr, "DllGetClassObject failed");

        IDispatch* server = nullptr;
        hr = factory->CreateInstance(nullptr, IID_IDispatch, reinterpret_cast<void**>(&server));
        factory->Release();
        AssertTrue(SUCCEEDED(hr) && server != nullptr, "CreateInstance(IDispatch) failed");

        // 1. Configure StaticRoot and Start
        PutPropertyBstr(server, L"StaticRoot", wwwDir);
        {
            VARIANT rootVar = GetProperty(server, L"StaticRoot");
            std::wstring actualRoot = TakeBstr(rootVar);
            AssertTrue(!actualRoot.empty(), "StaticRoot getter returned empty");
        }

        {
            VARIANT arg = MakeBstrVar(urlPrefix);
            VARIANT res = InvokeMethod(server, L"Start", { arg });
            VariantClear(&arg);
            AssertTrue(TakeBool(res), "Start() returned false");
        }

        {
            VARIANT runningVar = GetProperty(server, L"IsRunning");
            AssertTrue(TakeBool(runningVar), "IsRunning should be true after Start");
        }
        std::cout << "[PASS] 1. COM activation, StaticRoot, and Start()\n";

        // 2. Dynamic GET with query string
        {
            HttpClientResponse clientResp;
            std::thread clientThread([&]() {
                clientResp = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/hello?name=wsh&lang=cpp");
            });

            VARIANT timeoutArg = MakeIntVar(3000);
            VARIANT reqVar = InvokeMethod(server, L"NextRequest", { timeoutArg });
            VariantClear(&timeoutArg);
            AssertTrue(reqVar.vt == VT_DISPATCH && reqVar.pdispVal != nullptr, "Expected request object for GET");
            IDispatch* req = reqVar.pdispVal;

            VARIANT m = GetProperty(req, L"Method");
            VARIANT p = GetProperty(req, L"Path");
            VARIANT q = GetProperty(req, L"Query");
            AssertTrue(TakeBstr(m) == L"GET", "Method should be GET");
            AssertTrue(TakeBstr(p) == L"/hello", "Path should be /hello");
            AssertTrue(TakeBstr(q) == L"name=wsh&lang=cpp", "Query mismatch");

            VARIANT sArg = MakeIntVar(200);
            VARIANT bArg = MakeBstrVar(L"hello-wsh-\u4e2d\u6587");
            VARIANT ctArg = MakeBstrVar(L"text/plain; charset=utf-8");
            VARIANT sendRes = InvokeMethod(req, L"SendText", { sArg, bArg, ctArg });
            VariantClear(&sArg);
            VariantClear(&bArg);
            VariantClear(&ctArg);
            AssertTrue(TakeBool(sendRes), "SendText failed");

            VARIANT responded = GetProperty(req, L"Responded");
            AssertTrue(TakeBool(responded), "Responded should be true");
            VariantClear(&reqVar);

            clientThread.join();
            AssertTrue(clientResp.connected && clientResp.statusCode == 200, "GET status should be 200");
            AssertTrue(clientResp.body == "hello-wsh-\xE4\xB8\xAD\xE6\x96\x87", "GET UTF-8 body mismatch");
        }
        std::cout << "[PASS] 2. Dynamic GET with query string & UTF-8 response\n";

        // 3. Dynamic POST with UTF-8 JSON body
        {
            const std::string payload = "{\"msg\":\"hello \xE4\xB8\x96\xE7\x95\x8C\",\"n\":42}";
            HttpClientResponse clientResp;
            std::thread clientThread([&]() {
                clientResp = SendWinHttpRequest(
                    L"127.0.0.1", port, L"POST", L"/echo", payload, L"application/json; charset=utf-8"
                );
            });

            VARIANT timeoutArg = MakeIntVar(3000);
            VARIANT reqVar = InvokeMethod(server, L"NextRequest", { timeoutArg });
            VariantClear(&timeoutArg);
            AssertTrue(reqVar.vt == VT_DISPATCH && reqVar.pdispVal != nullptr, "Expected request object for POST");
            IDispatch* req = reqVar.pdispVal;

            VARIANT m = GetProperty(req, L"Method");
            VARIANT p = GetProperty(req, L"Path");
            VARIANT ct = GetProperty(req, L"ContentType");
            VARIANT body = GetProperty(req, L"Body");
            VARIANT len = GetProperty(req, L"BodyLength");
            AssertTrue(TakeBstr(m) == L"POST", "Method should be POST");
            AssertTrue(TakeBstr(p) == L"/echo", "Path should be /echo");
            AssertTrue(TakeBstr(ct).find(L"application/json") != std::wstring::npos, "ContentType mismatch");
            AssertTrue(TakeLong(len) == static_cast<LONG>(payload.size()), "BodyLength mismatch");

            std::wstring bodyText = TakeBstr(body);
            VARIANT sArg = MakeIntVar(200);
            VARIANT bArg = MakeBstrVar(bodyText);
            VARIANT ctArg = MakeBstrVar(L"application/json; charset=utf-8");
            VARIANT sendRes = InvokeMethod(req, L"SendText", { sArg, bArg, ctArg });
            VariantClear(&sArg);
            VariantClear(&bArg);
            VariantClear(&ctArg);
            AssertTrue(TakeBool(sendRes), "POST SendText failed");
            VariantClear(&reqVar);

            clientThread.join();
            AssertTrue(clientResp.connected && clientResp.statusCode == 200, "POST status should be 200");
            AssertTrue(clientResp.body == payload, "POST echoed body mismatch");
        }
        std::cout << "[PASS] 3. Dynamic POST with UTF-8 JSON body\n";

        // 4. Empty POST body
        {
            HttpClientResponse clientResp;
            std::thread clientThread([&]() {
                clientResp = SendWinHttpRequest(L"127.0.0.1", port, L"POST", L"/empty");
            });

            VARIANT timeoutArg = MakeIntVar(3000);
            VARIANT reqVar = InvokeMethod(server, L"NextRequest", { timeoutArg });
            VariantClear(&timeoutArg);
            AssertTrue(reqVar.vt == VT_DISPATCH && reqVar.pdispVal != nullptr, "Expected empty POST request");
            IDispatch* req = reqVar.pdispVal;

            VARIANT len = GetProperty(req, L"BodyLength");
            VARIANT body = GetProperty(req, L"Body");
            AssertTrue(TakeLong(len) == 0, "Empty POST BodyLength should be 0");
            AssertTrue(TakeBstr(body).empty(), "Empty POST Body should be empty");

            VARIANT sArg = MakeIntVar(204);
            VARIANT bArg = MakeBstrVar(L"");
            VARIANT sendRes = InvokeMethod(req, L"SendText", { sArg, bArg });
            VariantClear(&sArg);
            VariantClear(&bArg);
            AssertTrue(TakeBool(sendRes), "Empty POST SendText(204) failed");
            VariantClear(&reqVar);

            clientThread.join();
            AssertTrue(clientResp.connected && clientResp.statusCode == 204, "Empty POST status should be 204");
        }
        std::cout << "[PASS] 4. Empty POST body & 204 No Content\n";

        // 5. Automatic kernel-mode static file serving (index.html, hello.txt, data.json, empty.txt)
        {
            auto rIndex = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/");
            AssertTrue(rIndex.connected && rIndex.statusCode == 200, "GET / should return 200");
            AssertTrue(rIndex.contentType.find(L"text/html") != std::wstring::npos, "GET / MIME should be text/html");
            AssertTrue(rIndex.body.find("WSH HTTP.sys Prototype") != std::string::npos, "index.html body mismatch");

            auto rTxt = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/hello.txt");
            AssertTrue(rTxt.connected && rTxt.statusCode == 200, "GET /hello.txt should return 200");
            AssertTrue(rTxt.contentType.find(L"text/plain") != std::wstring::npos, "hello.txt MIME should be text/plain");
            AssertTrue(rTxt.body.find("Hello from static file!") != std::string::npos, "hello.txt body mismatch");

            auto rJson = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/data.json");
            AssertTrue(rJson.connected && rJson.statusCode == 200, "GET /data.json should return 200");
            AssertTrue(rJson.contentType.find(L"application/json") != std::wstring::npos, "data.json MIME should be application/json");
            AssertTrue(rJson.body.find("\"transport\":\"HTTP.sys\"") != std::string::npos, "data.json body mismatch");

            auto rEmpty = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/empty.txt");
            AssertTrue(rEmpty.connected && rEmpty.statusCode == 200, "GET /empty.txt should return 200");
            AssertTrue(rEmpty.body.empty(), "empty.txt should return 0 bytes");
        }
        std::cout << "[PASS] 5. Static file serving (index.html, hello.txt, data.json, 0-byte empty.txt)\n";

        // 6. Explicit req.SendFile()
        {
            HttpClientResponse clientResp;
            std::thread clientThread([&]() {
                clientResp = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/download-explicit");
            });

            VARIANT timeoutArg = MakeIntVar(3000);
            VARIANT reqVar = InvokeMethod(server, L"NextRequest", { timeoutArg });
            VariantClear(&timeoutArg);
            AssertTrue(reqVar.vt == VT_DISPATCH && reqVar.pdispVal != nullptr, "Expected request for /download-explicit");
            IDispatch* req = reqVar.pdispVal;

            VARIANT fileArg = MakeBstrVar(L"data.json");
            VARIANT sendRes = InvokeMethod(req, L"SendFile", { fileArg });
            VariantClear(&fileArg);
            AssertTrue(TakeBool(sendRes), "req.SendFile('data.json') failed");
            VariantClear(&reqVar);

            clientThread.join();
            AssertTrue(clientResp.connected && clientResp.statusCode == 200, "Explicit SendFile status should be 200");
            AssertTrue(clientResp.contentType.find(L"application/json") != std::wstring::npos, "Explicit SendFile MIME mismatch");
            AssertTrue(clientResp.body.find("\"static\":true") != std::string::npos, "Explicit SendFile body mismatch");
        }
        std::cout << "[PASS] 6. Explicit req.SendFile() kernel file response\n";

        // 7. Path traversal rejection & 405 Method Not Allowed
        {
            auto rTrav = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/%2e%2e/CMakeLists.txt");
            AssertTrue(rTrav.connected && (rTrav.statusCode == 403 || rTrav.statusCode == 400),
                       "Path traversal must be blocked with 403/400");

            auto rPut = SendWinHttpRequest(L"127.0.0.1", port, L"PUT", L"/resource", "data");
            AssertTrue(rPut.connected && rPut.statusCode == 405, "PUT must return 405 Method Not Allowed");
            AssertTrue(rPut.allowHeader.find(L"GET") != std::wstring::npos &&
                       rPut.allowHeader.find(L"POST") != std::wstring::npos,
                       "405 response should include Allow: GET, POST");

            auto rDel = SendWinHttpRequest(L"127.0.0.1", port, L"DELETE", L"/resource");
            AssertTrue(rDel.connected && rDel.statusCode == 405, "DELETE must return 405 Method Not Allowed");
        }
        std::cout << "[PASS] 7. Path traversal protection (403) and non-GET/POST rejection (405)\n";

        // 8. Stop(), idempotency, port release, and restart
        {
            VARIANT stopRes = InvokeMethod(server, L"Stop");
            VariantClear(&stopRes);

            VARIANT runningVar = GetProperty(server, L"IsRunning");
            AssertTrue(!TakeBool(runningVar), "IsRunning should be false after Stop");

            // Idempotent second Stop()
            VARIANT stopRes2 = InvokeMethod(server, L"Stop");
            VariantClear(&stopRes2);

            // Port should be closed
            auto rClosed = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/");
            AssertTrue(!rClosed.connected, "Connection should fail after Stop()");

            // Restartable on same prefix
            VARIANT arg = MakeBstrVar(urlPrefix);
            VARIANT startAgain = InvokeMethod(server, L"Start", { arg });
            VariantClear(&arg);
            AssertTrue(TakeBool(startAgain), "Restart after Stop failed");

            auto rAfterRestart = SendWinHttpRequest(L"127.0.0.1", port, L"GET", L"/hello.txt");
            AssertTrue(rAfterRestart.connected && rAfterRestart.statusCode == 200,
                       "Request after restart should return 200");

            VARIANT finalStop = InvokeMethod(server, L"Stop");
            VariantClear(&finalStop);
        }
        std::cout << "[PASS] 8. Stop(), idempotency, port release, and clean restart\n";

        server->Release();
        AssertTrue(canUnloadNow() == S_OK, "DllCanUnloadNow should return S_OK after releasing all objects");
        std::cout << "[PASS] 9. COM reference counting & DllCanUnloadNow() == S_OK\n";
    } catch (const std::exception& ex) {
        std::cerr << "[FAIL] " << ex.what() << "\n";
        exitCode = 1;
    }

    FreeLibrary(hDll);
    CoUninitialize();
    return exitCode;
}
