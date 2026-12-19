param(
    [ValidateSet("codegen", "configure", "build", "all")]
    [string]$Action = "all",

    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "RelWithDebInfo"
)

$ErrorActionPreference = "Stop"

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$SdkRoot = Join-Path $RepoRoot "sdk\rexglue-0.15.0\win-amd64"
$LlvmBin = Join-Path $RepoRoot "tools\llvm-22\bin"
$SdkBin = Join-Path $SdkRoot "bin"
$VsRoot = "C:\Program Files\Microsoft Visual Studio\2022\Community"
$CmakeBin = Join-Path $VsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin"
$NinjaBin = Join-Path $VsRoot "Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja"

# Locate MSVC toolset and Windows 10/11 SDK directly (avoids Launch-VsDevShell COM/vswhere hangs).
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

# Ensure LLVM 22.1.8 and ReXGlue v0.15.0 appear before any VS-bundled LLVM tools.
$env:PATH = "$LlvmBin;$SdkBin;$CmakeBin;$NinjaBin;$MsvcBin;$SdkBinRoot;$env:PATH"

Push-Location $RepoRoot
try {
    $PresetConfig = $Config.ToLowerInvariant()
    $SdkPrefixForward = $SdkRoot -replace "\\", "/"

    if ($Action -eq "codegen" -or $Action -eq "all") {
        New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "out") | Out-Null
        & (Join-Path $SdkBin "rexglue.exe") codegen (Join-Path $RepoRoot "acfa_manifest.toml")
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }

    if ($Action -eq "configure" -or $Action -eq "all") {
        cmake --preset win-amd64 "-DCMAKE_PREFIX_PATH=$SdkPrefixForward"
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }

    if ($Action -eq "build" -or $Action -eq "all") {
        cmake --build --preset "win-amd64-$PresetConfig"
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }
}
finally {
    Pop-Location
}
