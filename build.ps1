param(
    [switch]$SkipInstaller,
    [switch]$Asan
)

$ErrorActionPreference = 'Stop'

$Root = Split-Path -Parent $MyInvocation.MyCommand.Path
$BuildDir = Join-Path $Root 'build'
$DistDir = Join-Path $Root 'dist'

foreach ($d in @($BuildDir, $DistDir)) {
    if (-not (Test-Path $d)) {
        New-Item -ItemType Directory -Path $d | Out-Null
    }
}

# Read version string from src/version.h (single source of truth)
$versionHeader = Get-Content (Join-Path $Root 'src\version.h') -Raw
$AppVersion = '1.2.0'
if ($versionHeader -match '#define\s+TK_VERSION_STR\s+"([^"]+)"') {
    $AppVersion = $Matches[1]
}
Write-Host "TouchKey version: $AppVersion"

# Auto-detect vcvars64.bat via vswhere, falling back to well-known VS install paths.
function Find-VcVars64 {
    $vswhereCandidates = @(
        "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe",
        "$env:ProgramFiles\Microsoft Visual Studio\Installer\vswhere.exe"
    )
    foreach ($vswhere in $vswhereCandidates) {
        if ($vswhere -and (Test-Path $vswhere)) {
            $installPath = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath 2>$null | Select-Object -First 1
            if ($installPath) {
                $vc = Join-Path $installPath 'VC\Auxiliary\Build\vcvars64.bat'
                if (Test-Path $vc) { return $vc }
            }
        }
    }

    $roots = @($env:ProgramFiles, ${env:ProgramFiles(x86)}) | Where-Object { $_ }
    $years = @('2022', '2019')
    $editions = @('Community', 'Professional', 'Enterprise', 'BuildTools', 'Preview')
    foreach ($r in $roots) {
        foreach ($y in $years) {
            foreach ($e in $editions) {
                $vc = Join-Path $r "Microsoft Visual Studio\$y\$e\VC\Auxiliary\Build\vcvars64.bat"
                if (Test-Path $vc) { return $vc }
            }
        }
    }
    throw 'Could not locate vcvars64.bat. Please install Visual Studio 2019/2022 C++ Build Tools.'
}

function Find-ISCC {
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    $candidates = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
        "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe",
        "$env:ProgramFiles\Inno Setup 6\ISCC.exe"
    ) | Where-Object { $_ }
    foreach ($c in $candidates) {
        if (Test-Path $c) { return $c }
    }
    return $null
}

$VcVars = Find-VcVars64
Write-Host "Using vcvars64: $VcVars"

