#include "config_io.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <numeric>
#include <optional>
#include <sstream>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace acfa_launcher {
namespace {

std::string Trim(std::string_view sv) {
  std::size_t start = 0;
  while (start < sv.size() &&
         std::isspace(static_cast<unsigned char>(sv[start]))) {
    ++start;
  }
  std::size_t end = sv.size();
  while (end > start &&
         std::isspace(static_cast<unsigned char>(sv[end - 1]))) {
    --end;
  }
  return std::string(sv.substr(start, end - start));
}

std::string ToLowerAscii(std::string_view sv) {
  std::string out(sv);
  std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return out;
}

std::string NormalizeForwardSlashes(std::string value) {
  std::replace(value.begin(), value.end(), '\\', '/');
  return value;
}

std::string EscapeTomlString(const std::string& value) {
  std::string out;
  out.reserve(value.size() + 4);
  for (char c : value) {
    switch (c) {
      case '\\':
        out += "\\\\";
        break;
      case '"':
        out += "\\\"";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out += c;
        break;
    }
  }
  return out;
}

std::string UnescapeTomlBasicString(std::string_view inner) {
  std::string out;
  out.reserve(inner.size());
  for (std::size_t i = 0; i < inner.size(); ++i) {
    if (inner[i] == '\\' && i + 1 < inner.size()) {
      const char next = inner[++i];
      switch (next) {
        case '\\':
          out += '\\';
          break;
        case '"':
          out += '"';
          break;
        case 'n':
          out += '\n';
          break;
        case 'r':
          out += '\r';
          break;
        case 't':
          out += '\t';
          break;
        default:
          out += next;
          break;
      }
    } else {
      out += inner[i];
    }
  }
  return out;
}

// Strips an inline TOML comment outside of quotes.
std::pair<std::string, std::string> SplitInlineComment(std::string_view line) {
  bool in_double = false;
  bool in_single = false;
  bool escaped = false;
  for (std::size_t i = 0; i < line.size(); ++i) {
    const char c = line[i];
    if (in_double) {
      if (escaped) {
        escaped = false;
      } else if (c == '\\') {
        escaped = true;
      } else if (c == '"') {
        in_double = false;
      }
    } else if (in_single) {
      if (c == '\'') {
        in_single = false;
      }
    } else {
      if (c == '"') {
        in_double = true;
      } else if (c == '\'') {
        in_single = true;
      } else if (c == '#') {
        return {std::string(line.substr(0, i)), std::string(line.substr(i))};
      }
    }
  }
  return {std::string(line), {}};
}

std::optional<std::string> ParseSectionHeader(std::string_view line) {
  const auto [code, comment] = SplitInlineComment(line);
  (void)comment;
  const std::string trimmed = Trim(code);
  if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
    return Trim(std::string_view(trimmed).substr(1, trimmed.size() - 2));
  }
  return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> ParseKeyValue(
    std::string_view line) {
  const auto [code, comment] = SplitInlineComment(line);
  (void)comment;
  const std::string trimmed = Trim(code);
  if (trimmed.empty() || trimmed.front() == '[') {
    return std::nullopt;
  }
  const std::size_t eq_pos = trimmed.find('=');
  if (eq_pos == std::string::npos) {
    return std::nullopt;
  }
  const std::string key = Trim(std::string_view(trimmed).substr(0, eq_pos));
  const std::string val = Trim(std::string_view(trimmed).substr(eq_pos + 1));
  if (key.empty()) {
    return std::nullopt;
  }
  return std::make_pair(key, val);
}

std::optional<std::string> ParseIniSectionHeader(std::string_view line) {
  const std::string trimmed = Trim(line);
  if (trimmed.empty() || trimmed.front() == '#' || trimmed.front() == ';') {
    return std::nullopt;
  }
  if (trimmed.size() >= 2 && trimmed.front() == '[' && trimmed.back() == ']') {
    return Trim(std::string_view(trimmed).substr(1, trimmed.size() - 2));
  }
  return std::nullopt;
}

std::optional<std::pair<std::string, std::string>> ParseIniKeyValue(
    std::string_view line) {
  const std::string trimmed = Trim(line);
  if (trimmed.empty() || trimmed.front() == '#' || trimmed.front() == ';' ||
      trimmed.front() == '[') {
    return std::nullopt;
  }
  const std::size_t eq_pos = trimmed.find('=');
  if (eq_pos == std::string::npos) {
    return std::nullopt;
  }
  const std::string key = Trim(std::string_view(trimmed).substr(0, eq_pos));
  const std::string val = Trim(std::string_view(trimmed).substr(eq_pos + 1));
  if (key.empty()) {
    return std::nullopt;
  }
  return std::make_pair(key, val);
}

std::string ParseTomlStringValue(const std::string& raw) {
  const std::string trimmed = Trim(raw);
  if (trimmed.size() >= 2 && trimmed.front() == '"' && trimmed.back() == '"') {
    return UnescapeTomlBasicString(
        std::string_view(trimmed).substr(1, trimmed.size() - 2));
  }
  if (trimmed.size() >= 2 && trimmed.front() == '\'' && trimmed.back() == '\'') {
    return trimmed.substr(1, trimmed.size() - 2);
  }
  return trimmed;
}

std::optional<bool> ParseBool(const std::string& raw) {
  const std::string lower = ToLowerAscii(Trim(raw));
  if (lower == "true" || lower == "1") {
    return true;
  }
  if (lower == "false" || lower == "0") {
    return false;
  }
  return std::nullopt;
}

std::optional<int> ParseInt(const std::string& raw) {
  const std::string trimmed = Trim(raw);
  if (trimmed.empty()) {
    return std::nullopt;
  }
  try {
    std::size_t idx = 0;
    const int v = std::stoi(trimmed, &idx, 10);
    if (idx == trimmed.size()) {
      return v;
    }
  } catch (...) {
  }
  return std::nullopt;
}

std::optional<float> ParseFloat(const std::string& raw) {
  const std::string trimmed = Trim(raw);
  if (trimmed.empty()) {
    return std::nullopt;
  }
  try {
    std::size_t idx = 0;
    const float v = std::stof(trimmed, &idx);
    if (idx == trimmed.size() && std::isfinite(v)) {
      return v;
    }
  } catch (...) {
  }
  return std::nullopt;
}

std::vector<std::string> ReadFileLines(const std::filesystem::path& path,
                                       bool* out_exists) {
  std::vector<std::string> lines;
  std::ifstream in(path, std::ios::binary);
  if (!in.is_open()) {
    if (out_exists) {
      *out_exists = false;
    }
    return lines;
  }
  if (out_exists) {
    *out_exists = true;
  }

  std::string content((std::istreambuf_iterator<char>(in)),
                      std::istreambuf_iterator<char>());
  // Strip UTF-8 BOM if present.
  if (content.size() >= 3 &&
      static_cast<unsigned char>(content[0]) == 0xEF &&
      static_cast<unsigned char>(content[1]) == 0xBB &&
      static_cast<unsigned char>(content[2]) == 0xBF) {
    content.erase(0, 3);
  }

  std::size_t pos = 0;
  while (pos < content.size()) {
    std::size_t nl = content.find('\n', pos);
    if (nl == std::string::npos) {
      std::string line = content.substr(pos);
      if (!line.empty() && line.back() == '\r') {
        line.pop_back();
      }
      lines.push_back(std::move(line));
      break;
    }
    std::string line = content.substr(pos, nl - pos);
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    lines.push_back(std::move(line));
    pos = nl + 1;
  }
  return lines;
}

ConfigIoResult WriteFileUtf8(const std::filesystem::path& path,
                             const std::string& content) {
  std::error_code ec;
  const auto parent = path.parent_path();
  if (!parent.empty()) {
    std::filesystem::create_directories(parent, ec);
    if (ec) {
      return {false, "Failed to create directory: " + ec.message()};
    }
  }

  // Atomic-ish write via sibling temp file, falling back to direct write.
  auto tmp_path = path;
  tmp_path += L".tmp";
  {
    std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
    if (!out.is_open()) {
      return {false, "Failed to open temporary file for writing."};
    }
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    if (!out.good()) {
      out.close();
      std::filesystem::remove(tmp_path, ec);
      return {false, "Failed to write configuration data."};
    }
  }

  std::filesystem::rename(tmp_path, path, ec);
  if (ec) {
    std::error_code rm_ec;
    std::filesystem::remove(path, rm_ec);
    ec.clear();
    std::filesystem::rename(tmp_path, path, ec);
    if (ec) {
      std::filesystem::remove(tmp_path, rm_ec);
      std::ofstream direct(path, std::ios::binary | std::ios::trunc);
      if (!direct.is_open()) {
        return {false, "Failed to replace config file: " + ec.message()};
      }
      direct.write(content.data(), static_cast<std::streamsize>(content.size()));
      if (!direct.good()) {
        return {false, "Failed to write config file directly."};
      }
    }
  }

  return {true, {}};
}

using TomlMap = std::map<std::string, std::map<std::string, std::string>>;
using IniMap = std::map<std::string, std::string>;

TomlMap ParseTomlFile(const std::filesystem::path& path) {
  TomlMap result;
  bool exists = false;
  const auto lines = ReadFileLines(path, &exists);
  if (!exists) {
    return result;
  }

  std::string current_section;
  for (const auto& line : lines) {
    if (const auto section = ParseSectionHeader(line)) {
      current_section = *section;
      continue;
    }
    if (const auto kv = ParseKeyValue(line)) {
      result[current_section][kv->first] = kv->second;
    }
  }
  return result;
}

IniMap ParseIniFlat(const std::filesystem::path& path) {
  IniMap result;
  bool exists = false;
  const auto lines = ReadFileLines(path, &exists);
  if (!exists) {
    return result;
  }
  for (const auto& line : lines) {
    if (const auto kv = ParseIniKeyValue(line)) {
      result[kv->first] = kv->second;
    }
  }
  return result;
}

struct SectionUpdate {
  std::string section;
  std::vector<std::pair<std::string, std::string>> entries;
};

void ApplySectionUpdates(std::vector<std::string>& lines,
                         const std::vector<SectionUpdate>& updates) {
  for (const auto& sec_update : updates) {
    std::map<std::string, bool> updated;
    for (const auto& [key, val] : sec_update.entries) {
      updated[key] = false;
    }

    int section_header_idx = -1;
    int section_end_idx = static_cast<int>(lines.size());
    std::string current_section;

    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
      if (const auto header =
              ParseSectionHeader(lines[static_cast<std::size_t>(i)])) {
        if (section_header_idx >= 0) {
          section_end_idx = i;
          break;
        }
        current_section = *header;
        if (current_section == sec_update.section) {
          section_header_idx = i;
        }
        continue;
      }

      if (section_header_idx >= 0) {
        if (const auto kv =
                ParseKeyValue(lines[static_cast<std::size_t>(i)])) {
          for (const auto& [key, formatted_val] : sec_update.entries) {
            if (kv->first == key) {
              const auto [code, comment] =
                  SplitInlineComment(lines[static_cast<std::size_t>(i)]);
              (void)code;
              std::string replacement = key + " = " + formatted_val;
              if (!comment.empty()) {
                replacement += "  " + comment;
              }
              lines[static_cast<std::size_t>(i)] = std::move(replacement);
              updated[key] = true;
              break;
            }
          }
        }
      }
    }

    std::vector<std::string> missing_lines;
    for (const auto& [key, formatted_val] : sec_update.entries) {
      if (!updated[key]) {
        missing_lines.push_back(key + " = " + formatted_val);
      }
    }

    if (missing_lines.empty()) {
      continue;
    }

    if (section_header_idx >= 0) {
      int insert_at = section_end_idx;
      while (insert_at > section_header_idx + 1 &&
             Trim(lines[static_cast<std::size_t>(insert_at - 1)]).empty()) {
        --insert_at;
      }
      lines.insert(lines.begin() + insert_at, missing_lines.begin(),
                   missing_lines.end());
    } else {
      if (!lines.empty() && !Trim(lines.back()).empty()) {
        lines.emplace_back("");
      }
      lines.push_back("[" + sec_update.section + "]");
      for (auto& ml : missing_lines) {
        lines.push_back(std::move(ml));
      }
    }
  }
}

