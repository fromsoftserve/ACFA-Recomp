#include "acfa_debug_ui.h"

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
    "4: Motion Vectors",
    "5: Shadow Maps",
    "6: Scene Color",
    "7: Raw Depth",
    "8: Raw Bitmask GTAO",
    "9: Blurred Bitmask GTAO",
    "10: Phase 2 Split Wipe",
    "11: Contact Shadows Mask",
    "12: RUBICON-AA Reactive / Disocc",
    "13: RUBICON-AA Split Wipe",
    "14: Volumetric Light Shafts",
    "15: Volumetric Fog Split Wipe",
    "16: SMAA Edges",
    "17: SMAA Blend Weights",
    "18: SMAA Split Wipe",
};

constexpr std::array<const char*, 4> kSmaaPresetNames = {
    "Low",
    "Medium",
    "High",
    "Ultra",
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
    const unsigned long v = std::stoul(val_str);
    const uint32_t clamped =
        std::clamp(static_cast<uint32_t>(v), min_val, max_val);
    dst.store(clamped, std::memory_order_relaxed);
    return true;
  } catch (...) {
    return false;
  }
}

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

  out << "\n[motion_blur]\n";
  out << "disable_motion_blur=" << bridge.disable_motion_blur.load(std::memory_order_relaxed)
      << '\n';
  out << "disable_zoom_blur=" << bridge.disable_zoom_blur.load(std::memory_order_relaxed) << '\n';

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
    }
    // [motion_blur]
    else if (key == "disable_motion_blur") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_motion_blur);
    } else if (key == "disable_zoom_blur") {
      ParseAndStoreUint(val, 0u, 1u, bridge.disable_zoom_blur);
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
    }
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
  // [smaa]
  bridge.smaa_enabled.store(defaults.smaa_enabled.load(std::memory_order_relaxed),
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
  // [rubicon_aa]
  bridge.rubicon_aa_enabled.store(defaults.rubicon_aa_enabled.load(std::memory_order_relaxed),
                                  std::memory_order_relaxed);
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
}

void EnsureF6SettingsLoaded(AcfaFoundationBridge* bridge) {
  static bool loaded = false;
  if (!loaded && bridge) {
    loaded = true;
    LoadF6Settings(*bridge);
  }
}

class AcfaDebugPanelOverlay final : public rex::ui::DialogBase {
 public:
  bool WantsExclusiveInput() const override { return false; }

