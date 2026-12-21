#include "acfa_save_paths.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <string_view>
#include <system_error>
#include <unordered_set>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <shlobj.h>
#include <windows.h>
#endif

namespace acfa {
namespace {

constexpr std::string_view kCentralAppFolder = "ACFA-Recomp";
constexpr std::string_view kLegacyFallbackAppFolder = "acfa";
constexpr std::string_view kUserSubdir = "user";
constexpr std::string_view kPromptMarkerFilename = ".save_import_prompted";

std::string PathToUtf8Safe(const std::filesystem::path& path) {
#if defined(_WIN32)
  const std::wstring wide = path.wstring();
  if (wide.empty()) {
    return {};
  }
  const int required = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                           nullptr, 0, nullptr, nullptr);
  if (required <= 0) {
    return {};
  }
  std::string utf8(static_cast<std::size_t>(required), '\0');
  const int written = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                                          utf8.data(), required, nullptr, nullptr);
  if (written <= 0) {
    return {};
  }
  std::replace(utf8.begin(), utf8.end(), '\\', '/');
  return utf8;
#else
  return path.generic_string();
#endif
}

std::string ToLowerAscii(std::string_view sv) {
  std::string out;
  out.reserve(sv.size());
  for (unsigned char ch : sv) {
    out.push_back(static_cast<char>(std::tolower(ch)));
  }
  return out;
}

bool EqualsIgnoreCaseAscii(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

bool IsHexString(std::string_view sv, std::size_t expected_len) {
  if (sv.size() != expected_len) {
    return false;
  }
  for (unsigned char ch : sv) {
    if (!std::isxdigit(ch)) {
      return false;
    }
  }
  return true;
}

bool EndsWithIgnoreCaseAscii(std::string_view sv, std::string_view suffix) {
  if (sv.size() < suffix.size()) {
    return false;
  }
  return EqualsIgnoreCaseAscii(sv.substr(sv.size() - suffix.size()), suffix);
}

bool StartsWithIgnoreCaseAscii(std::string_view sv, std::string_view prefix) {
  if (sv.size() < prefix.size()) {
    return false;
  }
  return EqualsIgnoreCaseAscii(sv.substr(0, prefix.size()), prefix);
}

bool IsDirectoryNoThrow(const std::filesystem::path& p) {
  std::error_code ec;
  return !p.empty() && std::filesystem::is_directory(p, ec) && !ec;
}

bool IsRegularFileNoThrow(const std::filesystem::path& p) {
  std::error_code ec;
  return !p.empty() && std::filesystem::is_regular_file(p, ec) && !ec;
}

std::string NormalizedPathKey(const std::filesystem::path& p) {
  if (p.empty()) {
    return {};
  }
  std::error_code ec;
  std::filesystem::path norm = std::filesystem::weakly_canonical(p, ec);
  if (ec || norm.empty()) {
    ec.clear();
    norm = std::filesystem::absolute(p, ec);
    if (ec || norm.empty()) {
      norm = p;
    }
  }
  norm = norm.lexically_normal();
  std::string key = PathToUtf8Safe(norm);
  // Strip trailing slash unless it's a root path like "/" or "C:/".
  while (key.size() > 1 && key.back() == '/') {
    if (key.size() == 3 && key[1] == ':') {
      break;
    }
    key.pop_back();
  }
#if defined(_WIN32)
  key = ToLowerAscii(key);
#endif
  return key;
}

std::string FormatTimestamp() {
  std::time_t now = std::time(nullptr);
  std::tm local_tm{};
#if defined(_WIN32)
  localtime_s(&local_tm, &now);
#else
  localtime_r(&now, &local_tm);
#endif
  std::array<char, 32> buf{};
  const std::size_t n =
      std::strftime(buf.data(), buf.size(), "%Y%m%d_%H%M%S", &local_tm);
  return (n > 0) ? std::string(buf.data(), n) : std::string("backup");
}

#if defined(_WIN32)
std::filesystem::path GetKnownFolder(REFKNOWNFOLDERID id) {
  PWSTR raw = nullptr;
  std::filesystem::path result;
  if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &raw)) && raw != nullptr) {
    result.assign(raw);
  }
  if (raw != nullptr) {
    CoTaskMemFree(raw);
  }
  return result;
}

