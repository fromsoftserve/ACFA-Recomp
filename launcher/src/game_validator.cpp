#include "game_validator.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <cwctype>
#include <system_error>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace acfa_launcher {
namespace {

struct UniqueHandle {
  HANDLE handle = INVALID_HANDLE_VALUE;
  ~UniqueHandle() {
    if (handle != INVALID_HANDLE_VALUE && handle != nullptr) {
      CloseHandle(handle);
    }
  }
  explicit operator bool() const {
    return handle != INVALID_HANDLE_VALUE && handle != nullptr;
  }
};

bool EqualsIgnoreCaseAscii(const std::wstring& a, const std::wstring& b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (std::size_t i = 0; i < a.size(); ++i) {
    if (towlower(a[i]) != towlower(b[i])) {
      return false;
    }
  }
  return true;
}

std::filesystem::path FindDefaultXex(const std::filesystem::path& folder) {
  std::error_code ec;
  const auto direct = folder / "default.xex";
  if (std::filesystem::exists(direct, ec)) {
    return direct;
  }
  for (const auto& entry : std::filesystem::directory_iterator(folder, ec)) {
    if (ec) {
      break;
    }
    if (EqualsIgnoreCaseAscii(entry.path().filename().wstring(), L"default.xex")) {
      return entry.path();
    }
  }
  return {};
}

bool ReadBytesAt(HANDLE file, uint64_t offset, void* out_buf, DWORD byte_count) {
  LARGE_INTEGER target{};
  target.QuadPart = static_cast<LONGLONG>(offset);
  if (!SetFilePointerEx(file, target, nullptr, FILE_BEGIN)) {
    return false;
  }
  DWORD bytes_read = 0;
  return ReadFile(file, out_buf, byte_count, &bytes_read, nullptr) &&
         bytes_read == byte_count;
}

}  // namespace

ValidationResult ValidateGameSource(const std::filesystem::path& path) {
  ValidationResult result;

  if (path.empty()) {
    result.status_title = "Select AC:FA ISO, XISO, or Folder";
    result.status_detail =
        "Choose a legal Xbox 360 disc image (.iso / .xiso) or extracted folder "
        "containing default.xex.";
    return result;
  }

  std::error_code ec;
  if (!std::filesystem::exists(path, ec) || ec) {
    result.status_title = "Game Files Not Found";
    result.status_detail = "Selected path does not exist.";
    return result;
  }

  if (std::filesystem::is_directory(path, ec) && !ec) {
    const auto xex_path = FindDefaultXex(path);
    if (xex_path.empty()) {
      result.status_title = "Invalid Game Folder";
      result.status_detail = "Folder does not contain default.xex.";
      return result;
    }

    if (!std::filesystem::is_regular_file(xex_path, ec) || ec) {
      result.status_title = "Invalid default.xex";
      result.status_detail = "default.xex is missing the XEX2 header.";
      return result;
    }

    UniqueHandle file{CreateFileW(
        xex_path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!file) {
      result.status_title = "Invalid default.xex";
      result.status_detail = "Unable to open default.xex for verification.";
      return result;
    }

    std::array<char, 4> magic{};
    if (!ReadBytesAt(file.handle, 0, magic.data(), 4) ||
        std::memcmp(magic.data(), "XEX2", 4) != 0) {
      result.status_title = "Invalid default.xex";
      result.status_detail = "default.xex is missing the XEX2 header.";
      return result;
    }

    result.valid = true;
    result.kind = GameSourceKind::kExtractedFolder;
    result.status_title = "Game Files Ready";
    result.status_detail = "Extracted Folder (default.xex verified)";
    return result;
  }

  if (std::filesystem::is_regular_file(path, ec) && !ec) {
    UniqueHandle file{CreateFileW(
        path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)};
    if (!file) {
      result.status_title = "Invalid Disc Image";
      result.status_detail = "Unable to open disc image for verification.";
      return result;
    }

    LARGE_INTEGER file_size_li{};
    if (!GetFileSizeEx(file.handle, &file_size_li) || file_size_li.QuadPart < 0) {
      result.status_title = "Invalid Disc Image";
      result.status_detail = "Unable to determine disc image size.";
      return result;
    }
    const uint64_t file_size = static_cast<uint64_t>(file_size_li.QuadPart);

    // Exact ReXGlue GDFX constants (src/filesystem/gdfx.cpp):
    // kSectorSize = 2048, kMagicSector = 32 -> kMagicDelta = 0x10000 (65536).
    constexpr uint64_t kMagicDelta = 0x10000ULL;
    constexpr char kMagic[] = "MICROSOFT*XBOX*MEDIA";
    constexpr DWORD kMagicLen = 20;
    constexpr std::array<uint64_t, 5> kCandidateOffsets = {
        0x00000000ULL,
        0x0000FB20ULL,
        0x00020600ULL,
        0x02080000ULL,
        0x0FD90000ULL,
    };

    std::array<char, kMagicLen> buffer{};
    for (const uint64_t offset : kCandidateOffsets) {
      if (file_size < offset + kMagicDelta + kMagicLen) {
        continue;
      }
      if (!ReadBytesAt(file.handle, offset + kMagicDelta, buffer.data(),
                       kMagicLen)) {
        continue;
      }
      if (std::memcmp(buffer.data(), kMagic, kMagicLen) == 0) {
        result.valid = true;
        result.gdfx_offset = offset;
        result.status_title = "Game Files Ready";
        switch (offset) {
          case 0x00000000ULL:
            result.kind = GameSourceKind::kDiscImageXiso;
            result.status_detail =
                "Direct Mount Ready — Trimmed XISO (0x00000000)";
            break;
          case 0x0FD90000ULL:
            result.kind = GameSourceKind::kDiscImageXgd2;
            result.status_detail =
                "Direct Mount Ready — Redump ISO XGD2 (0x0FD90000)";
            break;
          case 0x02080000ULL:
            result.kind = GameSourceKind::kDiscImageXgd3;
            result.status_detail =
                "Direct Mount Ready — Redump ISO XGD3 (0x02080000)";
            break;
          default:
            result.kind = GameSourceKind::kDiscImageGdfxOther;
            result.status_detail = "Direct Mount Ready — Xbox 360 GDFX Image";
            break;
        }
        return result;
      }
    }

    result.status_title = "Invalid Disc Image";
    result.status_detail =
        "GDFX magic (MICROSOFT*XBOX*MEDIA) not found at any Xbox 360 "
        "partition offset.";
    return result;
  }

  result.status_title = "Game Files Not Found";
  result.status_detail = "Selected path is neither a file nor a directory.";
  return result;
}

}  // namespace acfa_launcher
