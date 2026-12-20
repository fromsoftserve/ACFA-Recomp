#include "config_io.h"
#include "game_validator.h"
#include "gpu_probe.h"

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
        << "rubicon_aa_enabled=1\n\n"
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
  Expect(ini1.find("rubicon_aa_enabled=1") != std::string::npos,
         "INI untouched rubicon_aa_enabled=1 was modified");
  Expect(ini1.find("smaa_preset=3") != std::string::npos,
         "INI smaa_preset lost");
  Expect(ini1.find("gtao_enabled=1") != std::string::npos, "s1 gtao_enabled=1");
  Expect(ini1.find("shadow_override_enabled=1") != std::string::npos, "s1 shadow_override_enabled=1 preserved");
  Expect(ini1.find("shadow_resolution_scale=2") != std::string::npos, "s1 shadow_resolution_scale=2");
  Expect(ini1.find("shadow_pcf_sync_grid=1") != std::string::npos, "s1 shadow_pcf_sync_grid=1");
  Expect(ini1.find("shadow_cascade_scale=1.750000") != std::string::npos, "s1 shadow_cascade_scale=1.750000 preserved");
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
  const std::string ini2 = ReadAllText(f6_ini);
  Expect(ini2.find("smaa_enabled=0") != std::string::npos, "s2 smaa_enabled=0");
  Expect(ini2.find("shadow_resolution_scale=1") != std::string::npos, "s2 shadow_resolution_scale=1");
  Expect(ini2.find("shadow_pcf_sync_grid=0") != std::string::npos, "s2 shadow_pcf_sync_grid=0");
  Expect(ini2.find("shadow_override_enabled=1") != std::string::npos, "s2 shadow_override_enabled=1 preserved");
  Expect(ini2.find("shadow_cascade_scale=1.750000") != std::string::npos, "s2 shadow_cascade_scale=1.750000 preserved");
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
  const std::string ini3 = ReadAllText(f6_ini);
  Expect(ini3.find("smaa_enabled=0") != std::string::npos, "s3 smaa_enabled=0");
  Expect(ini3.find("shadow_override_enabled=1") != std::string::npos, "s3 shadow_override_enabled preserved");
  Expect(ini3.find("shadow_cascade_scale=1.750000") != std::string::npos, "s3 shadow_cascade_scale preserved");
  Expect(ini3.find("gtao_radius=2.500000") != std::string::npos, "s3 gtao_radius preserved");
  Expect(ini3.find("image_exposure=1.150000") != std::string::npos, "s3 image_exposure preserved");
  Expect(ini3.find("contact_shadow_enabled=1") != std::string::npos, "s3 contact_shadow_enabled preserved");
  Expect(ini3.find("rubicon_aa_enabled=1") != std::string::npos, "s3 rubicon_aa_enabled preserved");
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

  std::filesystem::remove_all(temp_dir, ec);

  if (g_failures == 0) {
    std::cout << "[PASS] All acfa_launcher core unit tests passed.\n";
    return 0;
  }
  std::cerr << "[FAIL] " << g_failures << " assertion(s) failed.\n";
  return 1;
}