void AppendRegistryValuePaths(HKEY root, const wchar_t* subkey, bool strip_mui_suffix,
                              std::vector<std::filesystem::path>& out) {
  HKEY key = nullptr;
  if (RegOpenKeyExW(root, subkey, 0, KEY_READ, &key) != ERROR_SUCCESS || !key) {
    return;
  }

  std::vector<wchar_t> name_buf(1024);
  for (DWORD index = 0;; ++index) {
    DWORD name_len = static_cast<DWORD>(name_buf.size());
    LONG status = RegEnumValueW(key, index, name_buf.data(), &name_len, nullptr, nullptr, nullptr,
                                nullptr);
    while (status == ERROR_MORE_DATA && name_buf.size() < 32768) {
      name_buf.resize(name_buf.size() * 2);
      name_len = static_cast<DWORD>(name_buf.size());
      status = RegEnumValueW(key, index, name_buf.data(), &name_len, nullptr, nullptr, nullptr,
                             nullptr);
    }
    if (status == ERROR_NO_MORE_ITEMS) {
      break;
    }
    if (status != ERROR_SUCCESS) {
      continue;
    }

    std::wstring value_name(name_buf.data(), name_len);
    if (strip_mui_suffix) {
      constexpr std::wstring_view kFriendlySuffix = L".FriendlyAppName";
      constexpr std::wstring_view kCompanySuffix = L".ApplicationCompany";
      if (value_name.size() > kFriendlySuffix.size() &&
          value_name.compare(value_name.size() - kFriendlySuffix.size(), kFriendlySuffix.size(),
                             kFriendlySuffix) == 0) {
        value_name.resize(value_name.size() - kFriendlySuffix.size());
      } else if (value_name.size() > kCompanySuffix.size() &&
                 value_name.compare(value_name.size() - kCompanySuffix.size(),
                                    kCompanySuffix.size(), kCompanySuffix) == 0) {
        value_name.resize(value_name.size() - kCompanySuffix.size());
      }
    }

    if (value_name.size() >= 7 &&
        ((value_name[1] == L':' && (value_name[2] == L'\\' || value_name[2] == L'/')))) {
      out.emplace_back(value_name);
    }
  }

  RegCloseKey(key);
}

std::vector<std::filesystem::path> CollectWindowsRegistryExePaths() {
  std::vector<std::filesystem::path> exe_paths;
  AppendRegistryValuePaths(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows NT\\CurrentVersion\\AppCompatFlags\\Compatibility Assistant\\Store",
      false, exe_paths);
  AppendRegistryValuePaths(
      HKEY_CURRENT_USER,
      L"Software\\Classes\\Local Settings\\Software\\Microsoft\\Windows\\Shell\\MuiCache",
      true, exe_paths);
  AppendRegistryValuePaths(
      HKEY_CURRENT_USER,
      L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\FeatureUsage\\AppSwitched",
      false, exe_paths);
  return exe_paths;
}

std::vector<std::filesystem::path> CollectFixedDriveRoots() {
  std::vector<std::filesystem::path> roots;
  const DWORD mask = GetLogicalDrives();
  for (int i = 0; i < 26; ++i) {
    if ((mask & (1u << i)) == 0) {
      continue;
    }
    wchar_t drive_root[4] = {static_cast<wchar_t>(L'A' + i), L':', L'\\', L'\0'};
    if (GetDriveTypeW(drive_root) == DRIVE_FIXED) {
      roots.emplace_back(drive_root);
    }
  }
  return roots;
}
#else
std::filesystem::path GetEnvPath(const char* name) {
  const char* val = std::getenv(name);
  if (!val || val[0] == '\0') {
    return {};
  }
  return std::filesystem::path(val);
}
#endif

std::filesystem::path GetAppConfigUserRoot(std::string_view app_folder) {
#if defined(_WIN32)
  const auto roaming = GetKnownFolder(FOLDERID_RoamingAppData);
  if (roaming.empty()) {
    return {};
  }
  return roaming / app_folder / kUserSubdir;
#elif defined(__APPLE__)
  const auto home = GetEnvPath("HOME");
  if (home.empty()) {
    return {};
  }
  return home / "Library" / "Application Support" / app_folder / kUserSubdir;
#else
  const auto xdg = GetEnvPath("XDG_CONFIG_HOME");
  if (!xdg.empty()) {
    return xdg / app_folder / kUserSubdir;
  }
  const auto home = GetEnvPath("HOME");
  if (home.empty()) {
    return {};
  }
  return home / ".config" / app_folder / kUserSubdir;
#endif
}

