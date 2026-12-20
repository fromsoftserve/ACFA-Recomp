param(
    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "Release",

    [switch]$RunTests = $true
)

$ErrorActionPreference = "Stop"

$LauncherRoot = Resolve-Path $PSScriptRoot
$RepoRoot = Resolve-Path (Join-Path $LauncherRoot "..")
$LlvmBin = Join-Path $RepoRoot "tools\llvm-22\bin"
$VsRoot = "C:\Program Files\Microsoft Visual Studio\2022\Community"
$CmakeBin = Join-Path $VsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
$NinjaBin = Join-Path $VsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"

# Locate MSVC toolset and Windows 10/11 SDK directly (mirrors root scripts/build.ps1).
$MsvcDir = Get-ChildItem (Join-Path $VsRoot "VC\Tools\MSVC") -Directory | Sort-Object Name -Descending | Select-Object -First 1
if (-not $MsvcDir) {
    throw "MSVC toolset not found under $VsRoot\VC\Tools\MSVC"
}
$WinSdkRoot = "C:\Program Files (x86)\Windows Kits\10"
$WinSdkVerDir = Get-ChildItem (Join-Path $WinSdkRoot "Include") -Directory | Where-Object { Test-Path (Join-Path $_.FullName "ucrt\stdio.h") } | Sort-Object Name -Descending | Select-Object -First 1
if (-not $WinSdkVerDir) {
    throw "Windows SDK not found under $WinSdkRoot\Include"
}
$WinSdkVer = $WinSdkVerDir.Name

$MsvcInclude = Join-Path $MsvcDir.FullName "include"
$MsvcLib = Join-Path $MsvcDir.FullName "lib\x64"
$MsvcBin = Join-Path $MsvcDir.FullName "bin\Hostx64\x64"

$SdkIncRoot = Join-Path $WinSdkRoot "Include\$WinSdkVer"
$SdkLibRoot = Join-Path $WinSdkRoot "Lib\$WinSdkVer"
$SdkBinRoot = Join-Path $WinSdkRoot "bin\$WinSdkVer\x64"

$env:INCLUDE = @(
    $MsvcInclude,
    (Join-Path $SdkIncRoot "ucrt"),
    (Join-Path $SdkIncRoot "shared"),
    (Join-Path $SdkIncRoot "um"),
    (Join-Path $SdkIncRoot "winrt"),
    (Join-Path $SdkIncRoot "cppwinrt")
) -join ";"

$env:LIB = @(
    $MsvcLib,
    (Join-Path $SdkLibRoot "ucrt\x64"),
    (Join-Path $SdkLibRoot "um\x64")
) -join ";"

$env:PATH = "$LlvmBin;$CmakeBin;$NinjaBin;$MsvcBin;$SdkBinRoot;$env:PATH"

$BuildDir = Join-Path $LauncherRoot "out\build"
$ClangCxx = (Join-Path $LlvmBin "clang++.exe") -replace "\\", "/"

Push-Location $LauncherRoot
try {
    cmake -S $LauncherRoot -B $BuildDir -G "Ninja Multi-Config" `
        "-DCMAKE_CXX_COMPILER=$ClangCxx"
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    cmake --build $BuildDir --config $Config --target acfa_launcher acfa_launcher_tests
    if ($LASTEXITCODE -ne 0) {
        exit $LASTEXITCODE
    }

    if ($RunTests) {
        $TestExe = Join-Path $BuildDir "$Config\acfa_launcher_tests.exe"
        if (-not (Test-Path $TestExe)) {
            throw "Test executable not found at $TestExe"
        }
        & $TestExe
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
}
finally {
    Pop-Location
}