  bool Draw(ImGuiIO& /*io*/) override {
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(360.0f, 480.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("AC:FA Phase 2 Foundation (F6)", &open)) {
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
    if (!status_msg_.empty()) {
      const ImVec4 color =
          status_ok_ ? ImVec4(0.4f, 1.0f, 0.5f, 1.0f) : ImVec4(1.0f, 0.55f, 0.3f, 1.0f);
      ImGui::TextColored(color, "%s", status_msg_.c_str());
    }

    ImGui::Separator();

    // Debug View selector + F8 hint
    int debug_view = static_cast<int>(bridge->debug_view.load(std::memory_order_relaxed));
    if (debug_view < 0 || debug_view >= static_cast<int>(AcfaFoundationBridge::kDebugViewCount)) {
      debug_view = 0;
    }
    if (ImGui::Combo("Debug View", &debug_view, kDebugViewNames.data(),
                     static_cast<int>(kDebugViewNames.size()))) {
      bridge->debug_view.store(static_cast<uint32_t>(debug_view), std::memory_order_relaxed);
      if ((debug_view == 10 || debug_view == 13 || debug_view == 15) &&
          bridge->split_pos.load(std::memory_order_relaxed) >= 0.99f) {
        bridge->split_pos.store(0.5f, std::memory_order_relaxed);
      }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(F8 to cycle)");

    // Split wipe slider
    float split_pos = bridge->split_pos.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Split Wipe", &split_pos, 0.0f, 1.0f, "%.2f")) {
      bridge->split_pos.store(split_pos, std::memory_order_relaxed);
    }

    static constexpr std::array<const char*, 6> kVolFogDiagNames = {
        "0: Final Light Shafts",
        "1: CSM Cascade Coverage (G/C/B/Y, Red=Miss)",
        "2: Raw 3D CSM Visibility (pre-blocker)",
        "3: 3D Depth Blocker (Green=Lit, Red=Blocked)",
        "4: Screen-Space Shafts Only (Red=CSM Gated)",
        "5: World Pos Grid (invVP check)",
    };
    if (debug_view == 14) {
      int vf_diag = static_cast<int>(bridge->volfog_debug_mode.load(std::memory_order_relaxed));
      if (vf_diag < 0 || vf_diag >= static_cast<int>(kVolFogDiagNames.size())) {
        vf_diag = 0;
      }
      if (ImGui::Combo("VolFog Diag", &vf_diag, kVolFogDiagNames.data(),
                       static_cast<int>(kVolFogDiagNames.size()))) {
        bridge->volfog_debug_mode.store(static_cast<uint32_t>(vf_diag), std::memory_order_relaxed);
      }
      const uint32_t t_csm = bridge->volfog_csm_status.load(std::memory_order_relaxed);
      const uint32_t t_proj = bridge->volfog_csm_proj_ok.load(std::memory_order_relaxed);
      const uint32_t t_reg = bridge->volfog_cam_reg.load(std::memory_order_relaxed);
      const float t_cx = bridge->volfog_cam_x.load(std::memory_order_relaxed);
      const float t_cy = bridge->volfog_cam_y.load(std::memory_order_relaxed);
      const float t_cz = bridge->volfog_cam_z.load(std::memory_order_relaxed);
      const float t_sfwd = bridge->volfog_sun_fwd.load(std::memory_order_relaxed);
      const char* t_csm_str = (t_csm == 1u) ? "LiveGPU"
                            : (t_csm == 4u) ? "LiveCPU"
                            : (t_csm == 2u) ? "Cached"
                            : (t_csm == 3u) ? "NoAtlas"
                                            : "None";
      const ImVec4 status_col =
          (t_proj != 0u && (t_reg == 8u || t_reg == 999u)) ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f)
                                                           : ImVec4(1.0f, 0.45f, 0.25f, 1.0f);
      char t_reg_buf[16];
      if (t_reg == 999u) {
        std::snprintf(t_reg_buf, sizeof(t_reg_buf), "CPU");
      } else {
        std::snprintf(t_reg_buf, sizeof(t_reg_buf), "c%u", t_reg);
      }
      ImGui::TextColored(
          status_col,
          "CSM: %s | Proj: %s | Reg: %s | Cam (%.0f,%.0f,%.0f) | SunFwd %.2f",
          t_csm_str, t_proj ? "OK" : "MISS", t_reg_buf, t_cx, t_cy, t_cz, t_sfwd);
    }

    ImGui::Separator();

    if (ImGui::BeginTabBar("##AcfaF6Tabs")) {
      if (ImGui::BeginTabItem("Main")) {

    // Bitmask GTAO (Effect #1)
    if (ImGui::CollapsingHeader("Bitmask GTAO (Effect #1)", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::PushID("gtao");
      bool gtao_enabled = bridge->gtao_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Enable Bitmask GTAO", &gtao_enabled)) {
        bridge->gtao_enabled.store(gtao_enabled ? 1u : 0u, std::memory_order_relaxed);
      }
      float gtao_strength = bridge->gtao_strength.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Strength", &gtao_strength, 0.0f, 2.0f, "%.2f")) {
        bridge->gtao_strength.store(gtao_strength, std::memory_order_relaxed);
      }
      float gtao_power = bridge->gtao_power.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Power", &gtao_power, 0.5f, 3.0f, "%.2f")) {
        bridge->gtao_power.store(gtao_power, std::memory_order_relaxed);
      }
      float gtao_radius = bridge->gtao_radius.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Radius (m)", &gtao_radius, 0.3f, 8.0f, "%.2f")) {
        bridge->gtao_radius.store(gtao_radius, std::memory_order_relaxed);
      }
      float gtao_distance_scale = bridge->gtao_distance_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Dist Scale", &gtao_distance_scale, 0.0f, 0.10f, "%.3f")) {
        bridge->gtao_distance_scale.store(gtao_distance_scale, std::memory_order_relaxed);
      }
      float gtao_thickness = bridge->gtao_thickness.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Thickness", &gtao_thickness, 0.1f, 1.0f, "%.2f")) {
        bridge->gtao_thickness.store(gtao_thickness, std::memory_order_relaxed);
      }
      float gtao_multi_bounce = bridge->gtao_multi_bounce.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Multi-Bounce", &gtao_multi_bounce, 0.0f, 1.0f, "%.2f")) {
        bridge->gtao_multi_bounce.store(gtao_multi_bounce, std::memory_order_relaxed);
      }
      float gtao_emissive_protect = bridge->gtao_emissive_protect.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Emissive Protect", &gtao_emissive_protect, 0.05f, 2.0f, "%.2f")) {
        bridge->gtao_emissive_protect.store(gtao_emissive_protect, std::memory_order_relaxed);
      }
      int gtao_slices = static_cast<int>(bridge->gtao_slices.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Slices", &gtao_slices, 1, 3)) {
        bridge->gtao_slices.store(static_cast<uint32_t>(gtao_slices), std::memory_order_relaxed);
      }
      int gtao_steps = static_cast<int>(bridge->gtao_steps.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Steps", &gtao_steps, 4, 8)) {
        bridge->gtao_steps.store(static_cast<uint32_t>(gtao_steps), std::memory_order_relaxed);
      }
      const bool gtao_applied = bridge->gtao_applied_this_frame.load(std::memory_order_relaxed) != 0;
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

    // Shadow Cascade Upgrade
    if (ImGui::CollapsingHeader("Shadow Cascade Upgrade", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::PushID("shadow_cascade");
      bool shadow_override = bridge->shadow_override_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Enable Cascade Scale", &shadow_override)) {
        bridge->shadow_override_enabled.store(shadow_override ? 1u : 0u, std::memory_order_relaxed);
      }
      bool force_4c = bridge->shadow_force_4cascade.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Force Full 4-Cascade Receiver", &force_4c)) {
        bridge->shadow_force_4cascade.store(force_4c ? 1u : 0u, std::memory_order_relaxed);
      }
      bool pancaking = bridge->shadow_pancaking_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Shadow Pancaking (No Near Clip)", &pancaking)) {
        bridge->shadow_pancaking_enabled.store(pancaking ? 1u : 0u, std::memory_order_relaxed);
      }
      bool disable_cull = bridge->shadow_disable_caster_cull.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Disable Caster Frustum Cull", &disable_cull)) {
        bridge->shadow_disable_caster_cull.store(disable_cull ? 1u : 0u, std::memory_order_relaxed);
      }
      float c0_split_scale = bridge->shadow_c0_split_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Cascade 0 Split Scale", &c0_split_scale, 0.25f, 2.00f, "%.2fx")) {
        bridge->shadow_c0_split_scale.store(c0_split_scale, std::memory_order_relaxed);
      }
      float cascade_scale = bridge->shadow_cascade_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Cascade Dist Scale", &cascade_scale, 1.0f, 4.0f, "%.2fx")) {
        bridge->shadow_cascade_scale.store(cascade_scale, std::memory_order_relaxed);
      }
      float caster_ext = bridge->shadow_caster_extrusion.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Caster Extrusion (m)", &caster_ext, 0.0f, 4000.0f, "%.0f m")) {
        bridge->shadow_caster_extrusion.store(caster_ext, std::memory_order_relaxed);
      }
      ImGui::Separator();
      ImGui::TextUnformatted("Directional Shadow Bias");
      float c0_bias_scale = bridge->shadow_c0_bias_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("C0 Bias Scale", &c0_bias_scale, 0.00f, 2.00f, "%.2fx")) {
        bridge->shadow_c0_bias_scale.store(c0_bias_scale, std::memory_order_relaxed);
      }
      float c1_bias_scale = bridge->shadow_c1_bias_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("C1+ Bias Scale", &c1_bias_scale, 0.00f, 2.00f, "%.2fx")) {
        bridge->shadow_c1_bias_scale.store(c1_bias_scale, std::memory_order_relaxed);
      }
      float param_a_scale = bridge->shadow_param_a_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Bias Param A Scale", &param_a_scale, 0.00f, 2.00f, "%.2fx")) {
        bridge->shadow_param_a_scale.store(param_a_scale, std::memory_order_relaxed);
      }
      float param_b_scale = bridge->shadow_param_b_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Bias Param B Scale", &param_b_scale, 0.00f, 2.00f, "%.2fx")) {
        bridge->shadow_param_b_scale.store(param_b_scale, std::memory_order_relaxed);
      }
      float gpu_depth_bias_scale =
          bridge->shadow_gpu_depth_bias_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("GPU DepthBias Scale", &gpu_depth_bias_scale, 0.00f, 2.00f,
                             "%.2fx")) {
        bridge->shadow_gpu_depth_bias_scale.store(gpu_depth_bias_scale, std::memory_order_relaxed);
      }
      float gpu_slope_bias_scale =
          bridge->shadow_gpu_slope_bias_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("GPU SlopeBias Scale", &gpu_slope_bias_scale, 0.00f, 2.00f,
                             "%.2fx")) {
        bridge->shadow_gpu_slope_bias_scale.store(gpu_slope_bias_scale, std::memory_order_relaxed);
      }
      float gpu_slope_bias_add = bridge->shadow_gpu_slope_bias_add.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("GPU SlopeBias Add", &gpu_slope_bias_add, -4.0f, 4.0f, "%+.2f")) {
        bridge->shadow_gpu_slope_bias_add.store(gpu_slope_bias_add, std::memory_order_relaxed);
      }
      ImGui::Separator();
      ImGui::TextUnformatted("Shadow Softness & Contrast");
      bool pcf_sync_grid = bridge->shadow_pcf_sync_grid.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Sync 3x3 Bilinear Grid (Fix Sawtooth)", &pcf_sync_grid)) {
        bridge->shadow_pcf_sync_grid.store(pcf_sync_grid ? 1u : 0u, std::memory_order_relaxed);
      }
      float pcf_scale = bridge->shadow_pcf_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCF Softness", &pcf_scale, 0.50f, 2.50f, "%.2fx")) {
        bridge->shadow_pcf_scale.store(pcf_scale, std::memory_order_relaxed);
      }
      ImGui::SetItemTooltip("1.00x = matched 3x3 bilinear tent, 0.50x = sharp native 2x");
      float pcf_jitter = bridge->shadow_pcf_jitter.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCF Rotation Jitter", &pcf_jitter, 0.00f, 1.00f, "%.2f")) {
        bridge->shadow_pcf_jitter.store(pcf_jitter, std::memory_order_relaxed);
      }
      float darkness_scale = bridge->shadow_darkness_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Shadow Contrast / Darkness", &darkness_scale, 0.00f, 2.00f,
                             "%.2fx")) {
        bridge->shadow_darkness_scale.store(darkness_scale, std::memory_order_relaxed);
      }
      ImGui::Separator();
      ImGui::TextUnformatted("NVIDIA PCSS Soft Shadows");
      bool pcss_enabled = bridge->shadow_pcss_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Enable NVIDIA PCSS", &pcss_enabled)) {
        bridge->shadow_pcss_enabled.store(pcss_enabled ? 1u : 0u, std::memory_order_relaxed);
      }
      int pcss_quality = static_cast<int>(
          bridge->shadow_pcss_quality.load(std::memory_order_relaxed) != 0 ? 1u : 0u);
      const char* pcss_quality_items[] = {"Fast (16+16 taps)", "Smooth (16+32 taps)"};
      if (ImGui::Combo("PCSS Quality", &pcss_quality, pcss_quality_items,
                       IM_ARRAYSIZE(pcss_quality_items))) {
        bridge->shadow_pcss_quality.store(static_cast<uint32_t>(pcss_quality),
                                          std::memory_order_relaxed);
      }
      float pcss_light_size = bridge->shadow_pcss_light_size.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCSS Light Size", &pcss_light_size, 0.0005f, 0.0100f, "%.4f")) {
        bridge->shadow_pcss_light_size.store(pcss_light_size, std::memory_order_relaxed);
      }
      float pcss_penumbra_scale =
          bridge->shadow_pcss_penumbra_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCSS Penumbra Scale", &pcss_penumbra_scale, 0.01f, 1.00f, "%.2f")) {
        bridge->shadow_pcss_penumbra_scale.store(pcss_penumbra_scale, std::memory_order_relaxed);
      }
      float pcss_max_radius = bridge->shadow_pcss_max_radius.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCSS Max Penumbra", &pcss_max_radius, 0.0005f, 0.0150f, "%.4f")) {
        bridge->shadow_pcss_max_radius.store(pcss_max_radius, std::memory_order_relaxed);
      }
      float pcss_blocker_bias = bridge->shadow_pcss_blocker_bias.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("PCSS Blocker Bias", &pcss_blocker_bias, 0.0000f, 0.0050f,
                             "%.5f")) {
        bridge->shadow_pcss_blocker_bias.store(pcss_blocker_bias, std::memory_order_relaxed);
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
        ImGui::Text("CPU Bias (C0/C1+/A/B): %.5f / %.5f / %.5f / %.5f",
                    bridge->shadow_orig_c0_bias.load(std::memory_order_relaxed),
                    bridge->shadow_orig_c1_bias.load(std::memory_order_relaxed),
                    bridge->shadow_orig_param_a.load(std::memory_order_relaxed),
                    bridge->shadow_orig_param_b.load(std::memory_order_relaxed));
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

    ImGui::Separator();

    // Motion Blur
    if (ImGui::CollapsingHeader("Motion Blur", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::PushID("motion_blur");
      bool disable_mb = bridge->disable_motion_blur.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Disable Motion Blur (CameraBlur)", &disable_mb)) {
        bridge->disable_motion_blur.store(disable_mb ? 1u : 0u, std::memory_order_relaxed);
      }
      bool disable_zb = bridge->disable_zoom_blur.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Disable Boost Zoom Blur (ZoomBlur)", &disable_zb)) {
        bridge->disable_zoom_blur.store(disable_zb ? 1u : 0u, std::memory_order_relaxed);
      }
      ImGui::Text("Suppressed/Frame: CameraBlur %u | ZoomBlur %u",
                  bridge->motion_blur_draws_suppressed.load(std::memory_order_relaxed),
                  bridge->zoom_blur_draws_suppressed.load(std::memory_order_relaxed));
      ImGui::PopID();
    }

    ImGui::Separator();

    // SMAA 1x (iryoku v2.8 Morphological AA)
    if (ImGui::CollapsingHeader("SMAA 1x (Morphological AA)", ImGuiTreeNodeFlags_DefaultOpen)) {
      ImGui::PushID("smaa");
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
      float smaa_thr = bridge->smaa_threshold.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Edge Threshold", &smaa_thr, 0.02f, 0.25f, "%.3f")) {
        bridge->smaa_threshold.store(smaa_thr, std::memory_order_relaxed);
      }
      int smaa_steps =
          static_cast<int>(bridge->smaa_max_search_steps.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Max Search Steps", &smaa_steps, 4, 32)) {
        bridge->smaa_max_search_steps.store(static_cast<uint32_t>(smaa_steps),
                                            std::memory_order_relaxed);
      }
      int smaa_diag =
          static_cast<int>(bridge->smaa_max_search_steps_diag.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Diagonal Search Steps", &smaa_diag, 0, 20)) {
        bridge->smaa_max_search_steps_diag.store(static_cast<uint32_t>(smaa_diag),
                                                 std::memory_order_relaxed);
      }
      int smaa_corner =
          static_cast<int>(bridge->smaa_corner_rounding.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Corner Rounding", &smaa_corner, 0, 100)) {
        bridge->smaa_corner_rounding.store(static_cast<uint32_t>(smaa_corner),
                                           std::memory_order_relaxed);
      }
      if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("0 = sharpest corners, 25 = Ultra default, 100 = corner detection off");
      }
      float smaa_lca = bridge->smaa_local_contrast.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Local Contrast Adapt.", &smaa_lca, 1.0f, 4.0f, "%.2f")) {
        bridge->smaa_local_contrast.store(smaa_lca, std::memory_order_relaxed);
      }
      bool pred_en = bridge->smaa_predication_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Depth Predication (Seam-Safe Log-Z)", &pred_en)) {
        bridge->smaa_predication_enabled.store(pred_en ? 1u : 0u, std::memory_order_relaxed);
      }
      if (pred_en) {
        float p_thr = bridge->smaa_pred_threshold.load(std::memory_order_relaxed);
        if (ImGui::SliderFloat("Pred Threshold", &p_thr, 0.002f, 0.05f, "%.3f")) {
          bridge->smaa_pred_threshold.store(p_thr, std::memory_order_relaxed);
        }
        float p_scale = bridge->smaa_pred_scale.load(std::memory_order_relaxed);
        if (ImGui::SliderFloat("Pred Scale", &p_scale, 1.0f, 4.0f, "%.2f")) {
          bridge->smaa_pred_scale.store(p_scale, std::memory_order_relaxed);
        }
        float p_str = bridge->smaa_pred_strength.load(std::memory_order_relaxed);
        if (ImGui::SliderFloat("Pred Strength", &p_str, 0.0f, 1.0f, "%.2f")) {
          bridge->smaa_pred_strength.store(p_str, std::memory_order_relaxed);
        }
      }
      const bool smaa_applied =
          bridge->smaa_applied_this_frame.load(std::memory_order_relaxed) != 0;
      const uint32_t smaa_w = bridge->smaa_width.load(std::memory_order_relaxed);
      const uint32_t smaa_h = bridge->smaa_height.load(std::memory_order_relaxed);
      const bool smaa_pred = bridge->smaa_predication_active.load(std::memory_order_relaxed) != 0;
      if (smaa_applied) {
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                           "SMAA 1x: Applied (%ux%u | Depth Pred: %s)", smaa_w, smaa_h,
                           smaa_pred ? "On" : "Off");
      } else {
        ImGui::TextDisabled("SMAA 1x: Idle");
      }
      ImGui::PopID();
    }

    ImGui::Separator();

    // RUBICON-AA (100% Native DLAA)
    if (ImGui::CollapsingHeader("RUBICON-AA (Native DLAA)")) {
      ImGui::PushID("rubicon_aa");
      bool aa_enabled = bridge->rubicon_aa_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Enable RUBICON-AA (100% Native AA)", &aa_enabled)) {
        bridge->rubicon_aa_enabled.store(aa_enabled ? 1u : 0u, std::memory_order_relaxed);
      }
      bool jitter_enabled = bridge->rubicon_aa_jitter_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Subpixel Camera Jitter (16x Halton)", &jitter_enabled)) {
        bridge->rubicon_aa_jitter_enabled.store(jitter_enabled ? 1u : 0u,
                                                std::memory_order_relaxed);
      }
      float aa_stability = bridge->rubicon_aa_stability.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Temporal Stability", &aa_stability, 0.50f, 0.97f, "%.2f")) {
        bridge->rubicon_aa_stability.store(aa_stability, std::memory_order_relaxed);
      }
      float aa_sharpness = bridge->rubicon_aa_sharpness.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Deconv Sharpness", &aa_sharpness, 0.00f, 1.00f, "%.2f")) {
        bridge->rubicon_aa_sharpness.store(aa_sharpness, std::memory_order_relaxed);
      }
      float aa_gamma = bridge->rubicon_aa_clamp_gamma.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Variance Clamp Gamma", &aa_gamma, 0.75f, 2.50f, "%.2f")) {
        bridge->rubicon_aa_clamp_gamma.store(aa_gamma, std::memory_order_relaxed);
      }
      float aa_vfx = bridge->rubicon_aa_vfx_reactive.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("VFX Reactive Strength", &aa_vfx, 0.00f, 2.00f, "%.2f")) {
        bridge->rubicon_aa_vfx_reactive.store(aa_vfx, std::memory_order_relaxed);
      }
      const bool aa_applied =
          bridge->rubicon_aa_applied_this_frame.load(std::memory_order_relaxed) != 0;
      const uint32_t aa_w = bridge->rubicon_aa_width.load(std::memory_order_relaxed);
      const uint32_t aa_h = bridge->rubicon_aa_height.load(std::memory_order_relaxed);
      const uint32_t aa_phase = bridge->rubicon_aa_jitter_phase.load(std::memory_order_relaxed);
      const bool aa_pre_vfx = bridge->rubicon_aa_has_pre_vfx.load(std::memory_order_relaxed) != 0;
      if (aa_applied) {
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                           "RUBICON-AA: Applied (%ux%u | Phase %u/16 | PreVFX: %s)", aa_w, aa_h,
                           aa_phase, aa_pre_vfx ? "Yes" : "No");
      } else {
        ImGui::TextDisabled("RUBICON-AA: Idle");
      }
      ImGui::PopID();
    }

    ImGui::Separator();

    // Depth Z Mode + live auto-detect readout
    int depth_mode = static_cast<int>(bridge->depth_reversed_mode.load(std::memory_order_relaxed));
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

    // Near / Far / Vis Scale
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
                         "Locked: c%u | Near %.2f | Far %.0f | VFOV %.1f", locked_reg, auto_near,
                         auto_far, auto_vfov);
    } else {
      ImGui::TextDisabled("Unlocked | Near %.2f | Far %.0f | VFOV %.1f", auto_near, auto_far,
                          auto_vfov);
    }

    float depth_near = bridge->depth_near.load(std::memory_order_relaxed);
    if (ImGui::DragFloat("Near", &depth_near, 0.05f, 0.01f, 100.0f, "%.2f")) {
      bridge->depth_near.store(depth_near, std::memory_order_relaxed);
    }
    float depth_far = bridge->depth_far.load(std::memory_order_relaxed);
    if (ImGui::DragFloat("Far", &depth_far, 10.0f, 1.0f, 100000.0f, "%.1f")) {
      bridge->depth_far.store(depth_far, std::memory_order_relaxed);
    }
    float vis_scale = bridge->depth_vis_scale.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Vis Scale", &vis_scale, 1.0f, 2000.0f, "%.1f",
                           ImGuiSliderFlags_Logarithmic)) {
      bridge->depth_vis_scale.store(vis_scale, std::memory_order_relaxed);
    }

    bool decode_7e3 = bridge->decode_scene_7e3.load(std::memory_order_relaxed) != 0;
    if (ImGui::Checkbox("Decode 7e3 HDR (View 6)", &decode_7e3)) {
      bridge->decode_scene_7e3.store(decode_7e3 ? 1u : 0u, std::memory_order_relaxed);
    }
    float shadow_contrast = bridge->shadow_contrast.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Shadow Map Contrast (View 5)", &shadow_contrast, 1.0f, 100.0f,
                           "%.1f")) {
      bridge->shadow_contrast.store(shadow_contrast, std::memory_order_relaxed);
    }

    ImGui::Separator();

    // 3D Grid / Camera Matrix
    ImGui::TextUnformatted("3D Grid / Camera Matrix");
    const uint32_t cand_count = bridge->matrix_candidate_count.load(std::memory_order_relaxed);
    const int max_cand = cand_count > 0 ? static_cast<int>(cand_count - 1) : 0;
    int cand_idx = static_cast<int>(bridge->matrix_candidate_index.load(std::memory_order_relaxed));
    cand_idx = std::clamp(cand_idx, 0, max_cand);
    if (ImGui::SliderInt("Matrix Candidate", &cand_idx, 0, max_cand)) {
      bridge->matrix_candidate_index.store(static_cast<uint32_t>(cand_idx),
                                           std::memory_order_relaxed);
    }
    const uint32_t active_reg = bridge->active_matrix_reg.load(std::memory_order_relaxed);
    const bool active_valid = bridge->active_matrix_valid.load(std::memory_order_relaxed) != 0;
    ImGui::Text("Active Matrix: VS c%u (%s, %u candidates)", active_reg,
                active_valid ? "Valid" : "None", cand_count);

    bool transpose = bridge->matrix_transpose.load(std::memory_order_relaxed) != 0;
    if (ImGui::Checkbox("Transpose Matrix", &transpose)) {
      bridge->matrix_transpose.store(transpose ? 1u : 0u, std::memory_order_relaxed);
    }

    float grid_scale = bridge->grid_scale.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Grid Scale", &grid_scale, 0.5f, 200.0f, "%.1f",
                           ImGuiSliderFlags_Logarithmic)) {
      bridge->grid_scale.store(grid_scale, std::memory_order_relaxed);
    }

    ImGui::Separator();

    // Frame dump trigger
    if (ImGui::Button("Dump Frame Passes (F9)")) {
      bridge->request_frame_dump.store(1u, std::memory_order_relaxed);
    }
    const uint32_t dumps_written = bridge->dump_completed_count.load(std::memory_order_relaxed);
    ImGui::Text("Dumps written: %u (out/acfa_frame_dump.txt)", dumps_written);

    ImGui::Separator();

    // Live Telemetry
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
    }

        ImGui::EndTabItem();
      }

      if (ImGui::BeginTabItem("Experimental")) {
        // Contact Shadows (Effect #2)
        if (ImGui::CollapsingHeader("Contact Shadows (Effect #2)", ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("contact_shadows");
          bool cs_enabled = bridge->contact_shadow_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Enable Contact Shadows", &cs_enabled)) {
            bridge->contact_shadow_enabled.store(cs_enabled ? 1u : 0u, std::memory_order_relaxed);
          }
          float cs_strength = bridge->contact_shadow_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Strength", &cs_strength, 0.0f, 1.0f, "%.2f")) {
            bridge->contact_shadow_strength.store(cs_strength, std::memory_order_relaxed);
          }
          float cs_length = bridge->contact_shadow_length.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Ray Length (m)", &cs_length, 0.5f, 15.0f, "%.2f")) {
            bridge->contact_shadow_length.store(cs_length, std::memory_order_relaxed);
          }
          float cs_dist_scale = bridge->contact_shadow_dist_scale.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Dist Scale", &cs_dist_scale, 0.0f, 0.10f, "%.3f")) {
            bridge->contact_shadow_dist_scale.store(cs_dist_scale, std::memory_order_relaxed);
          }
          float cs_thickness = bridge->contact_shadow_thickness.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Thickness (m)", &cs_thickness, 0.05f, 2.5f, "%.2f")) {
            bridge->contact_shadow_thickness.store(cs_thickness, std::memory_order_relaxed);
          }
          float cs_bias = bridge->contact_shadow_bias.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Depth Bias (m)", &cs_bias, 0.005f, 0.25f, "%.3f")) {
            bridge->contact_shadow_bias.store(cs_bias, std::memory_order_relaxed);
          }
          int cs_steps = static_cast<int>(bridge->contact_shadow_steps.load(std::memory_order_relaxed));
          if (ImGui::SliderInt("Steps", &cs_steps, 8, 32)) {
            bridge->contact_shadow_steps.store(static_cast<uint32_t>(cs_steps),
                                               std::memory_order_relaxed);
          }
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

        ImGui::Separator();

        // Volumetric Light Shafts
        if (ImGui::CollapsingHeader("Volumetric Light Shafts",
                                    ImGuiTreeNodeFlags_DefaultOpen)) {
          ImGui::PushID("volumetric_fog");
          int vf_diag_hdr = static_cast<int>(bridge->volfog_debug_mode.load(std::memory_order_relaxed));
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
          int vf_steps = static_cast<int>(bridge->volfog_steps.load(std::memory_order_relaxed));
          if (ImGui::SliderInt("Raymarch Steps", &vf_steps, 24, 96)) {
            bridge->volfog_steps.store(static_cast<uint32_t>(vf_steps), std::memory_order_relaxed);
          }
          float vf_density = bridge->volfog_density.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Density", &vf_density, 0.00005f, 0.00600f, "%.5f")) {
            bridge->volfog_density.store(vf_density, std::memory_order_relaxed);
          }
          float vf_sun = bridge->volfog_sun_intensity.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Sun Shaft Intensity", &vf_sun, 0.0f, 6.0f, "%.2f")) {
            bridge->volfog_sun_intensity.store(vf_sun, std::memory_order_relaxed);
          }
          float vf_ss = bridge->volfog_ss_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Screen-Space Shafts", &vf_ss, 0.0f, 2.5f, "%.2f")) {
            bridge->volfog_ss_strength.store(vf_ss, std::memory_order_relaxed);
          }
          float vf_focus = bridge->volfog_focus_bias.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Shaft Focus (Source <-> Target)", &vf_focus, -1.0f, 1.0f, "%.2f")) {
            bridge->volfog_focus_bias.store(vf_focus, std::memory_order_relaxed);
          }
          float vf_maxb = bridge->volfog_max_brightness.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Max Shaft Brightness", &vf_maxb, 0.08f, 1.20f, "%.2f")) {
            bridge->volfog_max_brightness.store(vf_maxb, std::memory_order_relaxed);
          }
          float vf_start = bridge->volfog_start_distance.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Start Distance (m)", &vf_start, 1.0f, 150.0f, "%.0f")) {
            bridge->volfog_start_distance.store(vf_start, std::memory_order_relaxed);
          }
          float vf_aniso = bridge->volfog_anisotropy.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Mie Anisotropy (g)", &vf_aniso, 0.0f, 0.88f, "%.2f")) {
            bridge->volfog_anisotropy.store(vf_aniso, std::memory_order_relaxed);
          }
          float vf_amb = bridge->volfog_ambient_intensity.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Ambient Haze", &vf_amb, 0.0f, 2.0f, "%.2f")) {
            bridge->volfog_ambient_intensity.store(vf_amb, std::memory_order_relaxed);
          }
          float vf_ext = bridge->volfog_extinction_scale.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Extinction Scale", &vf_ext, 0.0f, 2.0f, "%.2f")) {
            bridge->volfog_extinction_scale.store(vf_ext, std::memory_order_relaxed);
          }
          float vf_dist = bridge->volfog_max_distance.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Max Distance (m)", &vf_dist, 100.0f, 2500.0f, "%.0f")) {
            bridge->volfog_max_distance.store(vf_dist, std::memory_order_relaxed);
          }
          float vf_hfall = bridge->volfog_height_falloff.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Height Falloff", &vf_hfall, 0.0f, 0.0500f, "%.4f")) {
            bridge->volfog_height_falloff.store(vf_hfall, std::memory_order_relaxed);
          }
          float vf_hoff = bridge->volfog_height_offset.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Height Offset (m)", &vf_hoff, -200.0f, 400.0f, "%.0f")) {
            bridge->volfog_height_offset.store(vf_hoff, std::memory_order_relaxed);
          }
          float vf_noise = bridge->volfog_noise_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Wispy Noise", &vf_noise, 0.0f, 1.0f, "%.2f")) {
            bridge->volfog_noise_strength.store(vf_noise, std::memory_order_relaxed);
          }
          float vf_sky = bridge->volfog_sky_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Sky Shaft Strength", &vf_sky, 0.0f, 1.5f, "%.2f")) {
            bridge->volfog_sky_strength.store(vf_sky, std::memory_order_relaxed);
          }
          float vf_temp = bridge->volfog_temporal_blend.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Temporal Blend", &vf_temp, 0.0f, 0.96f, "%.2f")) {
            bridge->volfog_temporal_blend.store(vf_temp, std::memory_order_relaxed);
          }
          float vf_bias = bridge->volfog_shadow_bias.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Shadow Bias", &vf_bias, 0.0f, 0.0020f, "%.5f")) {
            bridge->volfog_shadow_bias.store(vf_bias, std::memory_order_relaxed);
          }
          const bool vf_applied = bridge->volfog_applied_this_frame.load(std::memory_order_relaxed) != 0;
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
          const char* vf_csm_str = (vf_csm == 1u) ? "LiveGPU"
                                 : (vf_csm == 4u) ? "LiveCPU"
                                 : (vf_csm == 2u) ? "Cached"
                                 : (vf_csm == 3u) ? "NoAtlas"
                                                  : "None";
          if (vf_applied) {
            const ImVec4 vf_col =
                (vf_proj != 0u && (vf_reg == 8u || vf_reg == 999u)) ? ImVec4(0.35f, 1.0f, 0.45f, 1.0f)
                                                                    : ImVec4(1.0f, 0.45f, 0.25f, 1.0f);
            char vf_reg_buf[16];
            if (vf_reg == 999u) {
              std::snprintf(vf_reg_buf, sizeof(vf_reg_buf), "CPU");
            } else {
              std::snprintf(vf_reg_buf, sizeof(vf_reg_buf), "c%u", vf_reg);
            }
            ImGui::TextColored(
                vf_col,
                "VolFog: Applied | Atlas %ux%u | CSM: %s | Proj: %s | Hist: %s",
                vf_sw, vf_sh, vf_csm_str, vf_proj ? "OK" : "MISS", vf_hist ? "Yes" : "No");
            ImGui::TextColored(
                vf_col,
                "Reg: %s | Cam (%.0f,%.0f,%.0f) | SunFwd %.2f | Sun (%.2f,%.2f,%.2f)",
                vf_reg_buf, vf_cx, vf_cy, vf_cz, vf_sfwd, vf_sr, vf_sg, vf_sb);
          } else {
            ImGui::TextDisabled("VolFog: Idle");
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

          float ggx_str = bridge->ggx_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Strength", &ggx_str, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_strength.store(ggx_str, std::memory_order_relaxed);
          }
          float ggx_em = bridge->ggx_energy_match.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Energy Match", &ggx_em, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_energy_match.store(ggx_em, std::memory_order_relaxed);
          }
          float ggx_w = bridge->ggx_width.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Lobe Width", &ggx_w, 0.25f, 4.0f, "%.2f")) {
            bridge->ggx_width.store(ggx_w, std::memory_order_relaxed);
          }
          float ggx_g = bridge->ggx_gain.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Spec Gain", &ggx_g, 0.0f, 4.0f, "%.2f")) {
            bridge->ggx_gain.store(ggx_g, std::memory_order_relaxed);
          }
          float ggx_f = bridge->ggx_fresnel_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Fresnel Strength", &ggx_f, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_fresnel_strength.store(ggx_f, std::memory_order_relaxed);
          }
          float ggx_cap = bridge->ggx_max_peak.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("HDR Peak Cap", &ggx_cap, 4.0f, 48.0f, "%.1f")) {
            bridge->ggx_max_peak.store(ggx_cap, std::memory_order_relaxed);
          }
          bool ggx_water = bridge->ggx_water_enabled.load(std::memory_order_relaxed) != 0;
          if (ImGui::Checkbox("Apply to Water", &ggx_water)) {
            bridge->ggx_water_enabled.store(ggx_water ? 1u : 0u, std::memory_order_relaxed);
          }

          ImGui::Separator();
          float ggx_env_str = bridge->ggx_env_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Env Split-Sum Strength", &ggx_env_str, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_env_strength.store(ggx_env_str, std::memory_order_relaxed);
          }
          float ggx_env_ec = bridge->ggx_env_energy_comp.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Env Energy Comp", &ggx_env_ec, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_env_energy_comp.store(ggx_env_ec, std::memory_order_relaxed);
          }

          ImGui::Separator();
          float ggx_diff_str = bridge->ggx_diffuse_strength.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Hammon Diffuse Strength", &ggx_diff_str, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_diffuse_strength.store(ggx_diff_str, std::memory_order_relaxed);
          }
          float ggx_diff_retro = bridge->ggx_diffuse_retro.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Diffuse Retroreflection", &ggx_diff_retro, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_diffuse_retro.store(ggx_diff_retro, std::memory_order_relaxed);
          }
          float ggx_diff_multi = bridge->ggx_diffuse_multi.load(std::memory_order_relaxed);
          if (ImGui::SliderFloat("Diffuse Multi-Scatter", &ggx_diff_multi, 0.0f, 1.0f, "%.2f")) {
            bridge->ggx_diffuse_multi.store(ggx_diff_multi, std::memory_order_relaxed);
          }
          ImGui::PopID();
        }

        ImGui::EndTabItem();
      }
      ImGui::EndTabBar();
    }

    ImGui::End();
    return open;
  }

 private:
  std::string status_msg_;
  bool status_ok_ = true;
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

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugPanelOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaDebugPanelOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugViewCyclerOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaDebugViewCyclerOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaFrameDumperOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaFrameDumperOverlay>();
}

}  // namespace

rex::Result<void> RegisterAcfaDebugOverlays(rex::ui::IUISystem& ui) {
  EnsureF6SettingsLoaded(GetBridge());
  static constexpr std::array<rex::ui::OverlayConfig, 3> kOverlays = {{
      {"acfa_debug", {rex::VirtualKey::kF6}, &CreateAcfaDebugPanelOverlay},
      {"acfa_debug_view_cycle", {rex::VirtualKey::kF8}, &CreateAcfaDebugViewCyclerOverlay},
      {"acfa_frame_dump", {rex::VirtualKey::kF9}, &CreateAcfaFrameDumperOverlay},
  }};
  return ui.AddOverlays(kOverlays);
}

}  // namespace acfa
