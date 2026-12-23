# AC:FA PC Port Launcher — Configuration Schema

The launcher manages two UTF-8 configuration files:
1. **`acfa.toml`** alongside `acfa.exe` (or alongside `acfa_launcher.exe` when `acfa.exe` is not yet built).
2. **`config/acfa_f6_settings.ini`** when running inside the repository tree (detected via `acfa_manifest.toml`), or `acfa_f6_settings.ini` alongside `acfa.exe` in standalone builds.

Both files are updated in-place, preserving all comments and unrelated keys.

---

## 1. `acfa.toml` (ReXGlue Engine Config)

### `[title]`
| Key | Type | Example / Values | Description |
|-----|------|------------------|-------------|
| `game_root` | string | `"D:/Games/ACFA.iso"` | UTF-8 forward-slash path to extracted folder (`default.xex`), `.iso`, or `.xiso`. |

### `[gpu]`
| Key | Type | Values | Description |
|-----|------|--------|-------------|
| `vsync` | bool | `true` \| `false` | Vertical sync toggle. |
| `resolution_scale_x` | int | `1..15` | Internal horizontal scale numerator (exact rational scale with `resolution_scale_x_denom`). |
| `resolution_scale_y` | int | `1..15` | Internal vertical scale numerator (exact rational scale with `resolution_scale_y_denom`). |
| `resolution_scale_x_denom` | int | `1` \| `2` \| `4` | Internal horizontal scale denominator (`1` default). |
| `resolution_scale_y_denom` | int | `1` \| `2` \| `4` | Internal vertical scale denominator (`1` default). |
| `anisotropic_override` | int | `0` \| `3` \| `4` \| `5` | ReXGlue `xenos::AnisoFilter` enum (`Range{-1, 5}`): **`0` = Off**, **`3` = 4x**, **`4` = 8x**, **`5` = 16x**. |

#### Resolution Presets
| Preset | `x_num/x_denom` | `y_num/y_denom` | `[gpu.xenos] present_aspect` | `[ui] resolution` |
|--------|-----------------|-----------------|------------------------------|-------------------|
| `720p (1x Native)` | `1/1` | `1/1` | `""` | `""` |
| `1280x800 (Steam Deck)` | `1/1` | `5/4` | `"16:10"` | `"1280x800"` |
| `900p (1.25x)` | `5/4` | `5/4` | `""` | `""` |
| `1080p (1.5x)` | `3/2` | `3/2` | `""` | `""` |
| `1440p (2x)` | `2/1` | `2/1` | `""` | `""` |
| `2160p / 4K (3x)` | `3/1` | `3/1` | `""` | `""` |

> **Note on `anisotropic_override`:** ReXGlue expects the enum ordinal (`0=Off, 1=1x, 2=2x, 3=4x, 4=8x, 5=16x`), *not* the sample count (`16`). The launcher maps legacy `8` -> `4` (`8x`) and `16` -> `5` (`16x`) on read, and always writes `0/3/4/5`.

### `[gpu.xenos]`
| Key | Type | Values | Description |
|-----|------|--------|-------------|
| `native_2x_msaa` | bool | `true` | Kept `true` so ReXGlue uses native 2× (not 4× emulation) when MSAA is enabled. |
| `disable_2x_msaa` | bool | `false` \| `true` | `false` ONLY for Original (2x MSAA); `true` for FXAA, SMAA, and all SSAA modes (renders host 2× targets at 1× while keeping EDRAM tile layout intact). |
| `swap_post_effect` | string | `"none"` \| `"fxaa"` | `"fxaa"` when FXAA is selected; `"none"` for Original MSAA or SMAA. |
| `present_aspect` | string | `""` \| `"16:10"` | `"16:10"` for the Steam Deck preset; cleared for 16:9 presets. |

### `[ui]`
| Key | Type | Values | Description |
|-----|------|--------|-------------|
| `resolution` | string | `""` \| `"1280x800"` | `"1280x800"` for the Steam Deck preset; cleared for 16:9 presets. |

---

## 2. `config/acfa_f6_settings.ini` (AC:FA F6 Graphics Settings)

