$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root 'build'
$DistDir = Join-Path $Root 'dist'

$VcVars = 'C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat'
$MtTool = 'C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\mt.exe'

foreach ($d in @($BuildDir, $DistDir)) {
    if (-not (Test-Path $d)) {
        New-Item -ItemType Directory -Path $d | Out-Null
    }
}

function Invoke-VsCmd([string]$CommandLine) {
    $wrapped = "call `"$VcVars`" >nul && $CommandLine"
    & cmd.exe /c $wrapped
    if ($LASTEXITCODE -ne 0) {
        throw "Build command failed (exit $LASTEXITCODE): $CommandLine"
    }
}

Write-Host '=== [1/5] Building and running unit tests ==='
$testExe = Join-Path $BuildDir 'touchkey_tests.exe'
$testCmd = "cl.exe /nologo /O2 /MT /std:c++20 /W4 /WX /EHsc /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Fo`"$BuildDir\\`" /Fe`"$testExe`" " +
           "`"$Root\tests\touchkey_tests.cpp`" `"$Root\src\gesture_recognizer.cpp`" `"$Root\src\hid_touch.cpp`" `"$Root\src\config.cpp`" `"$Root\src\autostart.cpp`" `"$Root\src\action_executor.cpp`" `"$Root\src\cheatsheet_overlay.cpp`" `"$Root\src\presets.cpp`" " +
           "/link hid.lib user32.lib gdi32.lib gdiplus.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib dwmapi.lib"
Invoke-VsCmd $testCmd
& $testExe
if ($LASTEXITCODE -ne 0) {
    throw "Unit tests failed (exit $LASTEXITCODE)"
}

Write-Host '=== [2/5] Building TouchKey.exe ==='
$resFile = Join-Path $BuildDir 'app.res'
$rcPath = Join-Path $Root 'src\app.rc'
$rcCmd = "rc.exe /nologo /fo`"$resFile`" `"$rcPath`""
Invoke-VsCmd $rcCmd

$distExe = Join-Path $DistDir 'TouchKey.exe'
$appCmd = "cl.exe /nologo /O2 /MT /std:c++20 /W4 /WX /EHsc /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Fo`"$BuildDir\\`" /Fe`"$distExe`" " +
          "`"$Root\src\main.cpp`" `"$Root\src\gesture_recognizer.cpp`" `"$Root\src\hid_touch.cpp`" " +
          "`"$Root\src\config.cpp`" `"$Root\src\autostart.cpp`" `"$Root\src\action_executor.cpp`" " +
          "`"$Root\src\presets.cpp`" `"$Root\src\cheatsheet_overlay.cpp`" `"$Root\src\trigger_bar.cpp`" `"$Root\src\tray_and_toast.cpp`" `"$Root\src\settings_window.cpp`" " +
          "`"$resFile`" " +
          "/link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib gdiplus.lib shell32.lib comctl32.lib ole32.lib oleaut32.lib advapi32.lib hid.lib comdlg32.lib dwmapi.lib"
Invoke-VsCmd $appCmd

Write-Host '=== [3/5] Embedding manifest ==='
$manifestPath = Join-Path $Root 'src\app.manifest'
& $MtTool -nologo -manifest $manifestPath "-outputresource:$distExe;#1"
if ($LASTEXITCODE -ne 0) {
    throw "mt.exe failed (exit $LASTEXITCODE)"
}

Write-Host '=== [4/5] Restoring Medium integrity level on TouchKey.exe (best effort) ==='
& icacls $distExe /setintegritylevel Medium 2>&1 | Out-Host
if ($LASTEXITCODE -ne 0) {
    Write-Warning "icacls could not raise integrity level inside this context (exit $LASTEXITCODE)."
}

Write-Host '=== [5/5] Building installer (TouchKey-Setup.exe) ==='
$issPath = Join-Path $Root 'installer\TouchKey.iss'
$isccCandidates = @(
    'C:\Users\byqy\AppData\Local\Programs\Inno Setup 6\ISCC.exe',
    'C:\Program Files (x86)\Inno Setup 6\ISCC.exe'
)
$iscc = $isccCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) {
    throw 'Inno Setup 6 (ISCC.exe) not found.'
}
& $iscc /Q $issPath
if ($LASTEXITCODE -ne 0) {
    throw "ISCC.exe failed (exit $LASTEXITCODE)"
}

$setupExe = Join-Path $DistDir 'TouchKey-Setup.exe'
& icacls $setupExe /setintegritylevel Medium 2>&1 | Out-Host
if ($LASTEXITCODE -ne 0) {
    Write-Warning "icacls could not raise integrity level on installer (exit $LASTEXITCODE)."
}

Write-Host '=== Build complete ==='
Get-Item $distExe, $setupExe | Select-Object FullName, Length, LastWriteTime
