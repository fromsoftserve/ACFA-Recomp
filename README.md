# Armored Core: For Answer — Native PC Port (ReXGlue)

An unofficial native Windows x64 static recompilation port of **Armored Core: For Answer** (Xbox 360), built on [ReXGlue SDK v0.15.0](https://github.com/rexglue/rexglue-sdk) with a standalone Windows launcher, Direct ISO Mounting, optional ISO extraction, and optional DirectX 12 rendering enhancements.

> **Legal Notice — No Game Files Included:**  
> This repository and its releases contain **zero** copyrighted *Armored Core: For Answer* assets, disc images, executables (`default.xex`), audio, movies, textures, models, or official promotional artwork. You must supply your own legally obtained Xbox 360 `.iso` / `.xiso` disc image or extracted game folder containing `default.xex`.

---

## Features

- **Native 60 FPS x64 Executable** — Statically recompiled from PowerPC using ReXGlue SDK v0.15.0 (D3D12 default backend; Vulkan backend included).
- **Standalone Windows Launcher (`acfa_launcher.exe`)**:
  - **Direct ISO Mounting** (Redump XGD2/XGD3 `.iso` and trimmed `.xiso`) and extracted folder (`default.xex`) support.
  - **Optional ISO Extraction** powered by bundled `rexglue.exe` (`rexglue vfs dump`).
  - Automatic GPU probe & configuration persistence (`acfa.toml` and `acfa_f6_settings.ini`).
  - Clean procedural tactical HUD backdrop (users may optionally place their own custom `launcher_bg.jpg` next to `acfa_launcher.exe`).
- **Rational Internal Resolution Scaling**:
  - `720p` (1x Native), `1280x800` (Steam Deck 16:10), `900p` (1.25x), `1080p` (1.5x), `1440p` (2x), and `2160p / 4K` (3x).
- **Anti-Aliasing & Supersampling**:
  - Default Pre-HUD **SMAA 1x** (iryoku v2.8) with seam-safe depth predication.
  - **SSAA** (`1.25x`, `1.5x`, `2.0x`, `Auto`) with linear-space Lanczos2, Mitchell bicubic, or Box/Area downsampling filters.
  - Optional Original 2x MSAA / FXAA.
- **Optional D3D12 Visual Enhancements** (live-tunable via in-game **`F6`** ImGui overlay):
  - Half-res **Visibility-Bitmask GTAO** with bilateral blur & multi-bounce composite.
  - **GGX PBR** shading model (direct GGX, Lagarde Fresnel, Karis EnvBRDF, Hammon rough diffuse).
  - **2x Shadow Resolution** with PCF grid sync and opt-in **NVIDIA PCSS**.
  - Opt-in **Contact Shadows**, **RUBICON-AA**, and **Volumetric Fog**.
  - Depth of Field toggle & up to **16x Anisotropic Filtering**.
- **Full Controller Support** via SDL3 and `gamecontrollerdb.txt` (plus XInput).

---

## System Requirements (Release Users)

- **OS:** Windows 10 or Windows 11 (64-bit)
- **GPU:** DirectX 12 capable GPU (recommended) or Vulkan 1.2+ GPU
- **Runtime:** [Microsoft Visual C++ 2015–2022 Redistributable (x64)](https://learn.microsoft.com/en-us/cpp/windows/latest-supported-vc-redist)
- **Game Data:** Your own legally obtained Xbox 360 copy of *Armored Core: For Answer* (`.iso`, `.xiso`, or extracted folder containing `default.xex`)

---

## Quick Start (Pre-built Release)

1. Download `ACFA-Recomp-v0.1.0-win-x64.zip` from the [Releases](https://github.com/fromsoftserve/ACFA-Recomp/releases) page and extract it to a folder.
2. Run **`acfa_launcher.exe`**.
3. Click **Browse ISO** to select your `.iso` / `.xiso` disc image (or **Browse Folder** for an already-extracted folder containing `default.xex`).
   - *Direct ISO Mount works out of the box.* You can optionally click **Extract ISO** to dump files using the bundled `rexglue.exe`.
4. Choose your preferred resolution, anti-aliasing, and graphics options.
5. Click **PLAY**.
6. Press **`F6`** in-game at any time to open the live graphics & debug overlay.

---

## Building from Source

### Prerequisites
- Windows 10/11 x64
- Visual Studio 2022 (or Build Tools) with **Desktop development with C++** and Windows 10/11 SDK
- **LLVM / Clang 22** (on `PATH` or staged in `tools/llvm-22/bin`)
- CMake 3.25+ and Ninja (bundled with Visual Studio 2022)
- Python 3.x

### Setup & Build
1. Clone this repository:
   ```powershell
   git clone https://github.com/fromsoftserve/ACFA-Recomp.git
   cd ACFA-Recomp
   ```
2. Clone ReXGlue SDK at tag `v0.15.0` and apply the cumulative AC:FA patch:
   ```powershell
   git clone https://github.com/rexglue/rexglue-sdk.git thirdparty/rexglue-sdk
   git -C thirdparty/rexglue-sdk checkout v0.15.0
   git -C thirdparty/rexglue-sdk apply "patches/rexglue-sdk-v0.15.0-acfa.patch"
   ```
3. Place your legally obtained extracted game files (including `default.xex`) into `assets/`.
4. Run codegen, configure, and build `acfa.exe` (Release):
   ```powershell
   .\scripts\build.ps1 -Action all -Config Release
   ```
5. Build the launcher and run its unit tests:
   ```powershell
   .\launcher\build.ps1 -Config Release -RunTests
   ```
6. Package a clean distributable zip into `dist/`:
   ```powershell
   .\scripts\package_release.ps1 -Version "0.1.0"
   ```

> **ReXGlue Configuration Docs:** See [launcher/CONFIG_SCHEMA.md](launcher/CONFIG_SCHEMA.md) for the exact `acfa.toml` and `acfa_f6_settings.ini` keys managed by the launcher.

---

## Frequently Asked Questions (FAQ)

### Are you planning on making any gameplay changes?
No gameplay changes will be made at all. If you heard from someone that I am thinking of making those changes or have made those changes, that is a lie. That's why this project is open source, so you can check the code yourself and see that no, I'm not making any gameplay changes at all.

### Is this one of those "native ports" that is actually just an emulator shoved into a container and then essentially specialized for that game?
No. This is purely based on the Recomp framework (ReXGlue), and that's it.

### Is this related to or a fork of the Armored Core Re-Answered Recomp project?
No. This project was started with just the Recomp framework (ReXGlue), fresh, and that's it.

---

## Development & AI-Assisted Workflow

This project was built collaboratively between a human lead and **Google's Gemini Neon model**, combining FromSoftware-specific reverse-engineering experience with AI-assisted C++ and shader implementation:

- **Direction, Domain Knowledge & Debugging (Human):** Project architecture, visual direction, and day-to-day debugging are driven by hands-on experience with FromSoftware's engines—knowing how their files are structured, how their Xbox 360-era rendering pipelines handle passes, lighting, shadows, and post-processing, and recognizing what looks right or wrong in-game. Every feature is guided, tested live, profiled, and verified manually, with specific technical feedback and visual/frame-level diagnostics steering each fix.
- **Implementation & Rapid Iteration (Google's Gemini Neon):** The model handles the bulk of the raw code writing—translating specifications and debugging findings into C++, HLSL shaders, ReXGlue SDK patches, D3D12 render hooks, ImGui debug tooling, and launcher/build scripts—allowing complex rendering features and fixes to be prototyped, tested, and refined much faster than writing everything by hand.

In short, nothing here is blind "one-shot" generation: human engine knowledge sets the target and catches edge cases, while the model accelerates the low-level coding required to get there.

---

## Credits & Licensing

- **ACFA-Recomp** (this repository): **BSD 3-Clause License** — see [LICENSE](LICENSE).
- **ReXGlue SDK v0.15.0** — Tom Clay (BSD 3-Clause)
- **Xenia Project** — Ben Vanik & contributors (BSD 3-Clause)
- **`rexglue.exe` CLI Tool** — GPL-2.0-or-later (due to GNU binutils `ppc-dis.c`); corresponding source links are in [licenses/rexglue/rexglue-NOTICE.txt](licenses/rexglue/rexglue-NOTICE.txt).
- **Third-Party Components** (FFmpeg LGPL-2.1+, libmspack LGPL-2.1+, SDL3 zlib, SMAA MIT, Dear ImGui MIT, etc.): see [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md) and the [licenses/](licenses/) directory.
