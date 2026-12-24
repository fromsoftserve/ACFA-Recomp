#include "acfa_debug_ui.h"
#include "acfa_lod_state.h"
#include "acfa_workbench_ipc.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>

#include <imgui.h>
#include <rex/gpu/acfa_foundation_bridge.h>
#include <rex/input_keys.h>
#include <rex/platform/file.h>
#include <rex/ui/ui_system.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace acfa {
namespace {

using rex::gpu::AcfaFoundationBridge;

constexpr std::array<const char*, AcfaFoundationBridge::kDebugViewCount> kDebugViewNames = {
    "0: Final (Off)",
    "1: Linear Depth",
    "2: Normals",
    "3: 3D World Grid",
    "4: Motion Vectors (Dynamic+Camera)",
    "5: Shadow Maps",
    "6: Scene Color",
    "7: Raw Depth",
    "8: Raw Bitmask GTAO",
    "9: Blurred Bitmask GTAO",
    "10: Phase 2 Split Wipe",
    "11: Contact Shadows Mask",
    "12: RUBICON-SR Reactive / Disocc / DynMV",
    "13: RUBICON-SR Split Wipe",
    "14: Volumetric Light Shafts",
    "15: Volumetric Fog Split Wipe",
    "16: SMAA Edges",
    "17: SMAA Blend Weights",
    "18: SMAA Split Wipe",
    "19: GI Indirect Irradiance",
    "20: GI Bent Normal / SkyVis",
    "21: GI Split Wipe",
    "22: G-Buffer True Albedo",
    "23: G-Buffer True Bumped Normal",
    "24: Synth Normal Class (Green=Native, Cyan=Synth)",
    "25: Planar Water Reflection",
    "26: Upscaler Split Wipe (Raw | Upscaler)",
    "27: Temporal Reproj Error (8x Jitter/MV)",
    "28: Upscaler Inputs Quad (Color/Depth/MV/Aux)",
    "29: Subpixel MVs High-Gain (x40 Drift Check)",
};

constexpr std::array<const char*, 4> kSmaaPresetNames = {
    "Low",
    "Medium",
    "High",
    "Ultra",
};

constexpr std::array<const char*, 4> kSsaaFilterNames = {
    "Off (Bilinear)",
    "Lanczos2 (Linear)",
    "Mitchell Bicubic (Linear)",
    "Box / Area (Linear)",
};

constexpr std::array<const char*, 4> kSsaaStepNames = {
    "1.0x (Native / Off)",
    "1.25x",
    "1.5x",
    "2.0x",
};

constexpr std::array<const char*, 3> kDepthZModeNames = {
    "Auto",
    "Force Reversed-Z",
    "Force Standard-Z",
};

AcfaFoundationBridge* GetBridge() {
#ifdef _WIN32
  static AcfaFoundationBridge* cached = nullptr;
  if (cached) {
    return cached;
  }
  HMODULE module = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
  if (!module) {
    module = GetModuleHandleW(L"rexgpu-xenos-d3d12rd.dll");
  }
  if (!module) {
    module = GetModuleHandleW(L"rexgpu-xenos-d3d12d.dll");
  }
  if (!module) {
    return nullptr;
  }
  auto* proc = reinterpret_cast<rex::gpu::AcfaGetFoundationBridgeFn>(
      GetProcAddress(module, "AcfaGetFoundationBridge"));
  if (!proc) {
    return nullptr;
  }
  cached = proc();
  return cached;
#else
  return nullptr;
#endif
}

std::filesystem::path GetF6SettingsPath() {
  std::error_code ec;
  const auto exe_dir = rex::platform::GetExecutableFolder();
  for (auto current = exe_dir; !current.empty();) {
    const bool has_manifest =
        std::filesystem::is_regular_file(current / "acfa_manifest.toml", ec) && !ec;
    ec.clear();
    if (has_manifest) {
      return current / "config" / "acfa_f6_settings.ini";
    }
    const auto parent = current.parent_path();
    if (parent == current) {
      break;
    }
    current = parent;
  }
  return exe_dir / "acfa_f6_settings.ini";
}

std::string Trim(std::string_view sv) {
  const auto is_space = [](unsigned char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
  };
  while (!sv.empty() && is_space(static_cast<unsigned char>(sv.front()))) {
    sv.remove_prefix(1);
  }
  while (!sv.empty() && is_space(static_cast<unsigned char>(sv.back()))) {
    sv.remove_suffix(1);
  }
  return std::string(sv);
}

bool ParseAndStoreFloat(const std::string& val_str, float min_val, float max_val,
                        std::atomic<float>& dst) {
  try {
    const float v = std::stof(val_str);
    if (!std::isfinite(v)) {
      return false;
    }
    dst.store(std::clamp(v, min_val, max_val), std::memory_order_relaxed);
    return true;
  } catch (...) {
    return false;
  }
}

bool ParseAndStoreUint(const std::string& val_str, uint32_t min_val, uint32_t max_val,
                       std::atomic<uint32_t>& dst) {
  try {
    const long long v = std::stoll(val_str);
    if (v < 0) {
      return false;
    }
    const uint32_t clamped = static_cast<uint32_t>(
        std::clamp<long long>(v, static_cast<long long>(min_val), static_cast<long long>(max_val)));
    dst.store(clamped, std::memory_order_relaxed);
    return true;
  } catch (...) {
    return false;
  }
}

std::atomic<int> g_preserved_launcher_aa_mode{-1};
std::atomic<int> g_preserved_shadow_resolution_scale{-1};

bool SaveF6Settings(const AcfaFoundationBridge& bridge, std::filesystem::path* out_path = nullptr) {
  const auto path = GetF6SettingsPath();
  if (out_path) {
    *out_path = path;
  }
  std::error_code ec;
  if (!path.parent_path().empty()) {
    std::filesystem::create_directories(path.parent_path(), ec);
    if (ec) {
      return false;
    }
  }

  std::ofstream out(path, std::ios::out | std::ios::trunc);
  if (!out.is_open()) {
    return false;
  }

  out << std::fixed << std::setprecision(6);
  out << "# Armored Core: For Answer - F6 Graphics Settings\n";
  out << "# Automatically loaded on startup.\n\n";

  out << "[gtao]\n";
  out << "gtao_enabled=" << bridge.gtao_enabled.load(std::memory_order_relaxed) << '\n';
  out << "gtao_strength=" << bridge.gtao_strength.load(std::memory_order_relaxed) << '\n';
  out << "gtao_power=" << bridge.gtao_power.load(std::memory_order_relaxed) << '\n';
  out << "gtao_radius=" << bridge.gtao_radius.load(std::memory_order_relaxed) << '\n';
  out << "gtao_distance_scale=" << bridge.gtao_distance_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "gtao_thickness=" << bridge.gtao_thickness.load(std::memory_order_relaxed) << '\n';
  out << "gtao_multi_bounce=" << bridge.gtao_multi_bounce.load(std::memory_order_relaxed) << '\n';
  out << "gtao_emissive_protect=" << bridge.gtao_emissive_protect.load(std::memory_order_relaxed)
      << '\n';
  out << "gtao_slices=" << bridge.gtao_slices.load(std::memory_order_relaxed) << '\n';
  out << "gtao_steps=" << bridge.gtao_steps.load(std::memory_order_relaxed) << '\n';
  out << "gtao_half_res=" << bridge.gtao_half_res.load(std::memory_order_relaxed) << '\n';

  out << "\n[contact_shadows]\n";
  out << "contact_shadow_enabled=" << bridge.contact_shadow_enabled.load(std::memory_order_relaxed)
      << '\n';
  out << "contact_shadow_strength="
      << bridge.contact_shadow_strength.load(std::memory_order_relaxed) << '\n';
  out << "contact_shadow_length=" << bridge.contact_shadow_length.load(std::memory_order_relaxed)
      << '\n';
  out << "contact_shadow_dist_scale="
      << bridge.contact_shadow_dist_scale.load(std::memory_order_relaxed) << '\n';
  out << "contact_shadow_thickness="
      << bridge.contact_shadow_thickness.load(std::memory_order_relaxed) << '\n';
  out << "contact_shadow_bias=" << bridge.contact_shadow_bias.load(std::memory_order_relaxed)
      << '\n';
  out << "contact_shadow_steps=" << bridge.contact_shadow_steps.load(std::memory_order_relaxed)
      << '\n';
  out << "contact_shadow_flip_sun="
      << bridge.contact_shadow_flip_sun.load(std::memory_order_relaxed) << '\n';

  out << "\n[shadows]\n";
  out << "shadow_override_enabled="
      << bridge.shadow_override_enabled.load(std::memory_order_relaxed) << '\n';
  out << "shadow_filter_mode="
      << bridge.shadow_filter_mode.load(std::memory_order_relaxed) << '\n';
  out << "shadow_c0_split_scale=" << bridge.shadow_c0_split_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_cascade_scale=" << bridge.shadow_cascade_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_force_4cascade=" << bridge.shadow_force_4cascade.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pancaking_enabled="
      << bridge.shadow_pancaking_enabled.load(std::memory_order_relaxed) << '\n';
  out << "shadow_caster_extrusion="
      << bridge.shadow_caster_extrusion.load(std::memory_order_relaxed) << '\n';
  out << "shadow_disable_caster_cull="
      << bridge.shadow_disable_caster_cull.load(std::memory_order_relaxed) << '\n';
  out << "shadow_c0_bias_scale=" << bridge.shadow_c0_bias_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_c0_bias_version=2\n";
  out << "shadow_c1_bias_scale=" << bridge.shadow_c1_bias_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_param_a_scale=" << bridge.shadow_param_a_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_param_b_scale=" << bridge.shadow_param_b_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_gpu_depth_bias_scale="
      << bridge.shadow_gpu_depth_bias_scale.load(std::memory_order_relaxed) << '\n';
  out << "shadow_gpu_slope_bias_scale="
      << bridge.shadow_gpu_slope_bias_scale.load(std::memory_order_relaxed) << '\n';
  out << "shadow_gpu_slope_bias_add="
      << bridge.shadow_gpu_slope_bias_add.load(std::memory_order_relaxed) << '\n';
  out << "shadow_pcf_sync_grid=" << bridge.shadow_pcf_sync_grid.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcf_scale=" << bridge.shadow_pcf_scale.load(std::memory_order_relaxed) << '\n';
  out << "shadow_pcf_jitter=" << bridge.shadow_pcf_jitter.load(std::memory_order_relaxed) << '\n';
  out << "shadow_darkness_scale=" << bridge.shadow_darkness_scale.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcss_enabled=" << bridge.shadow_pcss_enabled.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcss_quality=" << bridge.shadow_pcss_quality.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcss_light_size=" << bridge.shadow_pcss_light_size.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcss_penumbra_scale="
      << bridge.shadow_pcss_penumbra_scale.load(std::memory_order_relaxed) << '\n';
  out << "shadow_pcss_max_radius=" << bridge.shadow_pcss_max_radius.load(std::memory_order_relaxed)
      << '\n';
  out << "shadow_pcss_blocker_bias="
      << bridge.shadow_pcss_blocker_bias.load(std::memory_order_relaxed) << '\n';
  if (const int srs = g_preserved_shadow_resolution_scale.load(std::memory_order_relaxed);
      srs == 1 || srs == 2) {
    out << "shadow_resolution_scale=" << srs << '\n';
  }

  out << "\n[motion_blur]\n";
  out << "disable_motion_blur=" << bridge.disable_motion_blur.load(std::memory_order_relaxed)
      << '\n';
  out << "disable_zoom_blur=" << bridge.disable_zoom_blur.load(std::memory_order_relaxed) << '\n';
  out << "disable_sfx_blur=" << bridge.disable_sfx_blur.load(std::memory_order_relaxed) << '\n';
  out << "disable_dof=" << bridge.disable_dof.load(std::memory_order_relaxed) << '\n';
  out << "disable_film_grain=" << bridge.disable_film_grain.load(std::memory_order_relaxed) << '\n';

  out << "\n[image]\n";
  out << "image_grade_enabled=" << bridge.image_grade_enabled.load(std::memory_order_relaxed)
      << '\n';
  out << "image_exposure=" << bridge.image_exposure.load(std::memory_order_relaxed) << '\n';
  out << "image_brightness=" << bridge.image_brightness.load(std::memory_order_relaxed) << '\n';
  out << "image_gamma=" << bridge.image_gamma.load(std::memory_order_relaxed) << '\n';
  out << "image_contrast=" << bridge.image_contrast.load(std::memory_order_relaxed) << '\n';
  out << "image_shadows=" << bridge.image_shadows.load(std::memory_order_relaxed) << '\n';
  out << "image_highlights=" << bridge.image_highlights.load(std::memory_order_relaxed) << '\n';
  out << "image_saturation=" << bridge.image_saturation.load(std::memory_order_relaxed) << '\n';
  out << "image_vibrance=" << bridge.image_vibrance.load(std::memory_order_relaxed) << '\n';
  out << "image_temperature=" << bridge.image_temperature.load(std::memory_order_relaxed) << '\n';
  out << "image_tint=" << bridge.image_tint.load(std::memory_order_relaxed) << '\n';

  out << "\n[sharpen]\n";
  out << "sharpen_mode=" << bridge.sharpen_mode.load(std::memory_order_relaxed) << '\n';
  out << "sharpen_strength=" << bridge.sharpen_strength.load(std::memory_order_relaxed) << '\n';
  out << "sharpen_noise_floor=" << bridge.sharpen_noise_floor.load(std::memory_order_relaxed)
      << '\n';
  out << "sharpen_edge_protect=" << bridge.sharpen_edge_protect.load(std::memory_order_relaxed)
      << '\n';
  out << "sharpen_halo_limit=" << bridge.sharpen_halo_limit.load(std::memory_order_relaxed) << '\n';

  out << "\n[ssaa]\n";
  out << "ssaa_filter=" << bridge.ssaa_filter.load(std::memory_order_relaxed) << '\n';
  out << "ssaa_sharpness=" << bridge.ssaa_sharpness.load(std::memory_order_relaxed) << '\n';
  out << "ssaa_mode=" << bridge.ssaa_mode.load(std::memory_order_relaxed) << '\n';
  out << "ssaa_base_res=" << bridge.ssaa_base_res.load(std::memory_order_relaxed) << '\n';
  out << "ssaa_calibrated_step=" << bridge.ssaa_calibrated_step.load(std::memory_order_relaxed)
      << '\n';
  out << "ssaa_calibrated_gpu_p95_ms="
      << bridge.ssaa_calibrated_gpu_p95_ms.load(std::memory_order_relaxed) << '\n';

  out << "\n[smaa]\n";
  out << "smaa_enabled=" << bridge.smaa_enabled.load(std::memory_order_relaxed) << '\n';
  out << "smaa_preset=" << bridge.smaa_preset.load(std::memory_order_relaxed) << '\n';
  out << "smaa_threshold=" << bridge.smaa_threshold.load(std::memory_order_relaxed) << '\n';
  out << "smaa_max_search_steps=" << bridge.smaa_max_search_steps.load(std::memory_order_relaxed)
      << '\n';
  out << "smaa_max_search_steps_diag="
      << bridge.smaa_max_search_steps_diag.load(std::memory_order_relaxed) << '\n';
  out << "smaa_corner_rounding=" << bridge.smaa_corner_rounding.load(std::memory_order_relaxed)
      << '\n';
  out << "smaa_local_contrast=" << bridge.smaa_local_contrast.load(std::memory_order_relaxed)
      << '\n';
  out << "smaa_predication_enabled="
      << bridge.smaa_predication_enabled.load(std::memory_order_relaxed) << '\n';
  out << "smaa_pred_threshold=" << bridge.smaa_pred_threshold.load(std::memory_order_relaxed)
      << '\n';
  out << "smaa_pred_scale=" << bridge.smaa_pred_scale.load(std::memory_order_relaxed) << '\n';
  out << "smaa_pred_strength=" << bridge.smaa_pred_strength.load(std::memory_order_relaxed) << '\n';

  out << "\n[rubicon_aa]\n";
  out << "rubicon_aa_enabled=" << bridge.rubicon_aa_enabled.load(std::memory_order_relaxed) << '\n';
  out << "rubicon_aa_jitter_enabled="
      << bridge.rubicon_aa_jitter_enabled.load(std::memory_order_relaxed) << '\n';
  out << "rubicon_aa_stability=" << bridge.rubicon_aa_stability.load(std::memory_order_relaxed)
      << '\n';
  out << "rubicon_aa_sharpness=" << bridge.rubicon_aa_sharpness.load(std::memory_order_relaxed)
      << '\n';
  out << "rubicon_aa_clamp_gamma=" << bridge.rubicon_aa_clamp_gamma.load(std::memory_order_relaxed)
      << '\n';
  out << "rubicon_aa_vfx_reactive="
      << bridge.rubicon_aa_vfx_reactive.load(std::memory_order_relaxed) << '\n';
  out << "\n[rubicon_sr]\n";
  out << "rubicon_sr_mode=" << bridge.rubicon_sr_mode.load(std::memory_order_relaxed) << '\n';
  out << "rubicon_sr_dynamic_mv=" << bridge.rubicon_sr_dynamic_mv.load(std::memory_order_relaxed)
      << '\n';
  out << "rubicon_sr_mip_bias=" << bridge.rubicon_sr_mip_bias.load(std::memory_order_relaxed)
      << '\n';

  out << "\n[upscaling]\n";
  out << "upscaler_backend=" << bridge.upscaler_backend.load(std::memory_order_relaxed) << '\n';
  out << "upscaler_mode=" << bridge.upscaler_mode.load(std::memory_order_relaxed) << '\n';
  out << "upscaler_base_res=" << bridge.upscaler_base_res.load(std::memory_order_relaxed) << '\n';
  out << "upscaler_target_w=" << bridge.upscaler_target_w.load(std::memory_order_relaxed) << '\n';
  out << "upscaler_target_h=" << bridge.upscaler_target_h.load(std::memory_order_relaxed) << '\n';
  if (const int laa = g_preserved_launcher_aa_mode.load(std::memory_order_relaxed);
      laa >= 0 && laa <= 6) {
    out << "launcher_aa_mode=" << laa << '\n';
  }

  out << "\n[dlss]\n";
  out << "dlss_preset=" << bridge.dlss_preset.load(std::memory_order_relaxed) << '\n';
  out << "dlss_auto_exposure=" << bridge.dlss_auto_exposure.load(std::memory_order_relaxed) << '\n';
  out << "dlss_mip_bias_extra=" << bridge.dlss_mip_bias_extra.load(std::memory_order_relaxed)
      << '\n';
  out << "dlss_jitter_sign_flip=" << bridge.dlss_jitter_sign_flip.load(std::memory_order_relaxed)
      << '\n';
  out << "dlss_mv_sign_flip=" << bridge.dlss_mv_sign_flip.load(std::memory_order_relaxed) << '\n';

  out << "\n[fsr]\n";
  out << "fsr_auto_exposure=" << bridge.fsr_auto_exposure.load(std::memory_order_relaxed) << '\n';
  out << "fsr_sharpness=" << bridge.fsr_sharpness.load(std::memory_order_relaxed) << '\n';
  out << "fsr_mip_bias_extra=" << bridge.fsr_mip_bias_extra.load(std::memory_order_relaxed) << '\n';

  out << "\n[xess]\n";
  out << "xess_auto_exposure=" << bridge.xess_auto_exposure.load(std::memory_order_relaxed) << '\n';
  out << "xess_mip_bias_extra=" << bridge.xess_mip_bias_extra.load(std::memory_order_relaxed)
      << '\n';

  const uint32_t ll_mode_save = bridge.low_latency_mode.load(std::memory_order_relaxed);
  out << "\n[low_latency]\n";
  out << "low_latency_mode=" << ll_mode_save << '\n';
  out << "low_latency_fps_limit=" << bridge.low_latency_fps_limit.load(std::memory_order_relaxed)
      << '\n';

  out << "\n[reflex]\n";
  out << "reflex_mode=" << (ll_mode_save <= 2u ? ll_mode_save : 0u) << '\n';
  out << "reflex_fps_limit=" << bridge.low_latency_fps_limit.load(std::memory_order_relaxed)
      << '\n';
  out << "reflex_markers_enabled=" << bridge.reflex_markers_enabled.load(std::memory_order_relaxed)
      << '\n';

  out << "\n[volumetric_fog]\n";
  out << "volfog_enabled=" << bridge.volfog_enabled.load(std::memory_order_relaxed) << '\n';
  out << "volfog_steps=" << bridge.volfog_steps.load(std::memory_order_relaxed) << '\n';
  out << "volfog_density=" << bridge.volfog_density.load(std::memory_order_relaxed) << '\n';
  out << "volfog_sun_intensity=" << bridge.volfog_sun_intensity.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_anisotropy=" << bridge.volfog_anisotropy.load(std::memory_order_relaxed) << '\n';
  out << "volfog_ambient_intensity="
      << bridge.volfog_ambient_intensity.load(std::memory_order_relaxed) << '\n';
  out << "volfog_extinction_scale="
      << bridge.volfog_extinction_scale.load(std::memory_order_relaxed) << '\n';
  out << "volfog_max_distance=" << bridge.volfog_max_distance.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_height_falloff=" << bridge.volfog_height_falloff.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_height_offset=" << bridge.volfog_height_offset.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_noise_strength=" << bridge.volfog_noise_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_sky_strength=" << bridge.volfog_sky_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_temporal_blend=" << bridge.volfog_temporal_blend.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_shadow_bias=" << bridge.volfog_shadow_bias.load(std::memory_order_relaxed) << '\n';
  out << "volfog_ss_strength=" << bridge.volfog_ss_strength.load(std::memory_order_relaxed) << '\n';
  out << "volfog_focus_bias=" << bridge.volfog_focus_bias.load(std::memory_order_relaxed) << '\n';
  out << "volfog_max_brightness=" << bridge.volfog_max_brightness.load(std::memory_order_relaxed)
      << '\n';
  out << "volfog_start_distance=" << bridge.volfog_start_distance.load(std::memory_order_relaxed)
      << '\n';

  out << "\n[gi]\n";
  out << "gi_enabled=" << bridge.gi_enabled.load(std::memory_order_relaxed) << '\n';
  out << "gi_intensity=" << bridge.gi_intensity.load(std::memory_order_relaxed) << '\n';
  out << "gi_near_bounce=" << bridge.gi_near_bounce.load(std::memory_order_relaxed) << '\n';
  out << "gi_world_bounce=" << bridge.gi_world_bounce.load(std::memory_order_relaxed) << '\n';
  out << "gi_sky_rebalance=" << bridge.gi_sky_rebalance.load(std::memory_order_relaxed) << '\n';
  out << "gi_shadow_lift=" << bridge.gi_shadow_lift.load(std::memory_order_relaxed) << '\n';
  out << "gi_saturation=" << bridge.gi_saturation.load(std::memory_order_relaxed) << '\n';
  out << "gi_temporal_blend=" << bridge.gi_temporal_blend.load(std::memory_order_relaxed) << '\n';
  out << "gi_csm_seed_enabled=" << bridge.gi_csm_seed_enabled.load(std::memory_order_relaxed)
      << '\n';
  out << "gi_csm_seed_strength=" << bridge.gi_csm_seed_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "gi_max_brightness=" << bridge.gi_max_brightness.load(std::memory_order_relaxed) << '\n';
  out << "gbuf_enabled=" << bridge.gbuf_enabled.load(std::memory_order_relaxed) << '\n';

  out << "\n[ggx]\n";
  out << "ggx_enabled=" << bridge.ggx_enabled.load(std::memory_order_relaxed) << '\n';
  out << "ggx_strength=" << bridge.ggx_strength.load(std::memory_order_relaxed) << '\n';
  out << "ggx_energy_match=" << bridge.ggx_energy_match.load(std::memory_order_relaxed) << '\n';
  out << "ggx_width=" << bridge.ggx_width.load(std::memory_order_relaxed) << '\n';
  out << "ggx_gain=" << bridge.ggx_gain.load(std::memory_order_relaxed) << '\n';
  out << "ggx_fresnel_strength=" << bridge.ggx_fresnel_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "ggx_max_peak=" << bridge.ggx_max_peak.load(std::memory_order_relaxed) << '\n';
  out << "ggx_water_enabled=" << bridge.ggx_water_enabled.load(std::memory_order_relaxed) << '\n';
  out << "ggx_env_strength=" << bridge.ggx_env_strength.load(std::memory_order_relaxed) << '\n';
  out << "ggx_env_energy_comp=" << bridge.ggx_env_energy_comp.load(std::memory_order_relaxed)
      << '\n';
  out << "ggx_diffuse_strength=" << bridge.ggx_diffuse_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "ggx_diffuse_retro=" << bridge.ggx_diffuse_retro.load(std::memory_order_relaxed) << '\n';
  out << "ggx_diffuse_multi=" << bridge.ggx_diffuse_multi.load(std::memory_order_relaxed) << '\n';

  out << "\n[synthetic_normals]\n";
  out << "synth_normal_enabled=" << bridge.synth_normal_enabled.load(std::memory_order_relaxed)
      << '\n';
  out << "synth_normal_strength=" << bridge.synth_normal_strength.load(std::memory_order_relaxed)
      << '\n';
  out << "synth_normal_macro_balance="
      << bridge.synth_normal_macro_balance.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_chroma_guard="
      << bridge.synth_normal_chroma_guard.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_spec_fusion="
      << bridge.synth_normal_spec_fusion.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_deblock=" << bridge.synth_normal_deblock.load(std::memory_order_relaxed)
      << '\n';
  out << "synth_normal_toksvig_strength="
      << bridge.synth_normal_toksvig_strength.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_grazing_fade="
      << bridge.synth_normal_grazing_fade.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_flip_y=" << bridge.synth_normal_flip_y.load(std::memory_order_relaxed)
      << '\n';
  out << "synth_normal_max_gens_per_frame="
      << bridge.synth_normal_max_gens_per_frame.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_enabled="
      << bridge.synth_normal_neural_enabled.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_overlap="
      << bridge.synth_normal_neural_overlap.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_detail_blend="
      << bridge.synth_normal_neural_detail_blend.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_strength_scale="
      << bridge.synth_normal_neural_strength_scale.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_pacing="
      << bridge.synth_normal_neural_pacing.load(std::memory_order_relaxed) << '\n';
  out << "synth_normal_neural_opengl_y="
      << bridge.synth_normal_neural_opengl_y.load(std::memory_order_relaxed) << '\n';

  out << "\n[debug]\n";
  out << "depth_reversed_mode=" << bridge.depth_reversed_mode.load(std::memory_order_relaxed)
      << '\n';
  out << "auto_camera_planes=" << bridge.auto_camera_planes.load(std::memory_order_relaxed) << '\n';
  out << "depth_near=" << bridge.depth_near.load(std::memory_order_relaxed) << '\n';
  out << "depth_far=" << bridge.depth_far.load(std::memory_order_relaxed) << '\n';
  out << "depth_vis_scale=" << bridge.depth_vis_scale.load(std::memory_order_relaxed) << '\n';
  out << "decode_scene_7e3=" << bridge.decode_scene_7e3.load(std::memory_order_relaxed) << '\n';
  out << "shadow_contrast=" << bridge.shadow_contrast.load(std::memory_order_relaxed) << '\n';
  out << "grid_scale=" << bridge.grid_scale.load(std::memory_order_relaxed) << '\n';
  out << "matrix_transpose=" << bridge.matrix_transpose.load(std::memory_order_relaxed) << '\n';
  out << "split_pos=" << bridge.split_pos.load(std::memory_order_relaxed) << '\n';
  out << "planar_reflection_half_res="
      << bridge.planar_reflection_half_res.load(std::memory_order_relaxed) << '\n';

  {
    const auto& lod_state = GetMeshLodState();
    out << "\n[lod]\n";
    out << "disable_mesh_lod=" << lod_state.disable_mesh_lod.load(std::memory_order_relaxed)
        << '\n';
    out << "disable_shadow_lod=" << lod_state.disable_shadow_lod.load(std::memory_order_relaxed)
        << '\n';
  }
  {
    const auto& ms = GetMapShadowState();
    out << "\n[map_shadows]\n";
    out << "enable_all_map_shadows=" << ms.enable_all_map_shadows.load(std::memory_order_relaxed)
        << '\n';
    out << "enable_object_shadows=" << ms.enable_object_shadows.load(std::memory_order_relaxed)
        << '\n';
    out << "replace_sparse_retail_smd="
        << ms.replace_sparse_retail_smd.load(std::memory_order_relaxed) << '\n';
    out << "promote_shadow_receiver=" << ms.promote_shadow_receiver.load(std::memory_order_relaxed)
        << '\n';
  }

  out.flush();
  return out.good();
}

bool LoadF6Settings(AcfaFoundationBridge& bridge, std::filesystem::path* out_path = nullptr) {
  const auto path = GetF6SettingsPath();
  if (out_path) {
    *out_path = path;
  }
  std::ifstream in(path);
  if (!in.is_open()) {
    return false;
  }

  bool saw_shadow_filter_mode = false;
  bool saw_shadow_pcss_enabled = false;
  bool saw_shadow_c0_bias_version = false;
  bool saw_upscaler_backend = false;
  bool saw_low_latency_mode = false;
  bool saw_low_latency_fps = false;
  std::string line;
  while (std::getline(in, line)) {
    const std::string trimmed = Trim(line);
    if (trimmed.empty() || trimmed[0] == '#' || trimmed[0] == ';' || trimmed[0] == '[') {
      continue;
    }
    const size_t eq = trimmed.find('=');
    if (eq == std::string::npos) {
      continue;
    }
    const std::string key = Trim(std::string_view(trimmed).substr(0, eq));
    const std::string val = Trim(std::string_view(trimmed).substr(eq + 1));
    if (key.empty() || val.empty()) {
      continue;
    }

    // [gtao]
    if (key == "gtao_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.gtao_enabled);
    } else if (key == "gtao_strength") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.gtao_strength);
    } else if (key == "gtao_power") {
      ParseAndStoreFloat(val, 0.5f, 3.0f, bridge.gtao_power);
    } else if (key == "gtao_radius") {
      ParseAndStoreFloat(val, 0.3f, 8.0f, bridge.gtao_radius);
    } else if (key == "gtao_distance_scale") {
      ParseAndStoreFloat(val, 0.0f, 0.10f, bridge.gtao_distance_scale);
    } else if (key == "gtao_thickness") {
      ParseAndStoreFloat(val, 0.1f, 1.0f, bridge.gtao_thickness);
    } else if (key == "gtao_multi_bounce") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.gtao_multi_bounce);
    } else if (key == "gtao_emissive_protect") {
      ParseAndStoreFloat(val, 0.05f, 2.0f, bridge.gtao_emissive_protect);
    } else if (key == "gtao_slices") {
      ParseAndStoreUint(val, 1u, 3u, bridge.gtao_slices);
    } else if (key == "gtao_steps") {
      ParseAndStoreUint(val, 4u, 8u, bridge.gtao_steps);
    } else if (key == "gtao_half_res") {
      ParseAndStoreUint(val, 0u, 1u, bridge.gtao_half_res);
    }
    // [contact_shadows]
    else if (key == "contact_shadow_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.contact_shadow_enabled);
    } else if (key == "contact_shadow_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.contact_shadow_strength);
    } else if (key == "contact_shadow_length") {
      ParseAndStoreFloat(val, 0.5f, 15.0f, bridge.contact_shadow_length);
    } else if (key == "contact_shadow_dist_scale") {
      ParseAndStoreFloat(val, 0.0f, 0.10f, bridge.contact_shadow_dist_scale);
    } else if (key == "contact_shadow_thickness") {
      ParseAndStoreFloat(val, 0.05f, 2.5f, bridge.contact_shadow_thickness);
    } else if (key == "contact_shadow_bias") {
      ParseAndStoreFloat(val, 0.005f, 0.25f, bridge.contact_shadow_bias);
    } else if (key == "contact_shadow_steps") {
      ParseAndStoreUint(val, 8u, 32u, bridge.contact_shadow_steps);
    } else if (key == "contact_shadow_flip_sun") {
      ParseAndStoreUint(val, 0u, 1u, bridge.contact_shadow_flip_sun);
    }
    // [shadows]
    else if (key == "shadow_override_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_override_enabled);
    } else if (key == "shadow_filter_mode") {
      ParseAndStoreUint(val, 0u, 2u, bridge.shadow_filter_mode);
      saw_shadow_filter_mode = true;
    } else if (key == "shadow_c0_split_scale") {
      ParseAndStoreFloat(val, 0.25f, 2.0f, bridge.shadow_c0_split_scale);
    } else if (key == "shadow_cascade_scale") {
      ParseAndStoreFloat(val, 1.0f, 4.0f, bridge.shadow_cascade_scale);
    } else if (key == "shadow_force_4cascade") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_force_4cascade);
    } else if (key == "shadow_pancaking_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_pancaking_enabled);
    } else if (key == "shadow_caster_extrusion") {
      ParseAndStoreFloat(val, 0.0f, 4000.0f, bridge.shadow_caster_extrusion);
    } else if (key == "shadow_disable_caster_cull") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_disable_caster_cull);
    } else if (key == "shadow_c0_bias_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_c0_bias_scale);
    } else if (key == "shadow_c0_bias_version") {
      try {
        const unsigned long ver = std::stoul(val);
        saw_shadow_c0_bias_version = (ver >= 2ul);
      } catch (...) {
      }
    } else if (key == "shadow_c1_bias_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_c1_bias_scale);
    } else if (key == "shadow_param_a_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_param_a_scale);
    } else if (key == "shadow_param_b_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_param_b_scale);
    } else if (key == "shadow_gpu_depth_bias_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_gpu_depth_bias_scale);
    } else if (key == "shadow_gpu_slope_bias_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_gpu_slope_bias_scale);
    } else if (key == "shadow_gpu_slope_bias_add") {
      ParseAndStoreFloat(val, -4.0f, 4.0f, bridge.shadow_gpu_slope_bias_add);
    } else if (key == "shadow_pcf_sync_grid") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_pcf_sync_grid);
    } else if (key == "shadow_pcf_scale") {
      ParseAndStoreFloat(val, 0.50f, 2.50f, bridge.shadow_pcf_scale);
    } else if (key == "shadow_pcf_jitter") {
      ParseAndStoreFloat(val, 0.00f, 1.00f, bridge.shadow_pcf_jitter);
    } else if (key == "shadow_darkness_scale") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.shadow_darkness_scale);
    } else if (key == "shadow_pcss_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_pcss_enabled);
      saw_shadow_pcss_enabled = true;
    } else if (key == "shadow_pcss_quality") {
      ParseAndStoreUint(val, 0u, 1u, bridge.shadow_pcss_quality);
    } else if (key == "shadow_pcss_light_size") {
      ParseAndStoreFloat(val, 0.0005f, 0.0100f, bridge.shadow_pcss_light_size);
    } else if (key == "shadow_pcss_penumbra_scale") {
      ParseAndStoreFloat(val, 0.01f, 1.00f, bridge.shadow_pcss_penumbra_scale);
    } else if (key == "shadow_pcss_max_radius") {
      ParseAndStoreFloat(val, 0.0005f, 0.0150f, bridge.shadow_pcss_max_radius);
    } else if (key == "shadow_pcss_blocker_bias") {
      ParseAndStoreFloat(val, 0.0000f, 0.0050f, bridge.shadow_pcss_blocker_bias);
    } else if (key == "shadow_resolution_scale") {
      try {
        const int v = std::stoi(val);
        if (v == 1 || v == 2) {
          g_preserved_shadow_resolution_scale.store(v, std::memory_order_relaxed);
        }
      } catch (...) {
      }
    }
    // [motion_blur]
    else if (key == "disable_motion_blur") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_motion_blur);
    } else if (key == "disable_zoom_blur") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_zoom_blur);
    } else if (key == "disable_sfx_blur") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_sfx_blur);
    } else if (key == "disable_dof") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_dof);
    } else if (key == "disable_film_grain") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_film_grain);
    }
    // [image]
    else if (key == "image_grade_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.image_grade_enabled);
    } else if (key == "image_exposure") {
      ParseAndStoreFloat(val, 0.25f, 3.00f, bridge.image_exposure);
    } else if (key == "image_brightness") {
      ParseAndStoreFloat(val, 0.50f, 1.50f, bridge.image_brightness);
    } else if (key == "image_gamma") {
      ParseAndStoreFloat(val, 0.50f, 2.00f, bridge.image_gamma);
    } else if (key == "image_contrast") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.image_contrast);
    } else if (key == "image_shadows") {
      ParseAndStoreFloat(val, 0.25f, 2.00f, bridge.image_shadows);
    } else if (key == "image_highlights") {
      ParseAndStoreFloat(val, 0.25f, 2.00f, bridge.image_highlights);
    } else if (key == "image_saturation") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.image_saturation);
    } else if (key == "image_vibrance") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.image_vibrance);
    } else if (key == "image_temperature") {
      ParseAndStoreFloat(val, 0.50f, 1.50f, bridge.image_temperature);
    } else if (key == "image_tint") {
      ParseAndStoreFloat(val, 0.50f, 1.50f, bridge.image_tint);
    }
    // [sharpen]
    else if (key == "sharpen_mode") {
      ParseAndStoreUint(val, 0u, 2u, bridge.sharpen_mode);
    } else if (key == "sharpen_strength") {
      ParseAndStoreFloat(val, 0.00f, 1.00f, bridge.sharpen_strength);
    } else if (key == "sharpen_noise_floor") {
      ParseAndStoreFloat(val, 0.002f, 0.060f, bridge.sharpen_noise_floor);
    } else if (key == "sharpen_edge_protect") {
      ParseAndStoreFloat(val, 0.00f, 1.00f, bridge.sharpen_edge_protect);
    } else if (key == "sharpen_halo_limit") {
      ParseAndStoreFloat(val, 0.000f, 0.150f, bridge.sharpen_halo_limit);
    } else if (key == "sharpen_debug_mask") {
      bridge.sharpen_debug_mask.store(0u, std::memory_order_relaxed);
    } else if (key == "sharpen_split_compare") {
      bridge.sharpen_split_compare.store(0u, std::memory_order_relaxed);
    }
    // [smaa]
    else if (key == "smaa_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.smaa_enabled);
    } else if (key == "smaa_preset") {
      ParseAndStoreUint(val, 0u, 3u, bridge.smaa_preset);
    } else if (key == "smaa_threshold") {
      ParseAndStoreFloat(val, 0.02f, 0.25f, bridge.smaa_threshold);
    } else if (key == "smaa_max_search_steps") {
      ParseAndStoreUint(val, 4u, 32u, bridge.smaa_max_search_steps);
    } else if (key == "smaa_max_search_steps_diag") {
      ParseAndStoreUint(val, 0u, 20u, bridge.smaa_max_search_steps_diag);
    } else if (key == "smaa_corner_rounding") {
      ParseAndStoreUint(val, 0u, 100u, bridge.smaa_corner_rounding);
    } else if (key == "smaa_local_contrast") {
      ParseAndStoreFloat(val, 1.0f, 4.0f, bridge.smaa_local_contrast);
    } else if (key == "smaa_predication_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.smaa_predication_enabled);
    } else if (key == "smaa_pred_threshold") {
      ParseAndStoreFloat(val, 0.002f, 0.05f, bridge.smaa_pred_threshold);
    } else if (key == "smaa_pred_scale") {
      ParseAndStoreFloat(val, 1.0f, 4.0f, bridge.smaa_pred_scale);
    } else if (key == "smaa_pred_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.smaa_pred_strength);
    }
    // [rubicon_aa]
    else if (key == "rubicon_aa_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.rubicon_aa_enabled);
    } else if (key == "rubicon_aa_jitter_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.rubicon_aa_jitter_enabled);
    } else if (key == "rubicon_aa_stability") {
      ParseAndStoreFloat(val, 0.50f, 0.97f, bridge.rubicon_aa_stability);
    } else if (key == "rubicon_aa_sharpness") {
      ParseAndStoreFloat(val, 0.00f, 1.00f, bridge.rubicon_aa_sharpness);
    } else if (key == "rubicon_aa_clamp_gamma") {
      ParseAndStoreFloat(val, 0.75f, 2.50f, bridge.rubicon_aa_clamp_gamma);
    } else if (key == "rubicon_aa_vfx_reactive") {
      ParseAndStoreFloat(val, 0.00f, 2.00f, bridge.rubicon_aa_vfx_reactive);
    }
    // [rubicon_sr]
    else if (key == "rubicon_sr_mode") {
      ParseAndStoreUint(val, 0u, 2u, bridge.rubicon_sr_mode);
    } else if (key == "rubicon_sr_dynamic_mv") {
      ParseAndStoreUint(val, 0u, 1u, bridge.rubicon_sr_dynamic_mv);
    } else if (key == "rubicon_sr_mip_bias") {
      ParseAndStoreFloat(val, -1.00f, 0.50f, bridge.rubicon_sr_mip_bias);
    }
    // [upscaling]
    else if (key == "upscaler_backend") {
      if (ParseAndStoreUint(val, 0u, 4u, bridge.upscaler_backend)) {
        saw_upscaler_backend = true;
      }
    } else if (key == "upscaler_mode") {
      ParseAndStoreUint(val, 0u, 3u, bridge.upscaler_mode);
    } else if (key == "upscaler_base_res") {
      ParseAndStoreUint(val, 0u, 5u, bridge.upscaler_base_res);
    } else if (key == "upscaler_target_w") {
      ParseAndStoreUint(val, 0u, 16384u, bridge.upscaler_target_w);
    } else if (key == "upscaler_target_h") {
      ParseAndStoreUint(val, 0u, 16384u, bridge.upscaler_target_h);
    } else if (key == "launcher_aa_mode") {
      try {
        const int v = std::stoi(val);
        if (v >= 0 && v <= 6) {
          g_preserved_launcher_aa_mode.store(v, std::memory_order_relaxed);
        }
      } catch (...) {
      }
    }
    // [dlss]
    else if (key == "dlss_preset") {
      ParseAndStoreUint(val, 0u, 15u, bridge.dlss_preset);
    } else if (key == "dlss_auto_exposure") {
      ParseAndStoreUint(val, 0u, 1u, bridge.dlss_auto_exposure);
    } else if (key == "dlss_mip_bias_extra") {
      ParseAndStoreFloat(val, -1.50f, 1.00f, bridge.dlss_mip_bias_extra);
    } else if (key == "dlss_jitter_sign_flip") {
      ParseAndStoreUint(val, 0u, 1u, bridge.dlss_jitter_sign_flip);
    } else if (key == "dlss_mv_sign_flip") {
      ParseAndStoreUint(val, 0u, 1u, bridge.dlss_mv_sign_flip);
    }
    // [fsr]
    else if (key == "fsr_auto_exposure") {
      ParseAndStoreUint(val, 0u, 1u, bridge.fsr_auto_exposure);
    } else if (key == "fsr_sharpness") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.fsr_sharpness);
    } else if (key == "fsr_mip_bias_extra") {
      ParseAndStoreFloat(val, -1.50f, 1.00f, bridge.fsr_mip_bias_extra);
    }
    // [xess]
    else if (key == "xess_auto_exposure") {
      ParseAndStoreUint(val, 0u, 1u, bridge.xess_auto_exposure);
    } else if (key == "xess_mip_bias_extra") {
      ParseAndStoreFloat(val, -1.50f, 1.00f, bridge.xess_mip_bias_extra);
    }
    // [low_latency] & legacy [reflex]
    else if (key == "low_latency_mode") {
      if (ParseAndStoreUint(val, 0u, 4u, bridge.low_latency_mode)) {
        saw_low_latency_mode = true;
      }
    } else if (key == "low_latency_fps_limit") {
      if (ParseAndStoreUint(val, 0u, 240u, bridge.low_latency_fps_limit)) {
        saw_low_latency_fps = true;
      }
    } else if (key == "reflex_mode") {
      if (!saw_low_latency_mode) {
        ParseAndStoreUint(val, 0u, 2u, bridge.low_latency_mode);
      }
    } else if (key == "reflex_fps_limit") {
      if (!saw_low_latency_fps) {
        ParseAndStoreUint(val, 0u, 240u, bridge.low_latency_fps_limit);
      }
    } else if (key == "reflex_markers_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.reflex_markers_enabled);
    }
    // [ssaa]
    else if (key == "ssaa_filter") {
      ParseAndStoreUint(val, 0u, 3u, bridge.ssaa_filter);
    } else if (key == "ssaa_sharpness") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ssaa_sharpness);
    } else if (key == "ssaa_mode") {
      ParseAndStoreUint(val, 0u, 4u, bridge.ssaa_mode);
    } else if (key == "ssaa_base_res") {
      ParseAndStoreUint(val, 0u, 5u, bridge.ssaa_base_res);
    } else if (key == "ssaa_calibrated_step") {
      ParseAndStoreUint(val, 0u, 3u, bridge.ssaa_calibrated_step);
    } else if (key == "ssaa_calibrated_gpu_p95_ms") {
      ParseAndStoreFloat(val, 0.0f, 200.0f, bridge.ssaa_calibrated_gpu_p95_ms);
    }
    // [volumetric_fog]
    else if (key == "volfog_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.volfog_enabled);
    } else if (key == "volfog_steps") {
      ParseAndStoreUint(val, 24u, 96u, bridge.volfog_steps);
    } else if (key == "volfog_density") {
      ParseAndStoreFloat(val, 0.00005f, 0.00600f, bridge.volfog_density);
    } else if (key == "volfog_sun_intensity") {
      ParseAndStoreFloat(val, 0.0f, 6.0f, bridge.volfog_sun_intensity);
    } else if (key == "volfog_anisotropy") {
      ParseAndStoreFloat(val, 0.0f, 0.88f, bridge.volfog_anisotropy);
    } else if (key == "volfog_ambient_intensity") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.volfog_ambient_intensity);
    } else if (key == "volfog_extinction_scale") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.volfog_extinction_scale);
    } else if (key == "volfog_max_distance") {
      ParseAndStoreFloat(val, 100.0f, 2500.0f, bridge.volfog_max_distance);
    } else if (key == "volfog_height_falloff") {
      ParseAndStoreFloat(val, 0.0f, 0.0500f, bridge.volfog_height_falloff);
    } else if (key == "volfog_height_offset") {
      ParseAndStoreFloat(val, -200.0f, 400.0f, bridge.volfog_height_offset);
    } else if (key == "volfog_noise_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.volfog_noise_strength);
    } else if (key == "volfog_sky_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.5f, bridge.volfog_sky_strength);
    } else if (key == "volfog_temporal_blend") {
      ParseAndStoreFloat(val, 0.0f, 0.96f, bridge.volfog_temporal_blend);
    } else if (key == "volfog_shadow_bias") {
      ParseAndStoreFloat(val, 0.0f, 0.0020f, bridge.volfog_shadow_bias);
    } else if (key == "volfog_ss_strength") {
      ParseAndStoreFloat(val, 0.0f, 2.5f, bridge.volfog_ss_strength);
    } else if (key == "volfog_focus_bias") {
      ParseAndStoreFloat(val, -1.0f, 1.0f, bridge.volfog_focus_bias);
    } else if (key == "volfog_max_brightness") {
      ParseAndStoreFloat(val, 0.08f, 1.20f, bridge.volfog_max_brightness);
    } else if (key == "volfog_start_distance") {
      ParseAndStoreFloat(val, 1.0f, 150.0f, bridge.volfog_start_distance);
    }
    // [gi]
    else if (key == "gi_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.gi_enabled);
    } else if (key == "gi_intensity") {
      ParseAndStoreFloat(val, 0.0f, 3.0f, bridge.gi_intensity);
    } else if (key == "gi_near_bounce") {
      ParseAndStoreFloat(val, 0.0f, 3.0f, bridge.gi_near_bounce);
    } else if (key == "gi_world_bounce") {
      ParseAndStoreFloat(val, 0.0f, 3.0f, bridge.gi_world_bounce);
    } else if (key == "gi_sky_rebalance") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.gi_sky_rebalance);
    } else if (key == "gi_shadow_lift") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.gi_shadow_lift);
    } else if (key == "gi_saturation") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.gi_saturation);
    } else if (key == "gi_temporal_blend") {
      ParseAndStoreFloat(val, 0.0f, 0.96f, bridge.gi_temporal_blend);
    } else if (key == "gi_csm_seed_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.gi_csm_seed_enabled);
    } else if (key == "gi_csm_seed_strength") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.gi_csm_seed_strength);
    } else if (key == "gi_max_brightness") {
      ParseAndStoreFloat(val, 0.08f, 2.0f, bridge.gi_max_brightness);
    } else if (key == "gbuf_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.gbuf_enabled);
    }
    // [ggx]
    else if (key == "ggx_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.ggx_enabled);
    } else if (key == "ggx_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_strength);
    } else if (key == "ggx_energy_match") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_energy_match);
    } else if (key == "ggx_width") {
      ParseAndStoreFloat(val, 0.25f, 4.0f, bridge.ggx_width);
    } else if (key == "ggx_gain") {
      ParseAndStoreFloat(val, 0.0f, 4.0f, bridge.ggx_gain);
    } else if (key == "ggx_fresnel_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_fresnel_strength);
    } else if (key == "ggx_max_peak") {
      ParseAndStoreFloat(val, 2.0f, 60.0f, bridge.ggx_max_peak);
    } else if (key == "ggx_water_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.ggx_water_enabled);
    } else if (key == "ggx_env_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_env_strength);
    } else if (key == "ggx_env_energy_comp") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_env_energy_comp);
    } else if (key == "ggx_diffuse_strength") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_diffuse_strength);
    } else if (key == "ggx_diffuse_retro") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_diffuse_retro);
    } else if (key == "ggx_diffuse_multi") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.ggx_diffuse_multi);
    }
    // [synthetic_normals]
    else if (key == "synth_normal_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.synth_normal_enabled);
    } else if (key == "synth_normal_strength") {
      ParseAndStoreFloat(val, 0.0f, 4.0f, bridge.synth_normal_strength);
    } else if (key == "synth_normal_macro_balance") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.synth_normal_macro_balance);
    } else if (key == "synth_normal_chroma_guard") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.synth_normal_chroma_guard);
    } else if (key == "synth_normal_spec_fusion") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.synth_normal_spec_fusion);
    } else if (key == "synth_normal_deblock") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.synth_normal_deblock);
    } else if (key == "synth_normal_toksvig_strength") {
      ParseAndStoreFloat(val, 0.0f, 3.0f, bridge.synth_normal_toksvig_strength);
    } else if (key == "synth_normal_grazing_fade") {
      ParseAndStoreFloat(val, 0.0f, 2.0f, bridge.synth_normal_grazing_fade);
    } else if (key == "synth_normal_flip_y") {
      ParseAndStoreUint(val, 0u, 1u, bridge.synth_normal_flip_y);
    } else if (key == "synth_normal_max_gens_per_frame") {
      ParseAndStoreUint(val, 1u, 32u, bridge.synth_normal_max_gens_per_frame);
    } else if (key == "synth_normal_neural_enabled") {
      ParseAndStoreUint(val, 0u, 1u, bridge.synth_normal_neural_enabled);
    } else if (key == "synth_normal_neural_overlap") {
      ParseAndStoreUint(val, 0u, 2u, bridge.synth_normal_neural_overlap);
    } else if (key == "synth_normal_neural_detail_blend") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.synth_normal_neural_detail_blend);
    } else if (key == "synth_normal_neural_strength_scale") {
      ParseAndStoreFloat(val, 0.25f, 3.0f, bridge.synth_normal_neural_strength_scale);
    } else if (key == "synth_normal_neural_pacing") {
      ParseAndStoreUint(val, 0u, 2u, bridge.synth_normal_neural_pacing);
    } else if (key == "synth_normal_neural_opengl_y") {
      ParseAndStoreUint(val, 0u, 1u, bridge.synth_normal_neural_opengl_y);
    }
    // [debug]
    else if (key == "depth_reversed_mode") {
      ParseAndStoreUint(val, 0u, 2u, bridge.depth_reversed_mode);
    } else if (key == "auto_camera_planes") {
      ParseAndStoreUint(val, 0u, 1u, bridge.auto_camera_planes);
    } else if (key == "depth_near") {
      ParseAndStoreFloat(val, 0.01f, 100.0f, bridge.depth_near);
    } else if (key == "depth_far") {
      ParseAndStoreFloat(val, 1.0f, 100000.0f, bridge.depth_far);
    } else if (key == "depth_vis_scale") {
      ParseAndStoreFloat(val, 1.0f, 2000.0f, bridge.depth_vis_scale);
    } else if (key == "decode_scene_7e3") {
      ParseAndStoreUint(val, 0u, 1u, bridge.decode_scene_7e3);
    } else if (key == "shadow_contrast") {
      ParseAndStoreFloat(val, 1.0f, 100.0f, bridge.shadow_contrast);
    } else if (key == "grid_scale") {
      ParseAndStoreFloat(val, 0.5f, 200.0f, bridge.grid_scale);
    } else if (key == "matrix_transpose") {
      ParseAndStoreUint(val, 0u, 1u, bridge.matrix_transpose);
    } else if (key == "split_pos") {
      ParseAndStoreFloat(val, 0.0f, 1.0f, bridge.split_pos);
    } else if (key == "planar_reflection_half_res") {
      ParseAndStoreUint(val, 0u, 1u, bridge.planar_reflection_half_res);
    } else if (key == "disable_mesh_lod") {
      ParseAndStoreUint(val, 0u, 1u, GetMeshLodState().disable_mesh_lod);
    } else if (key == "disable_shadow_lod") {
      ParseAndStoreUint(val, 0u, 1u, GetMeshLodState().disable_shadow_lod);
    } else if (key == "enable_all_map_shadows") {
      ParseAndStoreUint(val, 0u, 1u, GetMapShadowState().enable_all_map_shadows);
    } else if (key == "enable_object_shadows") {
      ParseAndStoreUint(val, 0u, 1u, GetMapShadowState().enable_object_shadows);
    } else if (key == "replace_sparse_retail_smd") {
      ParseAndStoreUint(val, 0u, 1u, GetMapShadowState().replace_sparse_retail_smd);
    } else if (key == "promote_shadow_receiver") {
      ParseAndStoreUint(val, 0u, 1u, GetMapShadowState().promote_shadow_receiver);
    }
  }
  if (!saw_shadow_filter_mode && saw_shadow_pcss_enabled) {
    const uint32_t pcss_on = bridge.shadow_pcss_enabled.load(std::memory_order_relaxed);
    bridge.shadow_filter_mode.store(pcss_on != 0u ? 2u : 1u, std::memory_order_relaxed);
  }
  if (!saw_shadow_c0_bias_version &&
      bridge.shadow_c0_bias_scale.load(std::memory_order_relaxed) <= 0.001f) {
    bridge.shadow_c0_bias_scale.store(1.0f, std::memory_order_relaxed);
  }
  if (!saw_upscaler_backend && bridge.rubicon_aa_enabled.load(std::memory_order_relaxed) != 0u) {
    bridge.upscaler_backend.store(1u, std::memory_order_relaxed);
  }
  if (bridge.gtao_enabled.load(std::memory_order_relaxed) == 0u) {
    bridge.gi_enabled.store(0u, std::memory_order_relaxed);
  }
  return true;
}

