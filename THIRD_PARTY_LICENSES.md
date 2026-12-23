# Third-Party Licenses & Notices

This project (`ACFA-Recomp`) is licensed under the **BSD 3-Clause License** (see [LICENSE](LICENSE)). The release distribution also includes runtime libraries, tools, shader implementations, and data derived from third-party open-source and redistributable components, each governed by its own license listed below.

> **Legal Disclaimer:** No copyrighted *Armored Core: For Answer* game files, disc images, executables (`default.xex`), audio, movies, textures, models, or official promotional artwork are included in this repository or its releases. Users must supply their own legally obtained Xbox 360 copy of the game. *Armored Core: For Answer* is a trademark and copyrighted work of FromSoftware, Inc. / Bandai Namco Entertainment (or respective regional publishers).

---

## Component Inventory

| Component | Source / Version | License (SPDX) | Usage / Linking | License Text |
|-----------|------------------|----------------|-----------------|--------------|
| **ACFA-Recomp** (hooks, launcher, debug UI, patches) | This repository | `BSD-3-Clause` | Executable / launcher / patch set | [LICENSE](LICENSE) |
| **ReXGlue SDK** (libraries & runtime) | [rexglue/rexglue-sdk](https://github.com/rexglue/rexglue-sdk) `v0.15.0` (+ patch) | `BSD-3-Clause` | Dynamic libraries (`rex*.dll`) | [licenses/rexglue/LICENSE](licenses/rexglue/LICENSE) |
| **Xenia Project** (portions of runtime, GPU, VFS) | [xenia-project/xenia](https://xenia.jp) (via ReXGlue SDK) | `BSD-3-Clause` | Integrated into `rex*.dll` | [licenses/rexglue/LICENSE](licenses/rexglue/LICENSE) |
| **rexglue CLI Tool** (`rexglue.exe`) | ReXGlue SDK `v0.15.0` (+ patch) | `GPL-2.0-or-later` | Standalone CLI tool for optional ISO extraction | [licenses/rexglue/rexglue-COPYING.txt](licenses/rexglue/rexglue-COPYING.txt), [licenses/rexglue/rexglue-NOTICE.txt](licenses/rexglue/rexglue-NOTICE.txt) |
| **GNU binutils** (`ppc-dis.c`) | Bundled in `rexglue.exe` only | `GPL-2.0-or-later` | Linked into `rexglue.exe` only (not `acfa.exe`) | [licenses/disasm/COPYING](licenses/disasm/COPYING) |
| **FFmpeg** (`libavutil`, `libavcodec` — XMA decoding) | Bundled in ReXGlue SDK (no `--enable-gpl`) | `LGPL-2.1-or-later` | Compiled into `rexapu.dll` / `rexkernel.dll` | [licenses/FFmpeg/COPYING.LGPLv2.1](licenses/FFmpeg/COPYING.LGPLv2.1), [licenses/FFmpeg/LICENSE.md](licenses/FFmpeg/LICENSE.md) |
| **libmspack** (`lzxd.c` — LZX decompression) | Bundled in ReXGlue SDK | `LGPL-2.1-or-later` | Used for XEX decompression | [licenses/libmspack/COPYING.LIB](licenses/libmspack/COPYING.LIB) |
| **SDL3** | libsdl-org/SDL (via ReXGlue SDK) | `Zlib` | Dynamic library (`SDL3.dll`) | [licenses/SDL3/LICENSE.txt](licenses/SDL3/LICENSE.txt) |
| **SDL_GameControllerDB** | [mdqinc/SDL_GameControllerDB](https://github.com/mdqinc/SDL_GameControllerDB) | `Zlib` | `gamecontrollerdb.txt` | [licenses/SDL_GameControllerDB/LICENSE](licenses/SDL_GameControllerDB/LICENSE) |
| **SMAA** (Enhanced Subpixel Morphological AA v2.8) | iryoku / Jorge Jimenez et al. (2013) | `MIT` | D3D12 compute shader & LUTs | [licenses/smaa/LICENSE.txt](licenses/smaa/LICENSE.txt) |
| **NVIDIA Streamline SDK** (DLSS Super Resolution / DLAA / Reflex / PCL) | [NVIDIAGameWorks/Streamline](https://github.com/NVIDIAGameWorks/Streamline) `v2.14.16` | `MIT` (SDK) / NVIDIA DLSS SDK Redistributable (`nvngx_dlss.dll`) | Dynamically loaded (`streamline/*.dll`, zero static link) | [licenses/streamline/LICENSE.txt](licenses/streamline/LICENSE.txt), [licenses/nvidia-dlss/LICENSE.txt](licenses/nvidia-dlss/LICENSE.txt) |
| **AMD FidelityFX SDK** (FSR 4 / FSR 3.1 Super Resolution & Native AA) | [GPUOpen-LibrariesAndSDKs/FidelityFX-SDK](https://github.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK) `v2.4.0` | `MIT` | Dynamically loaded (`fidelityfx/*.dll`, zero static link) | [licenses/fidelityfx/LICENSE.txt](licenses/fidelityfx/LICENSE.txt) |
| **AMD Radeon Anti-Lag 2 SDK** (DX12 Low Latency) | [GPUOpen-LibrariesAndSDKs/AntiLag2-SDK](https://github.com/GPUOpen-LibrariesAndSDKs/AntiLag2-SDK) `2.0` | `MIT` | Header-only (`ffx_antilag2_dx12.h`; queries AMD driver `amdxc64.dll` dynamically) | [licenses/antilag2/LICENSE.txt](licenses/antilag2/LICENSE.txt) |
| **Intel XeSS SDK** (XeSS Super Resolution / Native AA & XeLL Low Latency) | [intel/xess](https://github.com/intel/xess) `v3.0.2` | Intel Simplified Software License (Oct 2022) | Dynamically loaded (`xess/libxess.dll`, `xess/libxell.dll`, zero static link) | [licenses/xess/LICENSE.txt](licenses/xess/LICENSE.txt) |
| **Dear ImGui** | ocornut/imgui (via ReXGlue SDK) | `MIT` | F6 in-game overlay | [licenses/imgui/LICENSE.txt](licenses/imgui/LICENSE.txt) |
| **CLI11** | CLIUtils/CLI11 (via ReXGlue SDK) | `BSD-3-Clause` | CLI parsing (`rexglue.exe`) | [licenses/cli11/LICENSE](licenses/cli11/LICENSE) |
| **dxbc / DXC** | ReXGlue SDK / Microsoft DXC headers | See file | Shader translation | [licenses/dxbc/LICENSE](licenses/dxbc/LICENSE), [licenses/dxc/LICENSE.TXT](licenses/dxc/LICENSE.TXT) |
| **excrypt** | ReXGlue SDK | See file | Xbox crypto helpers | [licenses/excrypt/LICENSE](licenses/excrypt/LICENSE) |
| **glslang** | KhronosGroup/glslang | BSD / Apache / MIT | Shader compilation | [licenses/glslang/LICENSE.txt](licenses/glslang/LICENSE.txt) |
| **inja** | pantor/inja | `MIT` | Codegen templates | [licenses/inja/LICENSE](licenses/inja/LICENSE) |
| **nlohmann/json** | nlohmann/json | `MIT` | JSON support | [licenses/nlohmann-json/LICENSE.MIT](licenses/nlohmann-json/LICENSE.MIT) |
| **ProggyFonts** | Tristan Grimmer | `MIT` | ImGui font | [licenses/ProggyFonts/LICENSE](licenses/ProggyFonts/LICENSE) |
| **RenderDoc API header** | baldurk/renderdoc | `MIT` | Optional capture integration | [licenses/renderdoc/LICENSE](licenses/renderdoc/LICENSE) |
| **SIMDe** | simd-everywhere/simde | `MIT` | SIMD portability | [licenses/simde/COPYING](licenses/simde/COPYING) |
| **spdlog** | gabime/spdlog | `MIT` | Logging | [licenses/spdlog/LICENSE](licenses/spdlog/LICENSE) |
| **stb** | nothings/stb | Public Domain / MIT | Image/utility headers | [licenses/stb/LICENSE](licenses/stb/LICENSE) |
| **TLSF** | Matthew Conte | `BSD-3-Clause` | Memory allocator | [licenses/tlsf/LICENSE](licenses/tlsf/LICENSE) |
| **toml++** (`tomlplusplus`) | marzer/tomlplusplus | `MIT` | TOML config parsing | [licenses/tomlplusplus/LICENSE](licenses/tomlplusplus/LICENSE) |
| **Tracy** (disabled in Release; notice retained) | wolfpld/tracy | `BSD-3-Clause` | Profiler (Debug/RelWithDebInfo only) | [licenses/tracy/LICENSE](licenses/tracy/LICENSE) |
| **Vulkan-Headers** | KhronosGroup/Vulkan-Headers | `Apache-2.0 OR MIT` | Vulkan backend headers | [licenses/Vulkan-Headers/LICENSE.md](licenses/Vulkan-Headers/LICENSE.md) |
| **VulkanMemoryAllocator** | GPUOpen-LibrariesAndSDKs/VMA | `MIT` | Vulkan backend allocator | [licenses/VulkanMemoryAllocator/LICENSE.txt](licenses/VulkanMemoryAllocator/LICENSE.txt) |
| **xxHash** | Cyan4973/xxHash | `BSD-2-Clause` | Fast hashing | [licenses/xxHash/LICENSE](licenses/xxHash/LICENSE) |

---

## GPLv2+ & LGPLv2.1+ Compliance Notes

### `rexglue.exe` (GPL-2.0-or-later)
`rexglue.exe` is included as a **separate, standalone command-line tool** solely for the launcher's optional "Extract ISO" feature. Because `rexglue.exe` incorporates GNU binutils' PowerPC disassembler (`thirdparty/disasm/ppc-dis.c`), `rexglue.exe` as a whole is distributed under **GPL-2.0-or-later**. Neither `acfa.exe` nor `acfa_launcher.exe` links this code; both communicate with `rexglue.exe` only as a separate OS process.

- **Corresponding Source Code:**
  - Upstream base: https://github.com/rexglue/rexglue-sdk/tree/v0.15.0
  - Modifications applied in this release: https://github.com/fromsoftserve/ACFA-Recomp/blob/main/patches/rexglue-sdk-v0.15.0-acfa.patch
- Full license texts: [licenses/rexglue/rexglue-COPYING.txt](licenses/rexglue/rexglue-COPYING.txt) and [licenses/disasm/COPYING](licenses/disasm/COPYING).

### FFmpeg & libmspack (LGPL-2.1-or-later)
- **FFmpeg** is built from the ReXGlue SDK vendored tree **without** `--enable-gpl` (only `libavutil` and `libavcodec` components required for Xbox XMA audio decoding).
- **libmspack** (`lzxd.c`) is used for LZX decompression of Xbox 360 executables.
- All ReXGlue runtime components are shipped as separate dynamic libraries (`rex*.dll`), and complete source code for reproducing or rebuilding them is publicly available at the upstream ReXGlue SDK tag and cumulative patch listed above.

---

## Rendering Technique & Research Attributions

The optional D3D12 shader enhancements in `patches/rexglue-sdk-v0.15.0-acfa.patch` are clean-room HLSL implementations inspired by published graphics literature:
- **Visibility-Bitmask GTAO** — Olivier Therrien et al. / Jimenez et al. (Ground-Truth Ambient Occlusion).
- **NVIDIA PCSS** — Randima Fernando (Percentage-Closer Soft Shadows, 2005).
- **Physically Based BRDF** — GGX microfacet distribution (Walter et al., 2007), Fresnel/visibility approximations (Lagarde & de Rousiers, 2014; Karis, 2013 EnvBRDF split-sum), and rough diffuse (Hammon, 2017).
- **SSAA Filtering** — Lanczos2 and Mitchell-Netravali bicubic linear-space downsampling filters.
- **SMAA 1x (v2.8)** — Jorge Jimenez et al. (`MIT`, see [licenses/smaa/LICENSE.txt](licenses/smaa/LICENSE.txt)).