Written using `key=value` with no spaces around `=` to match `SaveF6Settings()` in `src/acfa_debug_ui.cpp`. Existing keys are updated in-place regardless of section (avoiding duplicates); missing keys are inserted under their canonical section below.

| Section | Key | Values | Launcher Mapping |
|---------|-----|--------|------------------|
| `[gtao]` | `gtao_enabled` | `0` \| `1` | `0` = Original, `1` = Bitmask GTAO |
| `[shadows]` | `shadow_resolution_scale` | `1` \| `2` | `1` = Original (1920x1920), `2` = 2x (3840x3840) |
| `[shadows]` | `shadow_pcf_sync_grid` | `0` \| `1` | `0` for 1920x1920, `1` for 3840x3840 |
| `[shadows]` | `shadow_filter_mode` | `0` \| `1` \| `2` | `0` = Native 3x3 Bilinear, `1` = HW 5x5 Tent PCF (default), `2` = NVIDIA PCSS |
| `[shadows]` | `shadow_pcss_enabled` | `0` \| `1` | Legacy NVIDIA PCSS toggle synced with `shadow_filter_mode=2` (default `0`) |
| `[volumetric_fog]` | `volfog_enabled` | `0` \| `1` | Volumetric Fog toggle (default `0`) |
| `[motion_blur]` | `disable_dof` | `0` \| `1` | Inverted: `0` = Depth of Field ON, `1` = OFF |
| `[smaa]` | `smaa_enabled` | `0` \| `1` | `1` when SMAA is selected, else `0` |
| `[ssaa]` | `ssaa_filter` | `0..3` | `0` = Bilinear, `1` = Lanczos2 Linear (default), `2` = Mitchell Bicubic Linear, `3` = Box/Area Linear |
| `[ssaa]` | `ssaa_sharpness` | `0.0..1.0` | Subtle anti-ringed unsharp mask applied inside linear core bounds |
| `[ssaa]` | `ssaa_mode` | `0..4` | `0` = Off, `1` = SSAA `1.25x`, `2` = SSAA `1.5x`, `3` = SSAA `2x`, `4` = SSAA `Auto` |
| `[ssaa]` | `ssaa_base_res` | `0..5` | Saved base `ResolutionScale` ordinal used by launcher to reconstruct `(base, ssaa)` |
| `[ssaa]` | `ssaa_calibrated_step` | `0..3` | Saved in-game GPU timestamp calibration (`0` = None, `1` = `1.25x`, `2` = `1.5x`, `3` = `2x`) |
| `[ssaa]` | `ssaa_calibrated_gpu_p95_ms` | float | Measured P95 GPU frame time in ms at calibration time |
| `[rubicon_aa]` | `rubicon_aa_enabled` | `0` \| `1` | `1` when `upscaler_backend=1` (RUBICON-SR), else `0` |
| `[rubicon_sr]` | `rubicon_sr_mode` | `0` \| `1` \| `2` | `0` = Auto, `1` = Native Res (RUBICON-AA), `2` = Upscale to Display |
| `[upscaling]` | `upscaler_backend` | `0..4` | `0` = Off, `1` = RUBICON-SR, `2` = NVIDIA DLSS, `3` = AMD FSR (4 / 3.1), `4` = Intel XeSS |
| `[upscaling]` | `upscaler_mode` | `0..3` | `0` = Performance, `1` = Balanced, `2` = Quality, `3` = Native Res (DLAA / FSR Native AA / XeSS Native AA / RUBICON-AA) |
| `[upscaling]` | `upscaler_base_res` | `0..5` | Saved target `ResolutionScale` ordinal used by launcher to reconstruct `(target, mode)` |
| `[upscaling]` | `upscaler_target_w` | int | Explicit upscaler output width (`0` when Off) |
| `[upscaling]` | `upscaler_target_h` | int | Explicit upscaler output height (`0` when Off) |
| `[upscaling]` | `launcher_aa_mode` | `0..6` | Preserved Launcher `AaMode` restored when toggling Upscaling back to `Off` |
| `[dlss]` | `dlss_preset` | int | DLSS model preset (`0` = Recommended auto K/M/L default, `5` = E CNN Fast, `10` = J, `11` = K, `12` = L, `13` = M, `1` = Driver Default) |
| `[dlss]` | `dlss_auto_exposure` | `0` \| `1` | `1` = NGX auto-exposure enabled for pre-tonemap HDR DLAA (default `1`) |
| `[dlss]` | `dlss_mip_bias_extra` | float | Extra mip LOD bias offset added to automatic DLSS mip bias (`-1.50..1.00`, default `0.0`) |
| `[dlss]` | `dlss_jitter_sign_flip` | `0` \| `1` | Diagnostic jitter sign flip (default `0`) |
| `[dlss]` | `dlss_mv_sign_flip` | `0` \| `1` | Diagnostic motion vector sign flip (default `0`) |
| `[fsr]` | `fsr_auto_exposure` | `0` \| `1` | `1` = FidelityFX auto-exposure enabled for pre-tonemap HDR FSR Native AA (default `1`) |
| `[fsr]` | `fsr_sharpness` | float | Optional FSR built-in RCAS sharpening (`0.0..1.0`, default `0.0`) |
| `[fsr]` | `fsr_mip_bias_extra` | float | Extra mip LOD bias offset added to automatic FSR mip bias (`-1.50..1.00`, default `0.0`) |
| `[xess]` | `xess_auto_exposure` | `0` \| `1` | `1` = XeSS auto-exposure enabled for pre-tonemap HDR XeSS Native AA (default `1`) |
| `[xess]` | `xess_mip_bias_extra` | float | Extra mip LOD bias offset added to automatic XeSS mip bias (`-1.50..1.00`, default `0.0`) |
| `[low_latency]` | `low_latency_mode` | `0..4` | Explicit Low Latency selection (`0` = Off, `1` = NVIDIA Reflex, `2` = NVIDIA Reflex + Boost, `3` = AMD Anti-Lag 2, `4` = Intel XeLL) |
| `[low_latency]` | `low_latency_fps_limit` | `0` \| `30..240` | Shared Low Latency FPS cap (`0` = Unlimited; applied via Reflex Sleep, Anti-Lag 2 `maxFPS`, or XeLL) |
| `[reflex]` | `reflex_mode` | `0` \| `1` \| `2` | Legacy mirror (`1`/`2` when Reflex is selected, else `0`) for backwards compatibility |
| `[reflex]` | `reflex_fps_limit` | `0` \| `30..240` | Legacy mirror synced with `low_latency_fps_limit` for backwards compatibility |
| `[reflex]` | `reflex_markers_enabled` | `0` \| `1` | `1` = Emit PCL Simulation/RenderSubmit/Present latency markers (NVIDIA Reflex, default `1`) |
| `[ggx]` | `ggx_enabled` | `0` \| `1` | `0` = Original (Unnormalized Phong), `1` = GGX Diffuse/Specular |

### Anti-Aliasing & Upscaling Precedence on Load
1. When `upscaler_backend` is `1` (RUBICON-SR), `2` (NVIDIA DLSS), `3` (AMD FSR), or `4` (Intel XeSS), standard AA runtime flags (`disable_2x_msaa=true`, `swap_post_effect="none"`, `ssaa_mode=0`, `smaa_enabled=0`) are disabled in `acfa.toml`/INI while the user's preferred AA mode is preserved in `launcher_aa_mode`.
2. Otherwise (`upscaler_backend=0`): if `ssaa_mode` is `1..4` -> **SSAA** (`kSsaa125x` / `kSsaa150x` / `kSsaa200x` / `kSsaaAuto`), restoring `resolution_scale` from `ssaa_base_res` when present
3. Else if `smaa_enabled=1` -> **SMAA** (`kSmaa`)
4. Else if `[gpu.xenos].swap_post_effect` is `"fxaa"` or `"fxaa_extreme"` -> **FXAA** (`kFxaa`)
5. Else -> **Original MSAA** (`kMsaaOriginal`)