bool LooksLikeAcfaBuildDir(const std::filesystem::path& dir) {
  const std::string name_lower = ToLowerAscii(PathToUtf8Safe(dir.filename()));
  if (name_lower.find("acfa") != std::string::npos ||
      name_lower.find("ac4a") != std::string::npos ||
      name_lower.find("armored") != std::string::npos ||
      name_lower.find("for answer") != std::string::npos ||
      name_lower.find("foranswer") != std::string::npos) {
    return true;
  }
  if (IsRegularFileNoThrow(dir / "acfa.exe") ||
      IsRegularFileNoThrow(dir / "acfa_launcher.exe") ||
      IsRegularFileNoThrow(dir / "acfa_manifest.toml") ||
      IsRegularFileNoThrow(dir / "rexxam.dll") ||
      IsRegularFileNoThrow(dir / "rexkernel.dll")) {
    return true;
  }
  return false;
}

bool LooksLikeGameContainerDir(const std::filesystem::path& dir) {
  const std::string name = PathToUtf8Safe(dir.filename());
  constexpr std::array<std::string_view, 9> kPrefixes = {
      "games", "game", "emulators", "emulator", "xbox",
      "recomp", "ports", "pc ports", "fromsoft",
  };
  for (std::string_view prefix : kPrefixes) {
    if (StartsWithIgnoreCaseAscii(name, prefix)) {
      return true;
    }
  }
  return false;
}

template <typename Visitor>
void VisitSaveFiles(const std::filesystem::path& user_root, Visitor&& visitor) {
  if (!IsDirectoryNoThrow(user_root)) {
    return;
  }

  constexpr auto kDirOpts = std::filesystem::directory_options::skip_permission_denied;
  std::error_code ec;

  auto visit_tree = [&](const std::filesystem::path& subdir) {
    std::error_code rec_ec;
    for (std::filesystem::recursive_directory_iterator it(subdir, kDirOpts, rec_ec), end;
         !rec_ec && it != end; it.increment(rec_ec)) {
      std::error_code entry_ec;
      if (!it->is_regular_file(entry_ec) || entry_ec) {
        continue;
      }
      const auto file_path = it->path();
      std::error_code rel_ec;
      const auto rel_path = std::filesystem::relative(file_path, user_root, rel_ec);
      if (rel_ec || rel_path.empty()) {
        continue;
      }
      visitor(file_path, rel_path);
    }
  };

  for (std::filesystem::directory_iterator it(user_root, kDirOpts, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code entry_ec;
    if (!it->is_directory(entry_ec) || entry_ec) {
      continue;
    }

    const std::filesystem::path top_path = it->path();
    const std::string top_name = PathToUtf8Safe(top_path.filename());

    // Ignore shader/pipeline caches explicitly.
    if (EqualsIgnoreCaseAscii(top_name, "cache")) {
      continue;
    }

    // 1. <16-hex-XUID>/<8-hex-TitleID>/**
    if (IsHexString(top_name, 16)) {
      std::error_code sub_ec;
      for (std::filesystem::directory_iterator sub_it(top_path, kDirOpts, sub_ec), sub_end;
           !sub_ec && sub_it != sub_end; sub_it.increment(sub_ec)) {
        std::error_code sub_entry_ec;
        if (!sub_it->is_directory(sub_entry_ec) || sub_entry_ec) {
          continue;
        }
        const std::string sub_name = PathToUtf8Safe(sub_it->path().filename());
        if (IsHexString(sub_name, 8)) {
          visit_tree(sub_it->path());
        }
      }
      continue;
    }

    // 2. <8-hex-TitleID>/profile/**
    if (IsHexString(top_name, 8)) {
      std::error_code sub_ec;
      for (std::filesystem::directory_iterator sub_it(top_path, kDirOpts, sub_ec), sub_end;
           !sub_ec && sub_it != sub_end; sub_it.increment(sub_ec)) {
        std::error_code sub_entry_ec;
        if (!sub_it->is_directory(sub_entry_ec) || sub_entry_ec) {
          continue;
        }
        const std::string sub_name = PathToUtf8Safe(sub_it->path().filename());
        if (EqualsIgnoreCaseAscii(sub_name, "profile")) {
          visit_tree(sub_it->path());
        }
      }
      continue;
    }

    // 3. achievements/*.toml
    if (EqualsIgnoreCaseAscii(top_name, "achievements")) {
      std::error_code ach_ec;
      for (std::filesystem::directory_iterator ach_it(top_path, kDirOpts, ach_ec), ach_end;
           !ach_ec && ach_it != ach_end; ach_it.increment(ach_ec)) {
        std::error_code ach_entry_ec;
        if (!ach_it->is_regular_file(ach_entry_ec) || ach_entry_ec) {
          continue;
        }
        const std::string ach_name = PathToUtf8Safe(ach_it->path().filename());
        if (!EndsWithIgnoreCaseAscii(ach_name, ".toml")) {
          continue;
        }
        std::error_code rel_ec;
        const auto rel_path = std::filesystem::relative(ach_it->path(), user_root, rel_ec);
        if (rel_ec || rel_path.empty()) {
          continue;
        }
        visitor(ach_it->path(), rel_path);
      }
    }
  }
}

void CopySaveFiles(const std::filesystem::path& source_user_root,
                   const std::filesystem::path& target_user_root,
                   std::filesystem::copy_options copy_opts,
                   std::size_t& files_copied_out,
                   std::vector<std::string>& warnings_out) {
  VisitSaveFiles(source_user_root, [&](const std::filesystem::path& src_file,
                                       const std::filesystem::path& rel_path) {
    const std::filesystem::path dst_file = target_user_root / rel_path;
    std::error_code ec;
    const auto dst_parent = dst_file.parent_path();
    if (!dst_parent.empty()) {
      std::filesystem::create_directories(dst_parent, ec);
      if (ec) {
        warnings_out.push_back("Failed to create directory '" + PathToUtf8Safe(dst_parent) +
                               "': " + ec.message());
        return;
      }
    }

    const bool copied = std::filesystem::copy_file(src_file, dst_file, copy_opts, ec);
    if (ec) {
      warnings_out.push_back("Failed to copy '" + PathToUtf8Safe(src_file) + "' to '" +
                             PathToUtf8Safe(dst_file) + "': " + ec.message());
      return;
    }
    if (copied) {
      ++files_copied_out;
    }
  });
}

}  // namespace