// Updates INI keys flat in-place if they already exist anywhere in the file
// (avoiding duplicates across sections), otherwise inserts missing keys under
// their canonical [section] with no spaces around '='.
void ApplyIniUpdates(std::vector<std::string>& lines,
                     const std::vector<SectionUpdate>& updates) {
  std::map<std::string, std::string> desired_values;
  std::map<std::string, bool> updated;
  for (const auto& sec_update : updates) {
    for (const auto& [key, val] : sec_update.entries) {
      desired_values[key] = val;
      updated[key] = false;
    }
  }

  // Pass 1: Update any existing occurrences anywhere in the file.
  for (auto& line : lines) {
    if (const auto kv = ParseIniKeyValue(line)) {
      const auto it = desired_values.find(kv->first);
      if (it != desired_values.end()) {
        line = it->first + "=" + it->second;
        updated[it->first] = true;
      }
    }
  }

  // Pass 2: Insert any keys not yet present into their canonical section.
  for (const auto& sec_update : updates) {
    std::vector<std::string> missing_lines;
    for (const auto& [key, val] : sec_update.entries) {
      if (!updated[key]) {
        missing_lines.push_back(key + "=" + val);
      }
    }
    if (missing_lines.empty()) {
      continue;
    }

    int section_header_idx = -1;
    int section_end_idx = static_cast<int>(lines.size());
    for (int i = 0; i < static_cast<int>(lines.size()); ++i) {
      if (const auto header =
              ParseIniSectionHeader(lines[static_cast<std::size_t>(i)])) {
        if (section_header_idx >= 0) {
          section_end_idx = i;
          break;
        }
        if (*header == sec_update.section) {
          section_header_idx = i;
        }
      }
    }

    if (section_header_idx >= 0) {
      int insert_at = section_end_idx;
      while (insert_at > section_header_idx + 1 &&
             Trim(lines[static_cast<std::size_t>(insert_at - 1)]).empty()) {
        --insert_at;
      }
      lines.insert(lines.begin() + insert_at, missing_lines.begin(),
                   missing_lines.end());
    } else {
      if (!lines.empty() && !Trim(lines.back()).empty()) {
        lines.emplace_back("");
      }
      lines.push_back("[" + sec_update.section + "]");
      for (auto& ml : missing_lines) {
        lines.push_back(std::move(ml));
      }
    }
  }
}

