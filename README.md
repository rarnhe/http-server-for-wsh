# http-server-for-wsh

Minimal prototype of a **C++ COM DLL + Windows HTTP.sys (v2.0)** HTTP server built with **CMake + Visual Studio**, callable from Windows Script Host (**JScript**) either **without registration (Registration-Free COM via `Microsoft.Windows.ActCtx` + `.manifest`)** or via standard `regsvr32` + `ActiveXObject`.

Scope is intentionally minimal (no business logic):
- **GET** requests (`Method`, `Path`, `Query`, `RawUrl`, `SendText`)
- **POST** requests (`Body`, `BodyLength`, `ContentType`, `SendText`)
- **Static file serving** (automatic `StaticRoot` mapping + explicit `req.SendFile()`, served directly via HTTP.sys kernel `HttpDataChunkFromFileHandle` with MIME type detection and path-traversal protection)
- **Stop** (`server.Stop()` with graceful `HttpShutdownRequestQueue`, worker thread join, and port release)
- Non-`GET`/`POST` methods automatically receive `405 Method Not Allowed` (`Allow: GET, POST`)

## Project Structure

- `CMakeLists.txt` — Builds `WshHttpServer.dll` (static CRT `/MT` in Release for portable deployment), generates `WshHttpServer.manifest` beside the DLL, and builds `test_http_server` (CTest)
- `src/` — Pure Win32 C++ COM (`IDispatch`, `IClassFactory`, `regsvr32` registration) + HTTP.sys v2.0 implementation + `WshHttpServer.manifest.in`
- `examples/demo_regfree.js` — Standalone **Registration-Free COM** WSH JScript host (no `regsvr32` needed)
- `examples/demo_server.js` — WSH JScript host supporting both Reg-Free COM (with manifest arg) and Registered COM
- `examples/www/` — Sample static files (`index.html`, `hello.txt`, `data.json`, `empty.txt`)
- `tests/test_http_server.cpp` — C++ COM + HTTP.sys + WinHTTP automated tests
- `tests/test_wsh_e2e.ps1` — End-to-end verification of **Registration-Free COM** (confirming clean registry) and **Registered COM** (`regsvr32`)
- `.github/workflows/ci.yml` — Windows GitHub Actions CI pipeline
- `test_report.md` — Dual-track verification report

## Build (Windows + Visual Studio + CMake)

```powershell
cmake -S . -B build -A x64
cmake --build build --config Release
```

Output files in `build\Release\`:
- `WshHttpServer.dll`
- `WshHttpServer.manifest`

## Usage Option 1: Registration-Free COM (Recommended, No `regsvr32`)

Keep `WshHttpServer.dll` and `WshHttpServer.manifest` in the same directory and load via Windows built-in `Microsoft.Windows.ActCtx`:

```javascript
var actCtx = new ActiveXObject("Microsoft.Windows.ActCtx");
actCtx.Manifest = "C:\\path\\to\\WshHttpServer.manifest";
var server = actCtx.CreateObject("WshHttpServer.Server");

server.StaticRoot = "C:\\path\\to\\www";
server.Start("http://127.0.0.1:18080/");
```

Run directly with 64-bit `cscript.exe` (no `regsvr32` required):

```powershell
C:\Windows\System32\cscript.exe //Nologo examples\demo_regfree.js build\Release\WshHttpServer.manifest http://127.0.0.1:18080/ examples\www
```

## Usage Option 2: Standard Registered COM (`regsvr32`)

```powershell
# Register COM DLL (x64; falls back to HKCU if not elevated)
regsvr32 /s build\Release\WshHttpServer.dll

# Run JScript host using standard ActiveXObject("WshHttpServer.Server")
C:\Windows\System32\cscript.exe //Nologo examples\demo_server.js http://127.0.0.1:18080/ examples\www

# Unregister COM DLL when done
regsvr32 /u /s build\Release\WshHttpServer.dll
```

> Note: Binding an HTTP.sys URL prefix requires Administrator privileges or a URL ACL (`netsh http add urlacl url=http://127.0.0.1:18080/ user=%USERNAME%`).

## COM API (`WshHttpServer.Server`)

All responses (dynamic, binary, static files, and errors) automatically include default HTTP security headers (`X-Content-Type-Options: nosniff`, `X-Frame-Options: SAMEORIGIN`, `Referrer-Policy: no-referrer`, `Cache-Control: no-store`), which can be customized or overridden via `server.SetDefaultHeader` or `req.SetHeader`.

### `WshHttpServer.Server`
| Member | Kind | Description |
|---|---|---|
| `Start(urlPrefix)` | Method | Starts HTTP.sys listening on `urlPrefix` (e.g. `"http://127.0.0.1:18080/"`) |
| `Stop()` | Method | Gracefully stops HTTP.sys, joins worker thread, releases port (idempotent) |
| `NextRequest([timeoutMs])` | Method | Waits for next dynamic `GET`/`POST` request (`-1` infinite, `0` poll, `>0` ms); returns request object or `null` |
| `SetStaticRoot(dirPath)` | Method | Sets root directory for automatic kernel-mode static file serving |
| `SetDefaultHeader(name, value)` | Method | Sets/overrides a server-wide default response header (empty value removes it; rejects CR/LF) |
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
| `Host` | Property (R) | Request `Host` header |
| `Origin` | Property (R) | Request `Origin` header (empty if absent) |
| `Referer` | Property (R) | Request `Referer` header (empty if absent) |
| `UserAgent` | Property (R) | Request `User-Agent` header (empty if absent) |
| `RemoteAddress` | Property (R) | Client IP address (e.g. `"127.0.0.1"`, `"::1"`) |
| `Headers` | Property (R) | All request headers formatted as `"Name: Value\r\n..."` |
| `Body` | Property (R) | UTF-8 decoded request body |
| `BodyLength` | Property (R) | Request body length in bytes |
| `Responded` | Property (R) | `true` if a response has been sent |
| `GetHeader(name)` | Method | Case-insensitive lookup for any request header (known or unknown) |
| `SetHeader(name, value)` | Method | Sets/overrides a response header for this request (empty value suppresses a default header; rejects CR/LF) |
| `SendText(statusCode, body[, contentType])` | Method | Sends UTF-8 text response (default `text/plain; charset=utf-8`) |
| `SendBase64(statusCode, base64Body[, contentType])` | Method | Decodes Base64 and sends arbitrary raw memory bytes (default `application/octet-stream`) |
| `SendFile(filePath[, contentType])` | Method | Sends file via HTTP.sys kernel `HttpDataChunkFromFileHandle` |