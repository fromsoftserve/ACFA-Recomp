param(
    [string]$Version = "",
    [string]$OutDir = "dist"
)

$ErrorActionPreference = "Stop"

$RepoRoot = (Resolve-Path (Join-Path $PSScriptRoot "..")).Path
$VersionFile = Join-Path $RepoRoot "VERSION.txt"
$FileVersion = $null
if (Test-Path $VersionFile) {
    $Trimmed = (Get-Content -Path $VersionFile -Raw).Trim()
    if (-not [string]::IsNullOrWhiteSpace($Trimmed)) {
        $FileVersion = $Trimmed
    }
}
if ([string]::IsNullOrWhiteSpace($Version)) {
    $Version = if ($FileVersion) { $FileVersion } else { "0.1.2" }
}
elseif ($FileVersion -and ($Version -ne $FileVersion)) {
    Write-Warning "Explicit -Version '$Version' differs from VERSION.txt file '$FileVersion'. Ensure acfa_launcher.exe was built with -Version '$Version' so the updater reports the matching version."
}
$StageName = "ACFA-Recomp-v$Version-win-x64"
$OutPath = if ([System.IO.Path]::IsPathRooted($OutDir)) { $OutDir } else { Join-Path $RepoRoot $OutDir }
$StageDir = Join-Path $OutPath $StageName
$ZipPath = Join-Path $OutPath "$StageName.zip"

$AcfaBinDir = Join-Path $RepoRoot "out\build\win-amd64\Release"
$LauncherBinDir = Join-Path $RepoRoot "launcher\out\build\Release"
$RexGlueExe = Join-Path $RepoRoot "thirdparty\rexglue-sdk\out\win-amd64\Release\rexglue.exe"

$RequiredDlls = @(
    "SDL3.dll",
    "rexapp.dll",
    "rexapu.dll",
    "rexapu-sdl3.dll",
    "rexbase.dll",
    "rexfilesystem.dll",
    "rexgpu.dll",
    "rexgpu-xenos-d3d12.dll",
    "rexgpu-xenos-null.dll",
    "rexgpu-xenos-vulkan.dll",
    "rexhid.dll",
    "rexhid-sdl3.dll",
    "rexhid-xinput.dll",
    "rexkernel.dll",
    "rexppc.dll",
    "rexui.dll",
    "rexui-sdl3.dll",
    "rexxam.dll",
    "rexxbdm.dll"
)

# Verify all required inputs exist before staging.
$RequiredInputs = @(
    (Join-Path $LauncherBinDir "acfa_launcher.exe"),
    (Join-Path $AcfaBinDir "acfa.exe"),
    $RexGlueExe,
    (Join-Path $RepoRoot "config\acfa.toml"),
    (Join-Path $RepoRoot "config\gamecontrollerdb.txt"),
    (Join-Path $RepoRoot "LICENSE"),
    (Join-Path $RepoRoot "THIRD_PARTY_LICENSES.md"),
    (Join-Path $RepoRoot "licenses\rexglue\rexglue-COPYING.txt"),
    (Join-Path $RepoRoot "licenses\rexglue\rexglue-NOTICE.txt")
)
foreach ($dll in $RequiredDlls) {
    $RequiredInputs += (Join-Path $AcfaBinDir $dll)
}
foreach ($inputPath in $RequiredInputs) {
    if (-not (Test-Path $inputPath)) {
        throw "Missing required release input: $inputPath"
    }
}

# Clean and recreate staging directory.
if (Test-Path $StageDir) {
    Remove-Item -Recurse -Force $StageDir
}
if (Test-Path $ZipPath) {
    Remove-Item -Force $ZipPath
}
New-Item -ItemType Directory -Force -Path $StageDir | Out-Null

# Copy executables.
Copy-Item (Join-Path $LauncherBinDir "acfa_launcher.exe") $StageDir
Copy-Item (Join-Path $AcfaBinDir "acfa.exe") $StageDir
Copy-Item $RexGlueExe $StageDir

# Copy required runtime DLLs.
foreach ($dll in $RequiredDlls) {
    Copy-Item (Join-Path $AcfaBinDir $dll) $StageDir
}

# Copy clean config templates (NEVER copy out/build/.../acfa.toml).
Copy-Item (Join-Path $RepoRoot "config\acfa.toml") $StageDir
Copy-Item (Join-Path $RepoRoot "config\gamecontrollerdb.txt") $StageDir

# Copy licenses and GPLv2+ rexglue notice at root and full licenses/ tree.
Copy-Item (Join-Path $RepoRoot "LICENSE") $StageDir
Copy-Item (Join-Path $RepoRoot "THIRD_PARTY_LICENSES.md") $StageDir
Copy-Item (Join-Path $RepoRoot "licenses\rexglue\rexglue-COPYING.txt") $StageDir
Copy-Item (Join-Path $RepoRoot "licenses\rexglue\rexglue-NOTICE.txt") $StageDir
Copy-Item -Recurse (Join-Path $RepoRoot "licenses") (Join-Path $StageDir "licenses")

