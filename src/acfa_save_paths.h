#pragma once

#include <cstddef>
#include <filesystem>
#include <string>
#include <vector>

namespace acfa {

struct SaveRootInfo {
  bool has_saves = false;
  std::filesystem::file_time_type newest_write_time{};
  std::size_t file_count = 0;
};

struct SaveMigrationOptions {
  std::filesystem::path exe_dir;
  std::filesystem::path game_data_root;
  bool use_default_system_roots = true;
  std::vector<std::filesystem::path> extra_scan_roots;
  std::vector<std::filesystem::path> extra_direct_user_roots;
};

struct SaveMigrationResult {
  bool migrated = false;
  std::filesystem::path source_user_root;
  std::size_t files_copied = 0;
  std::vector<std::string> warnings;
};

std::filesystem::path GetCentralUserRoot();
std::filesystem::path GetLegacyFallbackUserRoot();
bool ArePathsEquivalent(const std::filesystem::path& a, const std::filesystem::path& b);
SaveRootInfo InspectUserRoot(const std::filesystem::path& user_root);
std::vector<std::filesystem::path> ExtractLegacyUserRootsFromExecutablePaths(
    const std::vector<std::filesystem::path>& exe_paths);
std::vector<std::filesystem::path> CollectLegacyUserRoots(const SaveMigrationOptions& opts);
std::filesystem::path ResolveUserRootFromPickedFolder(const std::filesystem::path& picked_folder);
SaveMigrationResult ImportSavesFromUserRoot(const std::filesystem::path& source_user_root,
                                            const std::filesystem::path& target_user_root,
                                            bool overwrite_existing = false,
                                            std::filesystem::path* backup_dir_out = nullptr);
SaveMigrationResult MigrateLegacySavesIfNeeded(const std::filesystem::path& target_user_root,
                                               const SaveMigrationOptions& opts);

std::filesystem::path GetSavePromptMarkerPath(const std::filesystem::path& central_user_root);
bool HasSaveImportPromptBeenDismissed(const std::filesystem::path& central_user_root);
void MarkSaveImportPromptDismissed(const std::filesystem::path& central_user_root);

}  // namespace acfa
