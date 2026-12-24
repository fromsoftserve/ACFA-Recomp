// acfa - ReXGlue Recompiled Project

#include <filesystem>

#include <rex/app/title_app.h>
#include <rex/kernel/title_paths.h>
#include <rex/logging/log_category.h>
#include <rex/path_settings.h>
#include <rex/platform/file.h>
#include <rex/settings_registry.h>
#include <rex/string/text.h>

#include "acfa_debug_ui.h"
#include "acfa_save_paths.h"
#include "acfa_workbench_ipc.h"
#include "generated/default/acfa_init.h"

class AcfaApp : public rex::app::TitleApp {
 public:
  AcfaApp() : TitleApp("acfa", GetRecompiledModule()) {}

 protected:
  [[nodiscard]] rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    central_user_root_ = acfa::GetCentralUserRoot();
    if (!central_user_root_.empty()) {
      REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "app.user_root",
                                    rex::string::PathToUTF8(central_user_root_)));
    }

    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.allow_invalid_fetch_constants",
                         "true"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.readback_resolve", "some"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle,
                                    "gpu.d3d12.submit_on_primary_buffer_end", "false"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.clear_memory_page_state", "false"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.direct_host_resolve", "false"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.disable_2x_msaa", "true"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.vsync", "true"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.anisotropic_override", "5")); // 5 = 16x AF (Range -1..5)
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_x", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_y", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_x_denom", "1"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_y_denom", "1"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "log.flush_level", "error"));
    return rex::Ok();
  }

  [[nodiscard]] rex::Result<void> OnInit() override {
    REX_TRY_VOID(TitleApp::OnInit());
    const auto settled_user_root = REX_PATHS().user_root.Get();
    REXSYS_INFO("AC:FA user_root = {}", rex::string::PathToUTF8(settled_user_root));
    if (!central_user_root_.empty() &&
        acfa::ArePathsEquivalent(settled_user_root, central_user_root_)) {
      acfa::SaveMigrationOptions opts;
      opts.exe_dir = rex::platform::GetExecutableFolder();
      opts.game_data_root = GetTitleRuntime().GetTitlePaths().game_root.Get();
      const auto result = acfa::MigrateLegacySavesIfNeeded(settled_user_root, opts);
      if (result.migrated) {
        REXSYS_INFO(
            "AC:FA migrated {} save file(s) from '{}' to '{}' (originals preserved)",
            result.files_copied, rex::string::PathToUTF8(result.source_user_root),
            rex::string::PathToUTF8(settled_user_root));
      }
      for (const auto& warning : result.warnings) {
        REXSYS_WARN("AC:FA save migration: {}", warning);
      }
    }
    return rex::Ok();
  }

  [[nodiscard]] rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) override {
    REX_TRY_VOID(TitleApp::OnTitleLaunch(title));
    REX_TRY_VOID(acfa::RegisterAcfaDebugOverlays(GetUI()));
    acfa::StartWorkbenchIpc(GetUI());
    return rex::Ok();
  }

  void OnRelease() override {
    acfa::StopWorkbenchIpc();
    TitleApp::OnRelease();
  }

 private:
  std::filesystem::path central_user_root_;
};

REX_TITLE_APP(AcfaApp)