std::filesystem::path GetCentralUserRoot() {
  return GetAppConfigUserRoot(kCentralAppFolder);
}

std::filesystem::path GetLegacyFallbackUserRoot() {
  return GetAppConfigUserRoot(kLegacyFallbackAppFolder);
}

bool ArePathsEquivalent(const std::filesystem::path& a, const std::filesystem::path& b) {
  const std::string key_a = NormalizedPathKey(a);
  const std::string key_b = NormalizedPathKey(b);
  return !key_a.empty() && key_a == key_b;
}

SaveRootInfo InspectUserRoot(const std::filesystem::path& user_root) {
  SaveRootInfo info;
  if (user_root.empty() || !IsDirectoryNoThrow(user_root)) {
    return info;
  }

  VisitSaveFiles(user_root, [&](const std::filesystem::path& file_path,
                                const std::filesystem::path&) {
    ++info.file_count;
    std::error_code ec;
    const auto write_time = std::filesystem::last_write_time(file_path, ec);
    if (!ec) {
      if (!info.has_saves || write_time > info.newest_write_time) {
        info.newest_write_time = write_time;
      }
    }
    info.has_saves = true;
  });

  return info;
}

std::vector<std::filesystem::path> ExtractLegacyUserRootsFromExecutablePaths(
    const std::vector<std::filesystem::path>& exe_paths) {
  std::vector<std::filesystem::path> roots;
  std::unordered_set<std::string> seen;

  auto add_root = [&](const std::filesystem::path& user_dir) {
    if (!IsDirectoryNoThrow(user_dir)) {
      return;
    }
    const std::string key = NormalizedPathKey(user_dir);
    if (key.empty() || !seen.insert(key).second) {
      return;
    }
    roots.push_back(user_dir);
  };

  for (const auto& exe_path : exe_paths) {
    if (exe_path.empty()) {
      continue;
    }
    const std::string filename = PathToUtf8Safe(exe_path.filename());
    if (!EqualsIgnoreCaseAscii(filename, "acfa.exe") &&
        !EqualsIgnoreCaseAscii(filename, "acfa_launcher.exe")) {
      continue;
    }
    const auto parent = exe_path.parent_path();
    if (parent.empty()) {
      continue;
    }
    add_root(parent / kUserSubdir);

    std::filesystem::path probe = parent;
    for (int level = 0; level < 4 && !probe.empty(); ++level) {
      if (IsRegularFileNoThrow(probe / "acfa_manifest.toml")) {
        add_root(probe / kUserSubdir);
        break;
      }
      const auto up = probe.parent_path();
      if (up == probe) {
        break;
      }
      probe = up;
    }
  }

  return roots;
}

