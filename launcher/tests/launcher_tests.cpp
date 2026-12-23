#include "acfa_save_paths.h"
#include "config_io.h"
#include "game_validator.h"
#include "gpu_probe.h"
#include "updater.h"

#include <chrono>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <system_error>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winioctl.h>

namespace {

int g_failures = 0;

void Expect(bool cond, const char* msg) {
  if (!cond) {
    std::cerr << "[FAIL] " << msg << '\n';
    ++g_failures;
  }
}

std::string ReadAllText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
}

bool WriteSparseGdfxFile(const std::filesystem::path& path,
                         uint64_t gdfx_offset,
                         const char* magic_20) {
  HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                         FILE_ATTRIBUTE_NORMAL, nullptr);
  if (h == INVALID_HANDLE_VALUE) {
    return false;
  }

  DWORD bytes_returned = 0;
  DeviceIoControl(h, FSCTL_SET_SPARSE, nullptr, 0, nullptr, 0, &bytes_returned,
                  nullptr);

  LARGE_INTEGER target{};
  target.QuadPart = static_cast<LONGLONG>(gdfx_offset + 0x10000ULL);
  bool ok = false;
  if (SetFilePointerEx(h, target, nullptr, FILE_BEGIN)) {
    DWORD written = 0;
    ok = WriteFile(h, magic_20, 20, &written, nullptr) && written == 20;
  }
  CloseHandle(h);
  return ok;
}

void TestGdfxValidation(const std::filesystem::path& temp_dir) {
  struct Case {
    const char* name;
    uint64_t offset;
    acfa_launcher::GameSourceKind expected_kind;
  };
  constexpr const char* kMagic = "MICROSOFT*XBOX*MEDIA";
  const std::vector<Case> cases = {
      {"xiso.iso", 0x00000000ULL, acfa_launcher::GameSourceKind::kDiscImageXiso},
      {"fb20.iso", 0x0000FB20ULL, acfa_launcher::GameSourceKind::kDiscImageGdfxOther},
      {"20600.iso", 0x00020600ULL, acfa_launcher::GameSourceKind::kDiscImageGdfxOther},
      {"xgd3.iso", 0x02080000ULL, acfa_launcher::GameSourceKind::kDiscImageXgd3},
      {"xgd2.iso", 0x0FD90000ULL, acfa_launcher::GameSourceKind::kDiscImageXgd2},
  };

  for (const auto& c : cases) {
    const auto p = temp_dir / c.name;
    Expect(WriteSparseGdfxFile(p, c.offset, kMagic),
           "Failed to create sparse test image");
    const auto res = acfa_launcher::ValidateGameSource(p);
    Expect(res.valid, c.name);
    Expect(res.IsDiscImage(), "IsDiscImage() should be true");
    Expect(res.kind == c.expected_kind, "Unexpected GameSourceKind");
    Expect(res.gdfx_offset == c.offset, "Unexpected gdfx_offset");
  }

  const auto bad_iso = temp_dir / "invalid.iso";
  Expect(WriteSparseGdfxFile(bad_iso, 0x00000000ULL, "NOT*A*VALID*XBOX*IMG"),
         "Failed to create invalid test image");
  const auto bad_res = acfa_launcher::ValidateGameSource(bad_iso);
  Expect(!bad_res.valid, "Invalid ISO must be rejected");
  Expect(!bad_res.IsDiscImage(), "Invalid ISO IsDiscImage() must be false");
}

void TestExtractedFolderValidation(const std::filesystem::path& temp_dir) {
  const auto valid_dir = temp_dir / "valid_folder";
  std::filesystem::create_directories(valid_dir);
  {
    std::ofstream out(valid_dir / "default.xex", std::ios::binary);
    out.write("XEX2\x00\x00\x00\x00", 8);
  }
  const auto valid_res = acfa_launcher::ValidateGameSource(valid_dir);
  Expect(valid_res.valid, "Valid extracted folder should pass");
  Expect(valid_res.kind == acfa_launcher::GameSourceKind::kExtractedFolder,
         "Valid folder kind mismatch");
  Expect(!valid_res.IsDiscImage(), "Folder IsDiscImage() must be false");

  const auto missing_dir = temp_dir / "missing_folder";
  std::filesystem::create_directories(missing_dir);
  const auto missing_res = acfa_launcher::ValidateGameSource(missing_dir);
  Expect(!missing_res.valid, "Missing default.xex should fail");

  const auto corrupt_dir = temp_dir / "corrupt_folder";
  std::filesystem::create_directories(corrupt_dir);
  {
    std::ofstream out(corrupt_dir / "default.xex", std::ios::binary);
    out.write("BAD!\x00\x00\x00\x00", 8);
  }
  const auto corrupt_res = acfa_launcher::ValidateGameSource(corrupt_dir);
  Expect(!corrupt_res.valid, "Corrupt default.xex should fail");

  const auto empty_res = acfa_launcher::ValidateGameSource({});
  Expect(!empty_res.valid, "Empty path should fail");
}

