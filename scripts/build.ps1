param(
    [ValidateSet("codegen", "configure", "build", "all")]
    [string]$Action = "all",

    [ValidateSet("Debug", "RelWithDebInfo", "Release")]
    [string]$Config = "RelWithDebInfo",

    [bool]$UseSourceSdk = $false,

    [string]$PythonExecutable = ""
)

$ErrorActionPreference = "Stop"

$RepoRoot = Resolve-Path (Join-Path $PSScriptRoot "..")
$SdkRoot = Join-Path $RepoRoot "sdk\rexglue-0.15.0\win-amd64"
$SourceSdkRoot = Join-Path $RepoRoot "thirdparty\rexglue-sdk"
$HasSourceSdk = Test-Path (Join-Path $SourceSdkRoot "CMakeLists.txt")
if (-not $PSBoundParameters.ContainsKey("UseSourceSdk")) {
    $UseSourceSdk = $HasSourceSdk
}
$LlvmBin = Join-Path $RepoRoot "tools\llvm-22\bin"
$SdkBin = Join-Path $SdkRoot "bin"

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

# Ensure LLVM 22 and ReXGlue tools appear before any VS-bundled LLVM tools when staged locally.
$PathEntries = @()
if (Test-Path $LlvmBin) { $PathEntries += $LlvmBin }
if (Test-Path $SdkBin) { $PathEntries += $SdkBin }
if (Test-Path $CmakeBin) { $PathEntries += $CmakeBin }
if (Test-Path $NinjaBin) { $PathEntries += $NinjaBin }
$PathEntries += @($MsvcBin, $SdkBinRoot, $env:PATH)
$env:PATH = $PathEntries -join ";"

Push-Location $RepoRoot
try {
    $PresetConfig = $Config.ToLowerInvariant()
    $SdkPrefixForward = $SdkRoot -replace "\\", "/"
    $SourceSdkForward = ($SourceSdkRoot -replace "\\", "/").TrimEnd("/")
    $BuildDir = Join-Path $RepoRoot "out\build\win-amd64"

    if ($Action -eq "codegen" -or $Action -eq "all") {
        New-Item -ItemType Directory -Force -Path (Join-Path $RepoRoot "out") | Out-Null
        $RexGlueExe = Join-Path $SdkBin "rexglue.exe"
        if (-not (Test-Path $RexGlueExe)) {
            $RexGlueCandidates = @(
                (Join-Path $BuildDir "$Config\rexglue.exe"),
                (Join-Path $BuildDir "Release\rexglue.exe"),
                (Join-Path $BuildDir "RelWithDebInfo\rexglue.exe"),
                (Join-Path $BuildDir "rexglue.exe"),
                (Join-Path $BuildDir "bin\rexglue.exe")
            )
            $RexGlueExe = $RexGlueCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
            if (-not $RexGlueExe) {
                throw "rexglue.exe not found in $SdkBin or under $BuildDir"
            }
        }
        & $RexGlueExe codegen (Join-Path $RepoRoot "acfa_manifest.toml")
        if ($LASTEXITCODE -ne 0) {
            exit $LASTEXITCODE
        }
    }

    if ($Action -eq "configure" -or $Action -eq "all") {
        if ($UseSourceSdk) {
            $CacheFile = Join-Path $BuildDir "CMakeCache.txt"
            $ExpectedCacheEntry = "REXSDK_DIR:PATH=$SourceSdkForward"
            if (Test-Path $CacheFile) {
                $HasExpectedRexSdk = Get-Content -Path $CacheFile | Where-Object {
                    ($_ -replace "\\", "/").Trim().TrimEnd("/") -eq $ExpectedCacheEntry
                } | Select-Object -First 1
                if (-not $HasExpectedRexSdk) {
                    Remove-Item -Force $CacheFile
                    $CMakeFilesDir = Join-Path $BuildDir "CMakeFiles"
                    if (Test-Path $CMakeFilesDir) {
                        Remove-Item -Recurse -Force $CMakeFilesDir
                    }
                }
            }
            $CmakeArgs = @("--preset", "win-amd64", "-DREXSDK_DIR=$SourceSdkForward", "-DREXGLUE_BUILD_TESTS=OFF")
            if (-not [string]::IsNullOrWhiteSpace($PythonExecutable)) {
                $PyForward = ($PythonExecutable -replace "\\", "/")
                $CmakeArgs += "-DPYTHON_EXECUTABLE=$PyForward"
            }
            else {
                $PyCmd = Get-Command python -ErrorAction SilentlyContinue
                if ($PyCmd) {
                    $PyForward = ($PyCmd.Source -replace "\\", "/")
                    $CmakeArgs += "-DPYTHON_EXECUTABLE=$PyForward"
                }
            }
            cmake @CmakeArgs
        }
        else {
            cmake --preset win-amd64 "-DCMAKE_PREFIX_PATH=$SdkPrefixForward"
        }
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