std::vector<std::filesystem::path> CollectLegacyUserRoots(const SaveMigrationOptions& opts) {
  std::vector<std::filesystem::path> candidates;
  std::unordered_set<std::string> seen;

  auto add_candidate = [&](const std::filesystem::path& user_dir) {
    if (user_dir.empty() || !IsDirectoryNoThrow(user_dir)) {
      return;
    }
    const std::string key = NormalizedPathKey(user_dir);
    if (key.empty() || !seen.insert(key).second) {
      return;
    }
    candidates.push_back(user_dir);
  };

  // 1. In-place upgrade: <exe_dir>/user
  if (!opts.exe_dir.empty()) {
    add_candidate(opts.exe_dir / kUserSubdir);
  }

  // 2. Developer repository saves: walk up up to 6 levels for acfa_manifest.toml.
  if (!opts.exe_dir.empty()) {
    std::filesystem::path probe = opts.exe_dir;
    for (int level = 0; level <= 6 && !probe.empty(); ++level) {
      if (IsRegularFileNoThrow(probe / "acfa_manifest.toml")) {
        add_candidate(probe / kUserSubdir);
        break;
      }
      const auto parent = probe.parent_path();
      if (parent == probe) {
        break;
      }
      probe = parent;
    }
  }

  // 3. Relative to game_data_root (e.g. pointing launcher at old extracted assets/ or ISO).
  if (!opts.game_data_root.empty()) {
    const auto parent = opts.game_data_root.parent_path();
    if (!parent.empty()) {
      add_candidate(parent / kUserSubdir);
    }
    if (IsDirectoryNoThrow(opts.game_data_root)) {
      add_candidate(opts.game_data_root / kUserSubdir);
    }
  }

  // 4. Caller-provided direct user roots.
  for (const auto& direct : opts.extra_direct_user_roots) {
    add_candidate(direct);
  }

#if defined(_WIN32)
  // 5. Windows HKCU prior-launch history (finds renamed/relocated AC:FA builds on any drive).
  if (opts.use_default_system_roots) {
    const auto reg_exe_paths = CollectWindowsRegistryExePaths();
    for (const auto& user_dir : ExtractLegacyUserRootsFromExecutablePaths(reg_exe_paths)) {
      add_candidate(user_dir);
    }
  }
#endif

  // 6. Scan roots (bounded depth for ACFA-like directories and Games/Emulators containers).
  std::vector<std::filesystem::path> scan_roots;
  std::unordered_set<std::string> seen_scan_roots;
  auto add_scan_root = [&](const std::filesystem::path& root) {
    if (root.empty() || !IsDirectoryNoThrow(root)) {
      return;
    }
    const std::string key = NormalizedPathKey(root);
    if (key.empty() || !seen_scan_roots.insert(key).second) {
      return;
    }
    scan_roots.push_back(root);
  };

  if (!opts.exe_dir.empty()) {
    const auto parent = opts.exe_dir.parent_path();
    if (!parent.empty() && parent != opts.exe_dir) {
      add_scan_root(parent);
      const auto grandparent = parent.parent_path();
      if (!grandparent.empty() && grandparent != parent) {
        add_scan_root(grandparent);
      }
    }
  }

  if (opts.use_default_system_roots) {
#if defined(_WIN32)
    add_scan_root(GetKnownFolder(FOLDERID_Downloads));
    add_scan_root(GetKnownFolder(FOLDERID_Desktop));
    add_scan_root(GetKnownFolder(FOLDERID_Documents));
    add_scan_root(GetKnownFolder(FOLDERID_Profile));
    for (const auto& drive_root : CollectFixedDriveRoots()) {
      add_scan_root(drive_root);
    }
#else
    const auto home = GetEnvPath("HOME");
    if (!home.empty()) {
      add_scan_root(home / "Downloads");
      add_scan_root(home / "Desktop");
      add_scan_root(home / "Games");
      add_scan_root(home);
    }
#endif
  }

  for (const auto& extra_root : opts.extra_scan_roots) {
    add_scan_root(extra_root);
  }

  constexpr auto kDirOpts = std::filesystem::directory_options::skip_permission_denied;
  auto scan_acfa_dir_nested = [&](const std::filesystem::path& dir) {
    add_candidate(dir / kUserSubdir);
    std::error_code sub_ec;
    for (std::filesystem::directory_iterator sub_it(dir, kDirOpts, sub_ec), sub_end;
         !sub_ec && sub_it != sub_end; sub_it.increment(sub_ec)) {
      std::error_code sub_entry_ec;
      if (!sub_it->is_directory(sub_entry_ec) || sub_entry_ec) {
        continue;
      }
      const auto sub_dir = sub_it->path();
      if (LooksLikeAcfaBuildDir(sub_dir)) {
        add_candidate(sub_dir / kUserSubdir);
      }
    }
  };

  for (const auto& root : scan_roots) {
    std::error_code ec;
    for (std::filesystem::directory_iterator it(root, kDirOpts, ec), end;
         !ec && it != end; it.increment(ec)) {
      std::error_code entry_ec;
      if (!it->is_directory(entry_ec) || entry_ec) {
        continue;
      }
      const auto dir = it->path();
      if (LooksLikeAcfaBuildDir(dir)) {
        scan_acfa_dir_nested(dir);
      } else if (LooksLikeGameContainerDir(dir)) {
        std::error_code child_ec;
        for (std::filesystem::directory_iterator child_it(dir, kDirOpts, child_ec), child_end;
             !child_ec && child_it != child_end; child_it.increment(child_ec)) {
          std::error_code child_entry_ec;
          if (!child_it->is_directory(child_entry_ec) || child_entry_ec) {
            continue;
          }
          const auto child_dir = child_it->path();
          if (LooksLikeAcfaBuildDir(child_dir)) {
            scan_acfa_dir_nested(child_dir);
          }
        }
      }
    }
  }

  // 7. Legacy fallback config folder (%APPDATA%/acfa/user).
  if (opts.use_default_system_roots) {
    add_candidate(GetLegacyFallbackUserRoot());
  }

  return candidates;
}

