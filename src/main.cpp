// acfa - ReXGlue Recompiled Project

#include <filesystem>
#include <system_error>

#include <rex/app/title_app.h>
#include <rex/platform/file.h>
#include <rex/settings_registry.h>

#include "acfa_debug_ui.h"
#include "generated/default/acfa_init.h"

class AcfaApp : public rex::app::TitleApp {
 public:
  AcfaApp() : TitleApp("acfa", GetRecompiledModule()) {}

 protected:
  [[nodiscard]] rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    std::error_code ec;
    for (auto current = rex::platform::GetExecutableFolder(); !current.empty();) {
      const auto user_dir = current / "user";
      const bool has_manifest =
          std::filesystem::is_regular_file(current / "acfa_manifest.toml", ec) && !ec;
      ec.clear();
      const bool has_user_dir = std::filesystem::is_directory(user_dir, ec) && !ec;
      ec.clear();
      if (has_manifest && has_user_dir) {
        REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.user_root",
                                      user_dir.generic_string()));
        break;
      }
      const auto parent = current.parent_path();
      if (parent == current) {
        break;
      }
      current = parent;
    }

    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.allow_invalid_fetch_constants",
                         "true"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.readback_resolve", "some"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.clear_memory_page_state", "false"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.direct_host_resolve", "false"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.vsync", "true"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.anisotropic_override", "5")); // 5 = 16x AF (Range -1..5)
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_x", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_y", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_x_denom", "1"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_y_denom", "1"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "log.flush_level", "error"));
    return rex::Ok();
  }

  [[nodiscard]] rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    REX_TRY_VOID(acfa::RegisterAcfaDebugOverlays(GetUI()));
    return rex::Ok();
  }
};

REX_TITLE_APP(AcfaApp)
