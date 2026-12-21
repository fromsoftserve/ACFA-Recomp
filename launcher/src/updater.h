#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace acfa_launcher {

struct SemanticVersion {
  bool valid = false;
  int major = 0;
  int minor = 0;
  int patch = 0;
  int build = 0;
  std::string prerelease;
  std::string raw;
};

struct ReleaseAsset {
  std::string name;
  std::string download_url;
  std::uint64_t size = 0;
};

struct ReleaseInfo {
  std::string tag_name;
  std::string name;
  std::string html_url;
  std::string body;
  bool draft = false;
  bool prerelease = false;
  SemanticVersion version;
  std::vector<ReleaseAsset> assets;
  ReleaseAsset selected_asset;
};

struct UpdateCheckResult {
  bool ok = false;
  bool update_available = false;
  int http_status = 0;
  std::string current_version;
  ReleaseInfo release;
  std::string error;
};

struct DownloadProgress {
  std::uint64_t bytes_downloaded = 0;
  std::uint64_t total_bytes = 0;
  bool unpacking = false;
  std::string status_text;
};

struct UpdatePrepareResult {
  bool ok = false;
  bool cancelled = false;
  std::string target_version;
  std::filesystem::path staging_root;
  std::filesystem::path payload_dir;
  std::string error;
};

struct ApplyUpdateOptions {
  std::filesystem::path source_dir;
  std::filesystem::path target_dir;
  bool preserve_existing_acfa_toml = true;
  int max_retries_per_file = 12;
  int retry_delay_ms = 250;
  // Return true to retry copying the locked file, false to abort.
  std::function<bool(const std::filesystem::path& file, unsigned long win32_error)> on_locked_file;
};

struct ApplyUpdateResult {
  bool ok = false;
  int files_copied = 0;
  int files_skipped = 0;
  std::string error;
};

// Build-configured identity
std::string GetCurrentLauncherVersionString();
SemanticVersion GetCurrentLauncherVersion();
std::string GetGitHubRepoSlug();

// Pure testable helpers
SemanticVersion ParseSemanticVersion(const std::string& text);
// Returns -1 if a < b, 0 if a == b, +1 if a > b.
int CompareVersions(const SemanticVersion& a, const SemanticVersion& b);
ReleaseAsset SelectBestReleaseAsset(const std::vector<ReleaseAsset>& assets);
bool ParseGitHubReleaseJson(const std::string& json_text,
                            ReleaseInfo* out,
                            std::string* error_out);
// Formats GitHub Markdown release notes into clean CRLF plain text for a Win32 EDIT control.
std::string FormatReleaseNotesForDisplay(const std::string& markdown_body);

bool UnpackZipArchive(const std::filesystem::path& zip_path,
                      const std::filesystem::path& dest_dir,
                      std::string* error_out);
std::filesystem::path FindExtractedPayloadRoot(const std::filesystem::path& extracted_dir);
ApplyUpdateResult ApplyStagedUpdate(const ApplyUpdateOptions& opts);
bool IsSafeTempCleanupPath(const std::filesystem::path& path);
bool CheckDirectoryWritable(const std::filesystem::path& dir, std::string* error_out);

// Launches a self-copy of acfa_launcher.exe from staging_root to replace target_dir
// after the current process exits, then relaunch the updated launcher.
bool LaunchUpdateHelperAndPrepareExit(const std::filesystem::path& staging_root,
                                      const std::filesystem::path& payload_dir,
                                      const std::filesystem::path& target_dir,
                                      const std::string& new_version,
                                      std::string* error_out);

// Handles --apply-update (returns exit code so caller exits immediately),
// --cleanup-update <dir> (safely deletes old staging dir), and --updated-to <ver>.
// Returns std::nullopt during normal/post-update launcher startup.
std::optional<int> HandleUpdaterCommandLine(int argc,
                                            wchar_t** argv,
                                            std::string* out_updated_version);

class LauncherUpdater {
 public:
  LauncherUpdater() = default;
  ~LauncherUpdater();

  LauncherUpdater(const LauncherUpdater&) = delete;
  LauncherUpdater& operator=(const LauncherUpdater&) = delete;

  bool IsBusy() const { return busy_.load(); }

  bool StartCheck(const std::string& repo_slug,
                  const std::string& current_version,
                  std::function<void(const UpdateCheckResult&)> on_complete);

  bool StartDownloadAndUnpack(const ReleaseInfo& release,
                              std::function<void(const DownloadProgress&)> on_progress,
                              std::function<void(const UpdatePrepareResult&)> on_complete);

  void Cancel();

 private:
  std::atomic<bool> busy_{false};
  std::atomic<bool> cancel_requested_{false};
  std::thread worker_;
};

}  // namespace acfa_launcher