void ResetF6SettingsToDefaults(AcfaFoundationBridge& bridge) {
  const AcfaFoundationBridge defaults{};
  // [gtao]
  bridge.gtao_enabled.store(defaults.gtao_enabled.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.gtao_strength.store(defaults.gtao_strength.load(std::memory_order_relaxed),
                             std::memory_order_relaxed);
  bridge.gtao_power.store(defaults.gtao_power.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  bridge.gtao_radius.store(defaults.gtao_radius.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.gtao_distance_scale.store(defaults.gtao_distance_scale.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.gtao_thickness.store(defaults.gtao_thickness.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.gtao_multi_bounce.store(defaults.gtao_multi_bounce.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.gtao_emissive_protect.store(
      defaults.gtao_emissive_protect.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.gtao_slices.store(defaults.gtao_slices.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.gtao_steps.store(defaults.gtao_steps.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  bridge.gtao_half_res.store(defaults.gtao_half_res.load(std::memory_order_relaxed),
                             std::memory_order_relaxed);
  // [contact_shadows]
  bridge.contact_shadow_enabled.store(
      defaults.contact_shadow_enabled.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.contact_shadow_strength.store(
      defaults.contact_shadow_strength.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.contact_shadow_length.store(
      defaults.contact_shadow_length.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.contact_shadow_dist_scale.store(
      defaults.contact_shadow_dist_scale.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.contact_shadow_thickness.store(
      defaults.contact_shadow_thickness.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.contact_shadow_bias.store(defaults.contact_shadow_bias.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.contact_shadow_steps.store(defaults.contact_shadow_steps.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.contact_shadow_flip_sun.store(
      defaults.contact_shadow_flip_sun.load(std::memory_order_relaxed), std::memory_order_relaxed);
  // [shadows]
  bridge.shadow_override_enabled.store(
      defaults.shadow_override_enabled.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_filter_mode.store(
      defaults.shadow_filter_mode.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_c0_split_scale.store(
      defaults.shadow_c0_split_scale.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_cascade_scale.store(defaults.shadow_cascade_scale.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_force_4cascade.store(
      defaults.shadow_force_4cascade.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_pancaking_enabled.store(
      defaults.shadow_pancaking_enabled.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_caster_extrusion.store(
      defaults.shadow_caster_extrusion.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_disable_caster_cull.store(
      defaults.shadow_disable_caster_cull.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.shadow_c0_bias_scale.store(defaults.shadow_c0_bias_scale.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_c1_bias_scale.store(defaults.shadow_c1_bias_scale.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_param_a_scale.store(defaults.shadow_param_a_scale.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_param_b_scale.store(defaults.shadow_param_b_scale.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_gpu_depth_bias_scale.store(
      defaults.shadow_gpu_depth_bias_scale.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.shadow_gpu_slope_bias_scale.store(
      defaults.shadow_gpu_slope_bias_scale.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.shadow_gpu_slope_bias_add.store(
      defaults.shadow_gpu_slope_bias_add.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.shadow_pcf_sync_grid.store(defaults.shadow_pcf_sync_grid.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.shadow_pcf_scale.store(defaults.shadow_pcf_scale.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.shadow_pcf_jitter.store(defaults.shadow_pcf_jitter.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.shadow_darkness_scale.store(
      defaults.shadow_darkness_scale.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_pcss_enabled.store(defaults.shadow_pcss_enabled.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.shadow_pcss_quality.store(defaults.shadow_pcss_quality.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.shadow_pcss_light_size.store(
      defaults.shadow_pcss_light_size.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_pcss_penumbra_scale.store(
      defaults.shadow_pcss_penumbra_scale.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.shadow_pcss_max_radius.store(
      defaults.shadow_pcss_max_radius.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.shadow_pcss_blocker_bias.store(
      defaults.shadow_pcss_blocker_bias.load(std::memory_order_relaxed), std::memory_order_relaxed);
  // [motion_blur]
  bridge.disable_motion_blur.store(defaults.disable_motion_blur.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.disable_zoom_blur.store(defaults.disable_zoom_blur.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.disable_sfx_blur.store(defaults.disable_sfx_blur.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.disable_dof.store(defaults.disable_dof.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.disable_film_grain.store(defaults.disable_film_grain.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  // [image]
  bridge.image_grade_enabled.store(defaults.image_grade_enabled.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.image_exposure.store(defaults.image_exposure.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.image_brightness.store(defaults.image_brightness.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.image_gamma.store(defaults.image_gamma.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.image_contrast.store(defaults.image_contrast.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.image_shadows.store(defaults.image_shadows.load(std::memory_order_relaxed),
                             std::memory_order_relaxed);
  bridge.image_highlights.store(defaults.image_highlights.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.image_saturation.store(defaults.image_saturation.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.image_vibrance.store(defaults.image_vibrance.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.image_temperature.store(defaults.image_temperature.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.image_tint.store(defaults.image_tint.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  // [sharpen]
  bridge.sharpen_mode.store(defaults.sharpen_mode.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.sharpen_strength.store(defaults.sharpen_strength.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.sharpen_noise_floor.store(defaults.sharpen_noise_floor.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.sharpen_edge_protect.store(defaults.sharpen_edge_protect.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.sharpen_halo_limit.store(defaults.sharpen_halo_limit.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.sharpen_debug_mask.store(defaults.sharpen_debug_mask.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.sharpen_split_compare.store(defaults.sharpen_split_compare.load(std::memory_order_relaxed),
                                     std::memory_order_relaxed);
  // [ssaa] (keep launcher ssaa_mode/ssaa_base_res/calibration intact)
  bridge.ssaa_filter.store(defaults.ssaa_filter.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.ssaa_sharpness.store(defaults.ssaa_sharpness.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  // [smaa] (keep disabled if an upscaler is active so SMAA never stacks on top of RUBICON-SR/DLSS)
  const uint32_t cur_upscaler_be = bridge.upscaler_backend.load(std::memory_order_relaxed);
  const uint32_t cur_upscaler_mode = bridge.upscaler_mode.load(std::memory_order_relaxed);
  bridge.smaa_enabled.store(
      cur_upscaler_be != 0u ? 0u : defaults.smaa_enabled.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.smaa_preset.store(defaults.smaa_preset.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.smaa_threshold.store(defaults.smaa_threshold.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.smaa_max_search_steps.store(defaults.smaa_max_search_steps.load(std::memory_order_relaxed),
                                     std::memory_order_relaxed);
  bridge.smaa_max_search_steps_diag.store(
      defaults.smaa_max_search_steps_diag.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.smaa_corner_rounding.store(defaults.smaa_corner_rounding.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.smaa_local_contrast.store(defaults.smaa_local_contrast.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.smaa_predication_enabled.store(
      defaults.smaa_predication_enabled.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.smaa_pred_threshold.store(defaults.smaa_pred_threshold.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.smaa_pred_scale.store(defaults.smaa_pred_scale.load(std::memory_order_relaxed),
                               std::memory_order_relaxed);
  bridge.smaa_pred_strength.store(defaults.smaa_pred_strength.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  // [rubicon_aa] (keep synced with active upscaler_backend)
  bridge.rubicon_aa_enabled.store(cur_upscaler_be == 1u ? 1u : 0u, std::memory_order_relaxed);
  bridge.rubicon_aa_jitter_enabled.store(
      defaults.rubicon_aa_jitter_enabled.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.rubicon_aa_stability.store(defaults.rubicon_aa_stability.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.rubicon_aa_sharpness.store(defaults.rubicon_aa_sharpness.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.rubicon_aa_clamp_gamma.store(
      defaults.rubicon_aa_clamp_gamma.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.rubicon_aa_vfx_reactive.store(
      defaults.rubicon_aa_vfx_reactive.load(std::memory_order_relaxed), std::memory_order_relaxed);
  // [rubicon_sr] (keep synced with active upscaler_backend / upscaler_mode)
  bridge.rubicon_sr_mode.store(
      (cur_upscaler_be == 1u && cur_upscaler_mode == 3u) ? 1u : 0u, std::memory_order_relaxed);
  bridge.rubicon_sr_dynamic_mv.store(defaults.rubicon_sr_dynamic_mv.load(std::memory_order_relaxed),
                                     std::memory_order_relaxed);
  bridge.rubicon_sr_mip_bias.store(defaults.rubicon_sr_mip_bias.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  // [dlss] (keep launcher upscaler_backend/mode/base_res/target intact)
  bridge.dlss_preset.store(defaults.dlss_preset.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.dlss_auto_exposure.store(defaults.dlss_auto_exposure.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.dlss_mip_bias_extra.store(defaults.dlss_mip_bias_extra.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.dlss_jitter_sign_flip.store(defaults.dlss_jitter_sign_flip.load(std::memory_order_relaxed),
                                     std::memory_order_relaxed);
  bridge.dlss_mv_sign_flip.store(defaults.dlss_mv_sign_flip.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  // [fsr]
  bridge.fsr_auto_exposure.store(defaults.fsr_auto_exposure.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.fsr_sharpness.store(defaults.fsr_sharpness.load(std::memory_order_relaxed),
                             std::memory_order_relaxed);
  bridge.fsr_mip_bias_extra.store(defaults.fsr_mip_bias_extra.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  // [xess]
  bridge.xess_auto_exposure.store(defaults.xess_auto_exposure.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.xess_mip_bias_extra.store(defaults.xess_mip_bias_extra.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  // [low_latency] & [reflex]
  bridge.low_latency_fps_limit.store(
      defaults.low_latency_fps_limit.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.reflex_markers_enabled.store(
      defaults.reflex_markers_enabled.load(std::memory_order_relaxed), std::memory_order_relaxed);
  // [volumetric_fog]
  bridge.volfog_enabled.store(defaults.volfog_enabled.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.volfog_steps.store(defaults.volfog_steps.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.volfog_density.store(defaults.volfog_density.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.volfog_sun_intensity.store(defaults.volfog_sun_intensity.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.volfog_anisotropy.store(defaults.volfog_anisotropy.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.volfog_ambient_intensity.store(
      defaults.volfog_ambient_intensity.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_extinction_scale.store(
      defaults.volfog_extinction_scale.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_max_distance.store(defaults.volfog_max_distance.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.volfog_height_falloff.store(
      defaults.volfog_height_falloff.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_height_offset.store(defaults.volfog_height_offset.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.volfog_noise_strength.store(
      defaults.volfog_noise_strength.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_sky_strength.store(defaults.volfog_sky_strength.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.volfog_temporal_blend.store(
      defaults.volfog_temporal_blend.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_shadow_bias.store(defaults.volfog_shadow_bias.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.volfog_ss_strength.store(defaults.volfog_ss_strength.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.volfog_focus_bias.store(defaults.volfog_focus_bias.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.volfog_max_brightness.store(
      defaults.volfog_max_brightness.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.volfog_start_distance.store(
      defaults.volfog_start_distance.load(std::memory_order_relaxed), std::memory_order_relaxed);
  // [gi]
  bridge.gi_enabled.store(defaults.gi_enabled.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  bridge.gi_intensity.store(defaults.gi_intensity.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.gi_near_bounce.store(defaults.gi_near_bounce.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.gi_world_bounce.store(defaults.gi_world_bounce.load(std::memory_order_relaxed),
                               std::memory_order_relaxed);
  bridge.gi_sky_rebalance.store(defaults.gi_sky_rebalance.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.gi_shadow_lift.store(defaults.gi_shadow_lift.load(std::memory_order_relaxed),
                              std::memory_order_relaxed);
  bridge.gi_saturation.store(defaults.gi_saturation.load(std::memory_order_relaxed),
                             std::memory_order_relaxed);
  bridge.gi_temporal_blend.store(defaults.gi_temporal_blend.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.gi_csm_seed_enabled.store(defaults.gi_csm_seed_enabled.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.gi_csm_seed_strength.store(defaults.gi_csm_seed_strength.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.gi_max_brightness.store(defaults.gi_max_brightness.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.gbuf_enabled.store(defaults.gbuf_enabled.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  // [ggx]
  bridge.ggx_enabled.store(defaults.ggx_enabled.load(std::memory_order_relaxed),
                           std::memory_order_relaxed);
  bridge.ggx_strength.store(defaults.ggx_strength.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.ggx_energy_match.store(defaults.ggx_energy_match.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.ggx_width.store(defaults.ggx_width.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
  bridge.ggx_gain.store(defaults.ggx_gain.load(std::memory_order_relaxed),
                        std::memory_order_relaxed);
  bridge.ggx_fresnel_strength.store(defaults.ggx_fresnel_strength.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.ggx_max_peak.store(defaults.ggx_max_peak.load(std::memory_order_relaxed),
                            std::memory_order_relaxed);
  bridge.ggx_water_enabled.store(defaults.ggx_water_enabled.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.ggx_env_strength.store(defaults.ggx_env_strength.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.ggx_env_energy_comp.store(defaults.ggx_env_energy_comp.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.ggx_diffuse_strength.store(defaults.ggx_diffuse_strength.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.ggx_diffuse_retro.store(defaults.ggx_diffuse_retro.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  bridge.ggx_diffuse_multi.store(defaults.ggx_diffuse_multi.load(std::memory_order_relaxed),
                                 std::memory_order_relaxed);
  // [synthetic_normals]
  bridge.synth_normal_enabled.store(defaults.synth_normal_enabled.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.synth_normal_strength.store(defaults.synth_normal_strength.load(std::memory_order_relaxed),
                                     std::memory_order_relaxed);
  bridge.synth_normal_macro_balance.store(
      defaults.synth_normal_macro_balance.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_chroma_guard.store(
      defaults.synth_normal_chroma_guard.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_spec_fusion.store(
      defaults.synth_normal_spec_fusion.load(std::memory_order_relaxed), std::memory_order_relaxed);
  bridge.synth_normal_deblock.store(defaults.synth_normal_deblock.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
  bridge.synth_normal_toksvig_strength.store(
      defaults.synth_normal_toksvig_strength.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_grazing_fade.store(
      defaults.synth_normal_grazing_fade.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_flip_y.store(defaults.synth_normal_flip_y.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.synth_normal_max_gens_per_frame.store(
      defaults.synth_normal_max_gens_per_frame.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_enabled.store(
      defaults.synth_normal_neural_enabled.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_overlap.store(
      defaults.synth_normal_neural_overlap.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_detail_blend.store(
      defaults.synth_normal_neural_detail_blend.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_strength_scale.store(
      defaults.synth_normal_neural_strength_scale.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_pacing.store(
      defaults.synth_normal_neural_pacing.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  bridge.synth_normal_neural_opengl_y.store(
      defaults.synth_normal_neural_opengl_y.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  // [debug]
  bridge.depth_reversed_mode.store(defaults.depth_reversed_mode.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
  bridge.auto_camera_planes.store(defaults.auto_camera_planes.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
  bridge.depth_near.store(defaults.depth_near.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  bridge.depth_far.store(defaults.depth_far.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
  bridge.depth_vis_scale.store(defaults.depth_vis_scale.load(std::memory_order_relaxed),
                               std::memory_order_relaxed);
  bridge.decode_scene_7e3.store(defaults.decode_scene_7e3.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.shadow_contrast.store(defaults.shadow_contrast.load(std::memory_order_relaxed),
                               std::memory_order_relaxed);
  bridge.grid_scale.store(defaults.grid_scale.load(std::memory_order_relaxed),
                          std::memory_order_relaxed);
  bridge.matrix_transpose.store(defaults.matrix_transpose.load(std::memory_order_relaxed),
                                std::memory_order_relaxed);
  bridge.split_pos.store(defaults.split_pos.load(std::memory_order_relaxed),
                         std::memory_order_relaxed);
  bridge.planar_reflection_half_res.store(
      defaults.planar_reflection_half_res.load(std::memory_order_relaxed),
      std::memory_order_relaxed);
  {
    const MeshLodState lod_defaults{};
    auto& lod_state = GetMeshLodState();
    lod_state.disable_mesh_lod.store(
        lod_defaults.disable_mesh_lod.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
    lod_state.disable_shadow_lod.store(
        lod_defaults.disable_shadow_lod.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
  }
  {
    const MapShadowState ms_defaults{};
    auto& ms = GetMapShadowState();
    ms.enable_all_map_shadows.store(
        ms_defaults.enable_all_map_shadows.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
    ms.enable_object_shadows.store(
        ms_defaults.enable_object_shadows.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
    ms.replace_sparse_retail_smd.store(
        ms_defaults.replace_sparse_retail_smd.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
    ms.promote_shadow_receiver.store(
        ms_defaults.promote_shadow_receiver.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
  }
}

void EnsureF6SettingsLoaded(AcfaFoundationBridge* bridge) {
  static bool loaded = false;
  if (!loaded && bridge) {
    loaded = true;
    LoadF6Settings(*bridge);
  }
}

const AcfaFoundationBridge& GetDefaults() {
  static const AcfaFoundationBridge kDefaults{};
  return kDefaults;
}

bool SliderFloatWithRevert(const char* label, std::atomic<float>& field, float default_val,
                           float v_min, float v_max, const char* format = "%.2f",
                           ImGuiSliderFlags flags = 0, const char* tooltip = nullptr) {
  float val = field.load(std::memory_order_relaxed);
  const float slider_w = std::clamp(ImGui::GetContentRegionAvail().x * 0.44f, 110.0f, 240.0f);
  ImGui::PushID(label);
  ImGui::PushItemWidth(slider_w);
  const bool changed = ImGui::SliderFloat(label, &val, v_min, v_max, format, flags);
  ImGui::PopItemWidth();
  if (tooltip) {
    ImGui::SetItemTooltip("%s", tooltip);
  }
  if (changed) {
    field.store(val, std::memory_order_relaxed);
  }
  const float eps = std::max(1e-6f, std::fabs(default_val) * 1e-5f);
  if (std::fabs(val - default_val) > eps) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Revert")) {
      field.store(default_val, std::memory_order_relaxed);
    }
    char def_buf[64];
    std::snprintf(def_buf, sizeof(def_buf), format, default_val);
    ImGui::SetItemTooltip("Revert to default (%s)", def_buf);
  }
  ImGui::PopID();
  return changed;
}

bool SliderIntWithRevert(const char* label, std::atomic<uint32_t>& field, uint32_t default_val,
                         int v_min, int v_max, const char* format = "%d",
                         const char* tooltip = nullptr) {
  int val = std::clamp(static_cast<int>(field.load(std::memory_order_relaxed)), v_min, v_max);
  const float slider_w = std::clamp(ImGui::GetContentRegionAvail().x * 0.44f, 110.0f, 240.0f);
  ImGui::PushID(label);
  ImGui::PushItemWidth(slider_w);
  const bool changed = ImGui::SliderInt(label, &val, v_min, v_max, format);
  ImGui::PopItemWidth();
  if (tooltip) {
    ImGui::SetItemTooltip("%s", tooltip);
  }
  if (changed) {
    field.store(static_cast<uint32_t>(val), std::memory_order_relaxed);
  }
  if (val != static_cast<int>(default_val)) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Revert")) {
      field.store(default_val, std::memory_order_relaxed);
    }
    char def_buf[64];
    std::snprintf(def_buf, sizeof(def_buf), format, static_cast<int>(default_val));
    ImGui::SetItemTooltip("Revert to default (%s)", def_buf);
  }
  ImGui::PopID();
  return changed;
}

bool DragFloatWithRevert(const char* label, std::atomic<float>& field, float default_val,
                         float v_speed, float v_min, float v_max, const char* format = "%.2f",
                         const char* tooltip = nullptr) {
  float val = field.load(std::memory_order_relaxed);
  const float item_w = std::clamp(ImGui::GetContentRegionAvail().x * 0.44f, 110.0f, 240.0f);
  ImGui::PushID(label);
  ImGui::PushItemWidth(item_w);
  const bool changed = ImGui::DragFloat(label, &val, v_speed, v_min, v_max, format);
  ImGui::PopItemWidth();
  if (tooltip) {
    ImGui::SetItemTooltip("%s", tooltip);
  }
  if (changed) {
    field.store(val, std::memory_order_relaxed);
  }
  const float eps = std::max(1e-6f, std::fabs(default_val) * 1e-5f);
  if (std::fabs(val - default_val) > eps) {
    ImGui::SameLine();
    if (ImGui::SmallButton("Revert")) {
      field.store(default_val, std::memory_order_relaxed);
    }
    char def_buf[64];
    std::snprintf(def_buf, sizeof(def_buf), format, default_val);
    ImGui::SetItemTooltip("Revert to default (%s)", def_buf);
  }
  ImGui::PopID();
  return changed;
}

class AcfaDebugPanelOverlay final : public rex::ui::DialogBase {
 public:
  explicit AcfaDebugPanelOverlay(rex::ui::IUISystem& ui) : ui_(ui) {}

  bool WantsExclusiveInput() const override { return false; }

  bool Draw(ImGuiIO& /*io*/) override {
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(520.0f, 580.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("AC:FA Graphics Settings (F6)", &open)) {
      ImGui::End();
      return open;
    }

    AcfaFoundationBridge* bridge = GetBridge();
    EnsureF6SettingsLoaded(bridge);
    if (!bridge) {
      ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "D3D12 Foundation: Not loaded");
      ImGui::TextDisabled("Waiting for rexgpu-xenos-d3d12.dll...");
      ImGui::End();
      return open;
    }

    const AcfaFoundationBridge& defs = GetDefaults();

    const bool active = bridge->foundation_active.load(std::memory_order_relaxed) != 0;
    if (active) {
      ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.4f, 1.0f), "D3D12 Foundation: Active");
    } else {
      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Waiting for first frame...");
    }

    if (ImGui::Button("Save Settings")) {
      std::filesystem::path saved_path;
      if (SaveF6Settings(*bridge, &saved_path)) {
        status_ok_ = true;
        status_msg_ = "Saved settings to " + saved_path.filename().generic_string();
      } else {
        status_ok_ = false;
        status_msg_ = "Failed to save settings";
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload")) {
      if (LoadF6Settings(*bridge)) {
        status_ok_ = true;
        status_msg_ = "Reloaded settings";
      } else {
        status_ok_ = false;
        status_msg_ = "No saved file yet";
      }
    }
    ImGui::SameLine();
    if (ImGui::Button("Reset Defaults")) {
      ResetF6SettingsToDefaults(*bridge);
      status_ok_ = true;
      status_msg_ = "Reset to defaults (unsaved)";
    }
    ImGui::SameLine();
    if (ImGui::Button("Pin Artifact (F10)")) {
      ui_.ShowOverlay("acfa_debug", false);
      ui_.ShowOverlay("acfa_pin_artifact", true);
    }
    if (IsWorkbenchIpcRunning()) {
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(0.35f, 0.92f, 0.55f, 1.0f), "[IPC: acfa]");
    }
    if (!status_msg_.empty()) {
      const ImVec4 color =
          status_ok_ ? ImVec4(0.4f, 1.0f, 0.5f, 1.0f) : ImVec4(1.0f, 0.55f, 0.3f, 1.0f);
      ImGui::TextColored(color, "%s", status_msg_.c_str());
    }

    int debug_view = static_cast<int>(bridge->debug_view.load(std::memory_order_relaxed));
    if (debug_view < 0 || debug_view >= static_cast<int>(AcfaFoundationBridge::kDebugViewCount)) {
      debug_view = 0;
    }
    if (debug_view != 0) {
      ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.25f, 1.0f), "Active Debug View: %s",
                         kDebugViewNames[static_cast<size_t>(debug_view)]);
      ImGui::SameLine();
      if (ImGui::SmallButton("Reset View")) {
        bridge->debug_view.store(0u, std::memory_order_relaxed);
        debug_view = 0;
      }
    }

    static constexpr std::array<const char*, 6> kVolFogDiagNames = {
        "0: Final Light Shafts",
        "1: CSM Cascade Coverage (G/C/B/Y, Red=Miss)",
        "2: Raw 3D CSM Visibility (pre-blocker)",
        "3: 3D Depth Blocker (Green=Lit, Red=Blocked)",
        "4: Screen-Space Shafts Only (Red=CSM Gated)",
        "5: World Pos Grid (invVP check)",
    };

    ImGui::Separator();

    if (ImGui::BeginTabBar("##AcfaF6Tabs")) {
      // ==================== IMAGE ====================
      if (ImGui::BeginTabItem("Image")) {
        ImGui::PushID("image_grade");
        bool img_enabled = bridge->image_grade_enabled.load(std::memory_order_relaxed) != 0;
        if (ImGui::Checkbox("Enable Image Adjustments", &img_enabled)) {
          bridge->image_grade_enabled.store(img_enabled ? 1u : 0u, std::memory_order_relaxed);
        }
        ImGui::SameLine();
        if (ImGui::Button("Reset Image to 1.0")) {
          bridge->image_exposure.store(defs.image_exposure.load(std::memory_order_relaxed),
                                       std::memory_order_relaxed);
          bridge->image_brightness.store(defs.image_brightness.load(std::memory_order_relaxed),
                                         std::memory_order_relaxed);
          bridge->image_gamma.store(defs.image_gamma.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
          bridge->image_contrast.store(defs.image_contrast.load(std::memory_order_relaxed),
                                       std::memory_order_relaxed);
          bridge->image_shadows.store(defs.image_shadows.load(std::memory_order_relaxed),
                                      std::memory_order_relaxed);
          bridge->image_highlights.store(defs.image_highlights.load(std::memory_order_relaxed),
                                         std::memory_order_relaxed);
          bridge->image_saturation.store(defs.image_saturation.load(std::memory_order_relaxed),
                                         std::memory_order_relaxed);
          bridge->image_vibrance.store(defs.image_vibrance.load(std::memory_order_relaxed),
                                       std::memory_order_relaxed);
          bridge->image_temperature.store(defs.image_temperature.load(std::memory_order_relaxed),
                                          std::memory_order_relaxed);
          bridge->image_tint.store(defs.image_tint.load(std::memory_order_relaxed),
                                   std::memory_order_relaxed);
        }
        ImGui::TextDisabled("1.00 = Default | < 1.00 lowers | > 1.00 raises");
        ImGui::Separator();

        ImGui::TextUnformatted("Tone & Exposure");
        SliderFloatWithRevert("Exposure", bridge->image_exposure,
                              defs.image_exposure.load(std::memory_order_relaxed), 0.25f, 3.00f);
        SliderFloatWithRevert("Brightness", bridge->image_brightness,
                              defs.image_brightness.load(std::memory_order_relaxed), 0.50f, 1.50f);
        SliderFloatWithRevert("Gamma", bridge->image_gamma,
                              defs.image_gamma.load(std::memory_order_relaxed), 0.50f, 2.00f);
        SliderFloatWithRevert("Contrast", bridge->image_contrast,
                              defs.image_contrast.load(std::memory_order_relaxed), 0.00f, 2.00f);
        SliderFloatWithRevert("Shadows", bridge->image_shadows,
                              defs.image_shadows.load(std::memory_order_relaxed), 0.25f, 2.00f);
        SliderFloatWithRevert("Highlights", bridge->image_highlights,
                              defs.image_highlights.load(std::memory_order_relaxed), 0.25f, 2.00f);

        ImGui::Separator();
        ImGui::TextUnformatted("Color & White Balance");
        SliderFloatWithRevert("Saturation", bridge->image_saturation,
                              defs.image_saturation.load(std::memory_order_relaxed), 0.00f, 2.00f);
        SliderFloatWithRevert("Vibrance", bridge->image_vibrance,
                              defs.image_vibrance.load(std::memory_order_relaxed), 0.00f, 2.00f);
        SliderFloatWithRevert("Temperature", bridge->image_temperature,
                              defs.image_temperature.load(std::memory_order_relaxed), 0.50f, 1.50f,
                              "%.2f", 0, "< 1.00 Cooler | > 1.00 Warmer");
        SliderFloatWithRevert("Tint", bridge->image_tint,
                              defs.image_tint.load(std::memory_order_relaxed), 0.50f, 1.50f,
                              "%.2f", 0, "< 1.00 Green | > 1.00 Magenta");

        ImGui::Separator();
        const bool img_applied =
            bridge->image_grade_applied_this_frame.load(std::memory_order_relaxed) != 0;
        if (img_applied) {
          ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f), "Image Grade: Active");
        } else {
          ImGui::TextDisabled("Image Grade: Bypassed (Default 1.0 / Disabled)");
        }
        ImGui::PopID();

        ImGui::Spacing();
        if (ImGui::CollapsingHeader("Detail-Adaptive Sharpening (AC6 Port)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("sharpen");
          static const char* const kSharpenModes[] = {
              "Off",
              "AMD FidelityFX CAS",
              "Intelligent Detail-Adaptive",
          };
          int sh_mode = static_cast<int>(bridge->sharpen_mode.load(std::memory_order_relaxed));
          sh_mode = std::clamp(sh_mode, 0, 2);
          if (ImGui::Combo("Mode", &sh_mode, kSharpenModes, 3)) {
            bridge->sharpen_mode.store(static_cast<uint32_t>(sh_mode), std::memory_order_relaxed);
          }
          SliderFloatWithRevert("Strength", bridge->sharpen_strength,
                                defs.sharpen_strength.load(std::memory_order_relaxed), 0.00f,
                                1.00f);
          if (sh_mode == 2) {
            SliderFloatWithRevert("Noise Floor", bridge->sharpen_noise_floor,
                                  defs.sharpen_noise_floor.load(std::memory_order_relaxed), 0.002f,
                                  0.060f, "%.3f", 0,
                                  "Suppresses sharpening on flat sky, fog gradients, and noise");
            SliderFloatWithRevert("Edge Protect", bridge->sharpen_edge_protect,
                                  defs.sharpen_edge_protect.load(std::memory_order_relaxed), 0.00f,
                                  1.00f, "%.2f", 0,
                                  "Prevents ringing halos on already-crisp high-contrast edges");
            SliderFloatWithRevert("Halo Limit", bridge->sharpen_halo_limit,
                                  defs.sharpen_halo_limit.load(std::memory_order_relaxed), 0.000f,
                                  0.150f, "%.3f", 0, "Maximum overshoot padding at hard edges");
          }
          bool sh_debug = bridge->sharpen_debug_mask.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Debug Gate Mask", &sh_debug)) {
            bridge->sharpen_debug_mask.store(sh_debug ? 1u : 0u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          bool sh_split = bridge->sharpen_split_compare.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Split A/B Compare (L=Off | R=On)", &sh_split)) {
            bridge->sharpen_split_compare.store(sh_split ? 1u : 0u, std::memory_order_relaxed);
          }
          const bool sh_applied =
              bridge->sharpen_applied_this_frame.load(std::memory_order_relaxed) != 0;
          const uint32_t sh_active =
              bridge->sharpen_active_mode.load(std::memory_order_relaxed);
          if (sh_applied && sh_active == 2u) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                               "Sharpen: Active (Intelligent)");
          } else if (sh_applied && sh_active == 1u) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f), "Sharpen: Active (AMD CAS)");
          } else {
            ImGui::TextDisabled("Sharpen: Off");
          }
          ImGui::PopID();
        }
        ImGui::EndTabItem();
      }

      // ==================== AA & UPSCALING ====================
      if (ImGui::BeginTabItem("AA & Upscaling")) {
        if (ImGui::CollapsingHeader("Upscaling (DLSS / FSR / XeSS / RUBICON-SR)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("dlss_upscaler");
          uint32_t raw_backend = bridge->upscaler_backend.load(std::memory_order_relaxed);
          if (raw_backend == 0u &&
              bridge->rubicon_aa_enabled.load(std::memory_order_relaxed) != 0u) {
            raw_backend = 1u;
          }
          int backend_idx = std::clamp(static_cast<int>(raw_backend), 0, 4);
          static constexpr const char* kUpscalerBackends[] = {
              "Off (Use Standard AA)",
              "RUBICON-SR (Temporal)",
              "NVIDIA DLSS (SR / DLAA)",
              "AMD FSR (4 / 3.1)",
              "Intel XeSS (XMX / DP4a)",
          };
          if (ImGui::Combo("Upscaling", &backend_idx, kUpscalerBackends, 5)) {
            bridge->upscaler_backend.store(static_cast<uint32_t>(backend_idx),
                                           std::memory_order_relaxed);
            bridge->rubicon_aa_enabled.store(backend_idx == 1 ? 1u : 0u, std::memory_order_relaxed);
            if (backend_idx == 1) {
              const uint32_t cur_m = bridge->upscaler_mode.load(std::memory_order_relaxed);
              bridge->rubicon_sr_mode.store(cur_m == 3u ? 1u : 0u, std::memory_order_relaxed);
            }
            if (backend_idx != 0) {
              bridge->smaa_enabled.store(0u, std::memory_order_relaxed);
            }
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Select temporal upscaler/AA backend (live-switchable in-game).\n"
                "Switching to Off restores native internal resolution; use Launcher to permanently\n"
                "change acfa.toml startup resolution or re-enable standard AA.");
          }

          int up_mode = std::clamp(
              static_cast<int>(bridge->upscaler_mode.load(std::memory_order_relaxed)), 0, 3);
          const char* native_label = "Native Res (DLAA)";
          if (backend_idx == 1) {
            native_label = "Native Res (RUBICON-AA)";
          } else if (backend_idx == 3) {
            native_label = "Native Res (FSR Native AA)";
          } else if (backend_idx == 4) {
            native_label = "Native Res (XeSS Native AA)";
          }
          const char* up_modes[4] = {
              "Performance",
              "Balanced",
              "Quality",
              native_label,
          };
          ImGui::BeginDisabled(backend_idx == 0);
          if (ImGui::Combo("Upscaling Mode", &up_mode, up_modes, 4)) {
            bridge->upscaler_mode.store(static_cast<uint32_t>(up_mode), std::memory_order_relaxed);
            if (backend_idx == 1) {
              bridge->rubicon_sr_mode.store(up_mode == 3 ? 1u : 0u, std::memory_order_relaxed);
            }
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "Switches internal render resolution live between frames:\n"
                "Native Res runs 1:1 pre-tonemap HDR (DLAA / FSR Native AA / XeSS Native AA / RUBICON-AA);\n"
                "Quality / Balanced / Performance render lower internally and upscale to target resolution.");
          }
          {
            const uint32_t cur_int_w = bridge->perf_internal_w.load(std::memory_order_relaxed);
            const uint32_t cur_int_h = bridge->perf_internal_h.load(std::memory_order_relaxed);
            const uint32_t cur_tgt_w = bridge->upscaler_target_w.load(std::memory_order_relaxed);
            const uint32_t cur_tgt_h = bridge->upscaler_target_h.load(std::memory_order_relaxed);
            if (backend_idx != 0 && cur_int_w > 0u && cur_int_h > 0u) {
              if (up_mode != 3 && cur_tgt_w > cur_int_w + 16u && cur_tgt_h > cur_int_h + 16u) {
                ImGui::TextDisabled(
                    "Internal -> Output: %ux%u -> %ux%u (%.0f%%)", cur_int_w, cur_int_h, cur_tgt_w,
                    cur_tgt_h,
                    100.0 * static_cast<double>(cur_int_w) / static_cast<double>(cur_tgt_w));
              } else {
                ImGui::TextDisabled("Internal Resolution: %ux%u (100%% Native)", cur_int_w,
                                    cur_int_h);
              }
            }
          }
          ImGui::EndDisabled();

          const bool sl_loaded = bridge->dlss_interposer_loaded.load(std::memory_order_relaxed) != 0;
          const bool dlss_sup = bridge->dlss_supported.load(std::memory_order_relaxed) != 0;
          const uint32_t msaa_now = bridge->perf_msaa_samples.load(std::memory_order_relaxed);
          if (backend_idx != 0 && msaa_now > 1u) {
            ImGui::TextColored(
                ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                "Warning: %ux MSAA active; disable MSAA via Launcher for best temporal quality.",
                msaa_now);
          }

          // DLSS Preset selector (maps discrete sl::DLSSPreset values)
          static constexpr uint32_t kDlssPresetValues[] = {0u, 5u, 11u, 13u, 12u, 10u, 1u};
          static constexpr const char* kDlssPresetNames[] = {
              "Recommended (Auto: K DLAA/Qual, M Perf)",
              "Preset E (CNN Fast — Lowest GPU Cost)",
              "Preset K (Transformer — Sharp & Fast)",
              "Preset M (DLSS 4.5 Transformer — Heavy)",
              "Preset L (Transformer — UltraPerf)",
              "Preset J (Transformer)",
              "Driver Default",
          };
          const uint32_t cur_preset = bridge->dlss_preset.load(std::memory_order_relaxed);
          int preset_idx = 0;
          for (int i = 0; i < 7; ++i) {
            if (kDlssPresetValues[i] == cur_preset) {
              preset_idx = i;
              break;
            }
          }
          ImGui::BeginDisabled(backend_idx != 2 || !dlss_sup);
          if (ImGui::Combo("DLSS Preset", &preset_idx, kDlssPresetNames, 7)) {
            bridge->dlss_preset.store(kDlssPresetValues[preset_idx], std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip("Select NVIDIA NGX DLSS model preset (live-switchable).");
          }

          bool auto_exp = bridge->dlss_auto_exposure.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("DLSS Auto-Exposure (HDR DLAA)", &auto_exp)) {
            bridge->dlss_auto_exposure.store(auto_exp ? 1u : 0u, std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "Enables NGX auto-exposure for pre-tonemap linear HDR Native Res (DLAA).\n"
                "Ignored during post-tonemap LDR Super Resolution upscaling.");
          }
          SliderFloatWithRevert("DLSS Extra Mip LOD Bias", bridge->dlss_mip_bias_extra,
                                defs.dlss_mip_bias_extra.load(std::memory_order_relaxed), -1.50f,
                                1.00f, "%+.2f", 0,
                                "Offset added to automatic -log2(scale) - 1.0 DLSS mip bias (also applies in DLAA)");
          ImGui::EndDisabled();

          // AMD FSR (4 / 3.1) controls
          const bool fsr_loaded = bridge->fsr_loader_loaded.load(std::memory_order_relaxed) != 0;
          const bool fsr_sup = bridge->fsr_supported.load(std::memory_order_relaxed) != 0;
          ImGui::BeginDisabled(backend_idx != 3 || !fsr_sup);
          bool fsr_auto_exp = bridge->fsr_auto_exposure.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("FSR Auto-Exposure (HDR Native AA)", &fsr_auto_exp)) {
            bridge->fsr_auto_exposure.store(fsr_auto_exp ? 1u : 0u, std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "Enables FidelityFX auto-exposure for pre-tonemap linear HDR FSR Native AA.\n"
                "Ignored during post-tonemap LDR Super Resolution upscaling.");
          }
          SliderFloatWithRevert("FSR Built-in RCAS Sharpness", bridge->fsr_sharpness,
                                defs.fsr_sharpness.load(std::memory_order_relaxed), 0.0f, 1.0f,
                                "%.2f", 0,
                                "Optional FidelityFX RCAS sharpening inside FSR (0.00 = use AC:FA post sharpen)");
          SliderFloatWithRevert("FSR Extra Mip LOD Bias", bridge->fsr_mip_bias_extra,
                                defs.fsr_mip_bias_extra.load(std::memory_order_relaxed), -1.50f,
                                1.00f, "%+.2f", 0,
                                "Offset added to automatic -log2(scale) - 1.0 FSR mip bias");
          ImGui::EndDisabled();

          // Intel XeSS controls
          const bool xess_loaded = bridge->xess_loader_loaded.load(std::memory_order_relaxed) != 0;
          const bool xess_sup = bridge->xess_supported.load(std::memory_order_relaxed) != 0;
          ImGui::BeginDisabled(backend_idx != 4 || !xess_sup);
          bool xess_auto_exp = bridge->xess_auto_exposure.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("XeSS Auto-Exposure (HDR Native AA)", &xess_auto_exp)) {
            bridge->xess_auto_exposure.store(xess_auto_exp ? 1u : 0u, std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "Enables XeSS auto-exposure for pre-tonemap linear HDR XeSS Native AA.\n"
                "Ignored during post-tonemap LDR Super Resolution upscaling.");
          }
          SliderFloatWithRevert("XeSS Extra Mip LOD Bias", bridge->xess_mip_bias_extra,
                                defs.xess_mip_bias_extra.load(std::memory_order_relaxed), -1.50f,
                                1.00f, "%+.2f", 0,
                                "Offset added to automatic -log2(scale) Intel XeSS mip bias");
          ImGui::EndDisabled();

          ImGui::BeginDisabled((backend_idx != 2 || !dlss_sup) && (backend_idx != 3 || !fsr_sup) &&
                               (backend_idx != 4 || !xess_sup));
          if (ImGui::TreeNode("Upscaler Diagnostics (Sign Calibration)")) {
            bool j_flip = bridge->dlss_jitter_sign_flip.load(std::memory_order_relaxed) != 0;
            if (ImGui::Checkbox("Flip Jitter Sign", &j_flip)) {
              bridge->dlss_jitter_sign_flip.store(j_flip ? 1u : 0u, std::memory_order_relaxed);
            }
            bool mv_flip = bridge->dlss_mv_sign_flip.load(std::memory_order_relaxed) != 0;
            if (ImGui::Checkbox("Flip Motion Vector Sign", &mv_flip)) {
              bridge->dlss_mv_sign_flip.store(mv_flip ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::TreePop();
          }
          ImGui::EndDisabled();

          const bool dlss_act = bridge->dlss_active_this_frame.load(std::memory_order_relaxed) != 0;
          const bool dlss_dlaa = bridge->dlss_is_dlaa.load(std::memory_order_relaxed) != 0;
          const uint32_t in_w = bridge->dlss_in_width.load(std::memory_order_relaxed);
          const uint32_t in_h = bridge->dlss_in_height.load(std::memory_order_relaxed);
          const uint32_t out_w = bridge->dlss_out_width.load(std::memory_order_relaxed);
          const uint32_t out_h = bridge->dlss_out_height.load(std::memory_order_relaxed);
          const uint64_t vram_b = bridge->dlss_vram_bytes.load(std::memory_order_relaxed);
          const uint32_t sl_maj = bridge->dlss_sl_ver_major.load(std::memory_order_relaxed);
          const uint32_t sl_min = bridge->dlss_sl_ver_minor.load(std::memory_order_relaxed);
          const uint32_t sl_pat = bridge->dlss_sl_ver_patch.load(std::memory_order_relaxed);
          const uint32_t ngx_maj = bridge->dlss_ngx_ver_major.load(std::memory_order_relaxed);
          const uint32_t ngx_min = bridge->dlss_ngx_ver_minor.load(std::memory_order_relaxed);
          const uint32_t ngx_pat = bridge->dlss_ngx_ver_patch.load(std::memory_order_relaxed);
          const int32_t last_res = bridge->dlss_last_result.load(std::memory_order_relaxed);
          const uint64_t evals = bridge->dlss_eval_count.load(std::memory_order_relaxed);
          const uint32_t fallbacks = bridge->dlss_fallback_count.load(std::memory_order_relaxed);
          const bool sc_upgraded =
              bridge->dlss_swapchain_upgraded.load(std::memory_order_relaxed) != 0;
          const float dlss_ms = bridge->perf_pass_avg_ms[static_cast<size_t>(
                                    rex::gpu::AcfaPerfPass::kFxDlss)]
                                    .load(std::memory_order_relaxed);
          const float prep_ms = bridge->perf_pass_avg_ms[static_cast<size_t>(
                                    rex::gpu::AcfaPerfPass::kFxRubiconSrAa)]
                                    .load(std::memory_order_relaxed);
          const uint32_t jit_ok = bridge->jitter_applied_draws.load(std::memory_order_relaxed);
          const uint32_t jit_skip =
              bridge->jitter_skipped_depth_draws.load(std::memory_order_relaxed);
          const uint64_t jit_skip_vs =
              bridge->jitter_top_skipped_vs_hash.load(std::memory_order_relaxed);

          if (dlss_act) {
            if (dlss_dlaa) {
              ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                                 "DLSS Active: Native Res (DLAA) %ux%u | %.2f ms (Prep %.2f ms) | "
                                 "VRAM: %.1f MB",
                                 in_w, in_h, dlss_ms, prep_ms,
                                 static_cast<double>(vram_b) / (1024.0 * 1024.0));
            } else {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "DLSS Active: %ux%u -> %ux%u | %.2f ms (Prep %.2f ms) | VRAM: %.1f MB", in_w,
                  in_h, out_w, out_h, dlss_ms, prep_ms,
                  static_cast<double>(vram_b) / (1024.0 * 1024.0));
            }
            ImGui::TextDisabled(
                "SL %u.%u.%u | NGX %u.%u.%u | ProxySC: %s | Evals: %llu | Fallbacks: %u", sl_maj,
                sl_min, sl_pat, ngx_maj, ngx_min, ngx_pat, sc_upgraded ? "OK" : "OFF",
                static_cast<unsigned long long>(evals), fallbacks);
          } else if (dlss_sup) {
            ImGui::TextDisabled("DLSS Ready (Idle) | SL %u.%u.%u | NGX %u.%u.%u | ProxySC: %s",
                                sl_maj, sl_min, sl_pat, ngx_maj, ngx_min, ngx_pat,
                                sc_upgraded ? "OK" : "OFF");
          } else if (sl_loaded) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               "DLSS Unavailable on this GPU/Driver (sl::Result=%d)", last_res);
          } else {
            ImGui::TextDisabled("DLSS Unavailable (NVIDIA RTX GPU + Streamline DLLs required)");
          }

          const bool fsr_act = bridge->fsr_active_this_frame.load(std::memory_order_relaxed) != 0;
          const bool fsr_naa = bridge->fsr_is_native_aa.load(std::memory_order_relaxed) != 0;
          const bool fsr_is4 = bridge->fsr_is_fsr4.load(std::memory_order_relaxed) != 0;
          const uint32_t fsr_maj = bridge->fsr_ver_major.load(std::memory_order_relaxed);
          const uint32_t fsr_min = bridge->fsr_ver_minor.load(std::memory_order_relaxed);
          const uint32_t fsr_pat = bridge->fsr_ver_patch.load(std::memory_order_relaxed);
          const uint32_t fsr_iw = bridge->fsr_in_width.load(std::memory_order_relaxed);
          const uint32_t fsr_ih = bridge->fsr_in_height.load(std::memory_order_relaxed);
          const uint32_t fsr_ow = bridge->fsr_out_width.load(std::memory_order_relaxed);
          const uint32_t fsr_oh = bridge->fsr_out_height.load(std::memory_order_relaxed);
          const uint64_t fsr_vram = bridge->fsr_vram_bytes.load(std::memory_order_relaxed);
          const int32_t fsr_rc = bridge->fsr_last_result.load(std::memory_order_relaxed);
          const uint64_t fsr_evals = bridge->fsr_eval_count.load(std::memory_order_relaxed);
          const uint32_t fsr_fb = bridge->fsr_fallback_count.load(std::memory_order_relaxed);
          const float fsr_ms = bridge->perf_pass_avg_ms[static_cast<size_t>(
                                   rex::gpu::AcfaPerfPass::kFxFsr)]
                                   .load(std::memory_order_relaxed);
          const char* fsr_tier = fsr_is4 ? "FSR 4 (ML)" : "FSR 3.1";
          if (fsr_act) {
            if (fsr_naa) {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "%s Active: Native AA %ux%u | %.2f ms (Prep %.2f ms) | VRAM: %.1f MB", fsr_tier,
                  fsr_iw, fsr_ih, fsr_ms, prep_ms,
                  static_cast<double>(fsr_vram) / (1024.0 * 1024.0));
            } else {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "%s Active: %ux%u -> %ux%u | %.2f ms (Prep %.2f ms) | VRAM: %.1f MB", fsr_tier,
                  fsr_iw, fsr_ih, fsr_ow, fsr_oh, fsr_ms, prep_ms,
                  static_cast<double>(fsr_vram) / (1024.0 * 1024.0));
            }
            ImGui::TextDisabled("FidelityFX %u.%u.%u | Evals: %llu | Fallbacks: %u", fsr_maj,
                                fsr_min, fsr_pat, static_cast<unsigned long long>(fsr_evals),
                                fsr_fb);
          } else if (fsr_sup) {
            ImGui::TextDisabled("%s Ready (Idle) | FidelityFX %u.%u.%u", fsr_tier, fsr_maj,
                                fsr_min, fsr_pat);
          } else if (fsr_loaded) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               "AMD FSR Unavailable on this GPU/Driver (ffxReturnCode=%d)", fsr_rc);
          } else {
            ImGui::TextDisabled("AMD FSR Unavailable (FidelityFX SDK 2.4 DLLs missing)");
          }

          const bool xess_act = bridge->xess_active_this_frame.load(std::memory_order_relaxed) != 0;
          const bool xess_naa = bridge->xess_is_native_aa.load(std::memory_order_relaxed) != 0;
          const bool xess_xmx = bridge->xess_is_xmx.load(std::memory_order_relaxed) != 0;
          const uint32_t xess_maj = bridge->xess_ver_major.load(std::memory_order_relaxed);
          const uint32_t xess_min = bridge->xess_ver_minor.load(std::memory_order_relaxed);
          const uint32_t xess_pat = bridge->xess_ver_patch.load(std::memory_order_relaxed);
          const uint32_t xefx_maj = bridge->xess_xefx_ver_major.load(std::memory_order_relaxed);
          const uint32_t xefx_min = bridge->xess_xefx_ver_minor.load(std::memory_order_relaxed);
          const uint32_t xefx_pat = bridge->xess_xefx_ver_patch.load(std::memory_order_relaxed);
          const uint32_t xess_iw = bridge->xess_in_width.load(std::memory_order_relaxed);
          const uint32_t xess_ih = bridge->xess_in_height.load(std::memory_order_relaxed);
          const uint32_t xess_ow = bridge->xess_out_width.load(std::memory_order_relaxed);
          const uint32_t xess_oh = bridge->xess_out_height.load(std::memory_order_relaxed);
          const uint64_t xess_vram = bridge->xess_vram_bytes.load(std::memory_order_relaxed);
          const int32_t xess_rc = bridge->xess_last_result.load(std::memory_order_relaxed);
          const uint64_t xess_evals = bridge->xess_eval_count.load(std::memory_order_relaxed);
          const uint32_t xess_fb = bridge->xess_fallback_count.load(std::memory_order_relaxed);
          const float xess_ms = bridge->perf_pass_avg_ms[static_cast<size_t>(
                                    rex::gpu::AcfaPerfPass::kFxXess)]
                                    .load(std::memory_order_relaxed);
          const char* xess_path = xess_xmx ? "Intel XMX/XeFX" : "DP4a SM6.4";
          if (xess_act) {
            if (xess_naa) {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "XeSS Active (%s): Native AA %ux%u | %.2f ms (Prep %.2f ms) | VRAM: %.1f MB",
                  xess_path, xess_iw, xess_ih, xess_ms, prep_ms,
                  static_cast<double>(xess_vram) / (1024.0 * 1024.0));
            } else {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "XeSS Active (%s): %ux%u -> %ux%u | %.2f ms (Prep %.2f ms) | VRAM: %.1f MB",
                  xess_path, xess_iw, xess_ih, xess_ow, xess_oh, xess_ms, prep_ms,
                  static_cast<double>(xess_vram) / (1024.0 * 1024.0));
            }
            ImGui::TextDisabled("XeSS %u.%u.%u (XeFX %u.%u.%u) | Evals: %llu | Fallbacks: %u",
                                xess_maj, xess_min, xess_pat, xefx_maj, xefx_min, xefx_pat,
                                static_cast<unsigned long long>(xess_evals), xess_fb);
          } else if (xess_sup) {
            ImGui::TextDisabled("XeSS Ready (Idle, %s) | SDK %u.%u.%u", xess_path, xess_maj,
                                xess_min, xess_pat);
          } else if (xess_loaded) {
            ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                               "Intel XeSS Unavailable on this GPU/Driver (xess_result=%d)",
                               xess_rc);
          } else {
            ImGui::TextDisabled("Intel XeSS Unavailable (xess/libxess.dll missing)");
          }
          if (jit_ok > 0u || jit_skip > 0u) {
            ImGui::TextDisabled("Jitter 3D Draws: %u applied | %u skipped (top VS: %016llX)",
                                jit_ok, jit_skip, static_cast<unsigned long long>(jit_skip_vs));
          }
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Low Latency (Reflex / Anti-Lag 2 / XeLL)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("low_latency");
          const bool r_sup = bridge->reflex_supported.load(std::memory_order_relaxed) != 0;
          const bool al_sup = bridge->antilag2_supported.load(std::memory_order_relaxed) != 0;
          const bool xl_sup = bridge->xell_supported.load(std::memory_order_relaxed) != 0;

          static constexpr const char* kLowLatencyModes[] = {
              "Off",
              "NVIDIA Reflex",
              "NVIDIA Reflex + Boost",
              "AMD Anti-Lag 2",
              "Intel XeLL",
          };
          auto ll_item_enabled = [&](int idx) -> bool {
            switch (idx) {
              case 0:
                return true;
              case 1:
              case 2:
                return r_sup;
              case 3:
                return al_sup;
              case 4:
                return xl_sup;
              default:
                return false;
            }
          };
          int ll_mode = std::clamp(
              static_cast<int>(bridge->low_latency_mode.load(std::memory_order_relaxed)), 0, 4);
          if (ImGui::BeginCombo("Low Latency", kLowLatencyModes[ll_mode])) {
            for (int i = 0; i < 5; ++i) {
              const bool item_ok = ll_item_enabled(i);
              const bool is_sel = (ll_mode == i);
              ImGui::BeginDisabled(!item_ok);
              if (ImGui::Selectable(kLowLatencyModes[i], is_sel)) {
                ll_mode = i;
                bridge->low_latency_mode.store(static_cast<uint32_t>(i),
                                               std::memory_order_relaxed);
              }
              if (is_sel) {
                ImGui::SetItemDefaultFocus();
              }
              ImGui::EndDisabled();
            }
            ImGui::EndCombo();
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Select low-latency frame pacing technology:\n"
                "- NVIDIA Reflex / Reflex + Boost: NVIDIA GPUs.\n"
                "- AMD Anti-Lag 2: AMD RDNA 1+ GPUs (Adrenalin 24.7.1+; Alt+Shift+L for overlay).\n"
                "- Intel XeLL: Intel Arc / compatible Xe GPUs.");
          }

          const bool selected_supported =
              (ll_mode == 1 || ll_mode == 2) ? r_sup
                                             : (ll_mode == 3 ? al_sup : (ll_mode == 4 ? xl_sup : r_sup));
          const bool fps_limit_enabled =
              (ll_mode == 0 && r_sup) || (ll_mode != 0 && selected_supported);
          ImGui::BeginDisabled(!fps_limit_enabled);
          int ll_fps =
              static_cast<int>(bridge->low_latency_fps_limit.load(std::memory_order_relaxed));
          if (ImGui::SliderInt("Low Latency FPS Limit (0=Unlimited)", &ll_fps, 0, 240)) {
            if (ll_fps > 0 && ll_fps < 30) ll_fps = 30;
            bridge->low_latency_fps_limit.store(static_cast<uint32_t>(ll_fps),
                                                std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
            ImGui::SetTooltip(
                "0 = Unlimited; 30..240 caps frame rate via Reflex Sleep, Anti-Lag 2, or XeLL\n"
                "(on AMD Anti-Lag 2 and Intel XeLL, the matching Low Latency option must be selected).");
          }
          ImGui::EndDisabled();

          if (r_sup) {
            bool r_markers = bridge->reflex_markers_enabled.load(std::memory_order_relaxed) != 0;
            if (ImGui::Checkbox("Emit PCL Latency Markers", &r_markers)) {
              bridge->reflex_markers_enabled.store(r_markers ? 1u : 0u, std::memory_order_relaxed);
            }
            if (ImGui::IsItemHovered()) {
              ImGui::SetTooltip(
                  "Emits Simulation/RenderSubmit/Present PCL markers for Reflex telemetry.");
            }
          }

          if (ll_mode == 1 || ll_mode == 2) {
            if (r_sup) {
              const bool r_act = bridge->reflex_active.load(std::memory_order_relaxed) != 0;
              const uint32_t r_be = bridge->reflex_backend.load(std::memory_order_relaxed);
              const uint64_t r_sleeps = bridge->reflex_sleep_count.load(std::memory_order_relaxed);
              const char* be_name = (r_be == 1u) ? "Streamline" : (r_be == 2u ? "NVAPI" : "None");
              if (r_act) {
                ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                                   "NVIDIA Reflex Active (%s) | Sleeps: %llu", be_name,
                                   static_cast<unsigned long long>(r_sleeps));
              } else {
                ImGui::TextDisabled("NVIDIA Reflex Initializing (%s)...", be_name);
              }
              if (bridge->reflex_has_latency_report.load(std::memory_order_relaxed) != 0u) {
                const float tot = bridge->reflex_total_ms.load(std::memory_order_relaxed);
                const float sim = bridge->reflex_sim_ms.load(std::memory_order_relaxed);
                const float sub = bridge->reflex_render_submit_ms.load(std::memory_order_relaxed);
                const float osq = bridge->reflex_os_queue_ms.load(std::memory_order_relaxed);
                const float gact = bridge->reflex_gpu_active_ms.load(std::memory_order_relaxed);
                const float gfrm = bridge->reflex_gpu_frame_ms.load(std::memory_order_relaxed);
                ImGui::TextDisabled(
                    "PC Latency: %.2f ms (Sim %.2f | Sub %.2f | OSQ %.2f | GPU %.2f | Frame %.2f)",
                    tot, sim, sub, osq, gact, gfrm);
              }
            } else {
              ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                                 "NVIDIA Reflex unavailable on this GPU");
            }
          } else if (ll_mode == 3) {
            if (al_sup) {
              const bool al_act = bridge->antilag2_active.load(std::memory_order_relaxed) != 0;
              const uint64_t al_upd = bridge->antilag2_update_count.load(std::memory_order_relaxed);
              const uint64_t al_eof =
                  bridge->antilag2_end_of_frame_count.load(std::memory_order_relaxed);
              if (al_act) {
                ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                                   "AMD Anti-Lag 2 Active | Updates: %llu | EOF: %llu",
                                   static_cast<unsigned long long>(al_upd),
                                   static_cast<unsigned long long>(al_eof));
              } else {
                ImGui::TextDisabled("AMD Anti-Lag 2 Initializing...");
              }
              ImGui::TextDisabled("Tip: Press Alt+Shift+L for Radeon Anti-Lag 2 Latency Monitor");
            } else {
              ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                                 "AMD Anti-Lag 2 unavailable (requires AMD RDNA 1+ & Adrenalin 24.7.1+)");
            }
          } else if (ll_mode == 4) {
            if (xl_sup) {
              const bool xl_act = bridge->xell_active.load(std::memory_order_relaxed) != 0;
              const uint32_t xl_maj = bridge->xell_ver_major.load(std::memory_order_relaxed);
              const uint32_t xl_min = bridge->xell_ver_minor.load(std::memory_order_relaxed);
              const uint32_t xl_pat = bridge->xell_ver_patch.load(std::memory_order_relaxed);
              const uint64_t xl_sleeps = bridge->xell_sleep_count.load(std::memory_order_relaxed);
              if (xl_act) {
                ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                                   "Intel XeLL %u.%u.%u Active | Sleeps: %llu", xl_maj, xl_min,
                                   xl_pat, static_cast<unsigned long long>(xl_sleeps));
              } else {
                ImGui::TextDisabled("Intel XeLL %u.%u.%u Initializing...", xl_maj, xl_min, xl_pat);
              }
              if (bridge->xell_has_latency_report.load(std::memory_order_relaxed) != 0u) {
                const float tot = bridge->xell_total_ms.load(std::memory_order_relaxed);
                const float sim = bridge->xell_sim_ms.load(std::memory_order_relaxed);
                const float sub = bridge->xell_render_submit_ms.load(std::memory_order_relaxed);
                const float pres = bridge->xell_present_ms.load(std::memory_order_relaxed);
                ImGui::TextDisabled("XeLL Latency: %.2f ms (Sim %.2f | Sub %.2f | Pres %.2f)", tot,
                                    sim, sub, pres);
              }
            } else {
              ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.25f, 1.0f),
                                 "Intel XeLL unavailable (requires Intel Arc / compatible Xe GPU)");
            }
          } else {
            if (r_sup) {
              const uint32_t r_be = bridge->reflex_backend.load(std::memory_order_relaxed);
              const char* be_name = (r_be == 1u) ? "Streamline" : (r_be == 2u ? "NVAPI" : "None");
              ImGui::TextDisabled("Available on this GPU: NVIDIA Reflex (%s)", be_name);
            } else if (al_sup) {
              ImGui::TextDisabled("Available on this GPU: AMD Anti-Lag 2");
            } else if (xl_sup) {
              ImGui::TextDisabled("Available on this GPU: Intel XeLL");
            } else {
              ImGui::TextDisabled("No hardware low-latency backend detected on this GPU/driver");
            }
          }
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Supersampling (SSAA) & GPU Headroom")) {
          ImGui::PushID("ssaa");
          int filter_idx = static_cast<int>(bridge->ssaa_filter.load(std::memory_order_relaxed));
          filter_idx = std::clamp(filter_idx, 0, 3);
          if (ImGui::Combo("Downsample Filter", &filter_idx, kSsaaFilterNames.data(),
                           static_cast<int>(kSsaaFilterNames.size()))) {
            bridge->ssaa_filter.store(static_cast<uint32_t>(filter_idx), std::memory_order_relaxed);
          }
          SliderFloatWithRevert("Micro-Sharpen", bridge->ssaa_sharpness,
                                defs.ssaa_sharpness.load(std::memory_order_relaxed), 0.0f, 1.0f,
                                "%.2f", 0,
                                "Subtle anti-ringed unsharp mask applied inside linear core bounds");

          const bool ssaa_active = bridge->ssaa_active.load(std::memory_order_relaxed) != 0;
          const uint32_t ssaa_af = std::min<uint32_t>(
              bridge->ssaa_active_filter.load(std::memory_order_relaxed), 3u);
          const uint32_t src_w = bridge->ssaa_src_w.load(std::memory_order_relaxed);
          const uint32_t src_h = bridge->ssaa_src_h.load(std::memory_order_relaxed);
          const uint32_t dst_w = bridge->ssaa_dst_w.load(std::memory_order_relaxed);
          const uint32_t dst_h = bridge->ssaa_dst_h.load(std::memory_order_relaxed);
          if (ssaa_active && dst_w > 0 && dst_h > 0) {
            const float ratio = static_cast<float>(src_w) / static_cast<float>(dst_w);
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                               "SSAA Active: %ux%u -> %ux%u (%.2fx) | %s", src_w, src_h, dst_w,
                               dst_h, ratio, kSsaaFilterNames[ssaa_af]);
          } else {
            ImGui::TextDisabled(
                "SSAA Downsampler Idle (%ux%u -> %ux%u; raise Internal Res or enable SSAA in "
                "Launcher)",
                src_w, src_h, dst_w, dst_h);
          }

          ImGui::Spacing();
          const bool timing_valid = bridge->gpu_timing_valid.load(std::memory_order_relaxed) != 0;
          if (timing_valid) {
            const float avg_ms = bridge->gpu_frame_ms_avg.load(std::memory_order_relaxed);
            const float p95_ms = bridge->gpu_frame_ms_p95.load(std::memory_order_relaxed);
            const float headroom = bridge->gpu_headroom_pct.load(std::memory_order_relaxed);
            const uint32_t rec_step = std::min<uint32_t>(
                bridge->ssaa_recommended_step.load(std::memory_order_relaxed), 3u);
            const uint32_t rec_w = bridge->ssaa_recommended_w.load(std::memory_order_relaxed);
            const uint32_t rec_h = bridge->ssaa_recommended_h.load(std::memory_order_relaxed);
            ImVec4 hr_color(0.35f, 1.0f, 0.45f, 1.0f);
            if (headroom < 5.0f) {
              hr_color = ImVec4(1.0f, 0.35f, 0.35f, 1.0f);
            } else if (headroom < 20.0f) {
              hr_color = ImVec4(1.0f, 0.85f, 0.30f, 1.0f);
            }
            ImGui::TextColored(hr_color,
                               "GPU Frame Time: %.2f ms avg | %.2f ms P95 (%.0f%% headroom to 60 "
                               "fps)",
                               avg_ms, p95_ms, headroom);
            ImGui::Text("Recommended SSAA (60 fps target): %s (%ux%u)", kSsaaStepNames[rec_step],
                        rec_w, rec_h);

            static std::string cal_status;
            if (ImGui::Button("Save GPU Calibration for Launcher Auto-SSAA")) {
              bridge->ssaa_calibrated_step.store(rec_step, std::memory_order_relaxed);
              bridge->ssaa_calibrated_gpu_p95_ms.store(p95_ms, std::memory_order_relaxed);
              std::filesystem::path saved_path;
              if (SaveF6Settings(*bridge, &saved_path)) {
                cal_status = "Saved calibration: " + std::string(kSsaaStepNames[rec_step]) +
                             " -> " + saved_path.filename().string();
              } else {
                cal_status = "Failed to save calibration INI.";
              }
            }
            if (!cal_status.empty()) {
              ImGui::TextDisabled("%s", cal_status.c_str());
            }
          } else {
            ImGui::TextDisabled("GPU Headroom: Collecting D3D12 timestamp samples...");
          }
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("SMAA 1x (Morphological AA)", ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("smaa");
          const bool smaa_suppressed_by_upscaler =
              (bridge->upscaler_backend.load(std::memory_order_relaxed) != 0u) ||
              (bridge->rubicon_aa_enabled.load(std::memory_order_relaxed) != 0u);
          if (smaa_suppressed_by_upscaler) {
            ImGui::TextDisabled(
                "Disabled while Upscaling (DLSS / FSR / XeSS / RUBICON-SR) is active.");
          }
          ImGui::BeginDisabled(smaa_suppressed_by_upscaler);
          bool smaa_enabled = bridge->smaa_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable SMAA 1x (Default Pre-HUD AA)", &smaa_enabled)) {
            bridge->smaa_enabled.store(smaa_enabled ? 1u : 0u, std::memory_order_relaxed);
          }
          int preset = static_cast<int>(bridge->smaa_preset.load(std::memory_order_relaxed));
          preset = std::clamp(preset, 0, 3);
          if (ImGui::Combo("Quality Preset", &preset, kSmaaPresetNames.data(),
                           static_cast<int>(kSmaaPresetNames.size()))) {
            bridge->smaa_preset.store(static_cast<uint32_t>(preset), std::memory_order_relaxed);
            if (preset == 0) {
              bridge->smaa_threshold.store(0.15f, std::memory_order_relaxed);
              bridge->smaa_max_search_steps.store(4u, std::memory_order_relaxed);
              bridge->smaa_max_search_steps_diag.store(0u, std::memory_order_relaxed);
              bridge->smaa_corner_rounding.store(100u, std::memory_order_relaxed);
              bridge->smaa_local_contrast.store(2.0f, std::memory_order_relaxed);
            } else if (preset == 1) {
              bridge->smaa_threshold.store(0.10f, std::memory_order_relaxed);
              bridge->smaa_max_search_steps.store(8u, std::memory_order_relaxed);
              bridge->smaa_max_search_steps_diag.store(0u, std::memory_order_relaxed);
              bridge->smaa_corner_rounding.store(100u, std::memory_order_relaxed);
              bridge->smaa_local_contrast.store(2.0f, std::memory_order_relaxed);
            } else if (preset == 2) {
              bridge->smaa_threshold.store(0.08f, std::memory_order_relaxed);
              bridge->smaa_max_search_steps.store(16u, std::memory_order_relaxed);
              bridge->smaa_max_search_steps_diag.store(8u, std::memory_order_relaxed);
              bridge->smaa_corner_rounding.store(25u, std::memory_order_relaxed);
              bridge->smaa_local_contrast.store(2.0f, std::memory_order_relaxed);
            } else {
              bridge->smaa_threshold.store(0.05f, std::memory_order_relaxed);
              bridge->smaa_max_search_steps.store(32u, std::memory_order_relaxed);
              bridge->smaa_max_search_steps_diag.store(16u, std::memory_order_relaxed);
              bridge->smaa_corner_rounding.store(25u, std::memory_order_relaxed);
              bridge->smaa_local_contrast.store(2.0f, std::memory_order_relaxed);
            }
          }
          SliderFloatWithRevert("Edge Threshold", bridge->smaa_threshold,
                                defs.smaa_threshold.load(std::memory_order_relaxed), 0.02f, 0.25f,
                                "%.3f");
          SliderIntWithRevert("Max Search Steps", bridge->smaa_max_search_steps,
                              defs.smaa_max_search_steps.load(std::memory_order_relaxed), 4, 32);
          SliderIntWithRevert("Diagonal Search Steps", bridge->smaa_max_search_steps_diag,
                              defs.smaa_max_search_steps_diag.load(std::memory_order_relaxed), 0,
                              20);
          SliderIntWithRevert("Corner Rounding", bridge->smaa_corner_rounding,
                              defs.smaa_corner_rounding.load(std::memory_order_relaxed), 0, 100,
                              "%d",
                              "0 = sharpest corners, 25 = Ultra default, 100 = corner detection off");
          SliderFloatWithRevert("Local Contrast Adapt.", bridge->smaa_local_contrast,
                                defs.smaa_local_contrast.load(std::memory_order_relaxed), 1.0f,
                                4.0f);
          bool pred_en = bridge->smaa_predication_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Depth Predication (Seam-Safe Log-Z)", &pred_en)) {
            bridge->smaa_predication_enabled.store(pred_en ? 1u : 0u, std::memory_order_relaxed);
          }
          if (pred_en) {
            SliderFloatWithRevert("Pred Threshold", bridge->smaa_pred_threshold,
                                  defs.smaa_pred_threshold.load(std::memory_order_relaxed), 0.002f,
                                  0.05f, "%.3f");
            SliderFloatWithRevert("Pred Scale", bridge->smaa_pred_scale,
                                  defs.smaa_pred_scale.load(std::memory_order_relaxed), 1.0f, 4.0f);
            SliderFloatWithRevert("Pred Strength", bridge->smaa_pred_strength,
                                  defs.smaa_pred_strength.load(std::memory_order_relaxed), 0.0f,
                                  1.0f);
          }
          const bool smaa_applied =
              bridge->smaa_applied_this_frame.load(std::memory_order_relaxed) != 0;
          const uint32_t smaa_w = bridge->smaa_width.load(std::memory_order_relaxed);
          const uint32_t smaa_h = bridge->smaa_height.load(std::memory_order_relaxed);
          const bool smaa_pred =
              bridge->smaa_predication_active.load(std::memory_order_relaxed) != 0;
          if (smaa_applied) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                               "SMAA 1x: Applied (%ux%u | Depth Pred: %s)", smaa_w, smaa_h,
                               smaa_pred ? "On" : "Off");
          } else {
            ImGui::TextDisabled("SMAA 1x: Idle");
          }
          ImGui::EndDisabled();
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("RUBICON-SR (Temporal Upscaler & Native AA)")) {
          ImGui::PushID("rubicon_aa");
          const uint32_t be_now = bridge->upscaler_backend.load(std::memory_order_relaxed);
          bool aa_enabled = (be_now == 1u) ||
                            (be_now == 0u &&
                             bridge->rubicon_aa_enabled.load(std::memory_order_relaxed) != 0u);
          if (ImGui::Checkbox("Enable RUBICON-SR", &aa_enabled)) {
            bridge->rubicon_aa_enabled.store(aa_enabled ? 1u : 0u, std::memory_order_relaxed);
            if (aa_enabled) {
              bridge->upscaler_backend.store(1u, std::memory_order_relaxed);
              const uint32_t cur_m = bridge->upscaler_mode.load(std::memory_order_relaxed);
              bridge->rubicon_sr_mode.store(cur_m == 3u ? 1u : 0u, std::memory_order_relaxed);
              bridge->smaa_enabled.store(0u, std::memory_order_relaxed);
            } else if (be_now == 1u) {
              bridge->upscaler_backend.store(0u, std::memory_order_relaxed);
            }
          }
          static constexpr const char* kSrModes[] = {
              "Auto (Upscale to Display / Native AA)",
              "Native AA (100% Pre-Tonemap HDR)",
              "Upscale to Display",
          };
          int sr_mode = static_cast<int>(bridge->rubicon_sr_mode.load(std::memory_order_relaxed));
          if (sr_mode < 0 || sr_mode > 2) sr_mode = 0;
          if (ImGui::Combo("Mode", &sr_mode, kSrModes, 3)) {
            bridge->rubicon_sr_mode.store(static_cast<uint32_t>(sr_mode),
                                          std::memory_order_relaxed);
            if (bridge->upscaler_backend.load(std::memory_order_relaxed) == 1u) {
              if (sr_mode == 1) {
                bridge->upscaler_mode.store(3u, std::memory_order_relaxed);
              } else if (bridge->upscaler_mode.load(std::memory_order_relaxed) == 3u) {
                bridge->upscaler_mode.store(2u, std::memory_order_relaxed);
              }
            }
          }
          bool dyn_mv = bridge->rubicon_sr_dynamic_mv.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Dynamic Object Motion Vectors (GPU)", &dyn_mv)) {
            bridge->rubicon_sr_dynamic_mv.store(dyn_mv ? 1u : 0u, std::memory_order_relaxed);
          }
          bool jitter_enabled =
              bridge->rubicon_aa_jitter_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Subpixel Camera Jitter (Halton)", &jitter_enabled)) {
            bridge->rubicon_aa_jitter_enabled.store(jitter_enabled ? 1u : 0u,
                                                    std::memory_order_relaxed);
          }
          SliderFloatWithRevert("Temporal Stability", bridge->rubicon_aa_stability,
                                defs.rubicon_aa_stability.load(std::memory_order_relaxed), 0.50f,
                                0.97f);
          SliderFloatWithRevert("Sharpness (RCAS/Deconv)", bridge->rubicon_aa_sharpness,
                                defs.rubicon_aa_sharpness.load(std::memory_order_relaxed), 0.00f,
                                1.00f);
          SliderFloatWithRevert("Variance Clamp Gamma", bridge->rubicon_aa_clamp_gamma,
                                defs.rubicon_aa_clamp_gamma.load(std::memory_order_relaxed), 0.75f,
                                2.50f);
          SliderFloatWithRevert("VFX Reactive Strength", bridge->rubicon_aa_vfx_reactive,
                                defs.rubicon_aa_vfx_reactive.load(std::memory_order_relaxed), 0.00f,
                                2.00f);
          SliderFloatWithRevert("Texture Mip LOD Bias", bridge->rubicon_sr_mip_bias,
                                defs.rubicon_sr_mip_bias.load(std::memory_order_relaxed), -1.00f,
                                0.50f, "%+.2f");
          const bool aa_applied =
              bridge->rubicon_aa_applied_this_frame.load(std::memory_order_relaxed) != 0;
          const bool sr_up =
              bridge->rubicon_sr_upscale_active.load(std::memory_order_relaxed) != 0;
          const uint32_t aa_w = bridge->rubicon_aa_width.load(std::memory_order_relaxed);
          const uint32_t aa_h = bridge->rubicon_aa_height.load(std::memory_order_relaxed);
          const uint32_t out_w = bridge->rubicon_sr_out_width.load(std::memory_order_relaxed);
          const uint32_t out_h = bridge->rubicon_sr_out_height.load(std::memory_order_relaxed);
          const uint32_t aa_phase = bridge->rubicon_aa_jitter_phase.load(std::memory_order_relaxed);
          const uint32_t phase_cnt =
              bridge->rubicon_sr_jitter_phase_count.load(std::memory_order_relaxed);
          const uint32_t dyn_draws = bridge->rubicon_sr_dyn_draws.load(std::memory_order_relaxed);
          const bool aa_pre_vfx =
              bridge->rubicon_aa_has_pre_vfx.load(std::memory_order_relaxed) != 0;
          const bool pre_hud =
              bridge->rubicon_sr_pre_hud_captured.load(std::memory_order_relaxed) != 0;
          const float act_bias =
              bridge->rubicon_sr_active_mip_bias.load(std::memory_order_relaxed);
          if (aa_applied) {
            if (sr_up) {
              ImGui::TextColored(
                  ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                  "RUBICON-SR: Upscale %ux%u -> %ux%u | DynMVs: %u | Phase %u/%u", aa_w, aa_h,
                  out_w, out_h, dyn_draws, aa_phase, phase_cnt);
            } else {
              ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                                 "RUBICON-SR: Native AA %ux%u | DynMVs: %u | Phase %u/%u", aa_w,
                                 aa_h, dyn_draws, aa_phase, phase_cnt);
            }
            ImGui::TextDisabled("MipBias: %+.2f | PreVFX: %s | PreHUD: %s", act_bias,
                                aa_pre_vfx ? "Yes" : "No", pre_hud ? "Yes" : "No");
          } else {
            ImGui::TextDisabled("RUBICON-SR: Idle");
          }
          ImGui::PopID();
        }
        ImGui::EndTabItem();
      }

      // ==================== LIGHTING & AO ====================
      if (ImGui::BeginTabItem("Lighting & AO")) {
        if (ImGui::CollapsingHeader("Bitmask GTAO", ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("gtao");
          bool gtao_enabled = bridge->gtao_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Bitmask GTAO", &gtao_enabled)) {
            bridge->gtao_enabled.store(gtao_enabled ? 1u : 0u, std::memory_order_relaxed);
            if (!gtao_enabled) {
              bridge->gi_enabled.store(0u, std::memory_order_relaxed);
            }
          }
          SliderFloatWithRevert("Strength", bridge->gtao_strength,
                                defs.gtao_strength.load(std::memory_order_relaxed), 0.0f, 2.0f);
          SliderFloatWithRevert("Power", bridge->gtao_power,
                                defs.gtao_power.load(std::memory_order_relaxed), 0.5f, 3.0f);
          SliderFloatWithRevert("Radius (m)", bridge->gtao_radius,
                                defs.gtao_radius.load(std::memory_order_relaxed), 0.3f, 8.0f);
          SliderFloatWithRevert("Dist Scale", bridge->gtao_distance_scale,
                                defs.gtao_distance_scale.load(std::memory_order_relaxed), 0.0f,
                                0.10f, "%.3f");
          SliderFloatWithRevert("Thickness", bridge->gtao_thickness,
                                defs.gtao_thickness.load(std::memory_order_relaxed), 0.1f, 1.0f);
          SliderFloatWithRevert("Multi-Bounce", bridge->gtao_multi_bounce,
                                defs.gtao_multi_bounce.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Emissive Protect", bridge->gtao_emissive_protect,
                                defs.gtao_emissive_protect.load(std::memory_order_relaxed), 0.05f,
                                2.0f);
          SliderIntWithRevert("Slices", bridge->gtao_slices,
                              defs.gtao_slices.load(std::memory_order_relaxed), 1, 3);
          SliderIntWithRevert("Steps", bridge->gtao_steps,
                              defs.gtao_steps.load(std::memory_order_relaxed), 4, 8);
          bool gtao_half_res = bridge->gtao_half_res.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Half-Res GTAO (Bilateral Upsample)", &gtao_half_res)) {
            bridge->gtao_half_res.store(gtao_half_res ? 1u : 0u, std::memory_order_relaxed);
          }
          const bool gtao_applied =
              bridge->gtao_applied_this_frame.load(std::memory_order_relaxed) != 0;
          const uint32_t gtao_w = bridge->gtao_width.load(std::memory_order_relaxed);
          const uint32_t gtao_h = bridge->gtao_height.load(std::memory_order_relaxed);
          if (gtao_applied) {
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f), "GTAO: Applied (%ux%u)", gtao_w,
                               gtao_h);
          } else {
            ImGui::TextDisabled("GTAO: Idle");
          }
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("GGX BRDF (Direct + Env + Diffuse)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("ggx_section");
          bool ggx_enabled = bridge->ggx_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable GGX BRDF", &ggx_enabled)) {
            bridge->ggx_enabled.store(ggx_enabled ? 1u : 0u, std::memory_order_relaxed);
          }
          const uint32_t ggx_shaders =
              bridge->ggx_shaders_patched.load(std::memory_order_relaxed);
          const uint32_t ggx_env_shaders =
              bridge->ggx_env_shaders_patched.load(std::memory_order_relaxed);
          const uint32_t ggx_lobes = bridge->ggx_lobes_patched.load(std::memory_order_relaxed);
          const uint32_t ggx_diff_lobes =
              bridge->ggx_diffuse_lobes_patched.load(std::memory_order_relaxed);
          ImGui::TextDisabled("Patched Shaders: %u (Env: %u) | Spec Lobes: %u | Diff Lobes: %u",
                              ggx_shaders, ggx_env_shaders, ggx_lobes, ggx_diff_lobes);

          SliderFloatWithRevert("Strength", bridge->ggx_strength,
                                defs.ggx_strength.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Energy Match", bridge->ggx_energy_match,
                                defs.ggx_energy_match.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Lobe Width", bridge->ggx_width,
                                defs.ggx_width.load(std::memory_order_relaxed), 0.25f, 4.0f);
          SliderFloatWithRevert("Spec Gain", bridge->ggx_gain,
                                defs.ggx_gain.load(std::memory_order_relaxed), 0.0f, 4.0f);
          SliderFloatWithRevert("Fresnel Strength", bridge->ggx_fresnel_strength,
                                defs.ggx_fresnel_strength.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("HDR Peak Cap", bridge->ggx_max_peak,
                                defs.ggx_max_peak.load(std::memory_order_relaxed), 4.0f, 48.0f,
                                "%.1f");
          bool ggx_water = bridge->ggx_water_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Apply to Water", &ggx_water)) {
            bridge->ggx_water_enabled.store(ggx_water ? 1u : 0u, std::memory_order_relaxed);
          }

          ImGui::Separator();
          SliderFloatWithRevert("Env Split-Sum Strength", bridge->ggx_env_strength,
                                defs.ggx_env_strength.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Env Energy Comp", bridge->ggx_env_energy_comp,
                                defs.ggx_env_energy_comp.load(std::memory_order_relaxed), 0.0f,
                                1.0f);

          ImGui::Separator();
          SliderFloatWithRevert("Hammon Diffuse Strength", bridge->ggx_diffuse_strength,
                                defs.ggx_diffuse_strength.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("Diffuse Retroreflection", bridge->ggx_diffuse_retro,
                                defs.ggx_diffuse_retro.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Diffuse Multi-Scatter", bridge->ggx_diffuse_multi,
                                defs.ggx_diffuse_multi.load(std::memory_order_relaxed), 0.0f, 1.0f);
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Synthetic Normal Maps (Auto-BC5 + Toksvig)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("synth_normal_section");
          bool synth_enabled = bridge->synth_normal_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Synthetic Normal Maps", &synth_enabled)) {
            bridge->synth_normal_enabled.store(synth_enabled ? 1u : 0u, std::memory_order_relaxed);
          }

          SliderFloatWithRevert("Normal Strength", bridge->synth_normal_strength,
                                defs.synth_normal_strength.load(std::memory_order_relaxed), 0.0f,
                                4.0f);
          ImGui::TextDisabled("Macro/Chroma/Spec/Deblock auto-regen cache (~0.35s).");
          SliderFloatWithRevert("Macro / Micro Balance", bridge->synth_normal_macro_balance,
                                defs.synth_normal_macro_balance.load(std::memory_order_relaxed),
                                0.0f, 1.0f);
          SliderFloatWithRevert("Chromaticity Guard", bridge->synth_normal_chroma_guard,
                                defs.synth_normal_chroma_guard.load(std::memory_order_relaxed),
                                0.0f, 1.0f);
          SliderFloatWithRevert("Specular (tf1) Fusion", bridge->synth_normal_spec_fusion,
                                defs.synth_normal_spec_fusion.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("DXT1 Deblock", bridge->synth_normal_deblock,
                                defs.synth_normal_deblock.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("Toksvig Roughness Coupling", bridge->synth_normal_toksvig_strength,
                                defs.synth_normal_toksvig_strength.load(std::memory_order_relaxed),
                                0.0f, 3.0f);
          SliderFloatWithRevert("Grazing Fade", bridge->synth_normal_grazing_fade,
                                defs.synth_normal_grazing_fade.load(std::memory_order_relaxed),
                                0.0f, 2.0f);
          SliderIntWithRevert("Max GPU Gens / Frame", bridge->synth_normal_max_gens_per_frame,
                              defs.synth_normal_max_gens_per_frame.load(std::memory_order_relaxed),
                              1, 32);

          bool synth_flip_y = bridge->synth_normal_flip_y.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Flip Normal Y", &synth_flip_y)) {
            bridge->synth_normal_flip_y.store(synth_flip_y ? 1u : 0u, std::memory_order_relaxed);
          }

          if (ImGui::SmallButton("Class View")) {
            bridge->debug_view.store(24u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("G-Buf Normals")) {
            bridge->debug_view.store(23u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("Off")) {
            bridge->debug_view.store(0u, std::memory_order_relaxed);
          }

          if (ImGui::Button("Dump Visible Unbumped Hashes")) {
            bridge->request_synth_normal_dump.store(1u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          const uint32_t dump_count =
              bridge->synth_normal_dump_completed_count.load(std::memory_order_relaxed);
          const uint32_t last_dump_count =
              bridge->synth_normal_last_dump_count.load(std::memory_order_relaxed);
          ImGui::TextDisabled("Dumps: %u (Last: %u) -> out/acfa_unbumped_hashes.txt", dump_count,
                              last_dump_count);

          if (ImGui::Button("Reload Overrides")) {
            bridge->request_synth_normal_reload_overrides.store(1u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::Button("Clear Normal Cache")) {
            bridge->request_synth_normal_clear_cache.store(1u, std::memory_order_relaxed);
          }

          const uint32_t cache_entries =
              bridge->synth_normal_cache_entries.load(std::memory_order_relaxed);
          const double disk_mb =
              static_cast<double>(bridge->synth_normal_disk_bytes.load(std::memory_order_relaxed)) /
              (1024.0 * 1024.0);
          const uint32_t cache_hits =
              bridge->synth_normal_cache_hits.load(std::memory_order_relaxed);
          const uint32_t cache_misses =
              bridge->synth_normal_cache_misses.load(std::memory_order_relaxed);
          const uint32_t gpu_gen =
              bridge->synth_normal_gpu_generated.load(std::memory_order_relaxed);
          const uint32_t overrides_loaded =
              bridge->synth_normal_overrides_loaded.load(std::memory_order_relaxed);
          const uint32_t visible_count =
              bridge->synth_normal_visible_count.load(std::memory_order_relaxed);
          const double vram_mb =
              static_cast<double>(bridge->synth_normal_vram_bytes.load(std::memory_order_relaxed)) /
              (1024.0 * 1024.0);
          ImGui::TextDisabled(
              "Cache: %u entries (%.1f MB) | Hits/Misses: %u/%u | GPU Gen: %u | Overrides: %u | "
              "Visible: %u | VRAM: %.1f MB",
              cache_entries, disk_mb, cache_hits, cache_misses, gpu_gen, overrides_loaded,
              visible_count, vram_mb);

          ImGui::Separator();
          ImGui::TextColored(ImVec4(0.45f, 0.90f, 1.0f, 1.0f),
                             "Phase 2: Async Neural Refiner (DirectML / ONNX)");
          bool neural_en =
              bridge->synth_normal_neural_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Async Neural Upgrade (Tier 2)", &neural_en)) {
            bridge->synth_normal_neural_enabled.store(neural_en ? 1u : 0u,
                                                      std::memory_order_relaxed);
          }
          const uint32_t neural_status =
              bridge->synth_normal_neural_status.load(std::memory_order_relaxed);
          static constexpr const char* kNeuralStatusLabels[] = {
              "Idle / Off", "DirectML GPU Ready", "CPU Fallback Ready",
              "Missing onnxruntime.dll", "Missing .onnx Model", "Init Error",
          };
          const char* st_label =
              (neural_status < 6u) ? kNeuralStatusLabels[neural_status] : "Unknown";
          const ImVec4 st_color =
              (neural_status == 1u)
                  ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f)
                  : ((neural_status == 2u) ? ImVec4(1.0f, 0.85f, 0.30f, 1.0f)
                                           : ImVec4(0.75f, 0.75f, 0.75f, 1.0f));
          ImGui::SameLine();
          ImGui::TextColored(st_color, "[%s]", st_label);

          static constexpr const char* kOverlapModes[] = {"Small (32px)", "Medium (64px)",
                                                          "Large (128px)"};
          int overlap = static_cast<int>(
              bridge->synth_normal_neural_overlap.load(std::memory_order_relaxed));
          if (overlap < 0 || overlap > 2) overlap = 1;
          if (ImGui::Combo("Tile Overlap", &overlap, kOverlapModes, 3)) {
            bridge->synth_normal_neural_overlap.store(static_cast<uint32_t>(overlap),
                                                      std::memory_order_relaxed);
          }
          static constexpr const char* kPacingModes[] = {"Background (12ms)", "Balanced (4ms)",
                                                         "Fast (0ms)"};
          int pacing = static_cast<int>(
              bridge->synth_normal_neural_pacing.load(std::memory_order_relaxed));
          if (pacing < 0 || pacing > 2) pacing = 1;
          if (ImGui::Combo("GPU Pacing", &pacing, kPacingModes, 3)) {
            bridge->synth_normal_neural_pacing.store(static_cast<uint32_t>(pacing),
                                                     std::memory_order_relaxed);
          }
          SliderFloatWithRevert("Neural XY Gain", bridge->synth_normal_neural_strength_scale,
                                defs.synth_normal_neural_strength_scale.load(
                                    std::memory_order_relaxed),
                                0.25f, 3.0f);
          SliderFloatWithRevert("Hybrid Micro-Detail", bridge->synth_normal_neural_detail_blend,
                                defs.synth_normal_neural_detail_blend.load(
                                    std::memory_order_relaxed),
                                0.0f, 1.0f);
          bool opengl_y =
              bridge->synth_normal_neural_opengl_y.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Flip OpenGL +Y -> DirectX +V", &opengl_y)) {
            bridge->synth_normal_neural_opengl_y.store(opengl_y ? 1u : 0u,
                                                       std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::Button("Re-Refine Neural Cache")) {
            bridge->request_synth_normal_neural_rerefine.store(1u, std::memory_order_relaxed);
          }
          const uint32_t n_queued =
              bridge->synth_normal_neural_queued.load(std::memory_order_relaxed);
          const uint32_t n_done =
              bridge->synth_normal_neural_completed.load(std::memory_order_relaxed);
          const uint32_t n_cached =
              bridge->synth_normal_neural_cached.load(std::memory_order_relaxed);
          const float n_last_ms =
              bridge->synth_normal_neural_last_ms.load(std::memory_order_relaxed);
          ImGui::TextDisabled("Neural: %u upgraded | %u queued | Tier2 Disk: %u | Last: %.1f ms",
                              n_done, n_queued, n_cached, n_last_ms);
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Global Illumination (RUBICON-GI)",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("rubicon_gi");
          bool gi_en = bridge->gi_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable RUBICON-GI", &gi_en)) {
            bridge->gi_enabled.store(gi_en ? 1u : 0u, std::memory_order_relaxed);
            if (gi_en) {
              bridge->gtao_enabled.store(1u, std::memory_order_relaxed);
            }
          }
          ImGui::TextDisabled("Note: Requires Bitmask GTAO (disabling GTAO also turns off RUBICON-GI).");
          ImGui::SameLine();
          if (ImGui::SmallButton("Split Wipe")) {
            bridge->debug_view.store(21u, std::memory_order_relaxed);
            bridge->split_pos.store(0.5f, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("GI Only")) {
            bridge->debug_view.store(19u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("BentN")) {
            bridge->debug_view.store(20u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("Albedo")) {
            bridge->debug_view.store(22u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("WorldN")) {
            bridge->debug_view.store(23u, std::memory_order_relaxed);
          }
          bool gbuf_en = bridge->gbuf_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Capture True Albedo + Bumped Normal (RT1/RT2)", &gbuf_en)) {
            bridge->gbuf_enabled.store(gbuf_en ? 1u : 0u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          ImGui::TextDisabled(
              "G-Buf: %s (%ux%u %ux) | Shaders: %u | Draws: %u",
              bridge->gbuf_active_this_frame.load(std::memory_order_relaxed) ? "Active" : "Idle",
              bridge->gbuf_width.load(std::memory_order_relaxed),
              bridge->gbuf_height.load(std::memory_order_relaxed),
              bridge->gbuf_msaa_samples.load(std::memory_order_relaxed),
              bridge->gbuf_shaders_patched.load(std::memory_order_relaxed),
              bridge->gbuf_draws_this_frame.load(std::memory_order_relaxed));
          if (ImGui::SmallButton("Reset World Cache")) {
            bridge->gi_reset_hash.store(1u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          ImGui::TextDisabled(
              "GI: %s (%ux%u) | CSM Seed: %s | Resets: %u",
              bridge->gi_applied_this_frame.load(std::memory_order_relaxed) ? "Active" : "Idle",
              bridge->gi_width.load(std::memory_order_relaxed),
              bridge->gi_height.load(std::memory_order_relaxed),
              bridge->gi_csm_seeded_this_frame.load(std::memory_order_relaxed) ? "On" : "Off",
              bridge->gi_hash_reset_count.load(std::memory_order_relaxed));

          SliderFloatWithRevert("Intensity", bridge->gi_intensity,
                                defs.gi_intensity.load(std::memory_order_relaxed), 0.0f, 3.0f);
          SliderFloatWithRevert("Near Horizon Bounce", bridge->gi_near_bounce,
                                defs.gi_near_bounce.load(std::memory_order_relaxed), 0.0f, 3.0f);
          SliderFloatWithRevert("World Hash Bounce", bridge->gi_world_bounce,
                                defs.gi_world_bounce.load(std::memory_order_relaxed), 0.0f, 3.0f);
          SliderFloatWithRevert("Shadow Lift", bridge->gi_shadow_lift,
                                defs.gi_shadow_lift.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Sky Ambient Rebalance", bridge->gi_sky_rebalance,
                                defs.gi_sky_rebalance.load(std::memory_order_relaxed), 0.0f, 1.0f);
          SliderFloatWithRevert("Bounce Saturation", bridge->gi_saturation,
                                defs.gi_saturation.load(std::memory_order_relaxed), 0.0f, 2.0f);
          SliderFloatWithRevert("Temporal Stability", bridge->gi_temporal_blend,
                                defs.gi_temporal_blend.load(std::memory_order_relaxed), 0.0f,
                                0.96f);
          SliderFloatWithRevert("Max GI Brightness", bridge->gi_max_brightness,
                                defs.gi_max_brightness.load(std::memory_order_relaxed), 0.08f,
                                2.0f);

          ImGui::Separator();
          bool csm_seed = bridge->gi_csm_seed_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("360° CSM Shadow Seeding (Milestone 2)", &csm_seed)) {
            bridge->gi_csm_seed_enabled.store(csm_seed ? 1u : 0u, std::memory_order_relaxed);
          }
          SliderFloatWithRevert("CSM Seed Strength", bridge->gi_csm_seed_strength,
                                defs.gi_csm_seed_strength.load(std::memory_order_relaxed), 0.0f,
                                2.0f);
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Volumetric Light Shafts (Experimental)")) {
          ImGui::PushID("volumetric_fog");
          int vf_diag_hdr =
              static_cast<int>(bridge->volfog_debug_mode.load(std::memory_order_relaxed));
          if (vf_diag_hdr < 0 || vf_diag_hdr >= static_cast<int>(kVolFogDiagNames.size())) {
            vf_diag_hdr = 0;
          }
          if (ImGui::Combo("VolFog Diag Mode", &vf_diag_hdr, kVolFogDiagNames.data(),
                           static_cast<int>(kVolFogDiagNames.size()))) {
            bridge->volfog_debug_mode.store(static_cast<uint32_t>(vf_diag_hdr),
                                            std::memory_order_relaxed);
          }
          bool vf_enabled = bridge->volfog_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Volumetric Fog / Shafts", &vf_enabled)) {
            bridge->volfog_enabled.store(vf_enabled ? 1u : 0u, std::memory_order_relaxed);
          }
          SliderIntWithRevert("Raymarch Steps", bridge->volfog_steps,
                              defs.volfog_steps.load(std::memory_order_relaxed), 24, 96);
          SliderFloatWithRevert("Density", bridge->volfog_density,
                                defs.volfog_density.load(std::memory_order_relaxed), 0.00005f,
                                0.00600f, "%.5f");
          SliderFloatWithRevert("Sun Shaft Intensity", bridge->volfog_sun_intensity,
                                defs.volfog_sun_intensity.load(std::memory_order_relaxed), 0.0f,
                                6.0f);
          SliderFloatWithRevert("Screen-Space Shafts", bridge->volfog_ss_strength,
                                defs.volfog_ss_strength.load(std::memory_order_relaxed), 0.0f,
                                2.5f);
          SliderFloatWithRevert("Shaft Focus (Source <-> Target)", bridge->volfog_focus_bias,
                                defs.volfog_focus_bias.load(std::memory_order_relaxed), -1.0f,
                                1.0f);
          SliderFloatWithRevert("Max Shaft Brightness", bridge->volfog_max_brightness,
                                defs.volfog_max_brightness.load(std::memory_order_relaxed), 0.08f,
                                1.20f);
          SliderFloatWithRevert("Start Distance (m)", bridge->volfog_start_distance,
                                defs.volfog_start_distance.load(std::memory_order_relaxed), 1.0f,
                                150.0f, "%.0f");
          SliderFloatWithRevert("Mie Anisotropy (g)", bridge->volfog_anisotropy,
                                defs.volfog_anisotropy.load(std::memory_order_relaxed), 0.0f,
                                0.88f);
          SliderFloatWithRevert("Ambient Haze", bridge->volfog_ambient_intensity,
                                defs.volfog_ambient_intensity.load(std::memory_order_relaxed), 0.0f,
                                2.0f);
          SliderFloatWithRevert("Extinction Scale", bridge->volfog_extinction_scale,
                                defs.volfog_extinction_scale.load(std::memory_order_relaxed), 0.0f,
                                2.0f);
          SliderFloatWithRevert("Max Distance (m)", bridge->volfog_max_distance,
                                defs.volfog_max_distance.load(std::memory_order_relaxed), 100.0f,
                                2500.0f, "%.0f");
          SliderFloatWithRevert("Height Falloff", bridge->volfog_height_falloff,
                                defs.volfog_height_falloff.load(std::memory_order_relaxed), 0.0f,
                                0.0500f, "%.4f");
          SliderFloatWithRevert("Height Offset (m)", bridge->volfog_height_offset,
                                defs.volfog_height_offset.load(std::memory_order_relaxed), -200.0f,
                                400.0f, "%.0f");
          SliderFloatWithRevert("Wispy Noise", bridge->volfog_noise_strength,
                                defs.volfog_noise_strength.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("Sky Shaft Strength", bridge->volfog_sky_strength,
                                defs.volfog_sky_strength.load(std::memory_order_relaxed), 0.0f,
                                1.5f);
          SliderFloatWithRevert("Temporal Blend", bridge->volfog_temporal_blend,
                                defs.volfog_temporal_blend.load(std::memory_order_relaxed), 0.0f,
                                0.96f);
          SliderFloatWithRevert("Shadow Bias", bridge->volfog_shadow_bias,
                                defs.volfog_shadow_bias.load(std::memory_order_relaxed), 0.0f,
                                0.0020f, "%.5f");
          const bool vf_applied =
              bridge->volfog_applied_this_frame.load(std::memory_order_relaxed) != 0;
          const uint32_t vf_sw = bridge->volfog_shadow_atlas_w.load(std::memory_order_relaxed);
          const uint32_t vf_sh = bridge->volfog_shadow_atlas_h.load(std::memory_order_relaxed);
          const bool vf_hist = bridge->volfog_has_history.load(std::memory_order_relaxed) != 0;
          const float vf_sr = bridge->volfog_sun_r.load(std::memory_order_relaxed);
          const float vf_sg = bridge->volfog_sun_g.load(std::memory_order_relaxed);
          const float vf_sb = bridge->volfog_sun_b.load(std::memory_order_relaxed);
          const uint32_t vf_csm = bridge->volfog_csm_status.load(std::memory_order_relaxed);
          const uint32_t vf_proj = bridge->volfog_csm_proj_ok.load(std::memory_order_relaxed);
          const uint32_t vf_reg = bridge->volfog_cam_reg.load(std::memory_order_relaxed);
          const float vf_cx = bridge->volfog_cam_x.load(std::memory_order_relaxed);
          const float vf_cy = bridge->volfog_cam_y.load(std::memory_order_relaxed);
          const float vf_cz = bridge->volfog_cam_z.load(std::memory_order_relaxed);
          const float vf_sfwd = bridge->volfog_sun_fwd.load(std::memory_order_relaxed);
          const char* vf_csm_str = (vf_csm == 1u)   ? "LiveGPU"
                                   : (vf_csm == 4u) ? "LiveCPU"
                                   : (vf_csm == 2u) ? "Cached"
                                   : (vf_csm == 3u) ? "NoAtlas"
                                                    : "None";
          if (vf_applied) {
            const ImVec4 vf_col = (vf_proj != 0u && (vf_reg == 8u || vf_reg == 999u))
                                      ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f)
                                      : ImVec4(1.0f, 0.45f, 0.25f, 1.0f);
            char vf_reg_buf[16];
            if (vf_reg == 999u) {
              std::snprintf(vf_reg_buf, sizeof(vf_reg_buf), "CPU");
            } else {
              std::snprintf(vf_reg_buf, sizeof(vf_reg_buf), "c%u", vf_reg);
            }
            ImGui::TextColored(vf_col,
                               "VolFog: Applied | Atlas %ux%u | CSM: %s | Proj: %s | Hist: %s",
                               vf_sw, vf_sh, vf_csm_str, vf_proj ? "OK" : "MISS",
                               vf_hist ? "Yes" : "No");
            ImGui::TextColored(vf_col,
                               "Reg: %s | Cam (%.0f,%.0f,%.0f) | SunFwd %.2f | Sun (%.2f,%.2f,%.2f)",
                               vf_reg_buf, vf_cx, vf_cy, vf_cz, vf_sfwd, vf_sr, vf_sg, vf_sb);
          } else {
            ImGui::TextDisabled("VolFog: Idle");
          }
          ImGui::PopID();
        }
        ImGui::EndTabItem();
      }

      // ==================== SHADOWS ====================
      if (ImGui::BeginTabItem("Shadows")) {
        if (ImGui::CollapsingHeader("Shadow Cascade Upgrade", ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("shadow_cascade");
          bool shadow_override =
              bridge->shadow_override_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Cascade Scale", &shadow_override)) {
            bridge->shadow_override_enabled.store(shadow_override ? 1u : 0u,
                                                  std::memory_order_relaxed);
          }
          bool force_4c = bridge->shadow_force_4cascade.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Force Full 4-Cascade Receiver", &force_4c)) {
            bridge->shadow_force_4cascade.store(force_4c ? 1u : 0u, std::memory_order_relaxed);
          }
          bool pancaking = bridge->shadow_pancaking_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Shadow Pancaking (No Near Clip)", &pancaking)) {
            bridge->shadow_pancaking_enabled.store(pancaking ? 1u : 0u, std::memory_order_relaxed);
          }
          bool disable_cull =
              bridge->shadow_disable_caster_cull.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Disable Caster Frustum Cull", &disable_cull)) {
            bridge->shadow_disable_caster_cull.store(disable_cull ? 1u : 0u,
                                                     std::memory_order_relaxed);
          }
          {
            auto& lod_state = GetMeshLodState();
            bool disable_shadow_lod =
                lod_state.disable_shadow_lod.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Disable Shadow Mesh LODs & Pop-In", &disable_shadow_lod)) {
              lod_state.disable_shadow_lod.store(disable_shadow_lod ? 1u : 0u,
                                                 std::memory_order_relaxed);
            }
            if (ImGui::IsItemHovered()) {
              ImGui::SetTooltip(
                  "Forces shadow caster slot (slot 3) to highest existing LOD (0 with null-LOD0 "
                  "fallback) and prevents shadow-slot distance pop-out.");
            }
          }
          ImGui::Separator();
          {
            auto& ms = GetMapShadowState();
            ImGui::TextUnformatted("All Map & Object FLVER Shadows (Single-Sided SMD4)");
            bool all_map_sh = ms.enable_all_map_shadows.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Enable All Map/Object FLVER Shadows (Live A/B)", &all_map_sh)) {
              ms.enable_all_map_shadows.store(all_map_sh ? 1u : 0u, std::memory_order_relaxed);
            }
            if (ImGui::IsItemHovered()) {
              ImGui::SetTooltip(
                  "Promotes non-casting MSB MapPieces/Objects (Gate 1) and synthesizes retail-"
                  "identical single-sided SMD4 shadow meshes from FLVER0 (Gate 2, zero CULL_NONE). "
                  "Toggle live in-mission for instant A/B comparison!");
            }
            bool obj_sh = ms.enable_object_shadows.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Include Objects (Cranes/Towers/Props) [Next Load]", &obj_sh)) {
              ms.enable_object_shadows.store(obj_sh ? 1u : 0u, std::memory_order_relaxed);
            }
            bool rep_sparse = ms.replace_sparse_retail_smd.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Replace Simplified Retail Shadow Meshes (<85% tris) [Next Load]",
                                &rep_sparse)) {
              ms.replace_sparse_retail_smd.store(rep_sparse ? 1u : 0u, std::memory_order_relaxed);
            }
            if (ImGui::IsItemHovered()) {
              ImGui::SetTooltip(
                  "Replaces simplified retail *_s.smd proxies (<85%% of FLVER0 opaque tris, e.g. "
                  "m060 hallways & rooftop decks) with exact 1:1 FLVER0 shadow geometry.");
            }
            bool prom_recv = ms.promote_shadow_receiver.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Also Promote Shadow Receiver (IsShadowDest) [Next Load]",
                                &prom_recv)) {
              ms.promote_shadow_receiver.store(prom_recv ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::TextDisabled(
                "Gate 1 Promoted: %u MapPieces, %u Objects",
                ms.promoted_map_parts.load(std::memory_order_relaxed),
                ms.promoted_obj_parts.load(std::memory_order_relaxed));
            ImGui::TextDisabled(
                "Gate 2 Synthesized: %u models (%u LODs, %u meshes, %u multi-bone, %u sparse)",
                ms.synth_models.load(std::memory_order_relaxed),
                ms.synth_lods.load(std::memory_order_relaxed),
                ms.synth_meshes.load(std::memory_order_relaxed),
                ms.synth_multibone_models.load(std::memory_order_relaxed),
                ms.replaced_sparse_smds.load(std::memory_order_relaxed));
            ImGui::TextDisabled(
                "Filtered: %u translucent, %u skinned | Failures: %u",
                ms.skipped_translucent_meshes.load(std::memory_order_relaxed),
                ms.skipped_skinned_meshes.load(std::memory_order_relaxed),
                ms.synth_failures.load(std::memory_order_relaxed));
          }
          SliderFloatWithRevert("Cascade 0 Split Scale", bridge->shadow_c0_split_scale,
                                defs.shadow_c0_split_scale.load(std::memory_order_relaxed), 0.25f,
                                2.00f, "%.2fx");
          SliderFloatWithRevert("Cascade Dist Scale", bridge->shadow_cascade_scale,
                                defs.shadow_cascade_scale.load(std::memory_order_relaxed), 1.0f,
                                4.0f, "%.2fx");
          SliderFloatWithRevert("Caster Extrusion (m)", bridge->shadow_caster_extrusion,
                                defs.shadow_caster_extrusion.load(std::memory_order_relaxed), 0.0f,
                                4000.0f, "%.0f m");
          ImGui::Separator();
          ImGui::TextUnformatted("Directional Shadow Bias");
          SliderFloatWithRevert("C0 Bias Scale", bridge->shadow_c0_bias_scale,
                                defs.shadow_c0_bias_scale.load(std::memory_order_relaxed), 0.00f,
                                2.00f, "%.2fx");
          SliderFloatWithRevert("C1+ Bias Scale", bridge->shadow_c1_bias_scale,
                                defs.shadow_c1_bias_scale.load(std::memory_order_relaxed), 0.00f,
                                2.00f, "%.2fx");
          SliderFloatWithRevert("Bias Param A Scale", bridge->shadow_param_a_scale,
                                defs.shadow_param_a_scale.load(std::memory_order_relaxed), 0.00f,
                                2.00f, "%.2fx");
          SliderFloatWithRevert("Bias Param B Scale", bridge->shadow_param_b_scale,
                                defs.shadow_param_b_scale.load(std::memory_order_relaxed), 0.00f,
                                2.00f, "%.2fx");
          SliderFloatWithRevert("GPU DepthBias Scale", bridge->shadow_gpu_depth_bias_scale,
                                defs.shadow_gpu_depth_bias_scale.load(std::memory_order_relaxed),
                                0.00f, 2.00f, "%.2fx");
          SliderFloatWithRevert("GPU SlopeBias Scale", bridge->shadow_gpu_slope_bias_scale,
                                defs.shadow_gpu_slope_bias_scale.load(std::memory_order_relaxed),
                                0.00f, 2.00f, "%.2fx");
          SliderFloatWithRevert("GPU SlopeBias Add", bridge->shadow_gpu_slope_bias_add,
                                defs.shadow_gpu_slope_bias_add.load(std::memory_order_relaxed),
                                -4.0f, 4.0f, "%+.2f");
          ImGui::Separator();
          ImGui::TextUnformatted("Shadow Softness & Contrast");
          int filter_mode = static_cast<int>(
              std::min(bridge->shadow_filter_mode.load(std::memory_order_relaxed), 2u));
          const char* filter_mode_items[] = {"Native 3x3 Bilinear",
                                             "HW 5x5 Tent PCF (Zero-Noise)",
                                             "NVIDIA PCSS (Soft)"};
          if (ImGui::Combo("Shadow Filter Mode", &filter_mode, filter_mode_items,
                           IM_ARRAYSIZE(filter_mode_items))) {
            bridge->shadow_filter_mode.store(static_cast<uint32_t>(filter_mode),
                                             std::memory_order_relaxed);
            bridge->shadow_pcss_enabled.store(filter_mode == 2 ? 1u : 0u,
                                              std::memory_order_relaxed);
          }
          if (filter_mode == 0) {
            bool pcf_sync_grid = bridge->shadow_pcf_sync_grid.load(std::memory_order_relaxed) != 0;
            if (ImGui::Checkbox("Sync 3x3 Bilinear Grid (Fix Sawtooth)", &pcf_sync_grid)) {
              bridge->shadow_pcf_sync_grid.store(pcf_sync_grid ? 1u : 0u,
                                                 std::memory_order_relaxed);
            }
          }
          if (filter_mode != 2) {
            SliderFloatWithRevert("PCF Softness", bridge->shadow_pcf_scale,
                                  defs.shadow_pcf_scale.load(std::memory_order_relaxed), 0.50f,
                                  2.50f, "%.2fx", 0,
                                  filter_mode == 1
                                      ? "HW 5x5 Tent radius scale (1.00x = crisp, 1.50x = softer)"
                                      : "1.00x = exact matched 3x3 bilinear tent");
          }
          SliderFloatWithRevert("Shadow Contrast / Darkness", bridge->shadow_darkness_scale,
                                defs.shadow_darkness_scale.load(std::memory_order_relaxed), 0.00f,
                                2.00f, "%.2fx");
          if (filter_mode == 2) {
            ImGui::Separator();
            ImGui::TextUnformatted("NVIDIA PCSS Soft Shadows");
            int pcss_quality = static_cast<int>(
                bridge->shadow_pcss_quality.load(std::memory_order_relaxed) != 0 ? 1u : 0u);
            const char* pcss_quality_items[] = {"Fast (8+12 HW PCF)", "Smooth (8+20 HW PCF)"};
            if (ImGui::Combo("PCSS Quality", &pcss_quality, pcss_quality_items,
                             IM_ARRAYSIZE(pcss_quality_items))) {
              bridge->shadow_pcss_quality.store(static_cast<uint32_t>(pcss_quality),
                                                std::memory_order_relaxed);
            }
            SliderFloatWithRevert("PCSS Light Size", bridge->shadow_pcss_light_size,
                                  defs.shadow_pcss_light_size.load(std::memory_order_relaxed),
                                  0.0005f, 0.0100f, "%.4f");
            SliderFloatWithRevert("PCSS Penumbra Scale", bridge->shadow_pcss_penumbra_scale,
                                  defs.shadow_pcss_penumbra_scale.load(std::memory_order_relaxed),
                                  0.01f, 1.00f);
            SliderFloatWithRevert("PCSS Max Penumbra", bridge->shadow_pcss_max_radius,
                                  defs.shadow_pcss_max_radius.load(std::memory_order_relaxed),
                                  0.0005f, 0.0150f, "%.4f");
            SliderFloatWithRevert("PCSS Blocker Bias", bridge->shadow_pcss_blocker_bias,
                                  defs.shadow_pcss_blocker_bias.load(std::memory_order_relaxed),
                                  0.0000f, 0.0050f, "%.5f");
          }
          const bool shadow_hook_active =
              bridge->shadow_hook_active.load(std::memory_order_relaxed) != 0;
          if (shadow_hook_active) {
            ImGui::Text("Vanilla Splits: %.1f / %.1f / %.1f / %.1f / %.1f",
                        bridge->shadow_orig_split0.load(std::memory_order_relaxed),
                        bridge->shadow_orig_split1.load(std::memory_order_relaxed),
                        bridge->shadow_orig_split2.load(std::memory_order_relaxed),
                        bridge->shadow_orig_split3.load(std::memory_order_relaxed),
                        bridge->shadow_orig_split4.load(std::memory_order_relaxed));
            ImGui::Text("Active Splits:  %.1f / %.1f / %.1f / %.1f / %.1f",
                        bridge->shadow_active_split0.load(std::memory_order_relaxed),
                        bridge->shadow_active_split1.load(std::memory_order_relaxed),
                        bridge->shadow_active_split2.load(std::memory_order_relaxed),
                        bridge->shadow_active_split3.load(std::memory_order_relaxed),
                        bridge->shadow_active_split4.load(std::memory_order_relaxed));
            ImGui::Text("Single-Cascade Shortcuts/Frame: %u (%s)",
                        bridge->shadow_single_cascade_last_frame.load(std::memory_order_relaxed),
                        force_4c ? "Bypassed" : "Active");
            ImGui::Text("Caster Extrusion: %.0f m -> %.0f m | Culled/Frame: %u",
                        bridge->shadow_orig_extrusion.load(std::memory_order_relaxed),
                        bridge->shadow_active_extrusion.load(std::memory_order_relaxed),
                        bridge->shadow_caster_culled_last_frame.load(std::memory_order_relaxed));
            ImGui::Text("CPU Bias Orig (C0/C1+/A/B): %.5f / %.5f / %.5f / %.5f",
                        bridge->shadow_orig_c0_bias.load(std::memory_order_relaxed),
                        bridge->shadow_orig_c1_bias.load(std::memory_order_relaxed),
                        bridge->shadow_orig_param_a.load(std::memory_order_relaxed),
                        bridge->shadow_orig_param_b.load(std::memory_order_relaxed));
            ImGui::Text("CPU Bias Active (C0/C1+): %.5f / %.5f",
                        bridge->shadow_active_c0_bias.load(std::memory_order_relaxed),
                        bridge->shadow_active_c1_bias.load(std::memory_order_relaxed));
            ImGui::Text("GPU Bias (Const/Slope): %.2f / %.2f",
                        bridge->shadow_gpu_orig_depth_bias.load(std::memory_order_relaxed),
                        bridge->shadow_gpu_orig_slope_bias.load(std::memory_order_relaxed));
            ImGui::Text("Shadow Darkness (c73): %.2f -> %.2f",
                        bridge->shadow_orig_darkness.load(std::memory_order_relaxed),
                        bridge->shadow_active_darkness.load(std::memory_order_relaxed));
            ImGui::Text("PCF Bilinear Grid: %.0f -> %.0f",
                        bridge->shadow_orig_pcf_grid_freq.load(std::memory_order_relaxed),
                        bridge->shadow_active_pcf_grid_freq.load(std::memory_order_relaxed));
          } else {
            ImGui::TextDisabled("Shadow Hook: Waiting for 3D scene...");
          }
          ImGui::PopID();
        }

        if (ImGui::CollapsingHeader("Contact Shadows (Experimental)")) {
          ImGui::PushID("contact_shadows");
          bool cs_enabled = bridge->contact_shadow_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Contact Shadows", &cs_enabled)) {
            bridge->contact_shadow_enabled.store(cs_enabled ? 1u : 0u, std::memory_order_relaxed);
          }
          SliderFloatWithRevert("Strength", bridge->contact_shadow_strength,
                                defs.contact_shadow_strength.load(std::memory_order_relaxed), 0.0f,
                                1.0f);
          SliderFloatWithRevert("Ray Length (m)", bridge->contact_shadow_length,
                                defs.contact_shadow_length.load(std::memory_order_relaxed), 0.5f,
                                15.0f);
          SliderFloatWithRevert("Dist Scale", bridge->contact_shadow_dist_scale,
                                defs.contact_shadow_dist_scale.load(std::memory_order_relaxed),
                                0.0f, 0.10f, "%.3f");
          SliderFloatWithRevert("Thickness (m)", bridge->contact_shadow_thickness,
                                defs.contact_shadow_thickness.load(std::memory_order_relaxed),
                                0.05f, 2.5f);
          SliderFloatWithRevert("Depth Bias (m)", bridge->contact_shadow_bias,
                                defs.contact_shadow_bias.load(std::memory_order_relaxed), 0.005f,
                                0.25f, "%.3f");
          SliderIntWithRevert("Steps", bridge->contact_shadow_steps,
                              defs.contact_shadow_steps.load(std::memory_order_relaxed), 8, 32);
          bool cs_flip_sun = bridge->contact_shadow_flip_sun.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Flip Sun Dir", &cs_flip_sun)) {
            bridge->contact_shadow_flip_sun.store(cs_flip_sun ? 1u : 0u, std::memory_order_relaxed);
          }
          const bool sun_locked = bridge->sun_dir_locked.load(std::memory_order_relaxed) != 0;
          if (sun_locked) {
            const float sx = bridge->sun_dir_world_x.load(std::memory_order_relaxed);
            const float sy = bridge->sun_dir_world_y.load(std::memory_order_relaxed);
            const float sz = bridge->sun_dir_world_z.load(std::memory_order_relaxed);
            const bool cs_applied =
                bridge->contact_shadow_applied.load(std::memory_order_relaxed) != 0;
            ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                               "Sun Dir: Locked (%.2f, %.2f, %.2f) | %s", sx, sy, sz,
                               cs_applied ? "Applied" : "Idle");
          } else {
            ImGui::TextDisabled("Sun Dir: Searching...");
          }
          ImGui::PopID();
        }
        ImGui::EndTabItem();
      }

      // ==================== MISC EFFECTS ====================
      if (ImGui::BeginTabItem("Misc Effects")) {
        ImGui::PushID("motion_blur");
        if (ImGui::CollapsingHeader("Mesh LOD & Pop-In", ImGuiTreeNodeFlags_DefaultOpen)) {
          auto& lod_state = GetMeshLodState();
          bool disable_mesh_lod = lod_state.disable_mesh_lod.load(std::memory_order_relaxed) != 0u;
          if (ImGui::Checkbox("Disable Mesh LODs & Pop-In (Main + Reflections)",
                              &disable_mesh_lod)) {
            lod_state.disable_mesh_lod.store(disable_mesh_lod ? 1u : 0u,
                                             std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Forces main & reflection model slots (0, 1) to LOD 0 (with fallback to lowest "
                "existing LOD 1..3 if LOD 0 is null) and disables distance pop-out. Also prevents "
                "LOD1/LOD2 low-res _l texture swaps and Bumpmap->Default shader downgrades.");
          }
          bool disable_shadow_lod =
              lod_state.disable_shadow_lod.load(std::memory_order_relaxed) != 0u;
          if (ImGui::Checkbox("Disable Shadow Mesh LODs & Pop-In", &disable_shadow_lod)) {
            lod_state.disable_shadow_lod.store(disable_shadow_lod ? 1u : 0u,
                                               std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Forces shadow caster slot (slot 3) to highest existing LOD (0 with null-LOD0 "
                "fallback) and disables shadow-slot distance pop-out.");
          }
          ImGui::Text("LOD Overrides/Frame: Main/Refl %u | Shadow %u | Non-LOD0 Fallback %u",
                      lod_state.main_override_last_frame.load(std::memory_order_relaxed),
                      lod_state.shadow_override_last_frame.load(std::memory_order_relaxed),
                      lod_state.fallback_non_lod0_last_frame.load(std::memory_order_relaxed));
        }

        if (ImGui::CollapsingHeader("Motion Blur", ImGuiTreeNodeFlags_DefaultOpen)) {
          bool disable_mb = bridge->disable_motion_blur.load(std::memory_order_relaxed) != 0;
          bool disable_zb = bridge->disable_zoom_blur.load(std::memory_order_relaxed) != 0;
          bool disable_sb = bridge->disable_sfx_blur.load(std::memory_order_relaxed) != 0;
          bool disable_all_mb = disable_mb && disable_zb && disable_sb;
          if (ImGui::Checkbox("Disable All Motion Blur", &disable_all_mb)) {
            const uint32_t val = disable_all_mb ? 1u : 0u;
            bridge->disable_motion_blur.store(val, std::memory_order_relaxed);
            bridge->disable_zoom_blur.store(val, std::memory_order_relaxed);
            bridge->disable_sfx_blur.store(val, std::memory_order_relaxed);
            disable_mb = disable_zb = disable_sb = disable_all_mb;
          }
          ImGui::Indent();
          const bool display_upscaling_mb =
              bridge->rubicon_sr_upscale_active.load(std::memory_order_relaxed) != 0u;
          if (ImGui::Checkbox("Camera Motion Blur (CameraBlur)", &disable_mb)) {
            bridge->disable_motion_blur.store(disable_mb ? 1u : 0u, std::memory_order_relaxed);
          }
          if (display_upscaling_mb && !disable_mb) {
            ImGui::SameLine();
            ImGui::TextColored(ImVec4(0.95f, 0.78f, 0.35f, 1.0f),
                               "(Auto-disabled by Display Upscaling)");
            if (ImGui::IsItemHovered()) {
              ImGui::SetTooltip(
                  "CameraBlur runs before post-tonemap Display Upscaling (XeSS / FSR / DLSS / "
                  "RUBICON-SR), which causes recursive temporal smear. It is automatically "
                  "suppressed in upscaled modes (still available in Native AA / Off).");
            }
          }
          if (ImGui::Checkbox("Boost Radial Blur (ZoomBlur)", &disable_zb)) {
            bridge->disable_zoom_blur.store(disable_zb ? 1u : 0u, std::memory_order_relaxed);
          }
          if (ImGui::Checkbox("SFX Radial/Boost Blur (Sfx_Blur)", &disable_sb)) {
            bridge->disable_sfx_blur.store(disable_sb ? 1u : 0u, std::memory_order_relaxed);
          }
          ImGui::Unindent();
        }

        if (ImGui::CollapsingHeader("Depth of Field", ImGuiTreeNodeFlags_DefaultOpen)) {
          bool disable_dof = bridge->disable_dof.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Disable Depth of Field (DoF + Mirage)", &disable_dof)) {
            bridge->disable_dof.store(disable_dof ? 1u : 0u, std::memory_order_relaxed);
          }
        }

        if (ImGui::CollapsingHeader("Film Grain", ImGuiTreeNodeFlags_DefaultOpen)) {
          bool disable_fg = bridge->disable_film_grain.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Disable Film Grain (OldFilm Noise)", &disable_fg)) {
            bridge->disable_film_grain.store(disable_fg ? 1u : 0u, std::memory_order_relaxed);
          }
          if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip(
                "Disables the OldFilm film grain overlay (PS c69.z) in HDR_FinalScenePassMulti* "
                "with mean-exposure compensation (PS c71/c72) to preserve original brightness "
                "and color grading.");
          }
        }

        ImGui::Separator();
        ImGui::Text("Suppressed/Frame: Cam %u | Zoom %u | Sfx %u | DoF %u | Grain %u",
                    bridge->motion_blur_draws_suppressed.load(std::memory_order_relaxed),
                    bridge->zoom_blur_draws_suppressed.load(std::memory_order_relaxed),
                    bridge->sfx_blur_draws_suppressed.load(std::memory_order_relaxed),
                    bridge->dof_draws_suppressed.load(std::memory_order_relaxed),
                    bridge->film_grain_draws_suppressed.load(std::memory_order_relaxed));
        ImGui::PopID();
        ImGui::EndTabItem();
      }

      // ==================== DEBUG ====================
      if (ImGui::BeginTabItem("Debug")) {
        if (ImGui::Combo("Debug View", &debug_view, kDebugViewNames.data(),
                         static_cast<int>(kDebugViewNames.size()))) {
          bridge->debug_view.store(static_cast<uint32_t>(debug_view), std::memory_order_relaxed);
          if ((debug_view == 10 || debug_view == 13 || debug_view == 15 || debug_view == 18 ||
               debug_view == 21 || debug_view == 26) &&
              bridge->split_pos.load(std::memory_order_relaxed) >= 0.99f) {
            bridge->split_pos.store(0.5f, std::memory_order_relaxed);
          }
        }
        ImGui::SameLine();
        ImGui::TextDisabled("(F8 to cycle)");

        SliderFloatWithRevert("Split Wipe", bridge->split_pos,
                              defs.split_pos.load(std::memory_order_relaxed), 0.0f, 1.0f);

        if (debug_view == 14) {
          int vf_diag = static_cast<int>(bridge->volfog_debug_mode.load(std::memory_order_relaxed));
          if (vf_diag < 0 || vf_diag >= static_cast<int>(kVolFogDiagNames.size())) {
            vf_diag = 0;
          }
          if (ImGui::Combo("VolFog Diag", &vf_diag, kVolFogDiagNames.data(),
                           static_cast<int>(kVolFogDiagNames.size()))) {
            bridge->volfog_debug_mode.store(static_cast<uint32_t>(vf_diag),
                                            std::memory_order_relaxed);
          }
          const uint32_t t_csm = bridge->volfog_csm_status.load(std::memory_order_relaxed);
          const uint32_t t_proj = bridge->volfog_csm_proj_ok.load(std::memory_order_relaxed);
          const uint32_t t_reg = bridge->volfog_cam_reg.load(std::memory_order_relaxed);
          const float t_cx = bridge->volfog_cam_x.load(std::memory_order_relaxed);
          const float t_cy = bridge->volfog_cam_y.load(std::memory_order_relaxed);
          const float t_cz = bridge->volfog_cam_z.load(std::memory_order_relaxed);
          const float t_sfwd = bridge->volfog_sun_fwd.load(std::memory_order_relaxed);
          const char* t_csm_str = (t_csm == 1u)   ? "LiveGPU"
                                  : (t_csm == 4u) ? "LiveCPU"
                                  : (t_csm == 2u) ? "Cached"
                                  : (t_csm == 3u) ? "NoAtlas"
                                                  : "None";
          const ImVec4 status_col = (t_proj != 0u && (t_reg == 8u || t_reg == 999u))
                                        ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f)
                                        : ImVec4(1.0f, 0.45f, 0.25f, 1.0f);
          char t_reg_buf[16];
          if (t_reg == 999u) {
            std::snprintf(t_reg_buf, sizeof(t_reg_buf), "CPU");
          } else {
            std::snprintf(t_reg_buf, sizeof(t_reg_buf), "c%u", t_reg);
          }
          ImGui::TextColored(status_col,
                             "CSM: %s | Proj: %s | Reg: %s | Cam (%.0f,%.0f,%.0f) | SunFwd %.2f",
                             t_csm_str, t_proj ? "OK" : "MISS", t_reg_buf, t_cx, t_cy, t_cz,
                             t_sfwd);
        }

        ImGui::Separator();
        ImGui::TextUnformatted("Depth & Camera Planes");
        int depth_mode =
            static_cast<int>(bridge->depth_reversed_mode.load(std::memory_order_relaxed));
        if (depth_mode < 0 || depth_mode >= static_cast<int>(kDepthZModeNames.size())) {
          depth_mode = 0;
        }
        if (ImGui::Combo("Depth Z Mode", &depth_mode, kDepthZModeNames.data(),
                         static_cast<int>(kDepthZModeNames.size()))) {
          bridge->depth_reversed_mode.store(static_cast<uint32_t>(depth_mode),
                                            std::memory_order_relaxed);
        }
        const bool detected_reversed =
            bridge->detected_reversed_z.load(std::memory_order_relaxed) != 0;
        ImGui::Text("Auto-Detected Z: %s", detected_reversed ? "Reversed-Z" : "Standard-Z");

        bool auto_planes = bridge->auto_camera_planes.load(std::memory_order_relaxed) != 0;
        if (ImGui::Checkbox("Auto Camera Planes", &auto_planes)) {
          bridge->auto_camera_planes.store(auto_planes ? 1u : 0u, std::memory_order_relaxed);
        }
        const bool pair_locked = bridge->camera_pair_locked.load(std::memory_order_relaxed) != 0;
        const float auto_near = bridge->auto_near.load(std::memory_order_relaxed);
        const float auto_far = bridge->auto_far.load(std::memory_order_relaxed);
        const float auto_vfov = bridge->auto_vfov_deg.load(std::memory_order_relaxed);
        const uint32_t locked_reg = bridge->active_matrix_reg.load(std::memory_order_relaxed);
        if (pair_locked) {
          ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                             "Locked: c%u | Near %.2f | Far %.0f | VFOV %.1f", locked_reg,
                             auto_near, auto_far, auto_vfov);
        } else {
          ImGui::TextDisabled("Unlocked | Near %.2f | Far %.0f | VFOV %.1f", auto_near, auto_far,
                              auto_vfov);
        }

        DragFloatWithRevert("Near", bridge->depth_near,
                            defs.depth_near.load(std::memory_order_relaxed), 0.05f, 0.01f, 100.0f);
        DragFloatWithRevert("Far", bridge->depth_far,
                            defs.depth_far.load(std::memory_order_relaxed), 10.0f, 1.0f, 100000.0f,
                            "%.1f");
        SliderFloatWithRevert("Vis Scale", bridge->depth_vis_scale,
                              defs.depth_vis_scale.load(std::memory_order_relaxed), 1.0f, 2000.0f,
                              "%.1f", ImGuiSliderFlags_Logarithmic);

        bool decode_7e3 = bridge->decode_scene_7e3.load(std::memory_order_relaxed) != 0;
        if (ImGui::Checkbox("Decode 7e3 HDR (View 6)", &decode_7e3)) {
          bridge->decode_scene_7e3.store(decode_7e3 ? 1u : 0u, std::memory_order_relaxed);
        }
        SliderFloatWithRevert("Shadow Map Contrast (View 5)", bridge->shadow_contrast,
                              defs.shadow_contrast.load(std::memory_order_relaxed), 1.0f, 100.0f,
                              "%.1f");

        ImGui::Separator();
        ImGui::TextUnformatted("3D Grid / Camera Matrix");
        const uint32_t cand_count =
            bridge->matrix_candidate_count.load(std::memory_order_relaxed);
        const int max_cand = cand_count > 0 ? static_cast<int>(cand_count - 1) : 0;
        SliderIntWithRevert("Matrix Candidate", bridge->matrix_candidate_index,
                            defs.matrix_candidate_index.load(std::memory_order_relaxed), 0,
                            max_cand);
        const uint32_t active_reg = bridge->active_matrix_reg.load(std::memory_order_relaxed);
        const bool active_valid = bridge->active_matrix_valid.load(std::memory_order_relaxed) != 0;
        ImGui::Text("Active Matrix: VS c%u (%s, %u candidates)", active_reg,
                    active_valid ? "Valid" : "None", cand_count);

        bool transpose = bridge->matrix_transpose.load(std::memory_order_relaxed) != 0;
        if (ImGui::Checkbox("Transpose Matrix", &transpose)) {
          bridge->matrix_transpose.store(transpose ? 1u : 0u, std::memory_order_relaxed);
        }

        SliderFloatWithRevert("Grid Scale", bridge->grid_scale,
                              defs.grid_scale.load(std::memory_order_relaxed), 0.5f, 200.0f,
                              "%.1f", ImGuiSliderFlags_Logarithmic);

        ImGui::Separator();
        if (ImGui::Button("Dump Frame Passes (F9)")) {
          bridge->request_frame_dump.store(1u, std::memory_order_relaxed);
        }
        const uint32_t dumps_written = bridge->dump_completed_count.load(std::memory_order_relaxed);
        ImGui::Text("Dumps written: %u (out/acfa_frame_dump.txt)", dumps_written);

        ImGui::Separator();
        if (ImGui::CollapsingHeader("Live Telemetry", ImGuiTreeNodeFlags_DefaultOpen)) {
          const uint64_t frame_idx = bridge->frame_index.load(std::memory_order_relaxed);
          const uint32_t draws = bridge->draws_this_frame.load(std::memory_order_relaxed);
          const uint32_t resolves = bridge->resolves_this_frame.load(std::memory_order_relaxed);
          const uint32_t depth_addr = bridge->scene_depth_addr.load(std::memory_order_relaxed);
          const uint32_t depth_w = bridge->scene_depth_w.load(std::memory_order_relaxed);
          const uint32_t depth_h = bridge->scene_depth_h.load(std::memory_order_relaxed);
          const uint32_t depth_fmt = bridge->scene_depth_fmt.load(std::memory_order_relaxed);
          const uint32_t color_addr = bridge->scene_color_addr.load(std::memory_order_relaxed);
          const uint32_t color_w = bridge->scene_color_w.load(std::memory_order_relaxed);
          const uint32_t color_h = bridge->scene_color_h.load(std::memory_order_relaxed);
          const uint32_t color_fmt = bridge->scene_color_fmt.load(std::memory_order_relaxed);
          const uint32_t s0_addr = bridge->shadow0_addr.load(std::memory_order_relaxed);
          const uint32_t s0_w = bridge->shadow0_w.load(std::memory_order_relaxed);
          const uint32_t s0_h = bridge->shadow0_h.load(std::memory_order_relaxed);
          const uint32_t s1_addr = bridge->shadow1_addr.load(std::memory_order_relaxed);
          const uint32_t s1_w = bridge->shadow1_w.load(std::memory_order_relaxed);
          const uint32_t s1_h = bridge->shadow1_h.load(std::memory_order_relaxed);

          ImGui::Text("Frame #: %llu", static_cast<unsigned long long>(frame_idx));
          ImGui::Text("Draws / Resolves: %u / %u", draws, resolves);
          ImGui::Text("Scene Depth: 0x%08X %ux%u fmt %u", depth_addr, depth_w, depth_h, depth_fmt);
          ImGui::Text("Scene Color: 0x%08X %ux%u fmt %u", color_addr, color_w, color_h, color_fmt);
          ImGui::Text("Shadow 0: 0x%08X %ux%u", s0_addr, s0_w, s0_h);
          ImGui::Text("Shadow 1: 0x%08X %ux%u", s1_addr, s1_w, s1_h);
          if (bridge->rubicon_aa_enabled.load(std::memory_order_relaxed) != 0) {
            const bool sr_up =
                bridge->rubicon_sr_upscale_active.load(std::memory_order_relaxed) != 0;
            const bool aa_app =
                bridge->rubicon_aa_applied_this_frame.load(std::memory_order_relaxed) != 0;
            const uint32_t in_w = bridge->rubicon_aa_width.load(std::memory_order_relaxed);
            const uint32_t in_h = bridge->rubicon_aa_height.load(std::memory_order_relaxed);
            const uint32_t out_w = bridge->rubicon_sr_out_width.load(std::memory_order_relaxed);
            const uint32_t out_h = bridge->rubicon_sr_out_height.load(std::memory_order_relaxed);
            const uint32_t dyn_draws = bridge->rubicon_sr_dyn_draws.load(std::memory_order_relaxed);
            const bool pre_hud =
                bridge->rubicon_sr_pre_hud_captured.load(std::memory_order_relaxed) != 0;
            ImGui::Text("RUBICON-SR: %s %ux%u->%ux%u | DynMVs: %u | PreHUD: %s",
                        aa_app ? (sr_up ? "Upscale" : "NativeAA") : "Idle", in_w, in_h, out_w,
                        out_h, dyn_draws, pre_hud ? "Yes" : "No");
          }
        }
        ImGui::EndTabItem();
      }
      if (ImGui::BeginTabItem("Profiler")) {
        const float gpu_avg = bridge->gpu_frame_ms_avg.load(std::memory_order_relaxed);
        const float gpu_p95 = bridge->gpu_frame_ms_p95.load(std::memory_order_relaxed);
        const float eng_tot = bridge->perf_engine_total_ms.load(std::memory_order_relaxed);
        const float fx_tot = bridge->perf_fx_total_ms.load(std::memory_order_relaxed);
        const float wall_ms = bridge->perf_cpu_frame_ms.load(std::memory_order_relaxed);
        const float cmd_ms = bridge->perf_cpu_cmd_proc_ms.load(std::memory_order_relaxed);
        const float wait_ms = bridge->perf_cpu_fence_wait_ms.load(std::memory_order_relaxed);
        const uint32_t draws = bridge->draws_this_frame.load(std::memory_order_relaxed);
        const uint32_t resolves = bridge->resolves_this_frame.load(std::memory_order_relaxed);
        const uint32_t subs = bridge->perf_submissions_per_frame.load(std::memory_order_relaxed);
        const uint32_t stalls = bridge->perf_fence_stalls_per_frame.load(std::memory_order_relaxed);
        const uint32_t rbs = bridge->perf_readbacks_per_frame.load(std::memory_order_relaxed);
        const uint32_t oqs =
            bridge->perf_occlusion_queries_per_frame.load(std::memory_order_relaxed);
        const uint32_t barriers = bridge->perf_barriers_per_frame.load(std::memory_order_relaxed);
        const uint32_t msaa = bridge->perf_msaa_samples.load(std::memory_order_relaxed);
        const uint32_t iw = bridge->perf_internal_w.load(std::memory_order_relaxed);
        const uint32_t ih = bridge->perf_internal_h.load(std::memory_order_relaxed);
        const bool valid = bridge->perf_profiler_valid.load(std::memory_order_relaxed) != 0u;

        if (!valid) {
          ImGui::TextDisabled("Waiting for GPU timestamp frames...");
        } else {
          constexpr float kBudget60 = 16.6667f;
          const ImVec4 budget_col = (gpu_p95 < 13.0f)
                                        ? ImVec4(0.35f, 0.95f, 0.45f, 1.0f)
                                        : ((gpu_p95 < 15.5f)
                                               ? ImVec4(0.95f, 0.85f, 0.25f, 1.0f)
                                               : ImVec4(1.0f, 0.35f, 0.30f, 1.0f));
          ImGui::TextColored(budget_col, "GPU Avg: %.2f ms | P95: %.2f ms (%.0f%% of 16.67 ms)",
                             gpu_avg, gpu_p95, gpu_p95 / kBudget60 * 100.0f);
          ImGui::Text("Frame Wall: %.2f ms (%.1f FPS) | Internal: %ux%u | MSAA: %ux", wall_ms,
                      wall_ms > 0.01f ? 1000.0f / wall_ms : 0.0f, iw, ih, msaa);
          ImGui::Text("Engine GPU: %.2f ms | Visual FX GPU: %.2f ms", eng_tot, fx_tot);
          ImGui::Text("CPU CmdProc: %.2f ms | Fence Wait: %.2f ms", cmd_ms, wait_ms);
          ImGui::Text(
              "Draws: %u | Resolves: %u | Sub: %u | Stalls: %u | RB: %u | OccQ: %u | Bar: %u",
              draws, resolves, subs, stalls, rbs, oqs, barriers);
          {
            const bool can_single_tile =
                bridge->xenos_disable_2x_msaa.load(std::memory_order_relaxed) != 0u;
            bool st_en = bridge->single_tile_enabled.load(std::memory_order_relaxed) != 0u;
            if (!can_single_tile) {
              ImGui::BeginDisabled();
            }
            if (ImGui::Checkbox("Single-Tile 1280x720 (Skip 2-Tile Predication)", &st_en)) {
              bridge->single_tile_enabled.store(st_en ? 1u : 0u, std::memory_order_relaxed);
            }
            if (!can_single_tile) {
              ImGui::EndDisabled();
            }
            ImGui::SameLine();
            const uint32_t bt_calls =
                bridge->perf_begin_tiling_last_frame.load(std::memory_order_relaxed);
            const uint32_t bt_rects =
                bridge->perf_begin_tiling_last_rects.load(std::memory_order_relaxed);
            const uint32_t bt_w = bridge->perf_begin_tiling_last_w.load(std::memory_order_relaxed);
            const uint32_t bt_h = bridge->perf_begin_tiling_last_h.load(std::memory_order_relaxed);
            ImGui::TextDisabled("BeginTiling/f: %u (%ux %ux%u)", bt_calls, bt_rects, bt_w, bt_h);
          }
          {
            bool hb_en = bridge->host_resolve_bypass_enabled.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Host-to-Host Resolve Bypass (Wave 2)", &hb_en)) {
              bridge->host_resolve_bypass_enabled.store(hb_en ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            ImGui::TextDisabled(
                "ResByp:%u (Copy:%u CS:%u) FB:%u | TexHit:%u Miss:%u",
                bridge->perf_host_resolve_bypasses.load(std::memory_order_relaxed),
                bridge->perf_host_resolve_copy_count.load(std::memory_order_relaxed),
                bridge->perf_host_resolve_cs_count.load(std::memory_order_relaxed),
                bridge->perf_host_resolve_fallbacks.load(std::memory_order_relaxed),
                bridge->perf_host_tex_bypass_hits.load(std::memory_order_relaxed),
                bridge->perf_host_tex_bypass_misses.load(std::memory_order_relaxed));
          }
          {
            bool zp_en = bridge->zprepass_enabled.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Host Z-Prepass (Wave 3)", &zp_en)) {
              bridge->zprepass_enabled.store(zp_en ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            bool sm_en = bridge->shadow_mask_enabled.load(std::memory_order_relaxed) != 0u;
            if (!zp_en) {
              ImGui::BeginDisabled();
            }
            if (ImGui::Checkbox("8x8 Shadow Mask", &sm_en)) {
              bridge->shadow_mask_enabled.store(sm_en ? 1u : 0u, std::memory_order_relaxed);
            }
            if (!zp_en) {
              ImGui::EndDisabled();
            }
            ImGui::SameLine();
            ImGui::TextDisabled(
                "ZPre:%u/%u Fl:%u | Mask:%s",
                bridge->perf_zprepass_draws.load(std::memory_order_relaxed),
                bridge->perf_zprepass_replayed.load(std::memory_order_relaxed),
                bridge->perf_zprepass_flushes.load(std::memory_order_relaxed),
                bridge->perf_shadow_mask_active.load(std::memory_order_relaxed) ? "ON" : "OFF");
          }
          {
            bool fr_en = bridge->volfog_froxel_enabled.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("3D Froxel VolFog (Wave 4)", &fr_en)) {
              bridge->volfog_froxel_enabled.store(fr_en ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            bool gi_cb = bridge->gi_checkerboard_enabled.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("120Hz Checkerboard GI", &gi_cb)) {
              bridge->gi_checkerboard_enabled.store(gi_cb ? 1u : 0u, std::memory_order_relaxed);
            }
            ImGui::SameLine();
            ImGui::TextDisabled(
                "Froxel:%s",
                bridge->perf_volfog_froxel_active.load(std::memory_order_relaxed) ? "ON" : "OFF");
          }
          {
            bool pr_half =
                bridge->planar_reflection_half_res.load(std::memory_order_relaxed) != 0u;
            if (ImGui::Checkbox("Half-Res Planar Reflections (640x360 guest, game restart)",
                                &pr_half)) {
              bridge->planar_reflection_half_res.store(pr_half ? 1u : 0u,
                                                       std::memory_order_relaxed);
            }
            const uint32_t pr_w =
                bridge->planar_reflection_active_w.load(std::memory_order_relaxed);
            const uint32_t pr_h =
                bridge->planar_reflection_active_h.load(std::memory_order_relaxed);
            if (pr_w > 0u && pr_h > 0u) {
              ImGui::SameLine();
              const uint32_t host_pr_w = (iw > 0u) ? ((pr_w * iw) / 1280u) : pr_w;
              const uint32_t host_pr_h = (ih > 0u) ? ((pr_h * ih) / 720u) : pr_h;
              ImGui::TextDisabled("Active: %ux%u (%ux%u host)", pr_w, pr_h, host_pr_w, host_pr_h);
            }
          }
          const uint32_t rb_addr = bridge->perf_last_rb_addr.load(std::memory_order_relaxed);
          if (rb_addr != 0u) {
            ImGui::TextDisabled("Last RB: 0x%08X (%ux%u)", rb_addr,
                                bridge->perf_last_rb_w.load(std::memory_order_relaxed),
                                bridge->perf_last_rb_h.load(std::memory_order_relaxed));
          }
          if (bridge->pso_cache_active.load(std::memory_order_relaxed) != 0) {
            const uint32_t pso_hits = bridge->pso_cache_hits.load(std::memory_order_relaxed);
            const uint32_t pso_misses = bridge->pso_cache_misses.load(std::memory_order_relaxed);
            const uint32_t pso_stored = bridge->pso_cache_stored.load(std::memory_order_relaxed);
            const double pso_mb =
                static_cast<double>(bridge->pso_cache_file_bytes.load(std::memory_order_relaxed)) /
                (1024.0 * 1024.0);
            ImGui::Text("PSO Library: Active | Hits: %u | Compiled: %u | New Stored: %u (%.2f MB)",
                        pso_hits, pso_misses, pso_stored, pso_mb);
          }

          // Automatic bottleneck warnings
          const ImVec4 warn_col(1.0f, 0.65f, 0.20f, 1.0f);
          if (wait_ms > 1.0f) {
            ImGui::TextColored(warn_col, "! High GPU Fence Wait (%.2f ms) — CPU stalling on GPU",
                               wait_ms);
          }
          if (subs > 2u) {
            ImGui::TextColored(warn_col, "! %u submissions/frame (extra flushes / stalls)", subs);
          }
          if (oqs > 0u) {
            ImGui::TextColored(warn_col, "! %u occlusion queries/frame (causes mid-frame flush!)",
                               oqs);
          }
          if (rbs > 0u) {
            ImGui::TextColored(warn_col, "! %u EDRAM readbacks/frame (GPU->CPU copy cost)", rbs);
          }
          if (msaa > 1u) {
            ImGui::TextColored(warn_col, "! Native 2x MSAA active (doubles RT0+GBuf fillrate)");
          }
          if (gpu_p95 > 15.5f) {
            ImGui::TextColored(ImVec4(1.0f, 0.35f, 0.30f, 1.0f),
                               "! GPU P95 near/over 60 FPS budget (%.2f ms)", gpu_p95);
          }

          ImGui::Separator();
          if (ImGui::Button("Dump Profile Snapshot")) {
            bridge->request_perf_dump.store(1u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          bool show_mini = bridge->perf_show_mini_hud.load(std::memory_order_relaxed) != 0u;
          if (ImGui::Checkbox("Show Mini Perf HUD", &show_mini)) {
            bridge->perf_show_mini_hud.store(show_mini ? 1u : 0u, std::memory_order_relaxed);
          }
          ImGui::SameLine();
          ImGui::Checkbox("Show 0.00ms", &show_inactive_passes_);
          const uint32_t pdumps =
              bridge->perf_dump_completed_count.load(std::memory_order_relaxed);
          ImGui::TextDisabled("Snapshots written: %u (out/acfa_perf_profile.txt)", pdumps);

          auto draw_pass_table = [&](const char* table_id, uint32_t start_idx, uint32_t end_idx) {
            std::vector<uint32_t> order;
            order.reserve(end_idx - start_idx);
            for (uint32_t i = start_idx; i < end_idx; ++i) {
              const float avg = bridge->perf_pass_avg_ms[i].load(std::memory_order_relaxed);
              if (show_inactive_passes_ || avg >= 0.005f) {
                order.push_back(i);
              }
            }
            std::sort(order.begin(), order.end(), [bridge](uint32_t a, uint32_t b) {
              return bridge->perf_pass_avg_ms[a].load(std::memory_order_relaxed) >
                     bridge->perf_pass_avg_ms[b].load(std::memory_order_relaxed);
            });
            if (ImGui::BeginTable(table_id, 5,
                                  ImGuiTableFlags_RowBg | ImGuiTableFlags_BordersInnerV |
                                      ImGuiTableFlags_SizingFixedFit)) {
              ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch);
              ImGui::TableSetupColumn("Avg", ImGuiTableColumnFlags_WidthFixed, 54.0f);
              ImGui::TableSetupColumn("Max", ImGuiTableColumnFlags_WidthFixed, 54.0f);
              ImGui::TableSetupColumn("%60", ImGuiTableColumnFlags_WidthFixed, 44.0f);
              ImGui::TableSetupColumn("Load", ImGuiTableColumnFlags_WidthFixed, 76.0f);
              ImGui::TableHeadersRow();
              for (uint32_t idx : order) {
                const float avg = bridge->perf_pass_avg_ms[idx].load(std::memory_order_relaxed);
                const float mx = bridge->perf_pass_max_ms[idx].load(std::memory_order_relaxed);
                const float pct = avg / kBudget60 * 100.0f;
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::TextUnformatted(rex::gpu::AcfaPerfPassName(idx));
                ImGui::TableSetColumnIndex(1);
                ImGui::Text("%.2f", avg);
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("%.2f", mx);
                ImGui::TableSetColumnIndex(3);
                ImGui::Text("%.0f%%", pct);
                ImGui::TableSetColumnIndex(4);
                ImGui::ProgressBar(std::clamp(avg / kBudget60, 0.0f, 1.0f), ImVec2(72.0f, 12.0f),
                                   "");
              }
              ImGui::EndTable();
            }
          };

          ImGui::Separator();
          if (ImGui::CollapsingHeader("Visual Effects GPU Cost", ImGuiTreeNodeFlags_DefaultOpen)) {
            draw_pass_table("##fx_perf_tbl", rex::gpu::kAcfaPerfFxStart,
                            rex::gpu::kAcfaPerfPassCount);
          }
          if (ImGui::CollapsingHeader("Game Engine GPU Cost", ImGuiTreeNodeFlags_DefaultOpen)) {
            draw_pass_table("##eng_perf_tbl", 0u, rex::gpu::kAcfaPerfFxStart);
          }
        }
        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }

    ImGui::End();
    return open;
  }

 private:
  rex::ui::IUISystem& ui_;
  std::string status_msg_;
  bool status_ok_ = true;
  bool show_inactive_passes_ = false;
};

class AcfaMiniPerfHudOverlay final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    AcfaFoundationBridge* bridge = GetBridge();
    if (!bridge || bridge->perf_show_mini_hud.load(std::memory_order_relaxed) == 0u ||
        bridge->perf_profiler_valid.load(std::memory_order_relaxed) == 0u) {
      return false;
    }
    const ImVec2 pos(io.DisplaySize.x - 12.0f, 12.0f);
    ImGui::SetNextWindowPos(pos, ImGuiCond_Always, ImVec2(1.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.72f);
    const ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoNav | ImGuiWindowFlags_NoInputs;
    if (!ImGui::Begin("##acfa_mini_perf_hud", nullptr, flags)) {
      ImGui::End();
      return false;
    }
    const float gpu_avg = bridge->gpu_frame_ms_avg.load(std::memory_order_relaxed);
    const float eng_tot = bridge->perf_engine_total_ms.load(std::memory_order_relaxed);
    const float fx_tot = bridge->perf_fx_total_ms.load(std::memory_order_relaxed);
    const float wall_ms = bridge->perf_cpu_frame_ms.load(std::memory_order_relaxed);
    const float wait_ms = bridge->perf_cpu_fence_wait_ms.load(std::memory_order_relaxed);
    const uint32_t subs = bridge->perf_submissions_per_frame.load(std::memory_order_relaxed);
    const uint32_t rbs = bridge->perf_readbacks_per_frame.load(std::memory_order_relaxed);
    const uint32_t oqs = bridge->perf_occlusion_queries_per_frame.load(std::memory_order_relaxed);
    ImGui::Text("GPU: %.2f ms (Eng %.2f | FX %.2f)", gpu_avg, eng_tot, fx_tot);
    ImGui::Text("Wall: %.2f ms (%.0f FPS) | Wait: %.2f ms", wall_ms,
                wall_ms > 0.01f ? 1000.0f / wall_ms : 0.0f, wait_ms);
    ImGui::Text("Sub: %u | RB: %u | OccQ: %u", subs, rbs, oqs);
    uint32_t top[3] = {0u, 1u, 2u};
    float top_v[3] = {-1.0f, -1.0f, -1.0f};
    for (uint32_t i = 0; i < rex::gpu::kAcfaPerfPassCount; ++i) {
      const float v = bridge->perf_pass_avg_ms[i].load(std::memory_order_relaxed);
      if (v > top_v[0]) {
        top_v[2] = top_v[1];
        top[2] = top[1];
        top_v[1] = top_v[0];
        top[1] = top[0];
        top_v[0] = v;
        top[0] = i;
      } else if (v > top_v[1]) {
        top_v[2] = top_v[1];
        top[2] = top[1];
        top_v[1] = v;
        top[1] = i;
      } else if (v > top_v[2]) {
        top_v[2] = v;
        top[2] = i;
      }
    }
    ImGui::Separator();
    for (int k = 0; k < 3; ++k) {
      if (top_v[k] > 0.005f) {
        ImGui::Text("%.2f ms  %s", top_v[k], rex::gpu::AcfaPerfPassName(top[k]));
      }
    }
    ImGui::End();
    return true;
  }
};

class AcfaDebugViewCyclerOverlay final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& /*io*/) override { return false; }

  bool OnToggle() override {
    if (AcfaFoundationBridge* bridge = GetBridge()) {
      const uint32_t cur = bridge->debug_view.load(std::memory_order_relaxed);
      const uint32_t next = (cur + 1u) % AcfaFoundationBridge::kDebugViewCount;
      bridge->debug_view.store(next, std::memory_order_relaxed);
    }
    return true;
  }
};

class AcfaFrameDumperOverlay final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& /*io*/) override { return false; }

  bool OnToggle() override {
    if (AcfaFoundationBridge* bridge = GetBridge()) {
      bridge->request_frame_dump.store(1u, std::memory_order_relaxed);
    }
    return true;
  }
};

class AcfaPinArtifactOverlay final : public rex::ui::DialogBase {
 public:
  bool WantsExclusiveInput() const override { return true; }

  void OnShow() override {
    phase_ = Phase::kCircle;
    dragging_ = false;
    has_circle_ = false;
    focus_input_ = false;
    pending_submit_frames_ = 0;
    probe_seq_ = 0;
    have_probe_ = false;
    note_buf_[0] = '\0';
  }

  bool Draw(ImGuiIO& io) override {
    if (pending_submit_frames_ > 0) {
      --pending_submit_frames_;
      if (pending_submit_frames_ == 0) {
        const auto res = SubmitPinArtifact(
            static_cast<int>(std::lround(circle_center_.x)),
            static_cast<int>(std::lround(circle_center_.y)),
            static_cast<int>(std::lround(circle_radius_)),
            static_cast<int>(std::lround(io.DisplaySize.x)),
            static_cast<int>(std::lround(io.DisplaySize.y)),
            note_buf_, have_probe_ ? &probe_res_ : nullptr);
        (void)res;
        return false;
      }
      return true;
    }

    if (ImGui::IsKeyPressed(ImGuiKey_Escape)) {
      return false;
    }

    if (probe_seq_ != 0 && !have_probe_) {
      rex::gpu::AcfaPixelProbeResult pr = {};
      if (TryReadLivePixelProbe(pr) && pr.seq >= probe_seq_) {
        probe_res_ = pr;
        have_probe_ = true;
      }
    }

    ImDrawList* fg = ImGui::GetForegroundDrawList();
    const ImVec2 disp = io.DisplaySize;

    fg->AddRect(ImVec2(2.0f, 2.0f), ImVec2(disp.x - 2.0f, disp.y - 2.0f),
                IM_COL32(92, 212, 255, 210), 0.0f, 0, 2.5f);

    const char* banner =
        (phase_ == Phase::kCircle)
            ? "F10 PIN ARTIFACT FOR NEON  |  Click & drag to circle the issue  |  ESC to cancel"
            : "F10 PIN ARTIFACT FOR NEON  |  Add a short note and press Enter to send  |  ESC to cancel";
    const ImVec2 txt_sz = ImGui::CalcTextSize(banner);
    const float bx0 = (disp.x - txt_sz.x) * 0.5f - 16.0f;
    const float bx1 = (disp.x + txt_sz.x) * 0.5f + 16.0f;
    fg->AddRectFilled(ImVec2(bx0, 12.0f), ImVec2(bx1, 42.0f), IM_COL32(12, 18, 24, 228), 5.0f);
    fg->AddRect(ImVec2(bx0, 12.0f), ImVec2(bx1, 42.0f), IM_COL32(92, 212, 255, 230), 5.0f, 0, 1.5f);
    fg->AddText(ImVec2(bx0 + 16.0f, 20.0f), IM_COL32(215, 245, 255, 255), banner);

    if (phase_ == Phase::kCircle) {
      ImGui::SetNextWindowPos(ImVec2(0.0f, 0.0f));
      ImGui::SetNextWindowSize(disp);
      constexpr ImGuiWindowFlags kCanvasFlags =
          ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoMove |
          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBringToFrontOnFocus;
      if (ImGui::Begin("##acfa_pin_canvas", nullptr, kCanvasFlags)) {
        ImGui::InvisibleButton("##acfa_pin_drag_area", disp, ImGuiButtonFlags_MouseButtonLeft);
        if (ImGui::IsItemActive() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
          dragging_ = true;
          has_circle_ = true;
          circle_center_ = io.MousePos;
          circle_radius_ = 28.0f;
        }
        if (dragging_ && ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
          const float dx = io.MousePos.x - circle_center_.x;
          const float dy = io.MousePos.y - circle_center_.y;
          circle_radius_ = std::max(18.0f, std::hypot(dx, dy));
        }
        if (dragging_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
          dragging_ = false;
          phase_ = Phase::kAnnotate;
          focus_input_ = true;
          have_probe_ = false;
          const float u = (disp.x > 1.0f) ? (circle_center_.x / disp.x) : 0.5f;
          const float v = (disp.y > 1.0f) ? (circle_center_.y / disp.y) : 0.5f;
          probe_seq_ = RequestLivePixelProbeUv(u, v);
        }
      }
      ImGui::End();
    }

    if (has_circle_) {
      fg->AddCircle(circle_center_, circle_radius_ + 2.0f, IM_COL32(100, 220, 255, 235), 64, 2.0f);
      fg->AddCircle(circle_center_, circle_radius_, IM_COL32(255, 64, 48, 255), 64, 3.0f);
      fg->AddLine(ImVec2(circle_center_.x - 10.0f, circle_center_.y),
                  ImVec2(circle_center_.x - 3.0f, circle_center_.y), IM_COL32(120, 235, 255, 255), 1.5f);
      fg->AddLine(ImVec2(circle_center_.x + 3.0f, circle_center_.y),
                  ImVec2(circle_center_.x + 10.0f, circle_center_.y), IM_COL32(120, 235, 255, 255), 1.5f);
      fg->AddLine(ImVec2(circle_center_.x, circle_center_.y - 10.0f),
                  ImVec2(circle_center_.x, circle_center_.y - 3.0f), IM_COL32(120, 235, 255, 255), 1.5f);
      fg->AddLine(ImVec2(circle_center_.x, circle_center_.y + 3.0f),
                  ImVec2(circle_center_.x, circle_center_.y + 10.0f), IM_COL32(120, 235, 255, 255), 1.5f);
    }

    if (phase_ == Phase::kAnnotate) {
      constexpr float kPopW = 470.0f;
      constexpr float kPopH = 175.0f;
      float px = circle_center_.x + circle_radius_ + 18.0f;
      if (px + kPopW > disp.x - 16.0f) {
        px = std::max(16.0f, circle_center_.x - circle_radius_ - kPopW - 18.0f);
      }
      float py = std::clamp(circle_center_.y - kPopH * 0.5f, 54.0f,
                            std::max(54.0f, disp.y - kPopH - 16.0f));

      ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.06f, 0.08f, 0.10f, 0.96f));
      ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.36f, 0.82f, 0.98f, 0.95f));
      ImGui::SetNextWindowPos(ImVec2(px, py), ImGuiCond_Always);
      ImGui::SetNextWindowSize(ImVec2(kPopW, 0.0f), ImGuiCond_Always);

      constexpr ImGuiWindowFlags kPopFlags =
          ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
          ImGuiWindowFlags_NoSavedSettings;
      if (ImGui::Begin("Pin Artifact -> Neon (AC:FA)", nullptr, kPopFlags)) {
        ImGui::Text("Center: (%d, %d)   Radius: %d px",
                    static_cast<int>(std::lround(circle_center_.x)),
                    static_cast<int>(std::lround(circle_center_.y)),
                    static_cast<int>(std::lround(circle_radius_)));

        if (have_probe_) {
          if (probe_res_.has_depth && probe_res_.linear_z < 60000.0f) {
            ImGui::TextColored(ImVec4(0.42f, 0.92f, 0.58f, 1.0f),
                               "GPU Probe: Z=%.1fm | W=(%.1f, %.1f, %.1f)",
                               probe_res_.linear_z, probe_res_.world_pos[0],
                               probe_res_.world_pos[1], probe_res_.world_pos[2]);
          } else {
            ImGui::TextColored(ImVec4(0.88f, 0.80f, 0.40f, 1.0f),
                               "GPU Probe: Sky / Background (LinearZ=%.0f)", probe_res_.linear_z);
          }
          if (probe_res_.has_gbuf) {
            const char* ncls = (probe_res_.normal_class == 1u)
                                   ? "Native"
                                   : ((probe_res_.normal_class == 2u)
                                          ? "Synth"
                                          : ((probe_res_.normal_class == 3u) ? "Neural/Ovr"
                                                                             : "Empty"));
            ImGui::TextColored(ImVec4(0.55f, 0.86f, 1.0f, 1.0f),
                               "GBuf: N=(%.2f,%.2f,%.2f) [%s] | Alb=(%.2f,%.2f,%.2f)",
                               probe_res_.world_normal[0], probe_res_.world_normal[1],
                               probe_res_.world_normal[2], ncls, probe_res_.albedo[0],
                               probe_res_.albedo[1], probe_res_.albedo[2]);
          }
        } else {
          ImGui::TextDisabled("Probing GPU Linear-Z & G-Buffer...");
        }

        ImGui::Spacing();
        if (focus_input_) {
          ImGui::SetKeyboardFocusHere();
          focus_input_ = false;
        }
        ImGui::SetNextItemWidth(-1.0f);
        const bool enter_pressed = ImGui::InputTextWithHint(
            "##acfa_pin_note", "What looks wrong here? (press Enter to send)", note_buf_,
            sizeof(note_buf_), ImGuiInputTextFlags_EnterReturnsTrue);

        ImGui::Spacing();
        if (enter_pressed || ImGui::Button("Send Pin to Neon (Enter)")) {
          pending_submit_frames_ = 2;
        }
        ImGui::SameLine();
        if (ImGui::Button("Re-circle")) {
          phase_ = Phase::kCircle;
          has_circle_ = false;
          have_probe_ = false;
          probe_seq_ = 0;
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel (ESC)")) {
          ImGui::End();
          ImGui::PopStyleColor(2);
          return false;
        }
      }
      ImGui::End();
      ImGui::PopStyleColor(2);
    }

    return true;
  }

 private:
  enum class Phase { kCircle, kAnnotate };

  Phase phase_ = Phase::kCircle;
  bool dragging_ = false;
  bool has_circle_ = false;
  bool focus_input_ = false;
  int pending_submit_frames_ = 0;
  ImVec2 circle_center_{0.0f, 0.0f};
  float circle_radius_ = 32.0f;
  uint64_t probe_seq_ = 0;
  bool have_probe_ = false;
  rex::gpu::AcfaPixelProbeResult probe_res_{};
  char note_buf_[256]{};
};

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugPanelOverlay(rex::ui::IUISystem& ui) {
  return std::make_unique<AcfaDebugPanelOverlay>(ui);
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugViewCyclerOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaDebugViewCyclerOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaFrameDumperOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaFrameDumperOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaMiniPerfHudOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaMiniPerfHudOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaPinArtifactOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaPinArtifactOverlay>();
}

}  // namespace

rex::Result<void> RegisterAcfaDebugOverlays(rex::ui::IUISystem& ui) {
  EnsureF6SettingsLoaded(GetBridge());
  static constexpr std::array<rex::ui::OverlayConfig, 5> kOverlays = {{
      {"acfa_debug", {rex::VirtualKey::kF6}, &CreateAcfaDebugPanelOverlay},
      {"acfa_debug_view_cycle", {rex::VirtualKey::kF8}, &CreateAcfaDebugViewCyclerOverlay},
      {"acfa_frame_dump", {rex::VirtualKey::kF9}, &CreateAcfaFrameDumperOverlay},
      {"acfa_pin_artifact", {rex::VirtualKey::kF10}, &CreateAcfaPinArtifactOverlay},
      {"acfa_mini_perf_hud", {}, &CreateAcfaMiniPerfHudOverlay},
  }};
  return ui.AddOverlays(kOverlays);
}

}  // namespace acfa
