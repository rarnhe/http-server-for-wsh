param(
    [Parameter(Mandatory = $true)]
    [string]$DllPath,

    [Parameter(Mandatory = $true)]
    [string]$DemoScriptPath,

    [Parameter(Mandatory = $true)]
    [string]$StaticRootPath,

    [int]$Port = 18282
)

$ErrorActionPreference = "Stop"

$DllFullPath = (Resolve-Path $DllPath).Path
$DemoFullPath = (Resolve-Path $DemoScriptPath).Path
$StaticFullPath = (Resolve-Path $StaticRootPath).Path
$BaseUrl = "http://127.0.0.1:$Port"
$Prefix = "$BaseUrl/"

function Assert-Condition {
    param([bool]$Condition, [string]$Message)
    if (-not $Condition) {
        throw "ASSERTION FAILED: $Message"
    }
}

function Get-HeaderString {
    param($Response, [string]$Name)
    $val = $Response.Headers[$Name]
    if ($null -eq $val) { return "" }
    return ($val -join ", ")
}

Write-Host "=== 1. Register COM DLL via regsvr32 ==="
$regProc = Start-Process -FilePath "regsvr32.exe" -ArgumentList "/s", "`"$DllFullPath`"" -Wait -PassThru
Assert-Condition ($regProc.ExitCode -eq 0) "regsvr32 registration failed with exit code $($regProc.ExitCode)"
Write-Host "[PASS] regsvr32 /s succeeded for $DllFullPath"

$stdoutFile = Join-Path $env:TEMP "wsh_e2e_stdout.txt"
$stderrFile = Join-Path $env:TEMP "wsh_e2e_stderr.txt"
if (Test-Path $stdoutFile) { Remove-Item $stdoutFile -Force }
if (Test-Path $stderrFile) { Remove-Item $stderrFile -Force }

$cscriptProc = $null
try {
    Write-Host "=== 2. Launch WSH JScript host (cscript.exe + ActiveXObject) ==="
    $cscriptProc = Start-Process -FilePath "cscript.exe" `
        -ArgumentList "//Nologo", "`"$DemoFullPath`"", "`"$Prefix`"", "`"$StaticFullPath`"" `
        -RedirectStandardOutput $stdoutFile `
        -RedirectStandardError $stderrFile `
        -NoNewWindow `
        -PassThru

    $ready = $false
    for ($i = 0; $i -lt 40; $i++) {
        if ($cscriptProc.HasExited) {
            $errText = if (Test-Path $stderrFile) { Get-Content $stderrFile -Raw } else { "" }
            $outText = if (Test-Path $stdoutFile) { Get-Content $stdoutFile -Raw } else { "" }
            throw "cscript exited prematurely with code $($cscriptProc.ExitCode). STDOUT: $outText STDERR: $errText"
        }
        try {
            $probe = Invoke-WebRequest -Uri "$BaseUrl/ping" -UseBasicParsing -TimeoutSec 2
            if ($probe.StatusCode -eq 200 -and $probe.Content -eq "pong") {
                $ready = $true
                break
            }
        } catch {
            Start-Sleep -Milliseconds 150
        }
    }
    Assert-Condition $ready "WSH JScript server did not become ready at $BaseUrl/ping"
    Write-Host "[PASS] WSH JScript ActiveX server listening on $Prefix (GET /ping -> 200 pong)"

    Write-Host "=== 3. Verify GET with query string ==="
    $rInfo = Invoke-WebRequest -Uri "$BaseUrl/info?user=jscript&mode=min" -UseBasicParsing
    Assert-Condition ($rInfo.StatusCode -eq 200) "GET /info expected 200"
    Assert-Condition ($rInfo.Content -eq "method=GET;path=/info;query=user=jscript&mode=min") "Unexpected GET /info body: $($rInfo.Content)"
    Write-Host "[PASS] GET /info?user=jscript&mode=min -> $($rInfo.Content)"

    Write-Host "=== 4. Verify POST with UTF-8 payload ==="
    # Pure ASCII construction for "Hello from WSH POST 中文测试 123" (safe on both PS 5.1 and PS 7)
    $cnTest = "$([char]0x4E2D)$([char]0x6587)$([char]0x6D4B)$([char]0x8BD5)"
    $postText = "Hello from WSH POST $cnTest 123"
    $postBytes = [System.Text.Encoding]::UTF8.GetBytes($postText)
    $rPost = Invoke-WebRequest -Uri "$BaseUrl/echo" -Method Post -Body $postBytes -ContentType "text/plain; charset=utf-8" -UseBasicParsing
    $echoedText = [System.Text.Encoding]::UTF8.GetString($rPost.RawContentStream.ToArray())
    Assert-Condition ($rPost.StatusCode -eq 200) "POST /echo expected 200"
    Assert-Condition ($echoedText -eq $postText) "POST /echo body mismatch: got '$echoedText'"
    Write-Host "[PASS] POST /echo echoed exact UTF-8 payload ($($postBytes.Length) bytes)"

    Write-Host "=== 5. Verify static file serving (index.html, hello.txt, data.json, empty.txt, explicit SendFile) ==="
    $rIndex = Invoke-WebRequest -Uri "$BaseUrl/" -UseBasicParsing
    Assert-Condition ($rIndex.StatusCode -eq 200) "GET / expected 200"
    Assert-Condition ((Get-HeaderString $rIndex "Content-Type") -like "text/html*") "GET / expected text/html"
    Assert-Condition ($rIndex.Content -like "*WSH HTTP.sys Prototype*") "GET / missing expected HTML content"

    $rHello = Invoke-WebRequest -Uri "$BaseUrl/hello.txt" -UseBasicParsing
    $helloText = [System.Text.Encoding]::UTF8.GetString($rHello.RawContentStream.ToArray()).Trim()
    $expectedStaticCn = "$([char]0x4E2D)$([char]0x6587)$([char]0x9759)$([char]0x6001)$([char]0x6587)$([char]0x4EF6)$([char]0x6D4B)$([char]0x8BD5)"
    Assert-Condition ($rHello.StatusCode -eq 200) "GET /hello.txt expected 200"
    Assert-Condition ((Get-HeaderString $rHello "Content-Type") -like "text/plain*") "GET /hello.txt expected text/plain"
    Assert-Condition ($helloText -eq "Hello from static file! $expectedStaticCn") "GET /hello.txt UTF-8 mismatch: $helloText"

    $rJson = Invoke-WebRequest -Uri "$BaseUrl/data.json" -UseBasicParsing
    Assert-Condition ($rJson.StatusCode -eq 200) "GET /data.json expected 200"
    Assert-Condition ((Get-HeaderString $rJson "Content-Type") -like "application/json*") "GET /data.json expected application/json"
    Assert-Condition ($rJson.Content -like '*"transport":"HTTP.sys"*') "GET /data.json content mismatch"

    $rEmpty = Invoke-WebRequest -Uri "$BaseUrl/empty.txt" -UseBasicParsing
    Assert-Condition ($rEmpty.StatusCode -eq 200) "GET /empty.txt expected 200"
    Assert-Condition ($rEmpty.RawContentStream.Length -eq 0) "GET /empty.txt expected 0 bytes"

    $rExplicit = Invoke-WebRequest -Uri "$BaseUrl/explicit" -UseBasicParsing
    Assert-Condition ($rExplicit.StatusCode -eq 200) "GET /explicit expected 200"
    Assert-Condition ($rExplicit.Content -like "*Hello from static file!*") "GET /explicit SendFile mismatch"
    Write-Host "[PASS] Static file serving verified (/, /hello.txt, /data.json, /empty.txt, /explicit)"

    Write-Host "=== 6. Verify 404, 403 traversal, and 405 Method Not Allowed ==="
    $status404 = & curl.exe -s -o NUL -w "%{http_code}" "$BaseUrl/no-such-route"
    Assert-Condition ($status404 -eq "404") "Expected 404 for unknown route, got $status404"

    $statusTrav = & curl.exe -s --path-as-is -o NUL -w "%{http_code}" "$BaseUrl/%2e%2e/CMakeLists.txt"
    Assert-Condition ($statusTrav -eq "403" -or $statusTrav -eq "400") "Expected 403/400 for traversal, got $statusTrav"

    $status405Put = & curl.exe -s -X PUT -H "Content-Length: 0" -o NUL -w "%{http_code}" "$BaseUrl/ping"
    Assert-Condition ($status405Put -eq "405") "Expected 405 for PUT, got $status405Put"

    $status405Delete = & curl.exe -s -X DELETE -o NUL -w "%{http_code}" "$BaseUrl/ping"
    Assert-Condition ($status405Delete -eq "405") "Expected 405 for DELETE, got $status405Delete"
    Write-Host "[PASS] 404 ($status404), traversal block ($statusTrav), PUT 405 ($status405Put), DELETE 405 ($status405Delete) verified"

    Write-Host "=== 7. Verify Stop() via POST /stop ==="
    $rStop = Invoke-WebRequest -Uri "$BaseUrl/stop" -Method Post -Body "" -UseBasicParsing
    Assert-Condition ($rStop.StatusCode -eq 200 -and $rStop.Content -eq "stopped") "POST /stop expected 200 'stopped'"

    $exited = $cscriptProc.WaitForExit(5000)
    Assert-Condition $exited "cscript.exe did not exit cleanly after server.Stop()"
    Assert-Condition ($cscriptProc.ExitCode -eq 0) "cscript.exe exited with non-zero code $($cscriptProc.ExitCode)"

    $stillUp = $true
    try {
        Invoke-WebRequest -Uri "$BaseUrl/ping" -UseBasicParsing -TimeoutSec 2 | Out-Null
    } catch {
        $stillUp = $false
    }
    Assert-Condition (-not $stillUp) "Server port $Port is still accepting connections after Stop()"
    Write-Host "[PASS] Stop() cleanly shut down HTTP.sys, exited cscript (code 0), and released port $Port"
}
finally {
    if ($cscriptProc -and -not $cscriptProc.HasExited) {
        Stop-Process -Id $cscriptProc.Id -Force -ErrorAction SilentlyContinue
    }

    Write-Host "=== 8. Unregister COM DLL via regsvr32 /u ==="
    $unregProc = Start-Process -FilePath "regsvr32.exe" -ArgumentList "/u", "/s", "`"$DllFullPath`"" -Wait -PassThru
    Assert-Condition ($unregProc.ExitCode -eq 0) "regsvr32 /u failed with exit code $($unregProc.ExitCode)"
    Write-Host "[PASS] regsvr32 /u /s succeeded"
}

Write-Host "=== ALL WSH JSCRIPT E2E TESTS PASSED ==="