void TestConfigRoundTripAndPreservation(const std::filesystem::path& temp_dir) {
  // Aniso mapping
  Expect(acfa_launcher::IntToAnisoMode(0) == acfa_launcher::AnisoMode::kOff,
         "IntToAnisoMode(0)");
  Expect(acfa_launcher::IntToAnisoMode(3) == acfa_launcher::AnisoMode::k4x,
         "IntToAnisoMode(3)");
  Expect(acfa_launcher::IntToAnisoMode(4) == acfa_launcher::AnisoMode::k8x,
         "IntToAnisoMode(4)");
  Expect(acfa_launcher::IntToAnisoMode(5) == acfa_launcher::AnisoMode::k16x,
         "IntToAnisoMode(5)");
  Expect(acfa_launcher::IntToAnisoMode(16) == acfa_launcher::AnisoMode::k16x,
         "IntToAnisoMode(16)");
  Expect(acfa_launcher::IntToAnisoMode(8) == acfa_launcher::AnisoMode::k8x,
         "IntToAnisoMode(8)");

  const auto acfa_toml = temp_dir / "acfa.toml";
  const auto f6_ini = temp_dir / "acfa_f6_settings.ini";

  // Seed acfa.toml with comments and unrelated keys.
  {
    std::ofstream out(acfa_toml, std::ios::binary);
    out << "# Top comment preserved\n"
        << "[title]\n"
        << "name = \"ACFA\" # inline comment\n"
        << "game_root = \"C:/Old/Path.iso\"\n\n"
        << "[custom]\n"
        << "keep_me = 42\n\n"
        << "[gpu]\n"
        << "backend = \"vulkan\"\n"
        << "vsync = false\n";
  }

  // Seed acfa_f6_settings.ini with unrelated keys & comments.
  {
    std::ofstream out(f6_ini, std::ios::binary);
    out << "# Existing F6 settings comment\n"
        << "[gtao]\n"
        << "gtao_enabled=0\n"
        << "gtao_radius=2.500000\n\n"
        << "[contact_shadows]\n"
        << "contact_shadow_enabled=1\n\n"
        << "[exposure]\n"
        << "image_exposure=1.150000\n\n"
        << "[shadows]\n"
        << "shadow_override_enabled=1\n"
        << "shadow_cascade_scale=1.750000\n\n"
        << "[rubicon_aa]\n"
        << "rubicon_aa_stability=0.880000\n\n"
        << "[smaa]\n"
        << "smaa_preset=3\n"
        << "smaa_enabled=0\n";
  }

  // Verify defaults for new checkboxes.
  {
    const auto defaults = acfa_launcher::LoadSettings(
        temp_dir / "nonexistent.toml", temp_dir / "nonexistent.ini");
    Expect(defaults.nvidia_pcss == false, "default nvidia_pcss should be false");
    Expect(defaults.volumetric_fog == false,
           "default volumetric_fog should be false");
  }

  // Case 1: SMAA + 2x Shadows + DoF Off + Original Phong + GTAO + PCSS + Volumetric Fog
  acfa_launcher::LauncherSettings s1;
  s1.game_root = "D:\\Games\\Armored Core For Answer\\ACFA.iso";
  s1.resolution_scale = acfa_launcher::ResolutionScale::k2160p_3x;
  s1.vsync = true;
  s1.ao_mode = acfa_launcher::AoMode::kBitmaskGtao;
  s1.aa_mode = acfa_launcher::AaMode::kSmaa;
  s1.aniso_mode = acfa_launcher::AnisoMode::k8x;
  s1.shadow_resolution = acfa_launcher::ShadowResolution::k2x3840;
  s1.depth_of_field = false;
  s1.shading_model = acfa_launcher::ShadingModel::kOriginalPhong;
  s1.nvidia_pcss = true;
  s1.volumetric_fog = true;

  Expect(acfa_launcher::SaveSettings(s1, acfa_toml, f6_ini).ok,
         "SaveSettings s1 failed");

  const auto l1 = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
  Expect(l1.game_root == "D:/Games/Armored Core For Answer/ACFA.iso",
         "s1 game_root normalization failed");
  Expect(l1.resolution_scale == acfa_launcher::ResolutionScale::k2160p_3x, "s1 res");
  Expect(l1.vsync == true, "s1 vsync");
  Expect(l1.ao_mode == acfa_launcher::AoMode::kBitmaskGtao, "s1 ao");
  Expect(l1.aa_mode == acfa_launcher::AaMode::kSmaa, "s1 aa");
  Expect(l1.aniso_mode == acfa_launcher::AnisoMode::k8x, "s1 aniso");
  Expect(l1.shadow_resolution == acfa_launcher::ShadowResolution::k2x3840, "s1 shadow res");
  Expect(l1.depth_of_field == false, "s1 dof");
  Expect(l1.shading_model == acfa_launcher::ShadingModel::kOriginalPhong, "s1 shading");
  Expect(l1.nvidia_pcss == true, "s1 nvidia_pcss");
  Expect(l1.volumetric_fog == true, "s1 volumetric_fog");

  const std::string toml1 = ReadAllText(acfa_toml);
  Expect(toml1.find("# Top comment preserved") != std::string::npos,
         "acfa.toml top comment lost");
  Expect(toml1.find("name = \"ACFA\" # inline comment") != std::string::npos,
         "acfa.toml unrelated [title] key lost");
  Expect(toml1.find("keep_me = 42") != std::string::npos,
         "acfa.toml unrelated [custom] key lost");
  Expect(toml1.find("backend = \"vulkan\"") != std::string::npos,
         "acfa.toml unrelated [gpu] key lost");
  Expect(toml1.find("native_2x_msaa = true") != std::string::npos,
         "acfa.toml native_2x_msaa = true missing");
  Expect(toml1.find("disable_2x_msaa = true") != std::string::npos,
         "acfa.toml disable_2x_msaa = true expected for kSmaa");
  Expect(toml1.find("swap_post_effect = \"none\"") != std::string::npos,
         "Expected swap_post_effect = \"none\" for kSmaa");
  Expect(toml1.find("anisotropic_override = 4") != std::string::npos,
         "Expected ReXGlue enum 4 for 8x anisotropic_override");

  const std::string ini1 = ReadAllText(f6_ini);
  Expect(ini1.find("# Existing F6 settings comment") != std::string::npos,
         "INI comment lost");
  Expect(ini1.find("gtao_radius=2.500000") != std::string::npos,
         "INI gtao_radius lost");
  Expect(ini1.find("image_exposure=1.150000") != std::string::npos,
         "INI image_exposure lost");
  Expect(ini1.find("contact_shadow_enabled=1") != std::string::npos,
         "INI untouched contact_shadow_enabled=1 was modified");
  Expect(ini1.find("rubicon_aa_stability=0.880000") != std::string::npos,
         "INI untouched rubicon_aa_stability=0.880000 was modified");
  Expect(ini1.find("smaa_preset=3") != std::string::npos,
         "INI smaa_preset lost");
  Expect(ini1.find("gtao_enabled=1") != std::string::npos, "s1 gtao_enabled=1");
  Expect(ini1.find("shadow_override_enabled=1") != std::string::npos, "s1 shadow_override_enabled=1 preserved");
  Expect(ini1.find("shadow_resolution_scale=2") != std::string::npos, "s1 shadow_resolution_scale=2");
  Expect(ini1.find("shadow_pcf_sync_grid=1") != std::string::npos, "s1 shadow_pcf_sync_grid=1");
  Expect(ini1.find("shadow_cascade_scale=1.750000") != std::string::npos, "s1 shadow_cascade_scale=1.750000 preserved");
  Expect(ini1.find("shadow_filter_mode=2") != std::string::npos, "s1 shadow_filter_mode=2");
  Expect(ini1.find("shadow_pcss_enabled=1") != std::string::npos, "s1 shadow_pcss_enabled=1");
  Expect(ini1.find("volfog_enabled=1") != std::string::npos, "s1 volfog_enabled=1");
  Expect(ini1.find("disable_dof=1") != std::string::npos, "s1 disable_dof=1");
  Expect(ini1.find("smaa_enabled=1") != std::string::npos, "s1 smaa_enabled=1");
  Expect(ini1.find("ggx_enabled=0") != std::string::npos, "s1 ggx_enabled=0");

  // Case 2: FXAA + Original 1920 Shadow + DoF On + GGX + Original AO + PCSS Off + Volumetric Fog Off
  acfa_launcher::LauncherSettings s2;
  s2.game_root = "E:/Extracted";
  s2.resolution_scale = acfa_launcher::ResolutionScale::k720p_1x;
  s2.vsync = false;
  s2.ao_mode = acfa_launcher::AoMode::kOriginal;
  s2.aa_mode = acfa_launcher::AaMode::kFxaa;
  s2.aniso_mode = acfa_launcher::AnisoMode::kOff;
  s2.shadow_resolution = acfa_launcher::ShadowResolution::kOriginal1920;
  s2.depth_of_field = true;
  s2.shading_model = acfa_launcher::ShadingModel::kGgx;
  s2.nvidia_pcss = false;
  s2.volumetric_fog = false;

  Expect(acfa_launcher::SaveSettings(s2, acfa_toml, f6_ini).ok,
         "SaveSettings s2 failed");
  const auto l2 = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
  Expect(l2.resolution_scale == acfa_launcher::ResolutionScale::k720p_1x, "s2 res");
  Expect(l2.vsync == false, "s2 vsync");
  Expect(l2.ao_mode == acfa_launcher::AoMode::kOriginal, "s2 ao");
  Expect(l2.aa_mode == acfa_launcher::AaMode::kFxaa, "s2 aa");
  Expect(l2.aniso_mode == acfa_launcher::AnisoMode::kOff, "s2 aniso");
  Expect(l2.shadow_resolution == acfa_launcher::ShadowResolution::kOriginal1920, "s2 shadow res");
  Expect(l2.depth_of_field == true, "s2 dof");
  Expect(l2.shading_model == acfa_launcher::ShadingModel::kGgx, "s2 shading");
  Expect(l2.nvidia_pcss == false, "s2 nvidia_pcss");
  Expect(l2.volumetric_fog == false, "s2 volumetric_fog");

  const std::string toml2 = ReadAllText(acfa_toml);
  Expect(toml2.find("swap_post_effect = \"fxaa\"") != std::string::npos,
         "Expected swap_post_effect = \"fxaa\" for kFxaa");
  Expect(toml2.find("disable_2x_msaa = true") != std::string::npos,
         "Expected disable_2x_msaa = true for kFxaa");
  const std::string ini2 = ReadAllText(f6_ini);
  Expect(ini2.find("smaa_enabled=0") != std::string::npos, "s2 smaa_enabled=0");
  Expect(ini2.find("shadow_resolution_scale=1") != std::string::npos, "s2 shadow_resolution_scale=1");
  Expect(ini2.find("shadow_pcf_sync_grid=0") != std::string::npos, "s2 shadow_pcf_sync_grid=0");
  Expect(ini2.find("shadow_override_enabled=1") != std::string::npos, "s2 shadow_override_enabled=1 preserved");
  Expect(ini2.find("shadow_cascade_scale=1.750000") != std::string::npos, "s2 shadow_cascade_scale=1.750000 preserved");
  Expect(ini2.find("shadow_filter_mode=1") != std::string::npos, "s2 shadow_filter_mode=1");
  Expect(ini2.find("shadow_pcss_enabled=0") != std::string::npos, "s2 shadow_pcss_enabled=0");
  Expect(ini2.find("volfog_enabled=0") != std::string::npos, "s2 volfog_enabled=0");
  Expect(ini2.find("disable_dof=0") != std::string::npos, "s2 disable_dof=0");
  Expect(ini2.find("ggx_enabled=1") != std::string::npos, "s2 ggx_enabled=1");

  // Case 3: MSAA Original + unrelated keys still preserved
  acfa_launcher::LauncherSettings s3 = s2;
  s3.aa_mode = acfa_launcher::AaMode::kMsaaOriginal;
  Expect(acfa_launcher::SaveSettings(s3, acfa_toml, f6_ini).ok,
         "SaveSettings s3 failed");
  const auto l3 = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
  Expect(l3.aa_mode == acfa_launcher::AaMode::kMsaaOriginal, "s3 aa");

  const std::string toml3 = ReadAllText(acfa_toml);
  Expect(toml3.find("swap_post_effect = \"none\"") != std::string::npos,
         "Expected swap_post_effect = \"none\" for kMsaaOriginal");
  Expect(toml3.find("native_2x_msaa = true") != std::string::npos,
         "Expected native_2x_msaa = true for kMsaaOriginal");
  Expect(toml3.find("disable_2x_msaa = false") != std::string::npos,
         "Expected disable_2x_msaa = false for kMsaaOriginal");
  const std::string ini3 = ReadAllText(f6_ini);
  Expect(ini3.find("smaa_enabled=0") != std::string::npos, "s3 smaa_enabled=0");
  Expect(ini3.find("shadow_override_enabled=1") != std::string::npos, "s3 shadow_override_enabled preserved");
  Expect(ini3.find("shadow_cascade_scale=1.750000") != std::string::npos, "s3 shadow_cascade_scale preserved");
  Expect(ini3.find("gtao_radius=2.500000") != std::string::npos, "s3 gtao_radius preserved");
  Expect(ini3.find("image_exposure=1.150000") != std::string::npos, "s3 image_exposure preserved");
  Expect(ini3.find("contact_shadow_enabled=1") != std::string::npos, "s3 contact_shadow_enabled preserved");
  Expect(ini3.find("rubicon_aa_stability=0.880000") != std::string::npos, "s3 rubicon_aa_stability preserved");
  Expect(ini3.find("smaa_preset=3") != std::string::npos, "s3 smaa_preset preserved");

  // Case 4: Rational presets + Steam Deck 16:10 + clean reset when switching back to 16:9
  auto test_preset = [&](acfa_launcher::ResolutionScale preset, const char* label,
                         const char* exp_x, const char* exp_xd,
                         const char* exp_y, const char* exp_yd,
                         const char* exp_aspect, const char* exp_ui_res) {
    acfa_launcher::LauncherSettings s = s3;
    s.resolution_scale = preset;
    Expect(acfa_launcher::SaveSettings(s, acfa_toml, f6_ini).ok,
           (std::string("SaveSettings failed for ") + label).c_str());
    const auto loaded = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
    Expect(loaded.resolution_scale == preset,
           (std::string("Round-trip mismatch for ") + label).c_str());
    const std::string t = ReadAllText(acfa_toml);
    Expect(t.find(std::string("resolution_scale_x = ") + exp_x) != std::string::npos,
           (std::string(label) + " resolution_scale_x").c_str());
    Expect(t.find(std::string("resolution_scale_x_denom = ") + exp_xd) != std::string::npos,
           (std::string(label) + " resolution_scale_x_denom").c_str());
    Expect(t.find(std::string("resolution_scale_y = ") + exp_y) != std::string::npos,
           (std::string(label) + " resolution_scale_y").c_str());
    Expect(t.find(std::string("resolution_scale_y_denom = ") + exp_yd) != std::string::npos,
           (std::string(label) + " resolution_scale_y_denom").c_str());
    Expect(t.find(std::string("present_aspect = \"") + exp_aspect + "\"") != std::string::npos,
           (std::string(label) + " present_aspect").c_str());
    Expect(t.find(std::string("resolution = \"") + exp_ui_res + "\"") != std::string::npos,
           (std::string(label) + " [ui] resolution").c_str());
  };

  test_preset(acfa_launcher::ResolutionScale::k800p_SteamDeck, "Steam Deck", "1", "1", "5", "4", "16:10", "1280x800");
  test_preset(acfa_launcher::ResolutionScale::k900p_1_25x, "900p", "5", "4", "5", "4", "", "");
  test_preset(acfa_launcher::ResolutionScale::k1080p_1_5x, "1080p", "3", "2", "3", "2", "", "");
  test_preset(acfa_launcher::ResolutionScale::k1440p_2x, "1440p", "2", "1", "2", "1", "", "");
  test_preset(acfa_launcher::ResolutionScale::k2160p_3x, "2160p", "3", "1", "3", "1", "", "");
  test_preset(acfa_launcher::ResolutionScale::k720p_1x, "720p", "1", "1", "1", "1", "", "");
}

