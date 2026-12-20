#pragma once
#include <atomic>
#include <filesystem>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace acfa_launcher {

struct ExtractResult {
  bool ok = false;
  unsigned long exit_code = 1;
  std::string message;
};

class IsoExtractor {
 public:
  IsoExtractor() = default;
  ~IsoExtractor();

  IsoExtractor(const IsoExtractor&) = delete;
  IsoExtractor& operator=(const IsoExtractor&) = delete;

  bool IsRunning() const { return running_.load(); }

  bool Start(const std::filesystem::path& rexglue_exe,
             const std::filesystem::path& source_image,
             const std::filesystem::path& dest_dir,
             std::function<void(const std::string&)> on_progress,
             std::function<void(const ExtractResult&)> on_complete);

  void Cancel();

 private:
  std::atomic<bool> running_{false};
  std::atomic<bool> cancel_requested_{false};
  std::thread worker_;
  std::mutex process_mutex_;
  void* process_handle_ = nullptr;
};

}  // namespace acfa_launcher
