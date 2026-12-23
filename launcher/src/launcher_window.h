#pragma once

#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>

#include <filesystem>
#include <string>

#include "config_io.h"
#include "extractor.h"
#include "game_validator.h"
#include "gpu_probe.h"
#include "paths.h"
#include "updater.h"

namespace acfa_launcher {

class LauncherWindow {
 public:
  LauncherWindow() = default;
  ~LauncherWindow();

  LauncherWindow(const LauncherWindow&) = delete;
  LauncherWindow& operator=(const LauncherWindow&) = delete;

  void SetUpdatedToVersion(const std::string& version) { updated_to_version_ = version; }
  bool Create(HINSTANCE instance);
  void Show(int cmd_show);
  HWND hwnd() const { return hwnd_; }

 private:
  static LRESULT CALLBACK WindowProc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam);
  static LRESULT CALLBACK ButtonSubclassProc(HWND hwnd,
                                             UINT msg,
                                             WPARAM wparam,
                                             LPARAM lparam,
                                             UINT_PTR subclass_id,
                                             DWORD_PTR ref_data);
  static LRESULT CALLBACK LowLatencyListSubclassProc(HWND hwnd,
                                                     UINT msg,
                                                     WPARAM wparam,
                                                     LPARAM lparam,
                                                     UINT_PTR subclass_id,
                                                     DWORD_PTR ref_data);

  bool IsLowLatencyItemEnabled(int item_idx) const;

  LRESULT HandleMessage(UINT msg, WPARAM wparam, LPARAM lparam);
  void OnCreate();
  void OnDestroy();
  void OnPaint();
  void OnCommand(WORD control_id, WORD notify_code);
  void OnDrawItem(const DRAWITEMSTRUCT* dis);
  void OnExtractProgress(const std::string& line);
  void OnExtractComplete(const ExtractResult& result);
  void OnUpdateCheckComplete(const UpdateCheckResult& result);
  void OnUpdateProgress(const DownloadProgress& progress);
  void OnUpdatePrepareComplete(const UpdatePrepareResult& result);
  HBRUSH OnCtlColor(HDC hdc, HWND ctrl, UINT msg);

  void CreateFonts();
  void CreateCompositedBackground();
  void DestroyResources();
  void EnableDarkTitleBar();
  void BuildControls();
  void ApplySettingsToControls(const LauncherSettings& settings);
  LauncherSettings GatherSettingsFromControls() const;

  void RefreshValidation();
  void RefreshSaveStatus(bool attempt_auto_migrate);
  bool RunManualSaveImport(bool allow_replace_existing);
  void RefreshExtractButtonState();
  void RefreshInteractiveControlStates();
  void SyncUpscalingModeLabels();
  void UpdateFooterSummary();
  void SetBusyState(bool busy);
  void SetStatusText(const std::wstring& title, const std::wstring& detail, COLORREF dot_color);
  void SetUpdateFooterStatus(const std::wstring& text, double progress_fraction = -1.0,
                             bool is_success = false);
  void InvalidateCard1Status();
  void InvalidateRectLogical(int x, int y, int w, int h);

  void OnBrowseIso();
  void OnBrowseFolder();
  void OnExtractOrCancel();
  void StartBackgroundUpdateCheck();
  void OnCheckOrCancelUpdate();
  bool ShowUpdateAvailableDialog(const UpdateCheckResult& result);
  void InvalidateUpdateBanner();
  void OnSaveConfig();
  void OnImportSave();
  void OnReportBug();
  void OnOpenPatreon();
  void OnOpenKofi();
  void OpenExternalUrl(const std::wstring& url, const wchar_t* dialog_title);
  void OnPlay();

  bool SaveCurrentSettings(std::string* error_out);
  std::wstring PickFileIso();
  std::wstring PickFolder(const std::filesystem::path& initial_dir, const wchar_t* title);
  void AddControlTooltip(HWND ctrl, const wchar_t* text);
  void AddRectTooltip(UINT_PTR id, const RECT& rect, const wchar_t* text);
  int Scale(int logical_px) const;
  RECT ScaleRect(int x, int y, int w, int h) const;