void TestSsaaEffectiveResolutionAndRoundTrip(const std::filesystem::path& temp_dir) {
  using acfa_launcher::AaMode;
  using acfa_launcher::ComputeEffectiveResolution;
  using acfa_launcher::RecommendAutoSsaaStep;
  using acfa_launcher::ResolutionScale;

  // 1440p base
  {
    const auto r125 = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kSsaa125x);
    Expect(r125.x_num == 5 && r125.x_denom == 2 && r125.width == 3200 && r125.height == 1800 && !r125.clamped,
           "1440p + SSAA 1.25x -> 5/2 (3200x1800)");
    const auto r150 = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kSsaa150x);
    Expect(r150.x_num == 3 && r150.x_denom == 1 && r150.width == 3840 && r150.height == 2160 && !r150.clamped,
           "1440p + SSAA 1.5x -> 3/1 (3840x2160)");
    const auto r200 = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kSsaa200x);
    Expect(r200.x_num == 4 && r200.x_denom == 1 && r200.width == 5120 && r200.height == 2880 && !r200.clamped,
           "1440p + SSAA 2x -> 4/1 (5120x2880)");
  }

  // 1080p base
  {
    const auto r125 = ComputeEffectiveResolution(ResolutionScale::k1080p_1_5x, AaMode::kSsaa125x);
    Expect(r125.x_num == 2 && r125.x_denom == 1 && r125.width == 2560 && r125.height == 1440,
           "1080p + SSAA 1.25x -> 2/1 (2560x1440)");
    const auto r150 = ComputeEffectiveResolution(ResolutionScale::k1080p_1_5x, AaMode::kSsaa150x);
    Expect(r150.x_num == 9 && r150.x_denom == 4 && r150.width == 2880 && r150.height == 1620,
           "1080p + SSAA 1.5x -> 9/4 (2880x1620)");
    const auto r200 = ComputeEffectiveResolution(ResolutionScale::k1080p_1_5x, AaMode::kSsaa200x);
    Expect(r200.x_num == 3 && r200.x_denom == 1 && r200.width == 3840 && r200.height == 2160,
           "1080p + SSAA 2x -> 3/1 (3840x2160)");
  }

  // 720p base
  {
    const auto r125 = ComputeEffectiveResolution(ResolutionScale::k720p_1x, AaMode::kSsaa125x);
    Expect(r125.x_num == 5 && r125.x_denom == 4 && r125.width == 1600 && r125.height == 900,
           "720p + SSAA 1.25x -> 5/4 (1600x900)");
    const auto r150 = ComputeEffectiveResolution(ResolutionScale::k720p_1x, AaMode::kSsaa150x);
    Expect(r150.x_num == 3 && r150.x_denom == 2 && r150.width == 1920 && r150.height == 1080,
           "720p + SSAA 1.5x -> 3/2 (1920x1080)");
    const auto r200 = ComputeEffectiveResolution(ResolutionScale::k720p_1x, AaMode::kSsaa200x);
    Expect(r200.x_num == 2 && r200.x_denom == 1 && r200.width == 2560 && r200.height == 1440,
           "720p + SSAA 2x -> 2/1 (2560x1440)");
  }

  // 2160p base (4x clamp check)
  {
    const auto r125 = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kSsaa125x);
    Expect(r125.x_num == 15 && r125.x_denom == 4 && r125.width == 4800 && r125.height == 2700 && !r125.clamped,
           "2160p + SSAA 1.25x -> 15/4 (4800x2700)");
    const auto r150 = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kSsaa150x);
    Expect(r150.x_num == 4 && r150.x_denom == 1 && r150.clamped,
           "2160p + SSAA 1.5x clamps to 4/1");
    const auto r200 = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kSsaa200x);
    Expect(r200.x_num == 4 && r200.x_denom == 1 && r200.clamped,
           "2160p + SSAA 2x clamps to 4/1");
  }

  // Steam Deck 16:10 base
  {
    const auto r200 = ComputeEffectiveResolution(ResolutionScale::k800p_SteamDeck, AaMode::kSsaa200x);
    Expect(r200.x_num == 2 && r200.x_denom == 1 && r200.y_num == 5 && r200.y_denom == 2 &&
               r200.width == 2560 && r200.height == 1800 && r200.present_aspect == "16:10",
           "SteamDeck + SSAA 2x -> 2/1 x 5/2 (2560x1800)");
  }

  // Auto recommendation VRAM tiers + calibrated override
  Expect(RecommendAutoSsaaStep(ResolutionScale::k1080p_1_5x, 16384, 0) == AaMode::kSsaa200x,
         "Auto 16GB @1080p -> 2x");
  Expect(RecommendAutoSsaaStep(ResolutionScale::k1440p_2x, 16384, 0) == AaMode::kSsaa150x,
         "Auto 16GB @1440p -> 1.5x");
  Expect(RecommendAutoSsaaStep(ResolutionScale::k1440p_2x, 8192, 0) == AaMode::kSsaa125x,
         "Auto 8GB @1440p -> 1.25x");
  Expect(RecommendAutoSsaaStep(ResolutionScale::k1080p_1_5x, 4096, 0) == AaMode::kSsaa125x,
         "Auto 4GB @1080p -> 1.25x");
  Expect(RecommendAutoSsaaStep(ResolutionScale::k1440p_2x, 4096, 3) == AaMode::kSsaa200x,
         "Auto calibrated_step=3 overrides VRAM tier");

  // Full SaveSettings -> LoadSettings round-trip preserving calibrated step and unrelated keys
  const auto acfa_toml = temp_dir / "ssaa_acfa.toml";
  const auto f6_ini = temp_dir / "ssaa_f6.ini";
  {
    std::ofstream out(f6_ini, std::ios::binary);
    out << "[ssaa]\n"
        << "ssaa_calibrated_step=2\n"
        << "ssaa_calibrated_gpu_p95_ms=8.450000\n"
        << "[gtao]\n"
        << "gtao_radius=3.500000\n";
  }

  auto test_ssaa_rt = [&](AaMode mode, AaMode auto_step, ResolutionScale base_res,
                          const char* exp_x, const char* exp_xd) {
    acfa_launcher::LauncherSettings s;
    s.resolution_scale = base_res;
    s.aa_mode = mode;
    s.ssaa_auto_resolved_step = auto_step;
    Expect(acfa_launcher::SaveSettings(s, acfa_toml, f6_ini).ok, "SaveSettings SSAA ok");
    const auto loaded = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
    Expect(loaded.aa_mode == mode, "SSAA round-trip aa_mode");
    Expect(loaded.resolution_scale == base_res, "SSAA round-trip base resolution_scale");
    Expect(loaded.ssaa_calibrated_step == 2, "SSAA calibration step preserved");
    const std::string t = ReadAllText(acfa_toml);
    Expect(t.find(std::string("resolution_scale_x = ") + exp_x) != std::string::npos,
           "SSAA effective resolution_scale_x");
    Expect(t.find(std::string("resolution_scale_x_denom = ") + exp_xd) != std::string::npos,
           "SSAA effective resolution_scale_x_denom");
    Expect(t.find("swap_post_effect = \"none\"") != std::string::npos,
           "SSAA disables swap FXAA");
    const std::string ini = ReadAllText(f6_ini);
    Expect(ini.find("smaa_enabled=0") != std::string::npos, "SSAA disables SMAA");
    Expect(ini.find("ssaa_filter=1") != std::string::npos, "SSAA sets Lanczos2 filter=1");
    Expect(ini.find("ssaa_calibrated_step=2") != std::string::npos,
           "SSAA INI preserves calibrated step");
    Expect(ini.find("gtao_radius=3.500000") != std::string::npos,
           "SSAA INI preserves unrelated keys");
  };

  test_ssaa_rt(AaMode::kSsaa125x, AaMode::kSsaa150x, ResolutionScale::k1440p_2x, "5", "2");
  test_ssaa_rt(AaMode::kSsaa150x, AaMode::kSsaa150x, ResolutionScale::k1440p_2x, "3", "1");
  test_ssaa_rt(AaMode::kSsaa200x, AaMode::kSsaa150x, ResolutionScale::k1440p_2x, "4", "1");
  test_ssaa_rt(AaMode::kSsaaAuto, AaMode::kSsaa150x, ResolutionScale::k1080p_1_5x, "9", "4");
}

