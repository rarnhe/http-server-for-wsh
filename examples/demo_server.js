// Minimal WSH JScript host for WshHttpServer.Server (C++ COM DLL + HTTP.sys)
// Usage: cscript //Nologo examples\demo_server.js [urlPrefix] [staticRoot]
// Pure ES3 JScript (no business logic; demonstrates GET, POST, static files, Stop).

var urlPrefix = WScript.Arguments.Length > 0 ? WScript.Arguments(0) : "http://127.0.0.1:18080/";
var staticRoot = WScript.Arguments.Length > 1 ? WScript.Arguments(1) : "";

var server = new ActiveXObject("WshHttpServer.Server");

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
