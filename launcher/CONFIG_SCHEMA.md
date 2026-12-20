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
| `resolution_scale_x` | int | `1` \| `2` \| `3` \| `5` | Internal horizontal scale numerator. |
| `resolution_scale_y` | int | `1` \| `2` \| `3` \| `5` | Internal vertical scale numerator. |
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
| `native_2x_msaa` | bool | `true` | Kept enabled as the base MSAA pass for all launcher AA modes. |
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
| `[shadows]` | `shadow_pcss_enabled` | `0` \| `1` | NVIDIA PCSS toggle (default `0`) |
| `[volumetric_fog]` | `volfog_enabled` | `0` \| `1` | Volumetric Fog toggle (default `0`) |
| `[motion_blur]` | `disable_dof` | `0` \| `1` | Inverted: `0` = Depth of Field ON, `1` = OFF |
| `[smaa]` | `smaa_enabled` | `0` \| `1` | `1` when SMAA is selected, else `0` |
| `[ggx]` | `ggx_enabled` | `0` \| `1` | `0` = Original (Unnormalized Phong), `1` = GGX Diffuse/Specular |

### Anti-Aliasing Precedence on Load
1. If `smaa_enabled=1` in `acfa_f6_settings.ini` → **SMAA** (`kSmaa`)
2. Else if `[gpu.xenos].swap_post_effect` is `"fxaa"` or `"fxaa_extreme"` → **FXAA** (`kFxaa`)
3. Else → **Original MSAA** (`kMsaaOriginal`)