ResolutionScale DecodeResolutionScale(int x_num, int x_denom, int y_num, int y_denom,
                                      const std::string& present_aspect,
                                      const std::string& ui_resolution) {
  if (x_denom <= 0) {
    x_denom = 1;
  }
  if (y_denom <= 0) {
    y_denom = 1;
  }
  if (x_num == 1 && x_denom == 1 && y_num == 5 && y_denom == 4) {
    return ResolutionScale::k800p_SteamDeck;
  }
  if (x_num == 1 && x_denom == 1 && y_num == 1 && y_denom == 1 &&
      (present_aspect == "16:10" || ui_resolution == "1280x800")) {
    return ResolutionScale::k800p_SteamDeck;
  }
  if (x_num == 5 && x_denom == 4 && y_num == 5 && y_denom == 4) {
    return ResolutionScale::k900p_1_25x;
  }
  if (x_num == 3 && x_denom == 2 && y_num == 3 && y_denom == 2) {
    return ResolutionScale::k1080p_1_5x;
  }
  if (x_num <= x_denom) {
    return ResolutionScale::k720p_1x;
  }
  const double ratio = static_cast<double>(x_num) / static_cast<double>(x_denom);
  if (std::abs(ratio - 1.25) < 0.05) {
    return ResolutionScale::k900p_1_25x;
  }
  if (std::abs(ratio - 1.5) < 0.05) {
    return ResolutionScale::k1080p_1_5x;
  }
  if (std::abs(ratio - 2.0) < 0.05) {
    return ResolutionScale::k1440p_2x;
  }
  if (ratio >= 2.5) {
    return ResolutionScale::k2160p_3x;
  }
  return ResolutionScale::k1440p_2x;
}