  HINSTANCE instance_ = nullptr;
  HWND hwnd_ = nullptr;
  UINT dpi_ = 96;

  // Theme brushes & pens
  HBRUSH bg_brush_ = nullptr;
  HBRUSH card_brush_ = nullptr;
  HBRUSH edit_brush_ = nullptr;
  HPEN card_border_pen_ = nullptr;
  HPEN edit_border_pen_ = nullptr;

  // Cached offscreen composited background (wallpaper + frosted glass panels)
  HDC composited_bg_dc_ = nullptr;
  HBITMAP composited_bg_bmp_ = nullptr;
  HGDIOBJ composited_bg_old_bmp_ = nullptr;

  // Fonts
  HFONT font_title_ = nullptr;
  HFONT font_subtitle_ = nullptr;
  HFONT font_section_ = nullptr;
  HFONT font_body_ = nullptr;
  HFONT font_body_bold_ = nullptr;
  HFONT font_small_ = nullptr;
  HFONT font_button_ = nullptr;
  HFONT font_play_ = nullptr;

  // Controls
  HWND edit_game_path_ = nullptr;
  HWND btn_browse_iso_ = nullptr;
  HWND btn_browse_folder_ = nullptr;
  HWND btn_extract_ = nullptr;

  HWND combo_resolution_ = nullptr;
  HWND combo_upscaling_ = nullptr;
  HWND combo_upscaling_mode_ = nullptr;
  HWND combo_aa_ = nullptr;
  HWND combo_ao_ = nullptr;
  HWND combo_shading_ = nullptr;
  HWND combo_shadow_res_ = nullptr;
  HWND combo_dof_ = nullptr;
  HWND combo_aniso_ = nullptr;
  HWND combo_low_latency_ = nullptr;
  HWND check_vsync_ = nullptr;
  HWND check_pcss_ = nullptr;
  HWND check_volfog_ = nullptr;
  HWND tooltip_hwnd_ = nullptr;

  HWND btn_update_ = nullptr;
  HWND btn_save_ = nullptr;
  HWND btn_play_ = nullptr;
  HWND btn_import_save_ = nullptr;
  HWND btn_report_bug_ = nullptr;
  HWND btn_patreon_ = nullptr;
  HWND btn_kofi_ = nullptr;

  // Hover state tracking for owner-drawn buttons
  HWND hovered_button_ = nullptr;
  int last_valid_low_latency_idx_ = 0;
  bool vsync_checked_ = true;
  bool pcss_checked_ = false;
  bool volfog_checked_ = false;

  // State
  ResolvedPaths paths_;
  LauncherSettings settings_;
  GpuAdapterInfo gpu_info_;
  ValidationResult validation_;
  IsoExtractor extractor_;
  LauncherUpdater updater_;
  bool updating_path_text_ = false;
  bool is_extracting_ = false;
  bool is_checking_update_ = false;
  bool is_auto_checking_update_ = false;
  bool has_new_version_available_ = false;
  bool is_downloading_update_ = false;
  bool is_unpacking_update_ = false;
  double update_progress_fraction_ = -1.0;
  bool update_status_is_success_ = false;
  std::wstring update_status_override_;
  std::string updated_to_version_;
  bool acfa_exe_exists_ = false;
  bool rexglue_exe_exists_ = false;
  std::filesystem::path pending_extract_dest_;

  std::wstring status_title_;
  std::wstring status_detail_;
  COLORREF status_dot_color_ = RGB(0xE5, 0xA9, 0x3B);
  std::wstring footer_engine_text_;
  std::wstring footer_config_text_;
  std::filesystem::path central_user_root_;
  bool has_central_saves_ = false;
  std::wstring save_status_line1_;
  std::wstring save_status_line2_;
};

}  // namespace acfa_launcher
