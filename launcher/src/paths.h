#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace acfa_launcher {

struct ResolvedPaths {
  std::filesystem::path launcher_dir;
  std::filesystem::path repo_root;         // empty if not inside repo tree
  std::filesystem::path acfa_exe;          // empty if not found
  std::filesystem::path rexglue_exe;       // empty if not found
  std::filesystem::path config_dir;        // dir containing acfa.toml
  std::filesystem::path acfa_toml;
  std::filesystem::path f6_settings_ini;
};

ResolvedPaths DiscoverPaths();
std::filesystem::path DefaultExtractDestination(const ResolvedPaths& paths);
std::string PathToUtf8ForwardSlash(const std::filesystem::path& path);
std::filesystem::path PathFromUtf8(const std::string& utf8);

}  // namespace acfa_launcher