void EncodeResolutionScale(ResolutionScale scale, int& x_num, int& x_denom, int& y_num, int& y_denom,
                           std::string& present_aspect, std::string& ui_resolution) {
  present_aspect.clear();
  ui_resolution.clear();
  switch (scale) {
    case ResolutionScale::k720p_1x:
      x_num = 1;
      x_denom = 1;
      y_num = 1;
      y_denom = 1;
      break;
    case ResolutionScale::k800p_SteamDeck:
      x_num = 1;
      x_denom = 1;
      y_num = 5;
      y_denom = 4;
      present_aspect = "16:10";
      ui_resolution = "1280x800";
      break;
    case ResolutionScale::k900p_1_25x:
      x_num = 5;
      x_denom = 4;
      y_num = 5;
      y_denom = 4;
      break;
    case ResolutionScale::k1080p_1_5x:
      x_num = 3;
      x_denom = 2;
      y_num = 3;
      y_denom = 2;
      break;
    case ResolutionScale::k1440p_2x:
      x_num = 2;
      x_denom = 1;
      y_num = 2;
      y_denom = 1;
      break;
    case ResolutionScale::k2160p_3x:
      x_num = 3;
      x_denom = 1;
      y_num = 3;
      y_denom = 1;
      break;
  }
}

}  // namespace

bool IsSsaaMode(AaMode mode) {
  switch (mode) {
    case AaMode::kSsaa125x:
    case AaMode::kSsaa150x:
    case AaMode::kSsaa200x:
    case AaMode::kSsaaAuto:
      return true;
    default:
      return false;
  }
}

int AaModeToSsaaModeInt(AaMode mode) {
  switch (mode) {
    case AaMode::kSsaa125x:
      return 1;
    case AaMode::kSsaa150x:
      return 2;
    case AaMode::kSsaa200x:
      return 3;
    case AaMode::kSsaaAuto:
      return 4;
    default:
      return 0;
  }
}

AaMode SsaaModeIntToAaMode(int value) {
  switch (value) {
    case 1:
      return AaMode::kSsaa125x;
    case 2:
      return AaMode::kSsaa150x;
    case 3:
      return AaMode::kSsaa200x;
    case 4:
      return AaMode::kSsaaAuto;
    default:
      return AaMode::kMsaaOriginal;
  }
}

