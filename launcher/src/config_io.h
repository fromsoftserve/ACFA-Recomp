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
  kMsaaOriginal,  // Default: native_2x_msaa=true, disable_2x_msaa=false, swap_post_effect="none", smaa_enabled=0, ssaa_mode=0
  kFxaa,          // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="fxaa", smaa_enabled=0, ssaa_mode=0
  kSmaa,          // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="none", smaa_enabled=1, ssaa_mode=0
  kSsaa125x,      // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="none", smaa_enabled=0, ssaa_mode=1 (1.25x)
  kSsaa150x,      // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="none", smaa_enabled=0, ssaa_mode=2 (1.5x)
  kSsaa200x,      // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="none", smaa_enabled=0, ssaa_mode=3 (2.0x)
  kSsaaAuto,      // native_2x_msaa=true, disable_2x_msaa=true, swap_post_effect="none", smaa_enabled=0, ssaa_mode=4 (Auto)
};

enum class UpscalerBackend : int {
  kOff = 0,
  kRubiconSr = 1,
  kDlss = 2,
  kFsr = 3,
  kXess = 4,
};

enum class UpscalerMode : int {
  kPerformance = 0,
  kBalanced = 1,
  kQuality = 2,
  kNativeRes = 3,  // Native Res (DLAA / FSR Native AA / XeSS Native AA / RUBICON-AA)
};

enum class LowLatencyMode : int {
  kOff = 0,
  kOn = 1,       // NVIDIA Reflex
  kOnBoost = 2,  // NVIDIA Reflex + Boost
  kAntiLag2 = 3, // AMD Anti-Lag 2
  kXell = 4,     // Intel XeLL
};
using ReflexMode = LowLatencyMode;

struct EffectiveResolution {
  int x_num = 2;
  int x_denom = 1;
  int y_num = 2;
  int y_denom = 1;
  int width = 2560;
  int height = 1440;
  int target_width = 2560;
  int target_height = 1440;
  bool clamped = false;
  std::string present_aspect;
  std::string ui_resolution;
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
  UpscalerBackend upscaler_backend = UpscalerBackend::kOff;
  UpscalerMode upscaler_mode = UpscalerMode::kQuality;
  LowLatencyMode low_latency_mode = LowLatencyMode::kOff;
  bool vsync = true;
  AoMode ao_mode = AoMode::kBitmaskGtao;
  AaMode aa_mode = AaMode::kMsaaOriginal;
  AnisoMode aniso_mode = AnisoMode::k16x;
  ShadowResolution shadow_resolution = ShadowResolution::k2x3840;
  bool depth_of_field = true;
  ShadingModel shading_model = ShadingModel::kGgx;
  bool nvidia_pcss = false;     // [shadows] shadow_pcss_enabled=0|1
  bool volumetric_fog = false;  // [volumetric_fog] volfog_enabled=0|1
  int ssaa_calibrated_step = 0;           // [ssaa] 0=none, 1=1.25x, 2=1.5x, 3=2.0x
  float ssaa_calibrated_gpu_p95_ms = 0.0f;
  AaMode ssaa_auto_resolved_step = AaMode::kSsaa150x;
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

bool IsSsaaMode(AaMode mode);
int AaModeToSsaaModeInt(AaMode mode);
AaMode SsaaModeIntToAaMode(int value);
EffectiveResolution ComputeEffectiveResolution(
    ResolutionScale base_res,
    AaMode aa_mode,
    AaMode auto_resolved_step = AaMode::kSsaa150x,
    UpscalerBackend upscaler_backend = UpscalerBackend::kOff,
    UpscalerMode upscaler_mode = UpscalerMode::kQuality);
std::string AaModeToSwapPostEffect(AaMode mode);
AnisoMode IntToAnisoMode(int value);

}  // namespace acfa_launcher
