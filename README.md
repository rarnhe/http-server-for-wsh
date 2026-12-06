# http-server-for-wsh

Minimal prototype of a **C++ COM DLL + Windows HTTP.sys (v2.0)** HTTP server built with **CMake + Visual Studio**, callable from Windows Script Host (**JScript**) via `ActiveXObject`.

Scope is intentionally minimal (no business logic):
- **GET** requests (`Method`, `Path`, `Query`, `RawUrl`, `SendText`)
- **POST** requests (`Body`, `BodyLength`, `ContentType`, `SendText`)
- **Static file serving** (automatic `StaticRoot` mapping + explicit `req.SendFile()`, served directly via HTTP.sys kernel `HttpDataChunkFromFileHandle` with MIME type detection and path-traversal protection)
- **Stop** (`server.Stop()` with graceful `HttpShutdownRequestQueue`, worker thread join, and port release)
- Non-`GET`/`POST` methods automatically receive `405 Method Not Allowed` (`Allow: GET, POST`)

## Project Structure

- `CMakeLists.txt` — Builds `WshHttpServer.dll` (COM DLL) and `test_http_server` (CTest integration suite) using Visual Studio
- `src/` — Pure Win32 C++ COM (`IDispatch`, `IClassFactory`, `regsvr32` registration) + HTTP.sys v2.0 implementation (no ATL/MFC or third-party dependencies)
- `examples/demo_server.js` — Minimal WSH JScript ActiveX host
- `examples/www/` — Sample static files (`index.html`, `hello.txt`, `data.json`, `empty.txt`)
- `tests/test_http_server.cpp` — C++ COM + HTTP.sys + WinHTTP automated tests
- `tests/test_wsh_e2e.ps1` — End-to-end `regsvr32` + `cscript.exe` JScript `ActiveXObject` verification
- `.github/workflows/ci.yml` — Windows GitHub Actions CI pipeline
- `test_report.md` — Dual-track verification report

## Build (Windows + Visual Studio + CMake)

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

Output DLL: `build\Release\WshHttpServer.dll`

## Register & Run with WSH JScript

```powershell
# Register COM DLL (x64; falls back to HKCU if not elevated)
regsvr32 /s build\Release\WshHttpServer.dll

# Run minimal JScript ActiveX server
cscript //Nologo examples\demo_server.js http://127.0.0.1:18080/ examples\www

# Unregister COM DLL when done
regsvr32 /u /s build\Release\WshHttpServer.dll
```

> Note: Binding an HTTP.sys URL prefix requires Administrator privileges or a URL ACL (`netsh http add urlacl url=http://127.0.0.1:18080/ user=%USERNAME%`).

## COM API (`WshHttpServer.Server`)

### `WshHttpServer.Server`
| Member | Kind | Description |
|---|---|---|
| `Start(urlPrefix)` | Method | Starts HTTP.sys listening on `urlPrefix` (e.g. `"http://127.0.0.1:18080/"`) |
| `Stop()` | Method | Gracefully stops HTTP.sys, joins worker thread, releases port (idempotent) |
| `NextRequest([timeoutMs])` | Method | Waits for next dynamic `GET`/`POST` request (`-1` infinite, `0` poll, `>0` ms); returns request object or `null` |
| `SetStaticRoot(dirPath)` | Method | Sets root directory for automatic kernel-mode static file serving |
| `StaticRoot` | Property (R/W) | Gets or sets static root directory |
| `IsRunning` | Property (R) | `true` while server is running |
| `UrlPrefix` | Property (R) | Bound URL prefix |
| `LastError` | Property (R) | Last Win32 error code |

### Request Object (returned by `NextRequest`)
| Member | Kind | Description |
|---|---|---|
| `Method` | Property (R) | `"GET"` or `"POST"` |
| `Path` | Property (R) | URL path without query string |
| `Query` | Property (R) | Query string without leading `?` |
| `RawUrl` | Property (R) | Raw request URL |
| `ContentType` | Property (R) | Request `Content-Type` header |
| `Body` | Property (R) | UTF-8 decoded request body |
| `BodyLength` | Property (R) | Request body length in bytes |
| `Responded` | Property (R) | `true` if a response has been sent |
| `SendText(statusCode, body[, contentType])` | Method | Sends UTF-8 response (default `text/plain; charset=utf-8`) |
| `SendFile(filePath[, contentType])` | Method | Sends file via HTTP.sys kernel `HttpDataChunkFromFileHandle` |