EffectiveResolution ComputeEffectiveResolution(ResolutionScale base_res,
                                               AaMode aa_mode,
                                               AaMode auto_resolved_step,
                                               UpscalerBackend upscaler_backend,
                                               UpscalerMode upscaler_mode) {
  EffectiveResolution out;
  EncodeResolutionScale(base_res, out.x_num, out.x_denom, out.y_num, out.y_denom,
                        out.present_aspect, out.ui_resolution);
  out.target_width = static_cast<int>(
      std::lround(1280.0 * static_cast<double>(out.x_num) / static_cast<double>(out.x_denom)));
  out.target_height = static_cast<int>(
      std::lround(720.0 * static_cast<double>(out.y_num) / static_cast<double>(out.y_denom)));

  if (upscaler_backend != UpscalerBackend::kOff) {
    // ReXGlue requires rational scales >= 1/1 (1280x720 minimum internal resolution)
    // with denominators in {1, 2, 4}. Native Res (DLAA / RUBICON-AA) renders 1:1.
    if (upscaler_mode != UpscalerMode::kNativeRes) {
      switch (base_res) {
        case ResolutionScale::k2160p_3x:
          if (upscaler_mode == UpscalerMode::kPerformance) {
            out.x_num = 3;
            out.x_denom = 2;  // 1920x1080 (50.0%)
          } else if (upscaler_mode == UpscalerMode::kBalanced) {
            out.x_num = 7;
            out.x_denom = 4;  // 2240x1260 (58.3%)
          } else {
            out.x_num = 2;
            out.x_denom = 1;  // 2560x1440 (66.7%)
          }
          out.y_num = out.x_num;
          out.y_denom = out.x_denom;
          break;
        case ResolutionScale::k1440p_2x:
          if (upscaler_mode == UpscalerMode::kPerformance) {
            out.x_num = 1;
            out.x_denom = 1;  // 1280x720 (50.0%)
          } else if (upscaler_mode == UpscalerMode::kBalanced) {
            out.x_num = 5;
            out.x_denom = 4;  // 1600x900 (62.5%)
          } else {
            out.x_num = 3;
            out.x_denom = 2;  // 1920x1080 (75.0%)
          }
          out.y_num = out.x_num;
          out.y_denom = out.x_denom;
          break;
        case ResolutionScale::k1080p_1_5x:
        case ResolutionScale::k900p_1_25x:
          // Clamped to ReXGlue 1x (1280x720) floor.
          out.x_num = 1;
          out.x_denom = 1;
          out.y_num = 1;
          out.y_denom = 1;
          out.clamped = true;
          break;
        case ResolutionScale::k720p_1x:
        case ResolutionScale::k800p_SteamDeck:
          // Already at 1x floor -> runs at Native Res (1:1).
          out.clamped = true;
          break;
      }
    }
    out.width = static_cast<int>(
        std::lround(1280.0 * static_cast<double>(out.x_num) / static_cast<double>(out.x_denom)));
    out.height = static_cast<int>(
        std::lround(720.0 * static_cast<double>(out.y_num) / static_cast<double>(out.y_denom)));
    return out;
  }

  if (IsSsaaMode(aa_mode)) {
    AaMode step = (aa_mode == AaMode::kSsaaAuto) ? auto_resolved_step : aa_mode;
    if (step != AaMode::kSsaa125x && step != AaMode::kSsaa150x && step != AaMode::kSsaa200x) {
      step = AaMode::kSsaa150x;
    }

    if (base_res == ResolutionScale::k800p_SteamDeck) {
      if (step == AaMode::kSsaa125x) {
        out.x_num = 5;
        out.x_denom = 4;
        out.y_num = 3;
        out.y_denom = 2;
      } else if (step == AaMode::kSsaa150x) {
        out.x_num = 3;
        out.x_denom = 2;
        out.y_num = 2;
        out.y_denom = 1;
      } else {
        out.x_num = 2;
        out.x_denom = 1;
        out.y_num = 5;
        out.y_denom = 2;
      }
    } else {
      double mult = 1.5;
      if (step == AaMode::kSsaa125x) {
        mult = 1.25;
      } else if (step == AaMode::kSsaa200x) {
        mult = 2.0;
      }
      const double base_scale =
          static_cast<double>(out.x_num) / static_cast<double>(out.x_denom);
      const double target = base_scale * mult;
      out.clamped = (target > 4.001);
      const int q = std::clamp(static_cast<int>(std::lround(target * 4.0)), 4, 16);
      const int g = std::gcd(q, 4);
      out.x_num = q / g;
      out.x_denom = 4 / g;
      out.y_num = out.x_num;
      out.y_denom = out.x_denom;
    }
  }

  out.width = static_cast<int>(
      std::lround(1280.0 * static_cast<double>(out.x_num) / static_cast<double>(out.x_denom)));
  out.height = static_cast<int>(
      std::lround(720.0 * static_cast<double>(out.y_num) / static_cast<double>(out.y_denom)));
  out.target_width = out.width;
  out.target_height = out.height;
  return out;
}

std::string AaModeToSwapPostEffect(AaMode mode) {
  switch (mode) {
    case AaMode::kFxaa:
      return "fxaa";
    case AaMode::kMsaaOriginal:
    case AaMode::kSmaa:
    case AaMode::kSsaa125x:
    case AaMode::kSsaa150x:
    case AaMode::kSsaa200x:
    case AaMode::kSsaaAuto:
    default:
      return "none";
  }
}

AnisoMode IntToAnisoMode(int value) {
  switch (value) {
    case 0:
      return AnisoMode::kOff;
    case 3:
      return AnisoMode::k4x;
    case 4:
    case 8:
      return AnisoMode::k8x;
    case 5:
    case 16:
      return AnisoMode::k16x;
    default:
      return AnisoMode::k16x;
  }
}

