param(
    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "Release",

    [switch]$RunTests = $true,

    [string]$Version = ""
)

$ErrorActionPreference = "Stop"

$LauncherRoot = Resolve-Path $PSScriptRoot
$RepoRoot = Resolve-Path (Join-Path $LauncherRoot "..")
$LlvmBin = Join-Path $RepoRoot "tools\llvm-22\bin"

# Locate Visual Studio 2022 installation via vswhere, falling back to standard paths.
$VsRoot = $null
$VsWhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $VsWhere) {
    $VsRoot = (& $VsWhere -latest -version "[17.0,18.0)" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    if (-not $VsRoot) {
        $VsRoot = (& $VsWhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath | Select-Object -First 1)
    }
}
if (-not $VsRoot) {
    $VsCandidates = @(
        "C:\Program Files\Microsoft Visual Studio\2022\Community",
        "C:\Program Files\Microsoft Visual Studio\2022\Professional",
        "C:\Program Files\Microsoft Visual Studio\2022\Enterprise",
        "C:\Program Files\Microsoft Visual Studio\2022\BuildTools"
    )
    $VsRoot = $VsCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
}
if (-not $VsRoot) {
    throw "Visual Studio 2022 (with C++ x64 build tools) not found. Install VS 2022 or Build Tools."
}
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

$PathEntries = @()
if (Test-Path $LlvmBin) { $PathEntries += $LlvmBin }
if (Test-Path $CmakeBin) { $PathEntries += $CmakeBin }
if (Test-Path $NinjaBin) { $PathEntries += $NinjaBin }
$PathEntries += @($MsvcBin, $SdkBinRoot, $env:PATH)
$env:PATH = $PathEntries -join ";"

$BuildDir = Join-Path $LauncherRoot "out\build"
$LocalClangCxx = Join-Path $LlvmBin "clang++.exe"
if (Test-Path $LocalClangCxx) {
    $ClangCxx = $LocalClangCxx -replace "\\", "/"
}
else {
    $ClangCmd = Get-Command clang++ -ErrorAction SilentlyContinue
    if (-not $ClangCmd) {
        throw "clang++ not found in $LlvmBin or on PATH. Install LLVM/Clang 22."
    }
    $ClangCxx = $ClangCmd.Source -replace "\\", "/"
}

Push-Location $LauncherRoot
try {
    $CmakeConfigureArgs = @("-S", $LauncherRoot, "-B", $BuildDir, "-G", "Ninja Multi-Config", "-DCMAKE_CXX_COMPILER=$ClangCxx")
    if (-not [string]::IsNullOrWhiteSpace($Version)) {
        $CmakeConfigureArgs += "-DACFA_LAUNCHER_VERSION=$Version"
    }
    cmake @CmakeConfigureArgs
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
