#include "paths.h"

#include <algorithm>
#include <system_error>
#include <vector>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace acfa_launcher {
namespace {

std::filesystem::path GetExecutablePath() {
  std::vector<wchar_t> buffer(MAX_PATH);
  for (;;) {
    DWORD copied = GetModuleFileNameW(nullptr, buffer.data(),
                                      static_cast<DWORD>(buffer.size()));
    if (copied == 0) {
      return {};
    }
    if (copied < buffer.size()) {
      return std::filesystem::path(std::wstring(buffer.data(), copied));
    }
    if (buffer.size() >= 32768) {
      return {};
    }
    buffer.resize(buffer.size() * 2);
  }
}

bool IsRegularFileNoThrow(const std::filesystem::path& p) {
  std::error_code ec;
  return std::filesystem::is_regular_file(p, ec);
}

std::filesystem::path FindFirstExisting(
    const std::vector<std::filesystem::path>& candidates) {
  for (const auto& candidate : candidates) {
    if (!candidate.empty() && IsRegularFileNoThrow(candidate)) {
      return candidate;
    }
  }
  return {};
}

}  // namespace

ResolvedPaths DiscoverPaths() {
  ResolvedPaths resolved;

  const auto exe_path = GetExecutablePath();
  if (!exe_path.empty()) {
    resolved.launcher_dir = exe_path.parent_path();
  } else {
    std::error_code ec;
    resolved.launcher_dir = std::filesystem::current_path(ec);
  }

  // Walk up parent directories (up to 6 levels) looking for acfa_manifest.toml.
  std::filesystem::path probe = resolved.launcher_dir;
  for (int level = 0; level <= 6; ++level) {
    if (probe.empty()) {
      break;
    }
    if (IsRegularFileNoThrow(probe / "acfa_manifest.toml")) {
      resolved.repo_root = probe;
      break;
    }
    const auto parent = probe.parent_path();
    if (parent == probe) {
      break;
    }
    probe = parent;
  }

  // Locate acfa.exe.
  std::vector<std::filesystem::path> acfa_candidates;
  acfa_candidates.push_back(resolved.launcher_dir / "acfa.exe");
  if (!resolved.repo_root.empty()) {
    acfa_candidates.push_back(resolved.repo_root / "out/build/win-amd64/Release/acfa.exe");
    acfa_candidates.push_back(resolved.repo_root / "out/build/win-amd64/RelWithDebInfo/acfa.exe");
    acfa_candidates.push_back(resolved.repo_root / "out/build/win-amd64/Debug/acfa.exe");
  }
  resolved.acfa_exe = FindFirstExisting(acfa_candidates);

  // Locate rexglue.exe.
  std::vector<std::filesystem::path> rexglue_candidates;
  rexglue_candidates.push_back(resolved.launcher_dir / "rexglue.exe");
  if (!resolved.repo_root.empty()) {
    rexglue_candidates.push_back(resolved.repo_root / "sdk/rexglue-0.15.0/win-amd64/bin/rexglue.exe");
    rexglue_candidates.push_back(resolved.repo_root / "thirdparty/rexglue-sdk/out/win-amd64/Release/rexglue.exe");
    rexglue_candidates.push_back(resolved.repo_root / "out/build/win-amd64/Release/rexglue.exe");
  }
  resolved.rexglue_exe = FindFirstExisting(rexglue_candidates);

  resolved.config_dir = !resolved.acfa_exe.empty()
                            ? resolved.acfa_exe.parent_path()
                            : resolved.launcher_dir;
  resolved.acfa_toml = resolved.config_dir / "acfa.toml";
  if (!resolved.repo_root.empty()) {
    resolved.f6_settings_ini =
        resolved.repo_root / "config" / "acfa_f6_settings.ini";
  } else {
    resolved.f6_settings_ini = resolved.config_dir / "acfa_f6_settings.ini";
  }

  return resolved;
}

std::filesystem::path DefaultExtractDestination(const ResolvedPaths& paths) {
  if (!paths.repo_root.empty()) {
    return paths.repo_root / "assets";
  }
  return paths.config_dir / "assets";
}

std::string PathToUtf8ForwardSlash(const std::filesystem::path& path) {
  const std::wstring wide = path.wstring();
  if (wide.empty()) {
    return {};
  }
  const int required = WideCharToMultiByte(
      CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
      nullptr, 0, nullptr, nullptr);
  if (required <= 0) {
    return {};
  }
  std::string utf8(static_cast<std::size_t>(required), '\0');
  const int written = WideCharToMultiByte(
      CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
      utf8.data(), required, nullptr, nullptr);
  if (written <= 0) {
    return {};
  }
  std::replace(utf8.begin(), utf8.end(), '\\', '/');
  return utf8;
}

std::filesystem::path PathFromUtf8(const std::string& utf8) {
  if (utf8.empty()) {
    return {};
  }
  const int required = MultiByteToWideChar(
      CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (required <= 0) {
    return {};
  }
  std::wstring wide(static_cast<std::size_t>(required), L'\0');
  const int written = MultiByteToWideChar(
      CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
      wide.data(), required);
  if (written <= 0) {
    return {};
  }
  return std::filesystem::path(wide);
}

}  // namespace acfa_launcher