std::filesystem::path ResolveUserRootFromPickedFolder(const std::filesystem::path& picked_folder) {
  if (picked_folder.empty() || !IsDirectoryNoThrow(picked_folder)) {
    return {};
  }

  // 1. Direct user root picked.
  if (InspectUserRoot(picked_folder).has_saves) {
    return picked_folder;
  }

  // 2. Build folder containing user/ picked.
  const auto child_user = picked_folder / kUserSubdir;
  if (InspectUserRoot(child_user).has_saves) {
    return child_user;
  }

  // 3. Outer wrapper folder (e.g. Windows "Extract All" double-nested folder).
  constexpr auto kDirOpts = std::filesystem::directory_options::skip_permission_denied;
  std::error_code ec;
  for (std::filesystem::directory_iterator it(picked_folder, kDirOpts, ec), end;
       !ec && it != end; it.increment(ec)) {
    std::error_code entry_ec;
    if (!it->is_directory(entry_ec) || entry_ec) {
      continue;
    }
    const auto sub = it->path();
    if (InspectUserRoot(sub / kUserSubdir).has_saves) {
      return sub / kUserSubdir;
    }
    if (InspectUserRoot(sub).has_saves) {
      return sub;
    }
  }

  // 4. User picked inside user/ (e.g. XUID, TitleID, 00000001, GAMEDAT0000, achievements).
  std::filesystem::path probe = picked_folder;
  for (int level = 0; level < 4; ++level) {
    const auto parent = probe.parent_path();
    if (parent.empty() || parent == probe) {
      break;
    }
    probe = parent;
    if (InspectUserRoot(probe).has_saves) {
      return probe;
    }
  }

  return {};
}

