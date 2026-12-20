#pragma once
#include <filesystem>
#include <string>

namespace acfa_launcher {

enum class ResolutionScale : int {
  k720p_1x = 0,
  k800p_SteamDeck = 1,
  k900p_1_25x = 2,
  k1080p_1_5x = 3,
  k1440p_2x = 4,
  k2160p_3x = 5,
};

enum class AoMode {
  kOriginal,
  kBitmaskGtao,
};

enum class AaMode {
  kMsaaOriginal,  // Default: native_2x_msaa=true, swap_post_effect="none", smaa_enabled=0, rubicon_aa_enabled=0
  kFxaa,          // native_2x_msaa=true, swap_post_effect="fxaa", smaa_enabled=0, rubicon_aa_enabled=0
  kSmaa,          // native_2x_msaa=true, swap_post_effect="none", smaa_enabled=1, rubicon_aa_enabled=0
};

enum class AnisoMode : int {
  kOff = 0,   // xenos::AnisoFilter::kDisabled
  k4x = 3,    // xenos::AnisoFilter::kMax41
  k8x = 4,    // xenos::AnisoFilter::kMax81
  k16x = 5,   // xenos::AnisoFilter::kMax161
};

enum class ShadowResolution : int {
  kOriginal1920 = 1,  // Original (1920x1920)
  k2x3840 = 2,        // 2x (3840x3840)
};

enum class ShadingModel {
  kOriginalPhong,  // Original (Unnormalized Phong) -> ggx_enabled=0
  kGgx,            // GGX Diffuse/Specular -> ggx_enabled=1
};

struct LauncherSettings {
  std::string game_root;
  ResolutionScale resolution_scale = ResolutionScale::k1440p_2x;
  bool vsync = true;
  AoMode ao_mode = AoMode::kBitmaskGtao;
  AaMode aa_mode = AaMode::kMsaaOriginal;
  AnisoMode aniso_mode = AnisoMode::k16x;
  ShadowResolution shadow_resolution = ShadowResolution::k2x3840;
  bool depth_of_field = true;
  ShadingModel shading_model = ShadingModel::kGgx;
  bool nvidia_pcss = false;     // [shadows] shadow_pcss_enabled=0|1
  bool volumetric_fog = false;  // [volumetric_fog] volfog_enabled=0|1
};

struct ConfigIoResult {
  bool ok = false;
  std::string error;
};

LauncherSettings LoadSettings(const std::filesystem::path& acfa_toml_path,
                              const std::filesystem::path& f6_settings_ini_path);

ConfigIoResult SaveSettings(const LauncherSettings& settings,
                            const std::filesystem::path& acfa_toml_path,
                            const std::filesystem::path& f6_settings_ini_path);

std::string AaModeToSwapPostEffect(AaMode mode);
AnisoMode IntToAnisoMode(int value);

}  // namespace acfa_launcher
