#include "extractor.h"

#include <array>
#include <cctype>
#include <string>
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

std::string TrimLine(const std::string& s) {
  std::size_t start = 0;
  while (start < s.size() &&
         std::isspace(static_cast<unsigned char>(s[start]))) {
    ++start;
  }
  std::size_t end = s.size();
  while (end > start &&
         std::isspace(static_cast<unsigned char>(s[end - 1]))) {
    --end;
  }
  return s.substr(start, end - start);
}

std::wstring QuoteArg(const std::wstring& arg) {
  return L"\"" + arg + L"\"";
}

}  // namespace

IsoExtractor::~IsoExtractor() {
  Cancel();
  if (worker_.joinable()) {
    worker_.join();
  }
}

bool IsoExtractor::Start(
    const std::filesystem::path& rexglue_exe,
    const std::filesystem::path& source_image,
    const std::filesystem::path& dest_dir,
    std::function<void(const std::string&)> on_progress,
    std::function<void(const ExtractResult&)> on_complete) {
  bool expected = false;
  if (!running_.compare_exchange_strong(expected, true)) {
    return false;
  }

  if (worker_.joinable()) {
    worker_.join();
  }

  cancel_requested_.store(false);

  worker_ = std::thread([this, rexglue_exe, source_image, dest_dir,
                         on_progress = std::move(on_progress),
                         on_complete = std::move(on_complete)]() {
    ExtractResult result;

    std::error_code ec;
    std::filesystem::create_directories(dest_dir, ec);
    if (ec) {
      result.message = "Failed to create destination folder: " + ec.message();
      running_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;
    sa.lpSecurityDescriptor = nullptr;

    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (!CreatePipe(&read_pipe, &write_pipe, &sa, 0)) {
      result.message = "Failed to create output pipe for extractor.";
      running_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    SetHandleInformation(read_pipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nullptr;
    si.hStdOutput = write_pipe;
    si.hStdError = write_pipe;

    PROCESS_INFORMATION pi{};
    std::wstring cmdline = QuoteArg(rexglue_exe.wstring()) + L" vfs dump " +
                           QuoteArg(source_image.wstring()) + L" " +
                           QuoteArg(dest_dir.wstring());

    const BOOL started = CreateProcessW(
        nullptr, cmdline.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW,
        nullptr, nullptr, &si, &pi);

    // Close write end in parent immediately so ReadFile observes EOF on exit.
    CloseHandle(write_pipe);
    write_pipe = nullptr;

    if (!started) {
      CloseHandle(read_pipe);
      result.message =
          "Failed to launch rexglue.exe (error " +
          std::to_string(GetLastError()) + ").";
      running_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    {
      std::lock_guard<std::mutex> lock(process_mutex_);
      process_handle_ = pi.hProcess;
    }

    std::array<char, 4096> chunk{};
    std::string pending;
    DWORD bytes_read = 0;
    while (ReadFile(read_pipe, chunk.data(), static_cast<DWORD>(chunk.size()),
                    &bytes_read, nullptr) &&
           bytes_read > 0) {
      pending.append(chunk.data(), bytes_read);
      std::size_t pos = 0;
      while (pos < pending.size()) {
        const std::size_t br = pending.find_first_of("\r\n", pos);
        if (br == std::string::npos) {
          break;
        }
        const std::string line = TrimLine(pending.substr(pos, br - pos));
        if (!line.empty() && on_progress) {
          on_progress(line);
        }
        pos = br + 1;
      }
      if (pos > 0) {
        pending.erase(0, pos);
      }
    }
    const std::string tail = TrimLine(pending);
    if (!tail.empty() && on_progress) {
      on_progress(tail);
    }

    CloseHandle(read_pipe);

    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD exit_code = 1;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    result.exit_code = exit_code;

    {
      std::lock_guard<std::mutex> lock(process_mutex_);
      process_handle_ = nullptr;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    if (cancel_requested_.load()) {
      result.ok = false;
      result.message = "Extraction cancelled.";
    } else if (exit_code == 0) {
      std::error_code xex_ec;
      if (std::filesystem::is_regular_file(dest_dir / "default.xex", xex_ec)) {
        result.ok = true;
        result.message = "Extraction completed successfully.";
      } else {
        result.ok = false;
        result.message =
            "rexglue exited with code 0, but default.xex was not found in "
            "destination folder.";
      }
    } else {
      result.ok = false;
      result.message =
          "Extraction failed with exit code " + std::to_string(exit_code) + ".";
    }

    running_.store(false);
    if (on_complete) {
      on_complete(result);
    }
  });

  return true;
}

void IsoExtractor::Cancel() {
  cancel_requested_.store(true);
  std::lock_guard<std::mutex> lock(process_mutex_);
  if (process_handle_ != nullptr) {
    TerminateProcess(static_cast<HANDLE>(process_handle_), 1);
  }
}

}  // namespace acfa_launcher