LauncherSettings LoadSettings(const std::filesystem::path& acfa_toml_path,
                              const std::filesystem::path& f6_settings_ini_path) {
  LauncherSettings settings;

  // 1. Read acfa.toml
  std::string swap_post_effect;
  std::string present_aspect;
  std::string ui_resolution;
  int res_x_num = 2;
  int res_x_denom = 1;
  int res_y_num = 2;
  int res_y_denom = 1;
  bool has_res = false;
  const TomlMap acfa = ParseTomlFile(acfa_toml_path);
  if (const auto sec = acfa.find("title"); sec != acfa.end()) {
    if (const auto it = sec->second.find("game_root"); it != sec->second.end()) {
      settings.game_root =
          NormalizeForwardSlashes(ParseTomlStringValue(it->second));
    }
  }
  if (const auto sec = acfa.find("gpu"); sec != acfa.end()) {
    if (const auto it = sec->second.find("vsync"); it != sec->second.end()) {
      if (const auto b = ParseBool(it->second)) {
        settings.vsync = *b;
      }
    }
    if (const auto it = sec->second.find("resolution_scale_x");
        it != sec->second.end()) {
      if (const auto v = ParseInt(it->second)) {
        res_x_num = *v;
        has_res = true;
      }
    }
    if (const auto it = sec->second.find("resolution_scale_y");
        it != sec->second.end()) {
      if (const auto v = ParseInt(it->second)) {
        res_y_num = *v;
        has_res = true;
      }
    }
    if (const auto it = sec->second.find("resolution_scale_x_denom");
        it != sec->second.end()) {
      if (const auto v = ParseInt(it->second)) {
        res_x_denom = *v;
      }
    }
    if (const auto it = sec->second.find("resolution_scale_y_denom");
        it != sec->second.end()) {
      if (const auto v = ParseInt(it->second)) {
        res_y_denom = *v;
      }
    }
    if (const auto it = sec->second.find("anisotropic_override");
        it != sec->second.end()) {
      if (const auto v = ParseInt(it->second)) {
        settings.aniso_mode = IntToAnisoMode(*v);
      }
    }
  }
  if (const auto sec = acfa.find("gpu.xenos"); sec != acfa.end()) {
    if (const auto it = sec->second.find("swap_post_effect");
        it != sec->second.end()) {
      swap_post_effect =
          ToLowerAscii(Trim(ParseTomlStringValue(it->second)));
    }
    if (const auto it = sec->second.find("present_aspect");
        it != sec->second.end()) {
      present_aspect = Trim(ParseTomlStringValue(it->second));
    }
  }
  if (const auto sec = acfa.find("ui"); sec != acfa.end()) {
    if (const auto it = sec->second.find("resolution");
        it != sec->second.end()) {
      ui_resolution = Trim(ParseTomlStringValue(it->second));
    }
  }
  if (has_res) {
    settings.resolution_scale = DecodeResolutionScale(
        res_x_num, res_x_denom, res_y_num, res_y_denom, present_aspect, ui_resolution);
  }

  // 2. Read acfa_f6_settings.ini (flat key=value across all sections).
  const IniMap ini = ParseIniFlat(f6_settings_ini_path);

  if (const auto it = ini.find("gtao_enabled"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      settings.ao_mode = *b ? AoMode::kBitmaskGtao : AoMode::kOriginal;
    }
  }

  if (const auto it = ini.find("shadow_filter_mode"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      settings.nvidia_pcss = (*v == 2);
    }
  } else if (const auto it = ini.find("shadow_pcss_enabled"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      settings.nvidia_pcss = *b;
    }
  }

  if (const auto it = ini.find("volfog_enabled"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      settings.volumetric_fog = *b;
    }
  }

  if (const auto it = ini.find("shadow_resolution_scale"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      settings.shadow_resolution =
          (*v >= 2) ? ShadowResolution::k2x3840
                    : ShadowResolution::kOriginal1920;
    }
  }

  if (const auto it = ini.find("disable_dof"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      settings.depth_of_field = !(*b);
    }
  }

  if (const auto it = ini.find("ggx_enabled"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      settings.shading_model =
          *b ? ShadingModel::kGgx : ShadingModel::kOriginalPhong;
    }
  }

  int ssaa_mode = 0;
  if (const auto it = ini.find("ssaa_mode"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      ssaa_mode = std::clamp(*v, 0, 4);
    }
  }
  int ssaa_base_res = -1;
  if (const auto it = ini.find("ssaa_base_res"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      if (*v >= 0 && *v <= 5) {
        ssaa_base_res = *v;
      }
    }
  }
  if (const auto it = ini.find("ssaa_calibrated_step"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      settings.ssaa_calibrated_step = std::clamp(*v, 0, 3);
    }
  }
  if (const auto it = ini.find("ssaa_calibrated_gpu_p95_ms"); it != ini.end()) {
    if (const auto f = ParseFloat(it->second)) {
      settings.ssaa_calibrated_gpu_p95_ms = std::clamp(*f, 0.0f, 200.0f);
    }
  }

  // Upscaling & Low Latency ([upscaling], [low_latency], legacy [reflex] / [rubicon_aa])
  bool has_upscaler_backend_key = false;
  if (const auto it = ini.find("upscaler_backend"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      const int clamped = std::clamp(*v, 0, 4);
      settings.upscaler_backend = static_cast<UpscalerBackend>(clamped);
      has_upscaler_backend_key = true;
    }
  }
  if (!has_upscaler_backend_key) {
    if (const auto it = ini.find("rubicon_aa_enabled"); it != ini.end()) {
      if (const auto b = ParseBool(it->second); b && *b) {
        settings.upscaler_backend = UpscalerBackend::kRubiconSr;
      }
    }
  }
  if (const auto it = ini.find("upscaler_mode"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      settings.upscaler_mode = static_cast<UpscalerMode>(std::clamp(*v, 0, 3));
    }
  }
  int upscaler_base_res = -1;
  if (const auto it = ini.find("upscaler_base_res"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      if (*v >= 0 && *v <= 5) {
        upscaler_base_res = *v;
      }
    }
  }
  bool has_low_latency_mode_key = false;
  if (const auto it = ini.find("low_latency_mode"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      settings.low_latency_mode = static_cast<LowLatencyMode>(std::clamp(*v, 0, 4));
      has_low_latency_mode_key = true;
    }
  }
  if (!has_low_latency_mode_key) {
    if (const auto it = ini.find("reflex_mode"); it != ini.end()) {
      if (const auto v = ParseInt(it->second)) {
        settings.low_latency_mode = static_cast<LowLatencyMode>(std::clamp(*v, 0, 2));
      }
    }
  }

  // AA precedence: when upscaler is active and runtime AA flags are suppressed, restore the
  // user's saved launcher_aa_mode so disabling upscaling later preserves their AA choice.
  bool smaa_enabled = false;
  if (const auto it = ini.find("smaa_enabled"); it != ini.end()) {
    if (const auto b = ParseBool(it->second)) {
      smaa_enabled = *b;
    }
  }
  int saved_launcher_aa = -1;
  if (const auto it = ini.find("launcher_aa_mode"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      if (*v >= 0 && *v <= static_cast<int>(AaMode::kSsaaAuto)) {
        saved_launcher_aa = *v;
      }
    }
  }
  int saved_upscaler_target_w = 0;
  if (const auto it = ini.find("upscaler_target_w"); it != ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      saved_upscaler_target_w = *v;
    }
  }
  const bool f6_disabled_upscaler_with_stale_toml =
      (settings.upscaler_backend == UpscalerBackend::kOff && saved_upscaler_target_w > 0);
  if ((settings.upscaler_backend != UpscalerBackend::kOff ||
       f6_disabled_upscaler_with_stale_toml) &&
      upscaler_base_res >= 0) {
    settings.resolution_scale = static_cast<ResolutionScale>(upscaler_base_res);
  }
  if (ssaa_mode >= 1 && ssaa_mode <= 4) {
    settings.aa_mode = SsaaModeIntToAaMode(ssaa_mode);
    if (settings.upscaler_backend == UpscalerBackend::kOff && ssaa_base_res >= 0) {
      settings.resolution_scale = static_cast<ResolutionScale>(ssaa_base_res);
    }
  } else if (smaa_enabled) {
    settings.aa_mode = AaMode::kSmaa;
  } else if (swap_post_effect == "fxaa" || swap_post_effect == "fxaa_extreme") {
    settings.aa_mode = AaMode::kFxaa;
  } else if ((settings.upscaler_backend != UpscalerBackend::kOff ||
              f6_disabled_upscaler_with_stale_toml) &&
             saved_launcher_aa >= 0) {
    settings.aa_mode = static_cast<AaMode>(saved_launcher_aa);
  } else {
    settings.aa_mode = AaMode::kMsaaOriginal;
  }

  return settings;
}