void TestUpscalingDlssAndReflexRoundTrip(const std::filesystem::path& temp_dir) {
  using acfa_launcher::AaMode;
  using acfa_launcher::ComputeEffectiveResolution;
  using acfa_launcher::LowLatencyMode;
  using acfa_launcher::ResolutionScale;
  using acfa_launcher::UpscalerBackend;
  using acfa_launcher::UpscalerMode;

  // 1. 4K (2160p) DLSS scaling table
  {
    const auto perf = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kPerformance);
    Expect(perf.x_num == 3 && perf.x_denom == 2 && perf.width == 1920 && perf.height == 1080 &&
               perf.target_width == 3840 && perf.target_height == 2160 && !perf.clamped,
           "4K DLSS Performance -> 3/2 (1920x1080 -> 3840x2160)");

    const auto bal = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kMsaaOriginal,
                                                AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                UpscalerMode::kBalanced);
    Expect(bal.x_num == 7 && bal.x_denom == 4 && bal.width == 2240 && bal.height == 1260 &&
               bal.target_width == 3840 && bal.target_height == 2160 && !bal.clamped,
           "4K DLSS Balanced -> 7/4 (2240x1260 -> 3840x2160)");

    const auto qual = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kQuality);
    Expect(qual.x_num == 2 && qual.x_denom == 1 && qual.width == 2560 && qual.height == 1440 &&
               qual.target_width == 3840 && qual.target_height == 2160 && !qual.clamped,
           "4K DLSS Quality -> 2/1 (2560x1440 -> 3840x2160)");

    const auto dlaa = ComputeEffectiveResolution(ResolutionScale::k2160p_3x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kNativeRes);
    Expect(dlaa.x_num == 3 && dlaa.x_denom == 1 && dlaa.width == 3840 && dlaa.height == 2160 &&
               dlaa.target_width == 3840 && dlaa.target_height == 2160 && !dlaa.clamped,
           "4K DLSS Native Res (DLAA) -> 3/1 (3840x2160 -> 3840x2160)");
  }

  // 2. 1440p DLSS scaling table
  {
    const auto perf = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kPerformance);
    Expect(perf.x_num == 1 && perf.x_denom == 1 && perf.width == 1280 && perf.height == 720 &&
               perf.target_width == 2560 && perf.target_height == 1440,
           "1440p DLSS Performance -> 1/1 (1280x720 -> 2560x1440)");

    const auto bal = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kMsaaOriginal,
                                                AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                UpscalerMode::kBalanced);
    Expect(bal.x_num == 5 && bal.x_denom == 4 && bal.width == 1600 && bal.height == 900 &&
               bal.target_width == 2560 && bal.target_height == 1440,
           "1440p DLSS Balanced -> 5/4 (1600x900 -> 2560x1440)");

    const auto qual = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kQuality);
    Expect(qual.x_num == 3 && qual.x_denom == 2 && qual.width == 1920 && qual.height == 1080 &&
               qual.target_width == 2560 && qual.target_height == 1440,
           "1440p DLSS Quality -> 3/2 (1920x1080 -> 2560x1440)");

    const auto dlaa = ComputeEffectiveResolution(ResolutionScale::k1440p_2x, AaMode::kMsaaOriginal,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kNativeRes);
    Expect(dlaa.x_num == 2 && dlaa.x_denom == 1 && dlaa.width == 2560 && dlaa.height == 1440 &&
               dlaa.target_width == 2560 && dlaa.target_height == 1440,
           "1440p DLSS Native Res (DLAA) -> 2/1 (2560x1440)");
  }

  // 3. 1080p clamped floor (1x = 1280x720 -> 1920x1080) & Native Res (1920x1080)
  {
    const auto qual = ComputeEffectiveResolution(ResolutionScale::k1080p_1_5x, AaMode::kSmaa,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kQuality);
    Expect(qual.x_num == 1 && qual.x_denom == 1 && qual.width == 1280 && qual.height == 720 &&
               qual.target_width == 1920 && qual.target_height == 1080 && qual.clamped,
           "1080p DLSS Quality clamps to 1/1 (1280x720 -> 1920x1080)");

    const auto dlaa = ComputeEffectiveResolution(ResolutionScale::k1080p_1_5x, AaMode::kSmaa,
                                                 AaMode::kSsaa150x, UpscalerBackend::kDlss,
                                                 UpscalerMode::kNativeRes);
    Expect(dlaa.x_num == 3 && dlaa.x_denom == 2 && dlaa.width == 1920 && dlaa.height == 1080 &&
               dlaa.target_width == 1920 && dlaa.target_height == 1080 && !dlaa.clamped,
           "1080p DLSS Native Res (DLAA) -> 3/2 (1920x1080)");
  }

  // 4. SaveSettings -> LoadSettings round-trip for DLSS + Reflex Boost + AA override
  const auto acfa_toml = temp_dir / "dlss_acfa.toml";
  const auto f6_ini = temp_dir / "dlss_f6.ini";
  {
    acfa_launcher::LauncherSettings s;
    s.resolution_scale = ResolutionScale::k2160p_3x;
    s.upscaler_backend = UpscalerBackend::kDlss;
    s.upscaler_mode = UpscalerMode::kQuality;
    s.aa_mode = AaMode::kMsaaOriginal;  // Must be overridden when DLSS is active!
    s.low_latency_mode = LowLatencyMode::kOnBoost;

    Expect(acfa_launcher::SaveSettings(s, acfa_toml, f6_ini).ok, "SaveSettings DLSS ok");
    const auto loaded = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
    Expect(loaded.upscaler_backend == UpscalerBackend::kDlss, "DLSS backend round-trip");
    Expect(loaded.upscaler_mode == UpscalerMode::kQuality, "DLSS mode round-trip");
    Expect(loaded.resolution_scale == ResolutionScale::k2160p_3x,
           "DLSS restores target resolution_scale from upscaler_base_res");
    Expect(loaded.low_latency_mode == LowLatencyMode::kOnBoost, "LowLatency On+Boost round-trip");

    const std::string t = ReadAllText(acfa_toml);
    Expect(t.find("resolution_scale_x = 2") != std::string::npos,
           "4K DLSS Quality writes 2/1 internal render scale");
    Expect(t.find("disable_2x_msaa = true") != std::string::npos,
           "DLSS forces disable_2x_msaa = true");
    Expect(t.find("swap_post_effect = \"none\"") != std::string::npos,
           "DLSS forces swap_post_effect = \"none\"");

    const std::string ini = ReadAllText(f6_ini);
    Expect(ini.find("upscaler_backend=2") != std::string::npos, "upscaler_backend=2 written");
    Expect(ini.find("upscaler_mode=2") != std::string::npos, "upscaler_mode=2 written");
    Expect(ini.find("upscaler_target_w=3840") != std::string::npos, "upscaler_target_w=3840");
    Expect(ini.find("upscaler_target_h=2160") != std::string::npos, "upscaler_target_h=2160");
    Expect(ini.find("smaa_enabled=0") != std::string::npos, "DLSS forces smaa_enabled=0");
    Expect(ini.find("ssaa_mode=0") != std::string::npos, "DLSS forces ssaa_mode=0");
    Expect(ini.find("rubicon_aa_enabled=0") != std::string::npos,
           "DLSS forces rubicon_aa_enabled=0");
    Expect(ini.find("low_latency_mode=2") != std::string::npos, "low_latency_mode=2 written");
    Expect(ini.find("reflex_mode=2") != std::string::npos, "reflex_mode=2 legacy mirror written");
  }

  // 5. RUBICON-SR Native Res + Low Latency On round-trip
  {
    acfa_launcher::LauncherSettings s;
    s.resolution_scale = ResolutionScale::k1440p_2x;
    s.upscaler_backend = UpscalerBackend::kRubiconSr;
    s.upscaler_mode = UpscalerMode::kNativeRes;
    s.low_latency_mode = LowLatencyMode::kOn;

    Expect(acfa_launcher::SaveSettings(s, acfa_toml, f6_ini).ok, "SaveSettings RUBICON-SR ok");
    const auto loaded = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
    Expect(loaded.upscaler_backend == UpscalerBackend::kRubiconSr, "RUBICON-SR backend round-trip");
    Expect(loaded.upscaler_mode == UpscalerMode::kNativeRes, "RUBICON-SR Native Res round-trip");
    Expect(loaded.resolution_scale == ResolutionScale::k1440p_2x, "RUBICON-SR base res round-trip");
    Expect(loaded.low_latency_mode == LowLatencyMode::kOn, "LowLatency On round-trip");

    const std::string ini = ReadAllText(f6_ini);
    Expect(ini.find("rubicon_aa_enabled=1") != std::string::npos,
           "RUBICON-SR sets rubicon_aa_enabled=1");
    Expect(ini.find("rubicon_sr_mode=1") != std::string::npos,
           "RUBICON-SR Native Res sets rubicon_sr_mode=1");
    Expect(ini.find("low_latency_mode=1") != std::string::npos, "low_latency_mode=1 written");
    Expect(ini.find("reflex_mode=1") != std::string::npos, "reflex_mode=1 legacy mirror written");
  }

  // 5b. AMD FSR (4 / 3.1) Quality & Native Res round-trip
  {
    const auto fsr_q = acfa_launcher::ComputeEffectiveResolution(
        ResolutionScale::k1440p_2x, AaMode::kSmaa, AaMode::kSsaa150x, UpscalerBackend::kFsr,
        UpscalerMode::kQuality);
    Expect(fsr_q.x_num == 3 && fsr_q.x_denom == 2 && fsr_q.width == 1920 && fsr_q.height == 1080,
           "FSR Quality at 1440p -> 3/2 (1920x1080)");
    Expect(fsr_q.target_width == 2560 && fsr_q.target_height == 1440,
           "FSR Quality at 1440p target -> 2560x1440");

    acfa_launcher::LauncherSettings s;
    s.resolution_scale = ResolutionScale::k1440p_2x;
    s.upscaler_backend = UpscalerBackend::kFsr;
    s.upscaler_mode = UpscalerMode::kBalanced;
    s.aa_mode = AaMode::kSmaa;
    Expect(acfa_launcher::SaveSettings(s, acfa_toml, f6_ini).ok, "SaveSettings FSR Balanced ok");
    const auto loaded = acfa_launcher::LoadSettings(acfa_toml, f6_ini);
    Expect(loaded.upscaler_backend == UpscalerBackend::kFsr, "FSR backend round-trip");
    Expect(loaded.upscaler_mode == UpscalerMode::kBalanced, "FSR Balanced round-trip");
    Expect(loaded.resolution_scale == ResolutionScale::k1440p_2x, "FSR base res round-trip");
    Expect(loaded.aa_mode == AaMode::kSmaa, "FSR preserves prior SMAA preference");

    const std::string ini = ReadAllText(f6_ini);
    Expect(ini.find("upscaler_backend=3") != std::string::npos, "upscaler_backend=3 written for FSR");
    Expect(ini.find("rubicon_aa_enabled=0") != std::string::npos, "FSR forces rubicon_aa_enabled=0");
    Expect(ini.find("smaa_enabled=0") != std::string::npos, "FSR suppresses SMAA");
    const std::string toml = ReadAllText(acfa_toml);
    Expect(toml.find("disable_2x_msaa = true") != std::string::npos, "FSR suppresses MSAA");
    Expect(toml.find("swap_post_effect = \"none\"") != std::string::npos, "FSR suppresses FXAA");

    // FSR Native Res (FSR Native AA) + [fsr] key preservation + AA-restore-on-disable
    {
      const auto fsr_toml = temp_dir / "fsr_full.toml";
      const auto fsr_ini = temp_dir / "fsr_full.ini";
      {
        std::ofstream out(fsr_ini, std::ios::binary);
        out << "[fsr]\nfsr_auto_exposure=0\nfsr_sharpness=0.35\nfsr_mip_bias_extra=-0.25\n";
      }
      acfa_launcher::LauncherSettings fs;
      fs.resolution_scale = ResolutionScale::k1440p_2x;
      fs.upscaler_backend = UpscalerBackend::kFsr;
      fs.upscaler_mode = UpscalerMode::kNativeRes;
      fs.aa_mode = AaMode::kSsaa150x;
      Expect(acfa_launcher::SaveSettings(fs, fsr_toml, fsr_ini).ok, "SaveSettings FSR Native AA ok");
      const std::string ini_after = ReadAllText(fsr_ini);
      Expect(ini_after.find("fsr_auto_exposure=0") != std::string::npos,
             "Launcher preserves [fsr] fsr_auto_exposure");
      Expect(ini_after.find("fsr_sharpness=0.35") != std::string::npos,
             "Launcher preserves [fsr] fsr_sharpness");
      Expect(ini_after.find("fsr_mip_bias_extra=-0.25") != std::string::npos,
             "Launcher preserves [fsr] fsr_mip_bias_extra");

      auto fs_loaded = acfa_launcher::LoadSettings(fsr_toml, fsr_ini);
      Expect(fs_loaded.upscaler_backend == UpscalerBackend::kFsr, "FSR Native AA backend reload");
      Expect(fs_loaded.upscaler_mode == UpscalerMode::kNativeRes, "FSR Native AA mode reload");
      Expect(fs_loaded.aa_mode == AaMode::kSsaa150x, "FSR preserves prior SSAA preference");

      fs_loaded.upscaler_backend = UpscalerBackend::kOff;
      Expect(acfa_launcher::SaveSettings(fs_loaded, fsr_toml, fsr_ini).ok, "Disable FSR save ok");
      const auto fs_off = acfa_launcher::LoadSettings(fsr_toml, fsr_ini);
      Expect(fs_off.upscaler_backend == UpscalerBackend::kOff, "FSR disabled cleanly");
      Expect(fs_off.aa_mode == AaMode::kSsaa150x, "Disabling FSR restores prior SSAA 1.5x");
      Expect(fs_off.resolution_scale == ResolutionScale::k1440p_2x,
             "Disabling FSR restores 1440p base resolution");
    }

    // 5c. Intel XeSS Quality + Native Res + [xess] preservation + AA-restore-on-disable
    {
      const auto xess_q = acfa_launcher::ComputeEffectiveResolution(
          ResolutionScale::k1440p_2x, AaMode::kSmaa, AaMode::kSsaa150x, UpscalerBackend::kXess,
          UpscalerMode::kQuality);
      Expect(xess_q.x_num == 3 && xess_q.x_denom == 2 && xess_q.width == 1920 &&
                 xess_q.height == 1080 && xess_q.target_width == 2560 &&
                 xess_q.target_height == 1440,
             "XeSS Quality at 1440p -> 3/2 (1920x1080 -> 2560x1440)");
      const auto xess_naa = acfa_launcher::ComputeEffectiveResolution(
          ResolutionScale::k1440p_2x, AaMode::kSmaa, AaMode::kSsaa150x, UpscalerBackend::kXess,
          UpscalerMode::kNativeRes);
      Expect(xess_naa.x_num == 2 && xess_naa.x_denom == 1 && xess_naa.width == 2560 &&
                 xess_naa.height == 1440 && xess_naa.target_width == 2560 &&
                 xess_naa.target_height == 1440,
             "XeSS Native AA at 1440p -> 2/1 (2560x1440)");

      const auto xess_toml = temp_dir / "xess_full.toml";
      const auto xess_ini = temp_dir / "xess_full.ini";
      {
        std::ofstream out(xess_ini, std::ios::binary);
        out << "[xess]\nxess_auto_exposure=0\nxess_mip_bias_extra=-0.30\n";
      }
      acfa_launcher::LauncherSettings xs;
      xs.resolution_scale = ResolutionScale::k1440p_2x;
      xs.upscaler_backend = UpscalerBackend::kXess;
      xs.upscaler_mode = UpscalerMode::kQuality;
      xs.aa_mode = AaMode::kSmaa;
      xs.low_latency_mode = LowLatencyMode::kXell;
      Expect(acfa_launcher::SaveSettings(xs, xess_toml, xess_ini).ok, "SaveSettings XeSS ok");
      const std::string ini_after = ReadAllText(xess_ini);
      Expect(ini_after.find("upscaler_backend=4") != std::string::npos,
             "upscaler_backend=4 written for XeSS");
      Expect(ini_after.find("low_latency_mode=4") != std::string::npos,
             "XeSS test writes low_latency_mode=4 (Intel XeLL)");
      Expect(ini_after.find("reflex_mode=0") != std::string::npos,
             "Intel XeLL writes legacy reflex_mode=0");
      Expect(ini_after.find("xess_auto_exposure=0") != std::string::npos,
             "Launcher preserves [xess] xess_auto_exposure");
      Expect(ini_after.find("xess_mip_bias_extra=-0.30") != std::string::npos,
             "Launcher preserves [xess] xess_mip_bias_extra");
      Expect(ini_after.find("smaa_enabled=0") != std::string::npos, "XeSS suppresses SMAA");

      auto xs_loaded = acfa_launcher::LoadSettings(xess_toml, xess_ini);
      Expect(xs_loaded.upscaler_backend == UpscalerBackend::kXess, "XeSS backend reload");
      Expect(xs_loaded.upscaler_mode == UpscalerMode::kQuality, "XeSS Quality reload");
      Expect(xs_loaded.low_latency_mode == LowLatencyMode::kXell,
             "XeSS Intel XeLL low_latency_mode reload");
      Expect(xs_loaded.aa_mode == AaMode::kSmaa, "XeSS preserves prior SMAA preference");

      xs_loaded.upscaler_mode = UpscalerMode::kNativeRes;
      xs_loaded.low_latency_mode = LowLatencyMode::kAntiLag2;
      Expect(acfa_launcher::SaveSettings(xs_loaded, xess_toml, xess_ini).ok,
             "SaveSettings XeSS Native AA + Anti-Lag 2 ok");
      const auto xs_naa_loaded = acfa_launcher::LoadSettings(xess_toml, xess_ini);
      Expect(xs_naa_loaded.upscaler_backend == UpscalerBackend::kXess &&
                 xs_naa_loaded.upscaler_mode == UpscalerMode::kNativeRes &&
                 xs_naa_loaded.low_latency_mode == LowLatencyMode::kAntiLag2,
             "XeSS Native AA + AMD Anti-Lag 2 round-trip");

      xs_loaded.upscaler_backend = UpscalerBackend::kOff;
      Expect(acfa_launcher::SaveSettings(xs_loaded, xess_toml, xess_ini).ok,
             "Disable XeSS save ok");
      const auto xs_off = acfa_launcher::LoadSettings(xess_toml, xess_ini);
      Expect(xs_off.upscaler_backend == UpscalerBackend::kOff, "XeSS disabled cleanly");
      Expect(xs_off.aa_mode == AaMode::kSmaa, "Disabling XeSS restores prior SMAA");
    }
  }

  // 6. Legacy INI compatibility: rubicon_aa_enabled=1 without upscaler_backend -> kRubiconSr
  //    and legacy reflex_mode without low_latency_mode, plus low_latency_mode precedence.
  {
    const auto legacy_toml = temp_dir / "legacy_rubicon.toml";
    const auto legacy_ini = temp_dir / "legacy_rubicon.ini";
    {
      std::ofstream out(legacy_ini, std::ios::binary);
      out << "[rubicon_aa]\nrubicon_aa_enabled=1\n[reflex]\nreflex_mode=2\n";
    }
    const auto loaded = acfa_launcher::LoadSettings(legacy_toml, legacy_ini);
    Expect(loaded.upscaler_backend == UpscalerBackend::kRubiconSr,
           "Legacy rubicon_aa_enabled=1 maps to kRubiconSr");
    Expect(loaded.low_latency_mode == LowLatencyMode::kOnBoost,
           "Legacy reflex_mode=2 loads into low_latency_mode");

    const auto prec_ini = temp_dir / "ll_precedence.ini";
    {
      std::ofstream out(prec_ini, std::ios::binary);
      out << "[low_latency]\nlow_latency_mode=1\n[reflex]\nreflex_mode=2\n";
    }
    const auto loaded_prec = acfa_launcher::LoadSettings(legacy_toml, prec_ini);
    Expect(loaded_prec.low_latency_mode == LowLatencyMode::kOn,
           "low_latency_mode takes precedence over stale reflex_mode");

    // Upgrading a legacy [reflex]-only INI appends [low_latency] while preserving F6 reflex keys.
    const auto upgrade_toml = temp_dir / "upgrade_reflex.toml";
    const auto upgrade_ini = temp_dir / "upgrade_reflex.ini";
    {
      std::ofstream out(upgrade_ini, std::ios::binary);
      out << "[reflex]\nreflex_mode=2\nreflex_fps_limit=144\nreflex_markers_enabled=0\n";
    }
    auto upg = acfa_launcher::LoadSettings(upgrade_toml, upgrade_ini);
    Expect(upg.low_latency_mode == LowLatencyMode::kOnBoost,
           "Legacy [reflex]-only INI loads On+Boost");
    Expect(acfa_launcher::SaveSettings(upg, upgrade_toml, upgrade_ini).ok,
           "Upgrading legacy [reflex]-only INI succeeds");
    const std::string upg_text = ReadAllText(upgrade_ini);
    Expect(upg_text.find("[low_latency]") != std::string::npos &&
               upg_text.find("low_latency_mode=2") != std::string::npos,
           "Upgrade appends [low_latency] low_latency_mode=2");
    Expect(upg_text.find("reflex_fps_limit=144") != std::string::npos,
           "Upgrade preserves reflex_fps_limit=144");
    Expect(upg_text.find("reflex_markers_enabled=0") != std::string::npos,
           "Upgrade preserves reflex_markers_enabled=0");

    // Verify GPU vendor helpers for Reflex / Anti-Lag 2 / XeLL routing
    acfa_launcher::GpuAdapterInfo nv{.name = "RTX", .dedicated_vram_mb = 16384, .vendor_id = 0x10DEu, .valid = true};
    acfa_launcher::GpuAdapterInfo amd{.name = "RX", .dedicated_vram_mb = 16384, .vendor_id = 0x1002u, .valid = true};
    acfa_launcher::GpuAdapterInfo intel{.name = "Arc", .dedicated_vram_mb = 16384, .vendor_id = 0x8086u, .valid = true};
    Expect(nv.IsNvidia() && !nv.IsAmd() && !nv.IsIntel(), "GPU vendor helper: NVIDIA");
    Expect(amd.IsAmd() && !amd.IsNvidia() && !amd.IsIntel(), "GPU vendor helper: AMD");
    Expect(intel.IsIntel() && !intel.IsNvidia() && !intel.IsAmd(), "GPU vendor helper: Intel");
  }

  // 7. AA mode preservation across DLSS enable -> reload -> disable round-trip (SMAA, FXAA, SSAA)
  {
    const auto aa_toml = temp_dir / "aa_preserve.toml";
    const auto aa_ini = temp_dir / "aa_preserve.ini";
    for (const AaMode orig_aa : {AaMode::kSmaa, AaMode::kFxaa, AaMode::kSsaa150x}) {
      acfa_launcher::LauncherSettings s;
      s.resolution_scale = ResolutionScale::k1440p_2x;
      s.upscaler_backend = UpscalerBackend::kDlss;
      s.upscaler_mode = UpscalerMode::kQuality;
      s.aa_mode = orig_aa;
      Expect(acfa_launcher::SaveSettings(s, aa_toml, aa_ini).ok, "SaveSettings DLSS+origAA ok");

      const std::string t = ReadAllText(aa_toml);
      Expect(t.find("disable_2x_msaa = true") != std::string::npos,
             "DLSS suppresses MSAA regardless of prior AA");
      Expect(t.find("swap_post_effect = \"none\"") != std::string::npos,
             "DLSS suppresses FXAA regardless of prior AA");
      const std::string ini = ReadAllText(aa_ini);
      Expect(ini.find("smaa_enabled=0") != std::string::npos,
             "DLSS suppresses SMAA regardless of prior AA");
      Expect(ini.find("ssaa_mode=0") != std::string::npos,
             "DLSS suppresses SSAA regardless of prior AA");

      // Reload while DLSS is still on: launcher_aa_mode preserves user's prior AA preference.
      auto loaded = acfa_launcher::LoadSettings(aa_toml, aa_ini);
      Expect(loaded.upscaler_backend == UpscalerBackend::kDlss, "DLSS backend preserved");
      Expect(loaded.aa_mode == orig_aa, "User AA preference preserved across DLSS reload");

      // Disable DLSS and save: prior AA mode re-engages cleanly and upscaler targets reset to 0.
      loaded.upscaler_backend = UpscalerBackend::kOff;
      Expect(acfa_launcher::SaveSettings(loaded, aa_toml, aa_ini).ok, "Disable DLSS save ok");
      const auto restored = acfa_launcher::LoadSettings(aa_toml, aa_ini);
      Expect(restored.upscaler_backend == UpscalerBackend::kOff, "Upscaler disabled");
      Expect(restored.aa_mode == orig_aa, "Prior AA mode re-engaged after disabling DLSS");
      Expect(restored.resolution_scale == ResolutionScale::k1440p_2x,
             "Base resolution restored after disabling DLSS");
      const std::string ini_off = ReadAllText(aa_ini);
      Expect(ini_off.find("upscaler_target_w=0") != std::string::npos &&
                 ini_off.find("upscaler_target_h=0") != std::string::npos,
             "Disabling upscaler resets upscaler_target_w/h to 0");
      Expect(ini_off.find("rubicon_aa_enabled=0") != std::string::npos,
             "Disabling upscaler resets rubicon_aa_enabled=0");
    }
  }

  // 8. Additional ComputeEffectiveResolution matrix: 900p, 720p, Steam Deck 1280x800, 1080p Perf/Bal
  {
    const auto p900_perf = acfa_launcher::ComputeEffectiveResolution(
        ResolutionScale::k900p_1_25x, AaMode::kMsaaOriginal, AaMode::kSsaa150x,
        UpscalerBackend::kDlss, UpscalerMode::kPerformance);
    Expect(p900_perf.width == 1280 && p900_perf.height == 720 && p900_perf.target_width == 1600 &&
               p900_perf.target_height == 900 && p900_perf.clamped,
           "900p DLSS Performance clamps to 1x floor (1280x720 -> 1600x900)");

    const auto p720_qual = acfa_launcher::ComputeEffectiveResolution(
        ResolutionScale::k720p_1x, AaMode::kMsaaOriginal, AaMode::kSsaa150x,
        UpscalerBackend::kDlss, UpscalerMode::kQuality);
    Expect(p720_qual.width == 1280 && p720_qual.height == 720 && p720_qual.target_width == 1280 &&
               p720_qual.target_height == 720 && p720_qual.clamped,
           "720p DLSS Quality clamps to 1:1 (1280x720)");

    const auto deck_bal = acfa_launcher::ComputeEffectiveResolution(
        ResolutionScale::k800p_SteamDeck, AaMode::kMsaaOriginal, AaMode::kSsaa150x,
        UpscalerBackend::kDlss, UpscalerMode::kBalanced);
    Expect(deck_bal.x_num == 1 && deck_bal.x_denom == 1 && deck_bal.y_num == 5 &&
               deck_bal.y_denom == 4 && deck_bal.width == 1280 && deck_bal.height == 900 &&
               deck_bal.present_aspect == "16:10" && deck_bal.ui_resolution == "1280x800" &&
               deck_bal.clamped,
           "Steam Deck 1280x800 preserves 16:10 1/1x5/4 and marks clamped");

    const auto p1080_perf = acfa_launcher::ComputeEffectiveResolution(
        ResolutionScale::k1080p_1_5x, AaMode::kMsaaOriginal, AaMode::kSsaa150x,
        UpscalerBackend::kDlss, UpscalerMode::kPerformance);
    Expect(p1080_perf.width == 1280 && p1080_perf.height == 720 && p1080_perf.target_width == 1920 &&
               p1080_perf.target_height == 1080 && p1080_perf.clamped,
           "1080p DLSS Performance clamps to 1x floor (1280x720 -> 1920x1080)");
  }

  // 9. F6 [dlss]/[reflex]/[rubicon_sr] key preservation + explicit upscaler_backend=0 + malformed inputs
  {
    const auto f6_pres_toml = temp_dir / "f6_preserve.toml";
    const auto f6_pres_ini = temp_dir / "f6_preserve.ini";
    {
      std::ofstream out(f6_pres_ini, std::ios::binary);
      out << "[dlss]\n"
          << "dlss_preset=5\n"
          << "dlss_auto_exposure=0\n"
          << "dlss_mip_bias_extra=-0.25\n"
          << "dlss_jitter_sign_flip=1\n"
          << "dlss_mv_sign_flip=0\n"
          << "[reflex]\n"
          << "reflex_mode=1\n"
          << "reflex_fps_limit=120\n"
          << "reflex_markers_enabled=1\n"
          << "[rubicon_sr]\n"
          << "rubicon_sr_dynamic_mv=1\n"
          << "rubicon_sr_mip_bias=-0.50\n";
    }
    auto s = acfa_launcher::LoadSettings(f6_pres_toml, f6_pres_ini);
    s.upscaler_backend = UpscalerBackend::kDlss;
    s.upscaler_mode = UpscalerMode::kNativeRes;
    s.low_latency_mode = LowLatencyMode::kOnBoost;
    Expect(acfa_launcher::SaveSettings(s, f6_pres_toml, f6_pres_ini).ok, "SaveSettings preserves F6 keys");
    const std::string ini = ReadAllText(f6_pres_ini);
    Expect(ini.find("dlss_preset=5") != std::string::npos, "Preserves dlss_preset");
    Expect(ini.find("dlss_auto_exposure=0") != std::string::npos, "Preserves dlss_auto_exposure");
    Expect(ini.find("dlss_mip_bias_extra=-0.25") != std::string::npos, "Preserves dlss_mip_bias_extra");
    Expect(ini.find("dlss_jitter_sign_flip=1") != std::string::npos, "Preserves dlss_jitter_sign_flip");
    Expect(ini.find("reflex_fps_limit=120") != std::string::npos, "Preserves reflex_fps_limit");
    Expect(ini.find("reflex_markers_enabled=1") != std::string::npos, "Preserves reflex_markers_enabled");
    Expect(ini.find("rubicon_sr_dynamic_mv=1") != std::string::npos, "Preserves rubicon_sr_dynamic_mv");
    Expect(ini.find("rubicon_sr_mip_bias=-0.50") != std::string::npos, "Preserves rubicon_sr_mip_bias");

    // Explicit upscaler_backend=0 overrides stale rubicon_aa_enabled=1; out-of-range clamps cleanly.
    const auto edge_toml = temp_dir / "edge_upscale.toml";
    const auto edge_ini = temp_dir / "edge_upscale.ini";
    {
      std::ofstream out(edge_ini, std::ios::binary);
      out << "[rubicon_aa]\nrubicon_aa_enabled=1\n"
          << "[upscaling]\nupscaler_backend=0\nupscaler_mode=99\nupscaler_base_res=invalid\n"
          << "[reflex]\nreflex_mode=99\n";
    }
    const auto edge = acfa_launcher::LoadSettings(edge_toml, edge_ini);
    Expect(edge.upscaler_backend == UpscalerBackend::kOff,
           "Explicit upscaler_backend=0 overrides legacy rubicon_aa_enabled=1");
    Expect(edge.upscaler_mode == UpscalerMode::kNativeRes, "Out-of-range upscaler_mode clamps to 3");
    Expect(edge.low_latency_mode == LowLatencyMode::kOnBoost,
           "Out-of-range reflex_mode clamps to 2");
  }

  // 10. GpuAdapterInfo vendor helpers
  {
    acfa_launcher::GpuAdapterInfo g;
    g.valid = false;
    g.vendor_id = 0x10DE;
    Expect(!g.IsNvidia(), "Invalid GpuAdapterInfo is never NVIDIA");
    g.vendor_id = 0x1002;
    Expect(!g.IsAmd(), "Invalid GpuAdapterInfo is never AMD");
    g.vendor_id = 0x8086;
    Expect(!g.IsIntel(), "Invalid GpuAdapterInfo is never Intel");
    g.valid = true;
    g.vendor_id = 0x10DE;
    Expect(g.IsNvidia() && !g.IsAmd() && !g.IsIntel(), "Valid vendor 0x10DE is NVIDIA");
    g.vendor_id = 0x1002;
    Expect(g.IsAmd() && !g.IsNvidia() && !g.IsIntel(), "Valid vendor 0x1002 is AMD");
    g.vendor_id = 0x8086;
    Expect(g.IsIntel() && !g.IsNvidia() && !g.IsAmd(), "Valid vendor 0x8086 is Intel");
  }
}

