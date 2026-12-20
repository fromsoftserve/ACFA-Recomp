#pragma once
#include <cstdint>
#include <filesystem>
#include <string>

namespace acfa_launcher {

enum class GameSourceKind {
  kNone,
  kExtractedFolder,
  kDiscImageXiso,
  kDiscImageXgd2,
  kDiscImageXgd3,
  kDiscImageGdfxOther,
};

struct ValidationResult {
  bool valid = false;
  GameSourceKind kind = GameSourceKind::kNone;
  uint64_t gdfx_offset = 0;
  std::string status_title;
  std::string status_detail;

  bool IsDiscImage() const {
    return kind == GameSourceKind::kDiscImageXiso ||
           kind == GameSourceKind::kDiscImageXgd2 ||
           kind == GameSourceKind::kDiscImageXgd3 ||
           kind == GameSourceKind::kDiscImageGdfxOther;
  }
};

ValidationResult ValidateGameSource(const std::filesystem::path& path);

}  // namespace acfa_launcher