ConfigIoResult SaveSettings(const LauncherSettings& settings,
                            const std::filesystem::path& acfa_toml_path,
                            const std::filesystem::path& f6_settings_ini_path) {
  // 1. Update acfa.toml in-place preserving unrelated keys & comments.
  bool toml_exists = false;
  auto toml_lines = ReadFileLines(acfa_toml_path, &toml_exists);

  const bool upscaler_active = (settings.upscaler_backend != UpscalerBackend::kOff);
  const EffectiveResolution eff = ComputeEffectiveResolution(
      settings.resolution_scale, settings.aa_mode, settings.ssaa_auto_resolved_step,
      settings.upscaler_backend, settings.upscaler_mode);
  const int res_x_num = eff.x_num;
  const int res_x_denom = eff.x_denom;
  const int res_y_num = eff.y_num;
  const int res_y_denom = eff.y_denom;
  const std::string& present_aspect = eff.present_aspect;
  const std::string& ui_resolution = eff.ui_resolution;
  const int aniso_int = static_cast<int>(settings.aniso_mode);
  const std::string normalized_game_root =
      NormalizeForwardSlashes(settings.game_root);

  std::vector<SectionUpdate> toml_updates;
  if (!normalized_game_root.empty()) {
    toml_updates.push_back(
        {"title",
          {{"game_root", "\"" + EscapeTomlString(normalized_game_root) + "\""}}});
  } else {
    toml_updates.push_back({"title", {{"game_root", "\"\""}}});
  }
  toml_updates.push_back({
      "gpu",
      {
          {"vsync", settings.vsync ? "true" : "false"},
          {"resolution_scale_x", std::to_string(res_x_num)},
          {"resolution_scale_y", std::to_string(res_y_num)},
          {"resolution_scale_x_denom", std::to_string(res_x_denom)},
          {"resolution_scale_y_denom", std::to_string(res_y_denom)},
          {"anisotropic_override", std::to_string(aniso_int)},
      },
  });
  // Temporal upscalers (DLSS / RUBICON-SR) replace standard AA: disable MSAA & swap FXAA.
  const bool disable_msaa = upscaler_active || (settings.aa_mode != AaMode::kMsaaOriginal);
  const std::string swap_post_effect_str =
      upscaler_active ? "none" : AaModeToSwapPostEffect(settings.aa_mode);
  toml_updates.push_back({
      "gpu.xenos",
      {
          {"native_2x_msaa", "true"},
          {"disable_2x_msaa", disable_msaa ? "true" : "false"},
          {"swap_post_effect", "\"" + swap_post_effect_str + "\""},
          {"present_aspect", "\"" + EscapeTomlString(present_aspect) + "\""},
      },
  });
  toml_updates.push_back({
      "ui",
      {
          {"resolution", "\"" + EscapeTomlString(ui_resolution) + "\""},
      },
  });

  ApplySectionUpdates(toml_lines, toml_updates);

  std::ostringstream acfa_out;
  for (const auto& line : toml_lines) {
    acfa_out << line << '\n';
  }
  if (const auto res = WriteFileUtf8(acfa_toml_path, acfa_out.str()); !res.ok) {
    return res;
  }

  // 2. Update acfa_f6_settings.ini in-place preserving unrelated keys & comments.
  bool ini_exists = false;
  auto ini_lines = ReadFileLines(f6_settings_ini_path, &ini_exists);
  if (!ini_exists) {
    ini_lines.push_back("# Armored Core: For Answer - F6 Graphics Settings");
    ini_lines.push_back("# Managed by acfa_launcher.exe and F6 overlay.");
  }

  const bool is_2x_shadow =
      settings.shadow_resolution == ShadowResolution::k2x3840;
  const int shadow_res_scale = is_2x_shadow ? 2 : 1;
  const int shadow_pcf_sync = is_2x_shadow ? 1 : 0;

  std::vector<std::pair<std::string, std::string>> ssaa_entries = {
      {"ssaa_mode", upscaler_active ? "0" : std::to_string(AaModeToSsaaModeInt(settings.aa_mode))},
      {"ssaa_base_res", std::to_string(static_cast<int>(settings.resolution_scale))},
  };
  if (!upscaler_active && IsSsaaMode(settings.aa_mode)) {
    ssaa_entries.emplace_back("ssaa_filter", "1");
  }

  const IniMap existing_ini = ParseIniFlat(f6_settings_ini_path);
  int existing_filter_mode = 1;
  if (const auto it = existing_ini.find("shadow_filter_mode"); it != existing_ini.end()) {
    if (const auto v = ParseInt(it->second)) {
      existing_filter_mode = *v;
    }
  }
  const int shadow_filter_mode =
      settings.nvidia_pcss ? 2 : (existing_filter_mode == 0 ? 0 : 1);

  const int upscaler_target_w = upscaler_active ? eff.target_width : 0;
  const int upscaler_target_h = upscaler_active ? eff.target_height : 0;
  const int rubicon_enabled =
      (settings.upscaler_backend == UpscalerBackend::kRubiconSr) ? 1 : 0;
  const int rubicon_sr_mode =
      (settings.upscaler_backend == UpscalerBackend::kRubiconSr &&
       settings.upscaler_mode == UpscalerMode::kNativeRes)
          ? 1
          : 0;

  std::vector<SectionUpdate> ini_updates = {
      {"gtao",
       {{"gtao_enabled",
         settings.ao_mode == AoMode::kBitmaskGtao ? "1" : "0"}}},
      {"shadows",
       {
           {"shadow_resolution_scale", std::to_string(shadow_res_scale)},
           {"shadow_pcf_sync_grid", std::to_string(shadow_pcf_sync)},
           {"shadow_filter_mode", std::to_string(shadow_filter_mode)},
           {"shadow_pcss_enabled", settings.nvidia_pcss ? "1" : "0"},
       }},
      {"volumetric_fog",
       {{"volfog_enabled", settings.volumetric_fog ? "1" : "0"}}},
      {"motion_blur",
       {{"disable_dof", settings.depth_of_field ? "0" : "1"}}},
      {"ssaa", std::move(ssaa_entries)},
      {"smaa",
       {{"smaa_enabled",
         (!upscaler_active && settings.aa_mode == AaMode::kSmaa) ? "1" : "0"}}},
      {"rubicon_aa",
       {{"rubicon_aa_enabled", std::to_string(rubicon_enabled)}}},
      {"rubicon_sr",
       {{"rubicon_sr_mode", std::to_string(rubicon_sr_mode)}}},
      {"upscaling",
       {
           {"upscaler_backend", std::to_string(static_cast<int>(settings.upscaler_backend))},
           {"upscaler_mode", std::to_string(static_cast<int>(settings.upscaler_mode))},
           {"upscaler_base_res", std::to_string(static_cast<int>(settings.resolution_scale))},
           {"upscaler_target_w", std::to_string(upscaler_target_w)},
           {"upscaler_target_h", std::to_string(upscaler_target_h)},
           {"launcher_aa_mode", std::to_string(static_cast<int>(settings.aa_mode))},
       }},
      {"low_latency",
       {{"low_latency_mode", std::to_string(static_cast<int>(settings.low_latency_mode))}}},
      {"reflex",
       {{"reflex_mode",
         std::to_string(static_cast<int>(settings.low_latency_mode) <= 2
                            ? static_cast<int>(settings.low_latency_mode)
                            : 0)}}},
      {"ggx",
       {{"ggx_enabled",
         settings.shading_model == ShadingModel::kGgx ? "1" : "0"}}},
  };

  ApplyIniUpdates(ini_lines, ini_updates);

  std::ostringstream ini_out;
  for (const auto& line : ini_lines) {
    ini_out << line << '\n';
  }
  return WriteFileUtf8(f6_settings_ini_path, ini_out.str());
}

}  // namespace acfa_launcher