void WriteTextFile(const std::filesystem::path& path, const std::string& content) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << content;
}

void SetWriteTimeOffset(const std::filesystem::path& path, std::chrono::seconds offset) {
  std::error_code ec;
  const auto now = std::filesystem::file_time_type::clock::now();
  std::filesystem::last_write_time(path, now + offset, ec);
  Expect(!ec, "last_write_time updated");
}

void TestSavePathsAndMigration(const std::filesystem::path& temp_dir) {
  const auto root = temp_dir / "save_migration";
  std::error_code ec;
  std::filesystem::remove_all(root, ec);

  // 1. GetCentralUserRoot() returns a non-empty path ending with ACFA-Recomp/user.
  const auto central = acfa::GetCentralUserRoot();
  Expect(!central.empty(), "GetCentralUserRoot is non-empty");
  Expect(central.filename() == "user", "GetCentralUserRoot ends with 'user'");
  Expect(central.parent_path().filename() == "ACFA-Recomp",
         "GetCentralUserRoot parent is 'ACFA-Recomp'");

  // 2. InspectUserRoot ignores empty dirs, cache/, and console_history.txt,
  //    and detects <16-hex-XUID>/<8-hex-TitleID>, <8-hex-TitleID>/profile, and achievements/*.toml.
  const auto cache_only = root / "cache_only_user";
  WriteTextFile(cache_only / "cache" / "shaders" / "465307DA.xsh", "shader");
  WriteTextFile(cache_only / "console_history.txt", "help\n");
  Expect(!acfa::InspectUserRoot(cache_only).has_saves,
         "InspectUserRoot ignores cache and console_history");

  const auto alt_title = root / "alt_title_user";
  WriteTextFile(alt_title / "B13EBABEBABEBABE" / "5553081E" / "00000001" / "SAVE0" / "DATA.DAT",
                "alt");
  Expect(acfa::InspectUserRoot(alt_title).has_saves,
         "InspectUserRoot detects alternate 8-hex TitleID");
  Expect(acfa::InspectUserRoot(alt_title).file_count == 1,
         "InspectUserRoot counts alternate TitleID file");

  const auto profile_only = root / "profile_only_user";
  WriteTextFile(profile_only / "465307DA" / "profile" / "settings.bin", "prof");
  Expect(acfa::InspectUserRoot(profile_only).has_saves,
         "InspectUserRoot detects <TitleID>/profile/");

  const auto ach_only = root / "ach_only_user";
  WriteTextFile(ach_only / "achievements" / "465307DA.toml", "unlocked = []\n");
  Expect(acfa::InspectUserRoot(ach_only).has_saves,
         "InspectUserRoot detects achievements/*.toml");

  // 3. In-place <exe_dir>/user migration copies saves/headers/profile/achievements,
  //    skips cache/ and console_history.txt, and preserves originals.
  {
    const auto case_dir = root / "case_inplace";
    const auto exe_dir = case_dir / "ACFA-Recomp-v0.1.2-win-x64";
    const auto target = case_dir / "central_user";
    const auto src_user = exe_dir / "user";
    const auto src_save = src_user / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    const auto src_hdr = src_user / "B13EBABEBABEBABE" / "465307DA" / "Headers" / "00000001" / "GAMEDAT0000.header";
    const auto src_prof = src_user / "465307DA" / "profile" / "user.dat";
    const auto src_ach = src_user / "achievements" / "465307DA.toml";
    WriteTextFile(src_save, "save_payload");
    WriteTextFile(src_hdr, "hdr_payload");
    WriteTextFile(src_prof, "prof_payload");
    WriteTextFile(src_ach, "ach_payload");
    WriteTextFile(src_user / "cache" / "shaders" / "465307DA.xsh", "cache_data");
    WriteTextFile(src_user / "console_history.txt", "history");

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = exe_dir;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "In-place migration reports migrated=true");
    Expect(res.files_copied == 4, "In-place migration copied 4 save/profile/ach files");
    Expect(res.warnings.empty(), "In-place migration has no warnings");
    Expect(acfa::ArePathsEquivalent(res.source_user_root, src_user),
           "In-place migration selected exe_dir/user");
    Expect(ReadAllText(target / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT") == "save_payload",
           "In-place migrated save matches");
    Expect(std::filesystem::exists(target / "B13EBABEBABEBABE" / "465307DA" / "Headers" / "00000001" / "GAMEDAT0000.header"),
           "In-place migrated header exists");
    Expect(std::filesystem::exists(target / "465307DA" / "profile" / "user.dat"),
           "In-place migrated profile exists");
    Expect(std::filesystem::exists(target / "achievements" / "465307DA.toml"),
           "In-place migrated achievements exists");
    Expect(!std::filesystem::exists(target / "cache"),
           "In-place migration skips cache/");
    Expect(!std::filesystem::exists(target / "console_history.txt"),
           "In-place migration skips console_history.txt");
    Expect(std::filesystem::exists(src_save),
           "In-place migration preserves original source save");
  }

  // 4 & 5. Sibling + double-nested Windows "Extract All" builds:
  //    selects newer save by last_write_time even when older build has newer cache/.
  //    Also verifies grandparent scan when new build itself is double-nested.
  {
    const auto downloads = root / "case_downloads" / "Downloads";
    const auto old_dir = downloads / "ACFA-Recomp-v0.1.0-win-x64";
    const auto old_save = old_dir / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    const auto old_cache = old_dir / "user" / "cache" / "shaders" / "465307DA.xsh";
    WriteTextFile(old_save, "old_save");
    WriteTextFile(old_cache, "new_cache_in_old_build");
    SetWriteTimeOffset(old_save, std::chrono::hours(-2));
    SetWriteTimeOffset(old_cache, std::chrono::minutes(-1));

    const auto newer_nested = downloads / "ACFA-Recomp-v0.1.1-win-x64" / "ACFA-Recomp-v0.1.1-win-x64";
    const auto newer_save = newer_nested / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    WriteTextFile(newer_save, "newer_nested_save");
    SetWriteTimeOffset(newer_save, std::chrono::hours(-1));

    const auto new_exe_dir = downloads / "ACFA-Recomp-v0.1.2-win-x64" / "ACFA-Recomp-v0.1.2-win-x64";
    std::filesystem::create_directories(new_exe_dir, ec);
    const auto target = root / "case_downloads" / "central_user";

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = new_exe_dir;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "Grandparent/nested sibling migration succeeded");
    Expect(acfa::ArePathsEquivalent(res.source_user_root, newer_nested / "user"),
           "Picked newer double-nested save over older build with newer cache");
    Expect(ReadAllText(target / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT") == "newer_nested_save",
           "Migrated content matches newer double-nested save");
  }

  // 6. game_data_root discovery (CustomDir/OldBuild/assets -> CustomDir/OldBuild/user).
  {
    const auto case_dir = root / "case_game_root";
    const auto old_assets = case_dir / "CustomDir" / "OldBuild" / "assets";
    const auto old_user = case_dir / "CustomDir" / "OldBuild" / "user";
    std::filesystem::create_directories(old_assets, ec);
    WriteTextFile(old_user / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "from_game_root");
    const auto exe_dir = case_dir / "Elsewhere" / "NewBuild";
    std::filesystem::create_directories(exe_dir, ec);
    const auto target = case_dir / "central_user";

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = exe_dir;
    opts.game_data_root = old_assets;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "game_data_root discovery migrated save");
    Expect(acfa::ArePathsEquivalent(res.source_user_root, old_user),
           "game_data_root discovery chose OldBuild/user");
  }

  // 7. Dev repo discovery (acfa_manifest.toml in ancestor -> <repo_root>/user).
  {
    const auto repo = root / "case_repo" / "Repo";
    WriteTextFile(repo / "acfa_manifest.toml", "[project]\nname = \"acfa\"\n");
    WriteTextFile(repo / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "from_repo");
    const auto exe_dir = repo / "out" / "build" / "win-amd64" / "Release";
    std::filesystem::create_directories(exe_dir, ec);
    const auto target = root / "case_repo" / "central_user";

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = exe_dir;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "Dev repo discovery migrated save");
    Expect(acfa::ArePathsEquivalent(res.source_user_root, repo / "user"),
           "Dev repo discovery chose <repo_root>/user");
  }

  // 8. No-op when target_user_root already contains save files.
  {
    const auto case_dir = root / "case_noop";
    const auto target = case_dir / "central_user";
    const auto target_save = target / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    WriteTextFile(target_save, "existing_central_save");
    const auto exe_dir = case_dir / "NewBuild";
    WriteTextFile(exe_dir / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "older_legacy_save");

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = exe_dir;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(!res.migrated, "No-op when central dir already has saves");
    Expect(ReadAllText(target_save) == "existing_central_save",
           "Existing central save was not overwritten");
  }

  // 9. Still migrates when target_user_root exists with ONLY cache/ and console_history.txt.
  {
    const auto case_dir = root / "case_target_cache_only";
    const auto target = case_dir / "central_user";
    WriteTextFile(target / "cache" / "shaders" / "465307DA.xsh", "target_cache");
    WriteTextFile(target / "console_history.txt", "target_hist");
    const auto exe_dir = case_dir / "OldBuild";
    WriteTextFile(exe_dir / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "migrated_save");

    acfa::SaveMigrationOptions opts;
    opts.exe_dir = exe_dir;
    opts.use_default_system_roots = false;
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "Migrates when target only contains cache/history");
    Expect(ReadAllText(target / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT") == "migrated_save",
           "Save copied into target that previously only had cache");
  }

  // 10. ExtractLegacyUserRootsFromExecutablePaths finds <dir>/user for acfa.exe
  //     and acfa_launcher.exe while ignoring unrelated executables.
  {
    const auto case_dir = root / "case_exe_history";
    const auto dir_a = case_dir / "CustomDrive" / "RandomFolderA";
    const auto dir_b = case_dir / "AnotherDir" / "RenamedBuild";
    const auto dir_other = case_dir / "SomeOtherApp";
    WriteTextFile(dir_a / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "from_acfa_exe");
    WriteTextFile(dir_b / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT",
                  "from_launcher_exe");
    WriteTextFile(dir_other / "user" / "dummy.txt", "unrelated");

    const auto found = acfa::ExtractLegacyUserRootsFromExecutablePaths({
        dir_a / "acfa.exe",
        dir_b / "ACFA_LAUNCHER.EXE",
        dir_other / "notepad.exe",
    });
    Expect(found.size() == 2, "ExtractLegacyUserRootsFromExecutablePaths found exactly 2 roots");
    Expect(acfa::ArePathsEquivalent(found[0], dir_a / "user"),
           "ExtractLegacyUserRootsFromExecutablePaths found acfa.exe user dir");
    Expect(acfa::ArePathsEquivalent(found[1], dir_b / "user"),
           "ExtractLegacyUserRootsFromExecutablePaths found acfa_launcher.exe user dir");
  }

  // 11. Container directory scan + broader AC:FA folder name matching (Games/AC4A, Emulators/For Answer).
  {
    const auto case_dir = root / "case_containers";
    const auto scan_root = case_dir / "FakeDrive";
    const auto ac4a_save = scan_root / "Games" / "AC4A" / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    const auto fa_save = scan_root / "Emulators" / "For Answer" / "user" / "B13EBABEBABEBABE" / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    WriteTextFile(ac4a_save, "ac4a_old");
    WriteTextFile(fa_save, "for_answer_newer");
    SetWriteTimeOffset(ac4a_save, std::chrono::hours(-2));
    SetWriteTimeOffset(fa_save, std::chrono::hours(-1));

    const auto target = case_dir / "central_user";
    acfa::SaveMigrationOptions opts;
    opts.exe_dir = case_dir / "NewPortable";
    opts.use_default_system_roots = false;
    opts.extra_scan_roots.push_back(scan_root);
    const auto res = acfa::MigrateLegacySavesIfNeeded(target, opts);
    Expect(res.migrated, "Container scan migrated save");
    Expect(acfa::ArePathsEquivalent(res.source_user_root, scan_root / "Emulators" / "For Answer" / "user"),
           "Container scan picked newer 'Emulators/For Answer/user'");
  }

  // 12. ResolveUserRootFromPickedFolder handles build root, outer wrapper, user/, XUID, TitleID, slot,
  //     and rejects unrelated empty folders.
  {
    const auto case_dir = root / "case_resolve_picked";
    const auto wrapper = case_dir / "Wrapper";
    const auto build_dir = wrapper / "ACFA-v0.1.1";
    const auto user_dir = build_dir / "user";
    const auto xuid_dir = user_dir / "B13EBABEBABEBABE";
    const auto title_dir = xuid_dir / "465307DA";
    const auto slot_dir = title_dir / "00000001" / "GAMEDAT0000";
    WriteTextFile(slot_dir / "APGD.DAT", "picked_payload");

    const auto unrelated = case_dir / "Unrelated";
    std::filesystem::create_directories(unrelated, ec);

    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(build_dir), user_dir),
           "ResolveUserRootFromPickedFolder handles build root");
    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(wrapper), user_dir),
           "ResolveUserRootFromPickedFolder handles outer wrapper");
    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(user_dir), user_dir),
           "ResolveUserRootFromPickedFolder handles user dir");
    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(xuid_dir), user_dir),
           "ResolveUserRootFromPickedFolder handles XUID dir");
    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(title_dir), user_dir),
           "ResolveUserRootFromPickedFolder handles TitleID dir");
    Expect(acfa::ArePathsEquivalent(acfa::ResolveUserRootFromPickedFolder(slot_dir), user_dir),
           "ResolveUserRootFromPickedFolder handles save slot dir");
    Expect(acfa::ResolveUserRootFromPickedFolder(unrelated).empty(),
           "ResolveUserRootFromPickedFolder rejects unrelated folder");
  }

  // 13. ImportSavesFromUserRoot with overwrite_existing=true backs up central saves first.
  {
    const auto case_dir = root / "case_backup_replace";
    const auto target = case_dir / "central_user";
    const auto src = case_dir / "old_user";
    const auto rel = std::filesystem::path("B13EBABEBABEBABE") / "465307DA" / "00000001" / "GAMEDAT0000" / "APGD.DAT";
    WriteTextFile(target / rel, "old_central_save");
    WriteTextFile(src / rel, "imported_replacement_save");

    std::filesystem::path backup_dir;
    const auto res = acfa::ImportSavesFromUserRoot(src, target, /*overwrite_existing=*/true,
                                                   &backup_dir);
    Expect(res.migrated, "Backup+replace import succeeded");
    Expect(!backup_dir.empty(), "Backup directory was created");
    Expect(ReadAllText(backup_dir / rel) == "old_central_save",
           "Backup contains previous central save");
    Expect(ReadAllText(target / rel) == "imported_replacement_save",
           "Central save was replaced with imported save");
    Expect(ReadAllText(src / rel) == "imported_replacement_save",
           "Source save remained intact");
  }

  // 14. Save prompt dismissal marker round-trip.
  {
    const auto case_dir = root / "case_prompt_marker";
    const auto target = case_dir / "central_user";
    Expect(!acfa::HasSaveImportPromptBeenDismissed(target),
           "Prompt marker initially not dismissed");
    acfa::MarkSaveImportPromptDismissed(target);
    Expect(acfa::HasSaveImportPromptBeenDismissed(target),
           "Prompt marker reports dismissed after marking");
  }
}

