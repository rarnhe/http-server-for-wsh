// Pure WSH JScript (ES3) build helper for MinGW-w64 + CMake.
// Automatically filters sh.exe from PATH and maps a temporary ASCII subst drive
// when the repository path contains non-ASCII characters (e.g. Chinese folder names)
// to avoid mingw32-make UTF-8/GBK path garbling.
//
// Usage:
//   cscript //Nologo scripts\build_mingw.js [mingwBinPath] [buildDirName]

var DEFAULT_MINGW = "C:\\Users\\h00021454\\AppData\\Local\\Programs\\x86_64-16.1.0-release-win32-seh-msvcrt-rt_v14-rev1\\mingw64\\bin";

var fso = new ActiveXObject("Scripting.FileSystemObject");
var shell = new ActiveXObject("WScript.Shell");

var mingwBin = WScript.Arguments.Length > 0 ? WScript.Arguments(0) : DEFAULT_MINGW;
var buildDirName = WScript.Arguments.Length > 1 ? WScript.Arguments(1) : "build-mingw";

function trimTrailingSlash(p) {
    while (p.length > 3 && (p.charAt(p.length - 1) == "\\" || p.charAt(p.length - 1) == "/")) {
        p = p.substring(0, p.length - 1);
    }
    return p;
}

function hasNonAscii(str) {
    return /[^\x00-\x7F]/.test(str);
}

function findFreeDriveLetter() {
    var letters = "ZYXWVUTSRQPONMLKJIHGFED";
    for (var i = 0; i < letters.length; i++) {
        var drive = letters.charAt(i) + ":";
        if (!fso.DriveExists(drive)) {
            return drive;
        }
    }
    return "";
}

function runCommand(cmdLine) {
    WScript.Echo(">> " + cmdLine);
    var exec = shell.Exec("cmd /c \"" + cmdLine + " 2>&1\"");
    while (!exec.StdOut.AtEndOfStream) {
        WScript.Echo(exec.StdOut.ReadLine());
    }
    while (exec.Status == 0) {
        WScript.Sleep(50);
    }
    return exec.ExitCode;
}

function sanitizePathForMinGW(binDir) {
    var procEnv = shell.Environment("Process");
    var rawPath = procEnv("PATH");
    var parts = rawPath.split(";");
    var kept = [];

    for (var i = 0; i < parts.length; i++) {
        var dir = parts[i];
        if (!dir || dir.length == 0) continue;
        try {
            if (fso.FileExists(fso.BuildPath(dir, "sh.exe"))) {
                continue;
            }
        } catch (e) {
            // Ignore malformed PATH entries
        }
        kept.push(dir);
    }

    procEnv("PATH") = binDir + ";" + kept.join(";");
}

function main() {
    var scriptDir = fso.GetParentFolderName(WScript.ScriptFullName);
    var repoDir = trimTrailingSlash(fso.GetParentFolderName(scriptDir));
    if (!fso.FileExists(fso.BuildPath(repoDir, "CMakeLists.txt"))) {
        repoDir = trimTrailingSlash(shell.CurrentDirectory);
    }

    mingwBin = trimTrailingSlash(mingwBin);
    var gxxPath = fso.BuildPath(mingwBin, "g++.exe");
    var makePath = fso.BuildPath(mingwBin, "mingw32-make.exe");

    if (!fso.FileExists(gxxPath)) {
        WScript.Echo("[ERROR] g++.exe not found at: " + gxxPath);
        return 1;
    }
    if (!fso.FileExists(makePath)) {
        WScript.Echo("[ERROR] mingw32-make.exe not found at: " + makePath);
        return 1;
    }

    sanitizePathForMinGW(mingwBin);

    var origCwd = shell.CurrentDirectory;
    var substDrive = "";
    var workDir = repoDir;

    try {
        if (hasNonAscii(repoDir)) {
            substDrive = findFreeDriveLetter();
            if (substDrive.length == 0) {
                WScript.Echo("[ERROR] Non-ASCII path detected and no free drive letter is available for subst.");
                return 1;
            }

            var parentDir = fso.GetParentFolderName(repoDir);
            var repoLeaf = fso.GetFileName(repoDir);
            var substTarget = repoDir;
            var mappedWorkDir = substDrive + "\\";

            if (parentDir.length > 0 && !hasNonAscii(repoLeaf)) {
                substTarget = parentDir;
                mappedWorkDir = substDrive + "\\" + repoLeaf;
            }

            WScript.Echo("[INFO] Non-ASCII path detected: " + repoDir);
            WScript.Echo("[INFO] Mapping temporary ASCII drive: " + substDrive + " -> " + substTarget);
            var substRc = runCommand("subst " + substDrive + " \"" + substTarget + "\"");
            if (substRc != 0) {
                WScript.Echo("[ERROR] subst failed with exit code " + substRc);
                substDrive = "";
                return substRc;
            }
            workDir = mappedWorkDir;
        }

        shell.CurrentDirectory = workDir;

        var buildPath = fso.BuildPath(workDir, buildDirName);
        var cachePath = fso.BuildPath(buildPath, "CMakeCache.txt");
        if (fso.FileExists(cachePath)) {
            var f = fso.OpenTextFile(cachePath, 1);
            var cacheText = f.ReadAll();
            f.Close();
            var expectedHome = "CMAKE_HOME_DIRECTORY:INTERNAL=" + workDir.replace(/\\/g, "/");
            if (cacheText.toLowerCase().indexOf(expectedHome.toLowerCase()) < 0) {
                WScript.Echo("[INFO] Removing stale build cache in " + buildDirName);
                fso.DeleteFolder(buildPath, true);
            }
        }

        var cmakeGxx = gxxPath.replace(/\\/g, "/");
        var cmakeMake = makePath.replace(/\\/g, "/");

        var cfgCmd = "cmake -S . -B \"" + buildDirName + "\" -G \"MinGW Makefiles\""
            + " -DCMAKE_BUILD_TYPE=Release"
            + " -DCMAKE_CXX_COMPILER=\"" + cmakeGxx + "\""
            + " -DCMAKE_MAKE_PROGRAM=\"" + cmakeMake + "\"";

        var rc = runCommand(cfgCmd);
        if (rc != 0) {
            WScript.Echo("[ERROR] CMake configure failed with exit code " + rc);
            return rc;
        }

        var buildCmd = "cmake --build \"" + buildDirName + "\" --parallel";
        rc = runCommand(buildCmd);
        if (rc != 0) {
            WScript.Echo("[ERROR] CMake build failed with exit code " + rc);
            return rc;
        }

        WScript.Echo("[OK] Build succeeded:");
        WScript.Echo("  DLL:      " + fso.BuildPath(fso.BuildPath(repoDir, buildDirName), "WshHttpServer.dll"));
        WScript.Echo("  Manifest: " + fso.BuildPath(fso.BuildPath(repoDir, buildDirName), "WshHttpServer.manifest"));
        return 0;
    } finally {
        shell.CurrentDirectory = origCwd;
        if (substDrive.length > 0) {
            WScript.Echo("[INFO] Removing temporary drive " + substDrive);
            runCommand("subst " + substDrive + " /D");
        }
    }
}

WScript.Quit(main());
