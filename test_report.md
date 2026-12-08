# 当前重构验证报告

状态：**待验证（PENDING）**。本次迁移必须重新执行 MSVC 和 MinGW-w64 的构建、导出检查、CTest 与 WSH E2E；不得沿用历史 PASS 作为本次结果。当前运行的 `test-report` artifact 包含带提交 SHA 的 `test_report.md`，无论构建成功或失败均尝试生成。

[查看 GitHub Actions](https://github.com/rarnhe/the-missing-dll-for-wsh/actions)

下方为迁移前的历史记录；仓库中已有的 `build-mingw/` 二进制仍为旧运行产物。

---

# Test & Verification Report (`http-server-for-wsh`)

## 1. Verification Summary

| Verification Track | Status | Details |
|---|---|---|
| **GitHub Actions CI (`windows-latest` MSVC + MinGW-w64)** | **PASS** | Workflow `Build and Verify WSH HTTP.sys COM DLL`, Run [`47774052881`](https://github.com/rarnhe/http-server-for-wsh/actions/runs/47774052881) (Visual Studio 52s + MinGW-w64 42s) |
| **CMake + Visual Studio DLL Build** | **PASS** | `WshHttpServer.dll` (x64 Release, static CRT `/MT`, 0 warnings at `/W4`) + `WshHttpServer.manifest`, uploaded as artifact `WshHttpServer-win-x64-msvc` |
| **CMake + MinGW-w64 DLL Build (`scripts\build_mingw.bat`)** | **PASS** | `WshHttpServer.dll`, `WshHttpServer.manifest`, `test_http_server.exe` (x64 Release, `-static`, zero external MinGW runtime DLL deps via `objdump`), committed into `build-mingw/` and uploaded as `WshHttpServer-win-x64-mingw` |
| **COM DLL Export Table (`dumpbin` / `objdump`)** | **PASS** | Verified all 4 COM entry points exported (`DllCanUnloadNow`, `DllGetClassObject`, `DllRegisterServer`, `DllUnregisterServer`) + SxS manifest generated beside DLL |
| **C++ COM + HTTP.sys Integration (`CTest`)** | **PASS** | `11 / 11` test cases passed on both MSVC and MinGW-w64 (`100% tests passed`) |
| **WSH JScript Registration-Free COM E2E (`Microsoft.Windows.ActCtx`)** | **PASS** | Verified clean registry (unregistered), then `GET`, `POST` UTF-8, `SendBase64` binary bytes, `Host`/`Origin`/`Referer`/`RemoteAddress`/`GetHeader`, HTTP security response headers, static files, `404`/`403`/`405`, and `Stop()` all passed with **zero `regsvr32`** |
| **WSH JScript Registered COM E2E (`regsvr32`)** | **PASS** | Full suite + `regsvr32 /s` / `regsvr32 /u /s` + clean registry verification passed on both MSVC and MinGW-w64 DLLs |

---

## 2. Build Environment & Artifact Verification

- **Runner**: GitHub Actions `windows-latest`
- **Visual Studio Toolchain**: `Visual Studio 18 2026`, `MSVC 19.52.37029.0` (`/W4 /utf-8 /EHsc`, C++17, static runtime `/MT` in Release, **0 warnings**)
- **MinGW-w64 Toolchain**: `MinGW Makefiles` via `scripts\build_mingw.bat` (`-std=c++17 -static -Wl,--kill-at`, zero external `libstdc++`/`libgcc`/`libwinpthread` DLL dependencies)
- **Committed Prebuilt MinGW Artifacts (`build-mingw/`, from CI Run `47774052881`)**:
  - `build-mingw/WshHttpServer.dll` (`867,100` bytes, SHA-256 `69836426594c7561a5927afb88ef1127e99a3404d6454c72fd8e8577d96e12b8`)
  - `build-mingw/WshHttpServer.manifest` (`504` bytes, SHA-256 `2b10b82baf4dc0f49a4b7d44db9064ebc18543939373e7755be04d9bc97ab794`)
  - `build-mingw/test_http_server.exe` (`2,731,123` bytes, SHA-256 `021960ee9599535a9cede7cccc539e3df3e8c9b78067b31b3ba88a65fe0bac40`)
- **COM Identity**: ProgID `WshHttpServer.Server`, CLSID `{7A4C2E91-5B8D-4F13-9C24-6E8A1D3F5B02}`

### Verified Default HTTP Security Response Headers

Included automatically on dynamic (`SendText`, `SendBase64`), static (`StaticRoot`, `SendFile`), and error (`403`, `405`) responses, and customizable via `server.SetDefaultHeader` / `req.SetHeader` (with CRLF injection rejection):
- `X-Content-Type-Options: nosniff`
- `X-Frame-Options: SAMEORIGIN`
- `Referrer-Policy: no-referrer`
- `Cache-Control: no-store`

---

## 3. Functional Verification Matrix

### 3.1 Layer 1 — C++ COM (`IDispatch`) + HTTP.sys + WinHTTP (`tests/test_http_server.cpp`)

Executed via `ctest` on both MSVC and MinGW-w64 builds against `http://127.0.0.1:18181/`:

| # | Test Case | Capability Verified | Result |
|---|---|---|---|
| 1 | `COM activation, StaticRoot, and Start()` | `DllGetClassObject` → `IClassFactory::CreateInstance(IID_IDispatch)`, `StaticRoot` R/W property, `Start()`, `IsRunning` | **PASS** |
| 2 | `Dynamic GET with query string, UTF-8 response & security headers` | `GET /hello?name=wsh&lang=cpp`, `Method`/`Path`/`Query`, `SendText(200, UTF-8)`, default security headers | **PASS** |
| 3 | `Dynamic POST with UTF-8 JSON body` | `POST /echo`, `ContentType`, `Body`, `BodyLength`, exact UTF-8 round-trip, security headers | **PASS** |
| 4 | `Empty POST body & 204 No Content` | `POST /empty` with 0-byte body (`BodyLength == 0`), `204 No Content` response | **PASS** |
| 5 | `Static file serving + security headers` | Kernel-mode `HttpDataChunkFromFileHandle`, `/` → `index.html`, MIME types, UTF-8 text, 0-byte file edge case, security headers | **PASS** |
| 6 | `Explicit req.SendFile() kernel file response` | `GET /download-explicit` → `req.SendFile("data.json")` with auto MIME and security headers | **PASS** |
| 7 | `SendBase64 binary bytes, Host/Origin/Referer/RemoteAddress/GetHeader & security headers` | Arbitrary binary payload with embedded `\x00`/`\xFF` (`AAEC/4lQTkc=`), invalid Base64 rejection, CRLF `SetHeader` rejection, `Host`/`Origin`/`Referer`/`UserAgent`/`RemoteAddress`/`Headers`/`GetHeader`, custom + security headers | **PASS** |
| 8 | `SetDefaultHeader override on security response headers` | `server.SetDefaultHeader("X-Frame-Options", "DENY")` verified on static response and restored | **PASS** |
| 9 | `Path traversal protection (403) and non-GET/POST rejection (405 + security headers)` | `GET /%2e%2e/CMakeLists.txt` → `403`, `PUT` / `DELETE` → `405 Method Not Allowed` with `Allow: GET, POST` and security headers | **PASS** |
| 10 | `Stop(), idempotency, port release, and clean restart` | `Stop()` sets `IsRunning=false`, second `Stop()` is safe, port closed, `Start()` succeeds again | **PASS** |
| 11 | `COM reference counting & DllCanUnloadNow() == S_OK` | Releasing all COM objects returns module refcount to `0` (`DllCanUnloadNow() == S_OK`) | **PASS** |

### 3.2 Layer 2A & 2B — WSH JScript E2E (`tests/test_wsh_e2e.ps1`, Reg-Free COM & Registered COM)

Executed on both MSVC (`build\Release\WshHttpServer.dll`) and MinGW-w64 (`build-mingw\WshHttpServer.dll`):

| Check | Test Scenario | Observed Result | Status |
|---|---|---|---|
| Reg-Free Pre-check | Confirm `new ActiveXObject("WshHttpServer.Server")` fails prior to `regsvr32` | Exit code `42` (not in registry) | **PASS** |
| GET + Security Headers | `GET /ping`, `GET /info?user=jscript&mode=min` | `200 OK`, `X-Content-Type-Options: nosniff`, `X-Frame-Options: SAMEORIGIN`, `Referrer-Policy: no-referrer`, `Cache-Control: no-store` | **PASS** |
| Request Metadata | `GET /headers` with `Origin`, `Referer`, `X-Custom` | Exact round-trip of `Host`, `Origin`, `Referer`, `RemoteAddress`, `GetHeader("X-Custom")` | **PASS** |
| Binary Memory Bytes | `GET /binary` via `req.SetHeader` + `req.SendBase64(200, "iVBORw0KGgo=", "image/png")` | Exact 8-byte PNG signature (`89 50 4E 47 0D 0A 1A 0A`), `Content-Type: image/png`, `X-Custom-Resp: bin-ok`, `nosniff` | **PASS** |
| POST UTF-8 | `POST /echo` with UTF-8 payload (`Hello from WSH POST 中文测试 123`, 36 bytes) | `200 OK`, exact 36-byte UTF-8 echo | **PASS** |
| Static files | `/`, `/hello.txt`, `/data.json`, `/empty.txt`, and `/explicit` (`req.SendFile`) | `200 OK` for all 5 + security headers | **PASS** |
| Security & verbs | Unknown route, traversal, unsupported methods | `404`, traversal `403`, `PUT` `405`, `DELETE` `405` | **PASS** |
| Stop & Cleanup | `POST /stop` → `server.Stop()`; Phase B `regsvr32 /u /s` | `cscript.exe` exited cleanly (code `0`), port released, registry clean | **PASS** |