void TestUpdaterCore(const std::filesystem::path& temp_dir) {
  using acfa_launcher::ApplyStagedUpdate;
  using acfa_launcher::ApplyUpdateOptions;
  using acfa_launcher::CompareVersions;
  using acfa_launcher::FindExtractedPayloadRoot;
  using acfa_launcher::IsSafeTempCleanupPath;
  using acfa_launcher::ParseGitHubReleaseJson;
  using acfa_launcher::ParseSemanticVersion;
  using acfa_launcher::ReleaseAsset;
  using acfa_launcher::ReleaseInfo;
  using acfa_launcher::SelectBestReleaseAsset;
  using acfa_launcher::UnpackZipArchive;

  // 1. SemVer parsing & comparison
  {
    const auto v010 = ParseSemanticVersion("v0.1.0");
    const auto v011 = ParseSemanticVersion("0.1.1");
    const auto v012a = ParseSemanticVersion("v0.1.2-alpha.1");
    const auto v012b = ParseSemanticVersion("v0.1.2-beta.1");
    const auto v012t = ParseSemanticVersion("v0.1.2-test");
    const auto v012 = ParseSemanticVersion("V0.1.2.0");
    const auto v012_eq = ParseSemanticVersion("0.1.2");
    const auto v020 = ParseSemanticVersion("0.2.0+build.42");
    const auto v100 = ParseSemanticVersion("v1.0.0");

    Expect(v010.valid && v011.valid && v012a.valid && v012b.valid && v012t.valid &&
               v012.valid && v012_eq.valid && v020.valid && v100.valid,
           "Valid SemVer strings parse successfully");
    Expect(CompareVersions(v010, v011) < 0, "0.1.0 < 0.1.1");
    Expect(CompareVersions(v011, v012a) < 0, "0.1.1 < 0.1.2-alpha.1");
    Expect(CompareVersions(v012a, v012b) < 0, "0.1.2-alpha.1 < 0.1.2-beta.1");
    Expect(CompareVersions(v012b, v012t) < 0, "0.1.2-beta.1 < 0.1.2-test");
    Expect(CompareVersions(v012t, v012) < 0, "0.1.2-test < 0.1.2");
    Expect(CompareVersions(v012, v012_eq) == 0, "V0.1.2.0 == 0.1.2");
    Expect(CompareVersions(v012, v020) < 0, "0.1.2 < 0.2.0");
    Expect(CompareVersions(v020, v100) < 0, "0.2.0 < 1.0.0");

    Expect(!ParseSemanticVersion("").valid, "Empty version invalid");
    Expect(!ParseSemanticVersion("v").valid, "Bare 'v' invalid");
    Expect(!ParseSemanticVersion("abc").valid, "Non-numeric version invalid");
    Expect(!ParseSemanticVersion("1.2-").valid, "Empty prerelease invalid");
    Expect(!ParseSemanticVersion("1").valid, "Single component version invalid");
  }

  // 2. GitHub release JSON parsing & asset selection
  {
    const std::string json = R"({
      "tag_name": "v0.1.3",
      "name": "AC:FA Recomp v0.1.3",
      "html_url": "https://github.com/fromsoftserve/ACFA-Recomp/releases/tag/v0.1.3",
      "draft": false,
      "prerelease": false,
      "author": { "login": "fromsoftserve", "name": "Nested Author Name" },
      "body": "Line 1 with \"quotes\"\nLine 2 \\ slash \u2014 dash",
      "assets": [
        {
          "name": "checksums.txt",
          "browser_download_url": "https://github.com/fromsoftserve/ACFA-Recomp/releases/download/v0.1.3/checksums.txt",
          "size": 128
        },
        {
          "name": "ACFA-Recomp-v0.1.3-linux-x64.zip",
          "browser_download_url": "https://github.com/fromsoftserve/ACFA-Recomp/releases/download/v0.1.3/ACFA-Recomp-v0.1.3-linux-x64.zip",
          "size": 123456
        },
        {
          "name": "ACFA-Recomp-v0.1.3-win-x64.zip",
          "browser_download_url": "https://github.com/fromsoftserve/ACFA-Recomp/releases/download/v0.1.3/ACFA-Recomp-v0.1.3-win-x64.zip",
          "size": 24000000
        }
      ]
    })";
    ReleaseInfo info;
    std::string err;
    Expect(ParseGitHubReleaseJson(json, &info, &err), "ParseGitHubReleaseJson succeeded");
    Expect(info.tag_name == "v0.1.3", "Release tag_name matches");
    Expect(info.name == "AC:FA Recomp v0.1.3", "Top-level name not shadowed by nested author.name");
    Expect(!info.draft && !info.prerelease, "Release flags parsed");
    Expect(info.version.valid && info.version.major == 0 && info.version.minor == 1 &&
               info.version.patch == 3,
           "Release semantic version parsed");
    Expect(info.selected_asset.name == "ACFA-Recomp-v0.1.3-win-x64.zip",
           "Selected win-x64 zip asset");
    Expect(info.selected_asset.size == 24000000ULL, "Selected asset size parsed");

    // Reject non-HTTPS download URLs
    std::vector<ReleaseAsset> insecure = {
        {"ACFA-Recomp-v0.1.3-win-x64.zip", "http://example.com/bad.zip", 100}};
    Expect(SelectBestReleaseAsset(insecure).download_url.empty(),
           "Insecure HTTP asset URL rejected");

    // Reject malformed JSON cleanly
    ReleaseInfo bad_info;
    Expect(!ParseGitHubReleaseJson("{invalid json", &bad_info, &err),
           "Malformed JSON rejected");
  }

  // 3. ZIP unpack & payload root discovery (nested wrapper dir matching package_release.ps1)
  {
    const auto upd_root = temp_dir / "updater_zip_test";
    std::error_code ec;
    std::filesystem::remove_all(upd_root, ec);

    const auto src_wrap = upd_root / "src_wrap" / "ACFA-Recomp-v0.1.3-win-x64";
    WriteTextFile(src_wrap / "acfa_launcher.exe", "new_launcher_bin");
    WriteTextFile(src_wrap / "acfa.exe", "new_acfa_bin");
    WriteTextFile(src_wrap / "acfa.toml", "[title]\ngame_root = \"\"\n");
    WriteTextFile(src_wrap / "licenses" / "rexglue" / "LICENSE", "BSD-3-Clause");

    const auto zip_path = upd_root / "ACFA-Recomp-v0.1.3-win-x64.zip";
    const auto extract_dir = upd_root / "extracted";

    std::wstring ps_cmd =
        L"powershell.exe -NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
        L"\"Add-Type -AssemblyName System.IO.Compression.FileSystem; "
        L"[System.IO.Compression.ZipFile]::CreateFromDirectory('" +
        src_wrap.wstring() + L"', '" + zip_path.wstring() +
        L"', [System.IO.Compression.CompressionLevel]::Optimal, $true)\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> cmd_buf(ps_cmd.begin(), ps_cmd.end());
    cmd_buf.push_back(L'\0');
    const BOOL created = CreateProcessW(nullptr, cmd_buf.data(), nullptr, nullptr, FALSE,
                                        CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi);
    Expect(created != FALSE, "Launched PowerShell to create test zip");
    if (created) {
      WaitForSingleObject(pi.hProcess, INFINITE);
      DWORD exit_code = 1;
      GetExitCodeProcess(pi.hProcess, &exit_code);
      CloseHandle(pi.hThread);
      CloseHandle(pi.hProcess);
      Expect(exit_code == 0, "Test zip creation succeeded");
    }

    std::string unpack_err;
    Expect(UnpackZipArchive(zip_path, extract_dir, &unpack_err), "UnpackZipArchive succeeded");
    const auto payload_root = FindExtractedPayloadRoot(extract_dir);
    Expect(!payload_root.empty(), "FindExtractedPayloadRoot unwrapped single top-level dir");
    Expect(payload_root.filename() == "ACFA-Recomp-v0.1.3-win-x64",
           "Payload root matches wrapper folder name");

    // 4. ApplyStagedUpdate preserving user acfa.toml and untouched user files
    const auto target_dir = upd_root / "install";
    WriteTextFile(target_dir / "acfa_launcher.exe", "old_launcher_bin");
    WriteTextFile(target_dir / "acfa.exe", "old_acfa_bin");
    WriteTextFile(target_dir / "acfa.toml", "[title]\ngame_root = \"D:/MyGames/ACFA.iso\"\n");
    WriteTextFile(target_dir / "acfa_f6_settings.ini", "[gtao]\ngtao_enabled=1\n");
    WriteTextFile(target_dir / "launcher_bg.jpg", "custom_bg");
    WriteTextFile(target_dir / "assets" / "default.xex", "XEX2_USER");

    ApplyUpdateOptions opts;
    opts.source_dir = payload_root;
    opts.target_dir = target_dir;
    opts.preserve_existing_acfa_toml = true;
    opts.max_retries_per_file = 2;
    opts.retry_delay_ms = 10;
    const auto apply_res = ApplyStagedUpdate(opts);
    Expect(apply_res.ok, "ApplyStagedUpdate succeeded");
    Expect(apply_res.files_skipped == 1, "Existing acfa.toml was skipped");
    Expect(apply_res.files_copied == 3, "Copied 3 non-config payload files");
    Expect(ReadAllText(target_dir / "acfa_launcher.exe") == "new_launcher_bin",
           "acfa_launcher.exe replaced");
    Expect(ReadAllText(target_dir / "acfa.exe") == "new_acfa_bin", "acfa.exe replaced");
    Expect(ReadAllText(target_dir / "licenses" / "rexglue" / "LICENSE") == "BSD-3-Clause",
           "Nested license file copied");
    Expect(ReadAllText(target_dir / "acfa.toml").find("D:/MyGames/ACFA.iso") != std::string::npos,
           "User acfa.toml preserved");
    Expect(ReadAllText(target_dir / "acfa_f6_settings.ini").find("gtao_enabled=1") != std::string::npos,
           "User acfa_f6_settings.ini untouched");
    Expect(ReadAllText(target_dir / "launcher_bg.jpg") == "custom_bg",
           "User launcher_bg.jpg untouched");
    Expect(ReadAllText(target_dir / "assets" / "default.xex") == "XEX2_USER",
           "User assets/default.xex untouched");

    // Fresh install dir without acfa.toml DOES receive template acfa.toml
    const auto fresh_dir = upd_root / "fresh_install";
    ApplyUpdateOptions fresh_opts = opts;
    fresh_opts.target_dir = fresh_dir;
    const auto fresh_res = ApplyStagedUpdate(fresh_opts);
    Expect(fresh_res.ok, "Fresh ApplyStagedUpdate succeeded");
    Expect(fresh_res.files_skipped == 0, "Fresh install skipped 0 files");
    Expect(std::filesystem::exists(fresh_dir / "acfa.toml"),
           "Fresh install received template acfa.toml");
  }

  // 5. Flat zip layout & invalid payload check
  {
    const auto flat_dir = temp_dir / "updater_flat";
    std::error_code ec;
    std::filesystem::remove_all(flat_dir, ec);
    WriteTextFile(flat_dir / "acfa_launcher.exe", "flat");
    Expect(FindExtractedPayloadRoot(flat_dir) == flat_dir,
           "FindExtractedPayloadRoot accepts flat layout");

    const auto empty_dir = temp_dir / "updater_empty";
    std::filesystem::create_directories(empty_dir, ec);
    Expect(FindExtractedPayloadRoot(empty_dir).empty(),
           "FindExtractedPayloadRoot rejects directory without acfa_launcher.exe");
  }

  // 6. Cleanup path safety validation
  {
    const auto sys_tmp = std::filesystem::temp_directory_path();
    Expect(IsSafeTempCleanupPath(sys_tmp / "ACFA-Recomp-Update-12345"),
           "Accepts valid staging temp path");
    Expect(!IsSafeTempCleanupPath(sys_tmp), "Rejects temp root itself");
    Expect(!IsSafeTempCleanupPath(sys_tmp / "other_folder"),
           "Rejects non-updater folder in temp");
    Expect(!IsSafeTempCleanupPath(std::filesystem::path("C:\\Windows")),
           "Rejects C:\\Windows");
    Expect(!IsSafeTempCleanupPath(sys_tmp / "ACFA-Recomp-Update-12345" / ".."),
           "Rejects parent traversal path");
  }

  // 7. Release notes Markdown formatter
  {
    using acfa_launcher::FormatReleaseNotesForDisplay;
    Expect(FormatReleaseNotesForDisplay("") == "No release notes were provided for this release.",
           "Empty release notes fallback");
    Expect(FormatReleaseNotesForDisplay("   \n\t ") ==
               "No release notes were provided for this release.",
           "Whitespace-only release notes fallback");

    const std::string md =
        "## What's New\n"
        "- **Updater**: Added [GitHub Releases](https://github.com/fromsoftserve/ACFA-Recomp/releases) check\n"
        "* Preserves `acfa_f6_settings.ini` and `acfa.toml`\n\n\n"
        "```ini\n"
        "gtao_enabled=1\n"
        "```\n"
        "---\n"
        "### Fixes\n"
        "+ Fixed keyboard prompt hang\n";
    const std::string formatted = FormatReleaseNotesForDisplay(md);
    Expect(formatted.find("\r\n") != std::string::npos, "Uses CRLF line endings");
    Expect(formatted.find("##") == std::string::npos, "Strips heading markers");
    Expect(formatted.find("**") == std::string::npos, "Strips bold markers");
    Expect(formatted.find('`') == std::string::npos, "Strips inline backticks");
    Expect(formatted.find("```") == std::string::npos, "Strips code fence markers");
    Expect(formatted.find("GitHub Releases") != std::string::npos, "Preserves link label");
    Expect(formatted.find("https://github.com/fromsoftserve/ACFA-Recomp/releases") ==
               std::string::npos,
           "Strips link URL syntax");
    Expect(formatted.find("acfa_f6_settings.ini") != std::string::npos,
           "Preserves underscores in filenames");
    Expect(formatted.find("acfa.toml") != std::string::npos, "Preserves acfa.toml");
    Expect(formatted.find("\xE2\x80\xA2 Updater:") != std::string::npos,
           "Converts '-' list item to bullet");
    Expect(formatted.find("\xE2\x80\xA2 Preserves") != std::string::npos,
           "Converts '*' list item to bullet");
    Expect(formatted.find("\xE2\x80\xA2 Fixed keyboard prompt hang") != std::string::npos,
           "Converts '+' list item to bullet");
  }
}

}  // namespace

int main() {
  const auto temp_dir =
      std::filesystem::temp_directory_path() / "acfa_launcher_unit_tests";
  std::error_code ec;
  std::filesystem::remove_all(temp_dir, ec);
  std::filesystem::create_directories(temp_dir, ec);

  TestGdfxValidation(temp_dir);
  TestExtractedFolderValidation(temp_dir);
  TestConfigRoundTripAndPreservation(temp_dir);
  TestSsaaEffectiveResolutionAndRoundTrip(temp_dir);
  TestUpscalingDlssAndReflexRoundTrip(temp_dir);
  TestSavePathsAndMigration(temp_dir);
  TestUpdaterCore(temp_dir);

  std::filesystem::remove_all(temp_dir, ec);

  if (g_failures == 0) {
    std::cout << "[PASS] All acfa_launcher core unit tests passed.\n";
    return 0;
  }
  std::cerr << "[FAIL] " << g_failures << " assertion(s) failed.\n";
  return 1;
}