function Invoke-VsCmd([string]$CommandLine) {
    $wrapped = "call `"$VcVars`" >nul && $CommandLine"
    & cmd.exe /c $wrapped
    if ($LASTEXITCODE -ne 0) {
        throw "Build command failed (exit $LASTEXITCODE): $CommandLine"
    }
}

$totalSteps = if ($SkipInstaller) { 4 } else { 5 }

Write-Host "=== [1/$totalSteps] Building and running unit tests ==="
$testExe = Join-Path $BuildDir 'touchkey_tests.exe'
$sanFlags = if ($Asan) { '/fsanitize=address /Zi /MD' } else { '/MT' }
$testCmd = "cl.exe /nologo /O2 $sanFlags /std:c++20 /W4 /WX /EHsc /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Fo`"$BuildDir\\`" /Fe`"$testExe`" " +
           "`"$Root\tests\touchkey_tests.cpp`" `"$Root\src\gesture_recognizer.cpp`" `"$Root\src\hid_touch.cpp`" `"$Root\src\config.cpp`" `"$Root\src\autostart.cpp`" `"$Root\src\action_executor.cpp`" `"$Root\src\cheatsheet_overlay.cpp`" `"$Root\src\presets.cpp`" `"$Root\src\ui_draw.cpp`" " +
           "/link hid.lib user32.lib gdi32.lib gdiplus.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib dwmapi.lib uuid.lib"
Invoke-VsCmd $testCmd
if ($Asan) {
    Invoke-VsCmd "`"$testExe`""
} else {
    & $testExe
    if ($LASTEXITCODE -ne 0) {
        throw "Unit tests failed (exit $LASTEXITCODE)"
    }
}

Write-Host "=== [2/$totalSteps] Building TouchKey.exe ==="
$resFile = Join-Path $BuildDir 'app.res'
$rcPath = Join-Path $Root 'src\app.rc'
$rcCmd = "rc.exe /nologo /I`"$Root\src`" /fo`"$resFile`" `"$rcPath`""
Invoke-VsCmd $rcCmd

$distExe = Join-Path $DistDir 'TouchKey.exe'
$appCmd = "cl.exe /nologo /O2 /MT /std:c++20 /W4 /WX /EHsc /utf-8 /DNOMINMAX /DUNICODE /D_UNICODE /Fo`"$BuildDir\\`" /Fe`"$distExe`" " +
          "`"$Root\src\main.cpp`" `"$Root\src\gesture_recognizer.cpp`" `"$Root\src\hid_touch.cpp`" " +
          "`"$Root\src\config.cpp`" `"$Root\src\autostart.cpp`" `"$Root\src\action_executor.cpp`" " +
          "`"$Root\src\presets.cpp`" `"$Root\src\ui_draw.cpp`" `"$Root\src\cheatsheet_overlay.cpp`" " +
          "`"$Root\src\trigger_bar.cpp`" `"$Root\src\tray_and_toast.cpp`" " +
          "`"$Root\src\settings_window.cpp`" `"$Root\src\rules_listview.cpp`" `"$Root\src\rule_editor_dialog.cpp`" `"$Root\src\presets_and_sys_dialogs.cpp`" " +
          "`"$resFile`" " +
          "/link /SUBSYSTEM:WINDOWS /MANIFEST:NO user32.lib gdi32.lib gdiplus.lib shell32.lib comctl32.lib ole32.lib oleaut32.lib advapi32.lib hid.lib comdlg32.lib dwmapi.lib uuid.lib"
Invoke-VsCmd $appCmd

Write-Host "=== [3/$totalSteps] Embedding manifest ==="
$manifestPath = Join-Path $Root 'src\app.manifest'
Invoke-VsCmd "mt.exe -nologo -manifest `"$manifestPath`" -outputresource:`"$distExe;#1`""

function Try-SetMediumIntegrity([string]$TargetPath) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    try {
        & icacls $TargetPath /setintegritylevel Medium 2>&1 | Out-Host
        if ($LASTEXITCODE -ne 0) {
            Write-Warning "icacls could not raise integrity level on $TargetPath inside this context (exit $LASTEXITCODE)."
        }
    } catch {
        Write-Warning "icacls could not raise integrity level on $TargetPath inside this context."
    } finally {
        $ErrorActionPreference = $prev
    }
}

Write-Host "=== [4/$totalSteps] Restoring Medium integrity level on TouchKey.exe (best effort) ==="
Try-SetMediumIntegrity $distExe

if (-not $SkipInstaller) {
    Write-Host "=== [5/$totalSteps] Building installer (TouchKey-Setup.exe) ==="
    $issPath = Join-Path $Root 'installer\TouchKey.iss'
    $iscc = Find-ISCC
    if (-not $iscc) {
        throw 'Inno Setup 6 (ISCC.exe) not found.'
    }
    & $iscc /Q "/DMyAppVersion=$AppVersion" $issPath
    if ($LASTEXITCODE -ne 0) {
        throw "ISCC.exe failed (exit $LASTEXITCODE)"
    }

    $setupExe = Join-Path $DistDir 'TouchKey-Setup.exe'
    Try-SetMediumIntegrity $setupExe

    Write-Host '=== Build complete ==='
    Get-Item $distExe, $setupExe | Select-Object FullName, Length, LastWriteTime
} else {
    Write-Host '=== Build complete (installer skipped) ==='
    Get-Item $distExe | Select-Object FullName, Length, LastWriteTime
}
