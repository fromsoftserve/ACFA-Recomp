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
    (Join-Path $RepoRoot "licenses\rexglue\rexglue-NOTICE.txt"),
    (Join-Path $RepoRoot "licenses\streamline\LICENSE.txt"),
    (Join-Path $RepoRoot "licenses\fidelityfx\LICENSE.txt"),
    (Join-Path $RepoRoot "licenses\antilag2\LICENSE.txt"),
    (Join-Path $RepoRoot "licenses\xess\LICENSE.txt")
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

# Copy NVIDIA Streamline (DLSS / Reflex / PCL) runtime DLLs into streamline/ using an explicit allowlist.
$ExpectedStreamlineDlls = @(
    "sl.interposer.dll",
    "sl.common.dll",
    "sl.dlss.dll",
    "sl.reflex.dll",
    "sl.pcl.dll",
    "nvngx_dlss.dll"
)
$StreamlineCandidates = @(
    (Join-Path $RepoRoot "thirdparty\streamline\bin\x64"),
    (Join-Path $AcfaBinDir "streamline")
)
$StreamlineSrc = $null
foreach ($cand in $StreamlineCandidates) {
    if (Test-Path $cand) {
        $allPresent = $true
        foreach ($slName in $ExpectedStreamlineDlls) {
            if (-not (Test-Path (Join-Path $cand $slName))) {
                $allPresent = $false
                break
            }
        }
        if ($allPresent) {
            $StreamlineSrc = $cand
            break
        }
    }
}
if ($StreamlineSrc) {
    $DlssLicense = Join-Path $RepoRoot "licenses\nvidia-dlss\LICENSE.txt"
    if (-not (Test-Path $DlssLicense)) {
        throw "Missing required NVIDIA DLSS license file: $DlssLicense"
    }
    $StreamlineDst = Join-Path $StageDir "streamline"
    New-Item -ItemType Directory -Force -Path $StreamlineDst | Out-Null
    foreach ($slName in $ExpectedStreamlineDlls) {
        Copy-Item (Join-Path $StreamlineSrc $slName) $StreamlineDst
    }
} else {
    foreach ($cand in $StreamlineCandidates) {
        if ((Test-Path $cand) -and ((Get-ChildItem -Path $cand -File -Filter "*.dll").Count -gt 0)) {
            $missing = $ExpectedStreamlineDlls | Where-Object { -not (Test-Path (Join-Path $cand $_)) }
            throw "Incomplete Streamline DLL directory '$cand' — missing: $($missing -join ', ')"
        }
    }
    Write-Warning "NVIDIA Streamline runtime DLLs not found; packaging without DLSS/Reflex Streamline binaries."
}

# Copy AMD FidelityFX SDK 2.4 (FSR 4 / FSR 3.1) signed runtime DLLs into fidelityfx/ using an explicit allowlist.
$ExpectedFidelityFxDlls = @(
    "amd_fidelityfx_loader_dx12.dll",
    "amd_fidelityfx_upscaler_dx12.dll"
)
$FidelityFxCandidates = @(
    (Join-Path $RepoRoot "thirdparty\fidelityfx\bin\x64"),
    (Join-Path $AcfaBinDir "fidelityfx")
)
$FidelityFxSrc = $null
foreach ($cand in $FidelityFxCandidates) {
    if (Test-Path $cand) {
        $allPresent = $true
        foreach ($ffxName in $ExpectedFidelityFxDlls) {
            if (-not (Test-Path (Join-Path $cand $ffxName))) {
                $allPresent = $false
                break
            }
        }
        if ($allPresent) {
            $FidelityFxSrc = $cand
            break
        }
    }
}
if ($FidelityFxSrc) {
    $FfxLicense = Join-Path $RepoRoot "licenses\fidelityfx\LICENSE.txt"
    if (-not (Test-Path $FfxLicense)) {
        throw "Missing required FidelityFX license file: $FfxLicense"
    }
    $FidelityFxDst = Join-Path $StageDir "fidelityfx"
    New-Item -ItemType Directory -Force -Path $FidelityFxDst | Out-Null
    foreach ($ffxName in $ExpectedFidelityFxDlls) {
        Copy-Item (Join-Path $FidelityFxSrc $ffxName) $FidelityFxDst
    }
} else {
    foreach ($cand in $FidelityFxCandidates) {
        if ((Test-Path $cand) -and ((Get-ChildItem -Path $cand -File -Filter "*.dll").Count -gt 0)) {
            $missing = $ExpectedFidelityFxDlls | Where-Object { -not (Test-Path (Join-Path $cand $_)) }
            throw "Incomplete FidelityFX DLL directory '$cand' — missing: $($missing -join ', ')"
        }
    }
    Write-Warning "AMD FidelityFX SDK 2.4 runtime DLLs not found; packaging without FSR 4/3.1 binaries."
}

# Copy Intel XeSS SDK 3.0.2 (XeSS SR/AA + XeLL) runtime DLLs into xess/ using an explicit allowlist.
$ExpectedXessDlls = @(
    "libxess.dll",
    "libxell.dll"
)
$XessCandidates = @(
    (Join-Path $RepoRoot "thirdparty\xess\bin\x64"),
    (Join-Path $AcfaBinDir "xess")
)
$XessSrc = $null
foreach ($cand in $XessCandidates) {
    if (Test-Path $cand) {
        $allPresent = $true
        foreach ($xessName in $ExpectedXessDlls) {
            if (-not (Test-Path (Join-Path $cand $xessName))) {
                $allPresent = $false
                break
            }
        }
        if ($allPresent) {
            $XessSrc = $cand
            break
        }
    }
}
if ($XessSrc) {
    $XessLicense = Join-Path $RepoRoot "licenses\xess\LICENSE.txt"
    if (-not (Test-Path $XessLicense)) {
        throw "Missing required Intel XeSS license file: $XessLicense"
    }
    $XessDst = Join-Path $StageDir "xess"
    New-Item -ItemType Directory -Force -Path $XessDst | Out-Null
    foreach ($xessName in $ExpectedXessDlls) {
        Copy-Item (Join-Path $XessSrc $xessName) $XessDst
    }
} else {
    foreach ($cand in $XessCandidates) {
        if ((Test-Path $cand) -and ((Get-ChildItem -Path $cand -File -Filter "*.dll").Count -gt 0)) {
            $missing = $ExpectedXessDlls | Where-Object { -not (Test-Path (Join-Path $cand $_)) }
            throw "Incomplete Intel XeSS DLL directory '$cand' — missing: $($missing -join ', ')"
        }
    }
    Write-Warning "Intel XeSS SDK 3.0.2 runtime DLLs not found; packaging without XeSS/XeLL binaries."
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
