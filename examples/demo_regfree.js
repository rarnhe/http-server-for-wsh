// Standalone Registration-Free COM example (no regsvr32 needed).
// Place WshHttpServer.dll and WshHttpServer.manifest in the same folder, then run:
//   cscript //Nologo examples\demo_regfree.js build\Release\WshHttpServer.manifest http://127.0.0.1:18080/ examples\www

var fso = new ActiveXObject("Scripting.FileSystemObject");
var manifestArg = WScript.Arguments.Length > 0 ? WScript.Arguments(0) : "WshHttpServer.manifest";
var urlPrefix = WScript.Arguments.Length > 1 ? WScript.Arguments(1) : "http://127.0.0.1:18080/";
var staticRoot = WScript.Arguments.Length > 2 ? WScript.Arguments(2) : "";

var actCtx = new ActiveXObject("Microsoft.Windows.ActCtx");
actCtx.Manifest = fso.GetAbsolutePathName(manifestArg);

var server = actCtx.CreateObject("WshHttpServer.Server");
if (staticRoot.length > 0) {
    server.StaticRoot = fso.GetAbsolutePathName(staticRoot);
}

server.Start(urlPrefix);
WScript.Echo("READY (Reg-Free) " + server.UrlPrefix);

while (server.IsRunning) {
    var req = server.NextRequest(250);
    if (!req) continue;

    if (req.Method == "GET" && req.Path == "/ping") {
        req.SendText(200, "pong", "text/plain; charset=utf-8");
    } else if (req.Method == "POST" && req.Path == "/echo") {
        req.SendText(200, req.Body, "text/plain; charset=utf-8");
    } else if (req.Method == "POST" && req.Path == "/stop") {
        req.SendText(200, "stopped", "text/plain; charset=utf-8");
        server.Stop();
    } else {
        req.SendText(404, "Not Found", "text/plain; charset=utf-8");
    }
}

WScript.Echo("STOPPED");
