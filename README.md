# the-missing-dll-for-wsh

为 Windows Script Host（WSH）的 JScript 补齐原生能力的 C++ COM DLL 项目。当前实现 HTTP Server 模块，未来可在 src/ 下增加其他独立功能模块。使用 Windows 原生 API、C++17 和 CMake，支持 Visual Studio（MSVC）及 MinGW-w64。

## 1. HTTP Server

基于 Windows HTTP.sys v2.0 与 COM IDispatch 实现 HTTP 服务，脚本通过 COM 对象访问，不需要 Node.js 或额外的 HTTP 服务进程。

- 支持 GET、POST、UTF-8 文本和 Base64 解码后的二进制响应。
- 支持查询参数、请求体、请求头、客户端 IP 地址以及自定义响应头。
- 支持 StaticRoot 自动映射静态文件和 SendFile 显式文件响应，借助 HTTP.sys 的 HttpDataChunkFromFileHandle 发送文件，自动识别 MIME 类型，并保护静态根目录免受路径穿越。
- 其他 HTTP 方法返回 405 Method Not Allowed，响应包含 Allow: GET, POST。
- Stop() 优雅关闭请求队列、等待工作线程退出并释放端口。
- 支持免注册 COM（推荐）和 regsvr32 注册 COM 两种加载方式。

## 2. 目录结构

~~~text
the-missing-dll-for-wsh/
├── CMakeLists.txt              # 统一构建入口
├── src/
│   └── http-server/            # HTTP Server 原生模块
│       ├── ComGuids.h           # COM 标识
│       ├── DllMain.cpp          # DLL 入口、类工厂及注册
│       ├── HttpSysServer.cpp    # HTTP.sys 服务
│       ├── HttpSysServer.h
│       ├── HttpRequestObject.cpp # 请求及响应对象
│       ├── HttpRequestObject.h
│       ├── StaticFileHelper.cpp # 静态文件处理
│       ├── StaticFileHelper.h
│       ├── WshHttpServer.def    # DLL 导出定义
│       └── WshHttpServer.manifest.in
├── scripts/
│   └── build_mingw.bat          # MinGW-w64 构建脚本
├── examples/
│   ├── demo_regfree.js          # 免注册 COM 示例
│   ├── demo_server.js           # 两种 COM 加载方式的示例
│   └── www/                     # 示例静态文件
├── tests/
│   ├── test_http_server.cpp     # C++ 集成测试
│   └── test_wsh_e2e.ps1          # WSH 端到端测试
├── .github/workflows/ci.yml     # Windows 自动化构建与测试
├── build-mingw/                 # 已提交的预编译产物
└── test_report.md               # 双轨验证记录
~~~

## 3. 编译

在 Windows 上从仓库根目录执行。需要 CMake 3.20 或更高版本，以及支持 C++17 的编译器。

### Visual Studio（x64）

~~~powershell
cmake -S . -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
~~~

产物位于 build\Release\，Release 静态链接 MSVC CRT（/MT）。

### MinGW-w64（x64）

~~~bat
scripts\build_mingw.bat "C:\path\to\mingw64\bin" build-mingw
ctest --test-dir build-mingw --output-on-failure
~~~

脚本自动过滤 PATH 中包含 sh.exe 的目录，并在仓库路径包含非 ASCII 字符时尝试使用临时 subst 盘符。MinGW 构建静态链接编译器运行库。

两个工具链均生成 WshHttpServer.dll、WshHttpServer.manifest 和测试程序 test_http_server.exe。部署时将 DLL 与 manifest 放在同一目录，且 DLL 位数须与 cscript.exe 一致。仓库已有预编译产物不等同于当前提交的新构建，请以对应提交的 Actions artifacts 为准。

## 4. 使用方法

### 方式一：免注册 COM（推荐）

通过 Windows 自带的 Microsoft.Windows.ActCtx 加载同目录下的 DLL 与 manifest，无须执行 regsvr32。

~~~javascript
var actCtx = new ActiveXObject("Microsoft.Windows.ActCtx");
actCtx.Manifest = "C:\\path\\to\\WshHttpServer.manifest";
var server = actCtx.CreateObject("WshHttpServer.Server");

server.StaticRoot = "C:\\path\\to\\www";
server.Start("http://127.0.0.1:18080/");
while (server.IsRunning) {
    var req = server.NextRequest(1000);
    if (req) req.SendText(200, "Hello from WSH!");
}
~~~

运行完整示例（64 位 cscript）：

~~~cmd
C:\Windows\System32\cscript.exe //Nologo examples\demo_regfree.js build\Release\WshHttpServer.manifest http://127.0.0.1:18080/ examples\www
~~~

