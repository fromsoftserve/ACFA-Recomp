// acfa - ReXGlue Recompiled Project

#include <rex/app/title_app.h>
#include <rex/settings_registry.h>

#include "generated/default/acfa_init.h"

class AcfaApp : public rex::app::TitleApp {
 public:
  AcfaApp() : TitleApp("acfa", GetRecompiledModule()) {}

 protected:
  [[nodiscard]] rex::Result<void> OnConfigure(rex::SettingsRegistry& settings) override {
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.allow_invalid_fetch_constants",
                         "true"));
    REX_TRY_VOID(
        settings.SetText(rex::SettingLayer::kTitle, "gpu.xenos.readback_resolve", "fast"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.vsync", "true"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.anisotropic_override", "4"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_x", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "gpu.resolution_scale_y", "2"));
    REX_TRY_VOID(settings.SetText(rex::SettingLayer::kTitle, "log.flush_level", "error"));
    return rex::Ok();
  }
};

REX_TITLE_APP(AcfaApp)
