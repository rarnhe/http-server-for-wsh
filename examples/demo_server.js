// Minimal WSH JScript host for WshHttpServer.Server (C++ COM DLL + HTTP.sys)
// Usage:
//   Registered COM:
//     cscript //Nologo examples\demo_server.js [urlPrefix] [staticRoot]
//   Registration-Free COM (no regsvr32 required):
//     cscript //Nologo examples\demo_server.js [urlPrefix] [staticRoot] [manifestPath]
// Pure ES3 JScript (no business logic; demonstrates GET, POST, static files, Stop).

var urlPrefix = WScript.Arguments.Length > 0 ? WScript.Arguments(0) : "http://127.0.0.1:18080/";
var staticRoot = WScript.Arguments.Length > 1 ? WScript.Arguments(1) : "";
var manifestPath = WScript.Arguments.Length > 2 ? WScript.Arguments(2) : "";

var actCtx = null;
var server = null;

if (manifestPath.length > 0) {
    actCtx = new ActiveXObject("Microsoft.Windows.ActCtx");
    actCtx.Manifest = manifestPath;
    server = actCtx.CreateObject("WshHttpServer.Server");
} else {
    server = new ActiveXObject("WshHttpServer.Server");
}

if (staticRoot.length > 0) {
    server.StaticRoot = staticRoot;
}

server.Start(urlPrefix);
WScript.Echo("READY " + server.UrlPrefix);

while (server.IsRunning) {
    var req = server.NextRequest(250);
    if (!req) {
        continue;
    }

    if (req.Method == "GET" && req.Path == "/ping") {
        req.SendText(200, "pong", "text/plain; charset=utf-8");
    } else if (req.Method == "GET" && req.Path == "/info") {
        var info = "method=" + req.Method + ";path=" + req.Path + ";query=" + req.Query;
        req.SendText(200, info, "text/plain; charset=utf-8");
    } else if (req.Method == "GET" && req.Path == "/headers") {
        var hdrInfo = "host=" + req.Host
            + ";origin=" + req.Origin
            + ";referer=" + req.Referer
            + ";remote=" + req.RemoteAddress
            + ";xcustom=" + req.GetHeader("X-Custom");
        req.SendText(200, hdrInfo, "text/plain; charset=utf-8");
    } else if (req.Method == "GET" && req.Path == "/binary") {
        req.SetHeader("X-Custom-Resp", "bin-ok");
        // 8-byte PNG signature: 89 50 4E 47 0D 0A 1A 0A
        req.SendBase64(200, "iVBORw0KGgo=", "image/png");
    } else if (req.Method == "GET" && req.Path == "/explicit") {
        if (!req.SendFile("hello.txt")) {
            req.SendText(404, "File Not Found", "text/plain; charset=utf-8");
        }
    } else if (req.Method == "POST" && req.Path == "/echo") {
        var ct = req.ContentType.length > 0 ? req.ContentType : "text/plain; charset=utf-8";
        req.SendText(200, req.Body, ct);
    } else if (req.Method == "POST" && req.Path == "/stop") {
        req.SendText(200, "stopped", "text/plain; charset=utf-8");
        server.Stop();
    } else {
        req.SendText(404, "Not Found", "text/plain; charset=utf-8");
    }
}

WScript.Echo("STOPPED");
