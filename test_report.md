# Test & Verification Report (`http-server-for-wsh`)

## 1. Verification Summary

| Verification Track | Status | Details |
|---|---|---|
| **GitHub Actions CI (`windows-latest`)** | **PASS** | Workflow `Build and Verify WSH HTTP.sys COM DLL`, Run [`47667536035`](https://github.com/rarnhe/http-server-for-wsh/actions/runs/47667536035) (commit `e6e9cf2`, duration `46s`) |
| **CMake + Visual Studio DLL Build** | **PASS** | `WshHttpServer.dll` (x64 Release, 0 compiler warnings at `/W4`), uploaded as artifact `WshHttpServer-win-x64` (`41,887` bytes zipped) |
| **COM DLL Export Table (`dumpbin /exports`)** | **PASS** | Verified all 4 COM entry points exported (`DllCanUnloadNow`, `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer`) |
| **C++ COM + HTTP.sys Integration (`CTest`)** | **PASS** | `9 / 9` test cases passed (`100% tests passed`, `2.14s`) |
| **WSH JScript `ActiveXObject` E2E (`cscript.exe`)** | **PASS** | `8 / 8` phases passed (`regsvr32 /s`, GET, POST UTF-8, static files, 404/403/405, `Stop()`, `regsvr32 /u /s`) |

---

## 2. Build Environment & Artifact Verification

- **Runner**: GitHub Actions `windows-latest`
- **CMake Generator**: `Visual Studio 18 2026` (`cmake -S . -B build -A x64`)
- **Compiler**: `MSVC 19.52.37029.0` (`/W4 /utf-8 /EHsc`, C++17, **0 warnings**)
- **Output Artifact**: `build\Release\WshHttpServer.dll` (COM ProgID: `WshHttpServer.Server`, CLSID: `{7A4C2E91-5B8D-4F13-9C24-6E8A1D3F5B02}`)
- **GitHub Actions Artifact**: `WshHttpServer-win-x64` (Artifact ID `15995535554`, SHA-256 `7450c81c34c398b16ef11766a995caf072f28714ec4391fc4a33a6d9ad9f25b1`)

### Verified DLL Exports (`dumpbin /exports build\Release\WshHttpServer.dll`)

```text
File Type: DLL
  Section contains the following exports for WshHttpServer.dll
           4 number of functions
           4 number of names

    ordinal hint RVA      name
          1    0 00002460 DllCanUnloadNow
          2    1 00002470 DllGetClassObject
          3    2 000025B0 DllRegisterServer
          4    3 00002820 DllUnregisterServer
```

---

## 3. Functional Verification Matrix

### 3.1 Layer 1 — C++ COM (`IDispatch`) + HTTP.sys + WinHTTP (`tests/test_http_server.cpp`)

Executed via `ctest --test-dir build -C Release --output-on-failure --verbose` against `http://127.0.0.1:18181/`:

| # | Test Case | Capability Verified | Result |
|---|---|---|---|
| 1 | `COM activation, StaticRoot, and Start()` | `DllGetClassObject` → `IClassFactory::CreateInstance(IID_IDispatch)`, `StaticRoot` R/W property, `Start()`, `IsRunning` | **PASS** |
| 2 | `Dynamic GET with query string & UTF-8 response` | `GET /hello?name=wsh&lang=cpp`, `Method`/`Path`/`Query`, `SendText(200, UTF-8)`, `Responded` | **PASS** |
| 3 | `Dynamic POST with UTF-8 JSON body` | `POST /echo`, `ContentType`, `Body`, `BodyLength`, exact UTF-8 round-trip | **PASS** |
| 4 | `Empty POST body & 204 No Content` | `POST /empty` with 0-byte body (`BodyLength == 0`), `204 No Content` response | **PASS** |
| 5 | `Static file serving (index.html, hello.txt, data.json, 0-byte empty.txt)` | Kernel-mode `HttpDataChunkFromFileHandle`, `/` → `index.html`, MIME types, UTF-8 text, 0-byte file edge case | **PASS** |
| 6 | `Explicit req.SendFile() kernel file response` | `GET /download-explicit` → `req.SendFile("data.json")` with auto MIME (`application/json; charset=utf-8`) | **PASS** |
| 7 | `Path traversal protection (403) and non-GET/POST rejection (405)` | `GET /%2e%2e/CMakeLists.txt` → `403`, `PUT` / `DELETE` → `405 Method Not Allowed` with `Allow: GET, POST` | **PASS** |
| 8 | `Stop(), idempotency, port release, and clean restart` | `Stop()` sets `IsRunning=false`, second `Stop()` is safe, port closed, `Start()` succeeds again | **PASS** |
| 9 | `COM reference counting & DllCanUnloadNow() == S_OK` | Releasing all COM objects returns module refcount to `0` (`DllCanUnloadNow() == S_OK`) | **PASS** |

### 3.2 Layer 2 — WSH JScript `ActiveXObject` End-to-End (`tests/test_wsh_e2e.ps1`)

Executed via PowerShell driving `regsvr32.exe` + `cscript.exe //Nologo examples/demo_server.js` against `http://127.0.0.1:18282/`:

| Phase | Test Scenario | Observed Result | Status |
|---|---|---|---|
| 1 | `regsvr32 /s build\Release\WshHttpServer.dll` | Exit code `0` | **PASS** |
| 2 | Launch `cscript.exe` (`new ActiveXObject("WshHttpServer.Server")`) + `GET /ping` | `200 OK`, body `pong` | **PASS** |
| 3 | `GET /info?user=jscript&mode=min` | `200 OK`, body `method=GET;path=/info;query=user=jscript&mode=min` | **PASS** |
| 4 | `POST /echo` with UTF-8 payload (`Hello from WSH POST 中文测试 123`, 36 bytes) | `200 OK`, exact 36-byte UTF-8 echo | **PASS** |
| 5 | Static files: `/`, `/hello.txt`, `/data.json`, `/empty.txt`, and explicit `/explicit` (`req.SendFile`) | `200 OK` for all 5, verified `text/html`, `text/plain` UTF-8, `application/json`, 0-byte body | **PASS** |
| 6 | Unknown route, traversal, unsupported methods | `GET /no-such-route` → `404`, `GET /%2e%2e/CMakeLists.txt` → `403`, `PUT` → `405`, `DELETE` → `405` | **PASS** |
| 7 | `POST /stop` triggers `server.Stop()` | `200 OK` (`stopped`), `cscript.exe` exited cleanly with code `0`, port `18282` closed | **PASS** |
| 8 | `regsvr32 /u /s build\Release\WshHttpServer.dll` | Exit code `0`, registry cleaned up | **PASS** |

---

## 4. Scope Confirmation

- Built with `CMakeLists.txt` + Visual Studio (`MSVC`), producing a standalone Windows COM DLL (`WshHttpServer.dll`) with zero third-party or ATL/MFC dependencies.
- Implements only **GET**, **POST**, **static file serving**, and **Stop** over Windows kernel **HTTP.sys v2.0** (`httpapi.lib`), with no business logic embedded in the COM component.
- Callable directly from Windows Script Host **JScript** via `new ActiveXObject("WshHttpServer.Server")`.