SaveMigrationResult ImportSavesFromUserRoot(const std::filesystem::path& source_user_root,
                                            const std::filesystem::path& target_user_root,
                                            bool overwrite_existing,
                                            std::filesystem::path* backup_dir_out) {
  SaveMigrationResult result;
  if (source_user_root.empty() || target_user_root.empty()) {
    result.warnings.push_back("Source or target save directory is empty.");
    return result;
  }
  if (ArePathsEquivalent(source_user_root, target_user_root)) {
    result.warnings.push_back("Source and target save directories are the same.");
    return result;
  }
  if (!InspectUserRoot(source_user_root).has_saves) {
    result.warnings.push_back("No AC:FA save files found in '" +
                              PathToUtf8Safe(source_user_root) + "'.");
    return result;
  }

  result.source_user_root = source_user_root;

  if (overwrite_existing && InspectUserRoot(target_user_root).has_saves) {
    const auto parent_dir = target_user_root.parent_path();
    if (parent_dir.empty()) {
      result.warnings.push_back("Cannot determine backup directory for existing central saves.");
      return result;
    }
    const std::string base_name = "user_backup_" + FormatTimestamp();
    std::filesystem::path backup_dir = parent_dir / base_name;
    for (int suffix = 1; std::filesystem::exists(backup_dir); ++suffix) {
      backup_dir = parent_dir / (base_name + "_" + std::to_string(suffix));
    }

    std::error_code ec;
    std::filesystem::create_directories(backup_dir, ec);
    if (ec) {
      result.warnings.push_back("Failed to create backup directory '" +
                                PathToUtf8Safe(backup_dir) + "': " + ec.message());
      return result;
    }

    std::size_t backup_copied = 0;
    CopySaveFiles(target_user_root, backup_dir, std::filesystem::copy_options::overwrite_existing,
                  backup_copied, result.warnings);
    if (backup_copied == 0) {
      result.warnings.push_back("Backup of existing saves did not copy any files; aborting.");
      return result;
    }
    if (backup_dir_out) {
      *backup_dir_out = backup_dir;
    }
  }

  const auto copy_opts = overwrite_existing ? std::filesystem::copy_options::overwrite_existing
                                            : std::filesystem::copy_options::skip_existing;
  CopySaveFiles(source_user_root, target_user_root, copy_opts, result.files_copied,
                result.warnings);
  result.migrated = (result.files_copied > 0);
  return result;
}

SaveMigrationResult MigrateLegacySavesIfNeeded(const std::filesystem::path& target_user_root,
                                               const SaveMigrationOptions& opts) {
  SaveMigrationResult result;
  if (target_user_root.empty()) {
    return result;
  }

  // If the central save directory already has save data, leave it untouched.
  if (InspectUserRoot(target_user_root).has_saves) {
    return result;
  }

  const auto candidates = CollectLegacyUserRoots(opts);
  std::filesystem::path best_source;
  SaveRootInfo best_info;

  for (const auto& candidate : candidates) {
    if (ArePathsEquivalent(candidate, target_user_root)) {
      continue;
    }
    const SaveRootInfo info = InspectUserRoot(candidate);
    if (!info.has_saves) {
      continue;
    }
    const bool is_better =
        !best_info.has_saves ||
        info.newest_write_time > best_info.newest_write_time ||
        (info.newest_write_time == best_info.newest_write_time &&
         info.file_count > best_info.file_count);
    if (is_better) {
      best_info = info;
      best_source = candidate;
    }
  }

  if (!best_info.has_saves || best_source.empty()) {
    return result;
  }

  return ImportSavesFromUserRoot(best_source, target_user_root, /*overwrite_existing=*/false,
                                 nullptr);
}

std::filesystem::path GetSavePromptMarkerPath(const std::filesystem::path& central_user_root) {
  if (central_user_root.empty()) {
    return {};
  }
  const auto parent = central_user_root.parent_path();
  if (parent.empty()) {
    return {};
  }
  return parent / kPromptMarkerFilename;
}

bool HasSaveImportPromptBeenDismissed(const std::filesystem::path& central_user_root) {
  return IsRegularFileNoThrow(GetSavePromptMarkerPath(central_user_root));
}

void MarkSaveImportPromptDismissed(const std::filesystem::path& central_user_root) {
  const auto marker = GetSavePromptMarkerPath(central_user_root);
  if (marker.empty()) {
    return;
  }
  std::error_code ec;
  const auto parent = marker.parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, ec);
  }
  std::ofstream out(marker, std::ios::binary | std::ios::trunc);
  if (out) {
    out << "dismissed\n";
  }
}

}  // namespace acfa