# Write plain-text Quick Start README.txt.
$ReadmeTxt = @"
Armored Core: For Answer - Native PC Port (ReXGlue) v$Version
============================================================

LEGAL NOTICE: NO GAME FILES INCLUDED
This package contains NO copyrighted Armored Core: For Answer game files,
disc images, executables (default.xex), audio, movies, models, textures,
or official promotional artwork. You must supply your own legally obtained
Xbox 360 copy (.iso / .xiso disc image or extracted folder with default.xex).

PREREQUISITES
- Windows 10 or Windows 11 (64-bit)
- DirectX 12 compatible GPU (recommended) or Vulkan 1.2+ GPU
- Microsoft Visual C++ 2015-2022 Redistributable (x64):
  https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist

QUICK START
1. Extract this entire archive to a folder.
2. Run acfa_launcher.exe.
3. Click "Browse ISO" to select your .iso / .xiso disc image
   (or "Browse Folder" for an extracted folder containing default.xex).
   Direct ISO Mount works out of the box. You may also click "Extract ISO"
   to dump files locally using the bundled rexglue.exe tool.
4. Select your preferred resolution, anti-aliasing, and graphics options.
5. Click PLAY.
6. Press F6 in-game at any time to open the live graphics & debug overlay.

SAVE FILES
Saves, profile data, and achievements are stored centrally at:
  %APPDATA%\ACFA-Recomp\user
On first launch, saves from prior ACFA-Recomp builds are automatically
detected and copied into this folder (original files are preserved).

OPTIONAL CUSTOM LAUNCHER BACKGROUND
You may optionally drop your own image named launcher_bg.jpg next to
acfa_launcher.exe to customize the launcher background.

LICENSING & SOURCE CODE
- ACFA-Recomp (acfa_launcher.exe, hooks, patches): BSD 3-Clause (see LICENSE)
- ReXGlue SDK libraries/runtime (rex*.dll): BSD 3-Clause (see licenses/rexglue/LICENSE)
- rexglue.exe CLI tool: GPL-2.0-or-later (see rexglue-COPYING.txt & rexglue-NOTICE.txt)
- FFmpeg & libmspack: LGPL-2.1-or-later (see licenses/FFmpeg/ & licenses/libmspack/)
- Full inventory & attributions: THIRD_PARTY_LICENSES.md

Corresponding source code:
- https://github.com/fromsoftserve/ACFA-Recomp
- https://github.com/rexglue/rexglue-sdk/tree/v0.15.0
"@
Set-Content -Path (Join-Path $StageDir "README.txt") -Value $ReadmeTxt -Encoding UTF8

# Built-in forbidden file / leak audit.
$ForbiddenPatterns = @("*.iso", "*.xiso", "*.xex", "*.pdb", "*.lib", "*.log", "launcher_bg.*", "TracyClient.dll", "acfa_f6_settings.ini")
foreach ($pattern in $ForbiddenPatterns) {
    $hits = Get-ChildItem -Path $StageDir -Recurse -File -Filter $pattern | Where-Object {
        -not ($pattern -eq "*.lib" -and $_.Name -ieq "COPYING.LIB")
    }
    if ($hits) {
        $list = ($hits | ForEach-Object { $_.FullName }) -join ", "
        throw "Forbidden file(s) found in release staging ($pattern): $list"
    }
}
$ForbiddenDirs = @("assets", "user", "logs")
foreach ($dirName in $ForbiddenDirs) {
    $dirPath = Join-Path $StageDir $dirName
    if (Test-Path $dirPath) {
        throw "Forbidden directory found in release staging: $dirPath"
    }
}
$StagedToml = Get-Content -Path (Join-Path $StageDir "acfa.toml") -Raw
if ($StagedToml -match "D:/|C:/|fromsoftserve") {
    throw "Personal path leak detected in staged acfa.toml!"
}

# Create zip archive.
Add-Type -AssemblyName System.IO.Compression.FileSystem
[System.IO.Compression.ZipFile]::CreateFromDirectory($StageDir, $ZipPath, [System.IO.Compression.CompressionLevel]::Optimal, $true)

$Hash = (Get-FileHash -Path $ZipPath -Algorithm SHA256).Hash
$SizeMB = [math]::Round((Get-Item $ZipPath).Length / 1MB, 2)
Write-Output "PACKAGE_OK: $ZipPath ($SizeMB MB)"
Write-Output "SHA256: $Hash"