MinGW 构建时，将 manifest 路径改为 build-mingw\WshHttpServer.manifest。

### 方式二：注册 COM

~~~cmd
regsvr32 /s build\Release\WshHttpServer.dll
C:\Windows\System32\cscript.exe //Nologo examples\demo_server.js http://127.0.0.1:18080/ examples\www
regsvr32 /u /s build\Release\WshHttpServer.dll
~~~

注册后可通过 new ActiveXObject("WshHttpServer.Server") 创建服务对象。注册代码在非提升权限时可回退到当前用户注册表。免注册 COM 不意味着免除 HTTP.sys 监听权限：绑定 URL 前缀需要管理员权限或对应 URL ACL。例如在管理员 CMD 中执行：

~~~cmd
netsh http add urlacl url=http://127.0.0.1:18080/ user="%USERDOMAIN%\%USERNAME%"
~~~

仅在确有需要且获得授权时添加 URL ACL；示例默认只监听本地回环地址。

## 5. COM API

ProgID：WshHttpServer.Server。下表 R 表示只读，R/W 表示可读写。

### 服务对象

| 成员 | 类型 | 说明 |
|---|---|---|
| Start(urlPrefix) | 方法 | 启动 HTTP.sys，绑定指定 URL 前缀 |
| Stop() | 方法 | 优雅停止、等待工作线程退出并释放端口；重复调用安全 |
| NextRequest([timeoutMs]) | 方法 | 等待下一个动态 GET/POST 请求；-1 无限等待，0 轮询，正数为毫秒；返回请求对象或 null |
| SetStaticRoot(dirPath) | 方法 | 设置自动静态文件服务根目录 |
| SetDefaultHeader(name, value) | 方法 | 设置或覆盖全局默认响应头；空值移除，拒绝 CR/LF |
| StaticRoot | R/W | 静态文件根目录 |
| IsRunning | R | 服务是否运行 |
| UrlPrefix | R | 已绑定的 URL 前缀 |
| LastError | R | 最近一次 Win32 错误码 |

### 请求对象（NextRequest 返回）

| 成员 | 类型 | 说明 |
|---|---|---|
| Method | R | GET 或 POST |
| Path | R | 不含查询字符串的 URL 路径 |
| Query | R | 不含前导问号的查询字符串 |
| RawUrl | R | 原始请求 URL |
| ContentType | R | 请求 Content-Type |
| Host | R | 请求 Host |
| Origin | R | 请求 Origin；不存在时为空 |
| Referer | R | 请求 Referer；不存在时为空 |
| UserAgent | R | 请求 User-Agent；不存在时为空 |
| RemoteAddress | R | 客户端 IP，例如 127.0.0.1、::1 |
| Headers | R | 所有请求头，格式为 Name: Value 后接 CRLF |
| Body | R | 按 UTF-8 解码的请求体 |
| BodyLength | R | 请求体字节数 |
| Responded | R | 是否已发送响应 |
| GetHeader(name) | 方法 | 不区分大小写地查找任意请求头 |
| SetHeader(name, value) | 方法 | 设置当前请求的响应头；空值抑制默认头，拒绝 CR/LF |
| SendText(statusCode, body[, contentType]) | 方法 | 发送 UTF-8 文本，默认 text/plain; charset=utf-8 |
| SendBase64(statusCode, base64Body[, contentType]) | 方法 | 解码 Base64 并发送原始字节，默认 application/octet-stream |
| SendFile(filePath[, contentType]) | 方法 | 使用 HTTP.sys 文件句柄发送文件 |

### 默认安全响应头

动态、二进制、静态文件及错误响应均默认包含以下响应头，可以通过 server.SetDefaultHeader 或 req.SetHeader 自定义：

- X-Content-Type-Options: nosniff
- X-Frame-Options: SAMEORIGIN
- Referrer-Policy: no-referrer
- Cache-Control: no-store

## 6. 双轨测试

- [GitHub Actions](https://github.com/rarnhe/the-missing-dll-for-wsh/actions)：Windows MSVC 和 MinGW-w64 均执行构建、COM 导出检查、CTest、免注册及注册 COM 端到端测试；MinGW 额外检查运行库依赖。
- [test_report.md](test_report.md)：记录验证结果。每次 CI 运行生成带提交 SHA 的 test-report artifact（包括失败时的报告），避免将历史结果误认为当前提交的结果。

新增原生功能时，可在 src/ 下建立独立模块，通过根 CMakeLists.txt 统一管理。HTTP Server 的 COM 标识、DLL 名称、manifest 名称及现有脚本调用方式保持不变。
