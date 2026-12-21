#include "updater.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <map>
#include <sstream>
#include <system_error>
#include <variant>
#include <vector>

#ifndef ACFA_LAUNCHER_VERSION_STR
#define ACFA_LAUNCHER_VERSION_STR "0.1.2"
#endif

#ifndef ACFA_GITHUB_REPO_STR
#define ACFA_GITHUB_REPO_STR "fromsoftserve/ACFA-Recomp"
#endif

namespace acfa_launcher {
namespace {

constexpr std::size_t kMaxApiResponseBytes = 2ULL * 1024ULL * 1024ULL;
constexpr DWORD kHttpTimeoutResolveMs = 15000;
constexpr DWORD kHttpTimeoutConnectMs = 15000;
constexpr DWORD kHttpTimeoutSendMs = 30000;
constexpr DWORD kHttpTimeoutReceiveMs = 30000;
constexpr wchar_t kStagingPrefix[] = L"ACFA-Recomp-Update-";

// ---------------------------------------------------------------------------
// String helpers
// ---------------------------------------------------------------------------

std::string ToLowerAscii(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) {
    return static_cast<char>(std::tolower(c));
  });
  return s;
}

std::wstring ToLowerWide(std::wstring s) {
  std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
    if (c >= L'A' && c <= L'Z') {
      return static_cast<wchar_t>(c - L'A' + L'a');
    }
    return c;
  });
  return s;
}

bool EndsWithInsensitive(const std::string& s, const std::string& suffix) {
  if (s.size() < suffix.size()) {
    return false;
  }
  return ToLowerAscii(s.substr(s.size() - suffix.size())) == ToLowerAscii(suffix);
}

bool StartsWithInsensitive(const std::string& s, const std::string& prefix) {
  if (s.size() < prefix.size()) {
    return false;
  }
  return ToLowerAscii(s.substr(0, prefix.size())) == ToLowerAscii(prefix);
}

std::string TrimAscii(const std::string& s) {
  std::size_t start = 0;
  while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) {
    ++start;
  }
  std::size_t end = s.size();
  while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) {
    --end;
  }
  return s.substr(start, end - start);
}

std::wstring Utf8ToWide(const std::string& utf8) {
  if (utf8.empty()) {
    return {};
  }
  const int needed = MultiByteToWideChar(
      CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
  if (needed <= 0) {
    return {};
  }
  std::wstring out(static_cast<std::size_t>(needed), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()),
                      out.data(), needed);
  return out;
}

std::string WideToUtf8(const std::wstring& wide) {
  if (wide.empty()) {
    return {};
  }
  const int needed = WideCharToMultiByte(
      CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
  if (needed <= 0) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()),
                      out.data(), needed, nullptr, nullptr);
  return out;
}

void AppendUtf8Codepoint(std::string& out, std::uint32_t cp) {
  if (cp <= 0x7FU) {
    out.push_back(static_cast<char>(cp));
  } else if (cp <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (cp >> 6)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  } else if (cp <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (cp >> 12)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  } else if (cp <= 0x10FFFFU) {
    out.push_back(static_cast<char>(0xF0U | (cp >> 18)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 12) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((cp >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (cp & 0x3FU)));
  }
}

bool IsAllDigits(const std::string& s) {
  if (s.empty()) {
    return false;
  }
  return std::all_of(s.begin(), s.end(), [](unsigned char c) {
    return std::isdigit(c) != 0;
  });
}

std::vector<std::string> SplitChar(const std::string& s, char delim) {
  std::vector<std::string> parts;
  std::size_t start = 0;
  for (;;) {
    const std::size_t pos = s.find(delim, start);
    if (pos == std::string::npos) {
      parts.push_back(s.substr(start));
      break;
    }
    parts.push_back(s.substr(start, pos - start));
    start = pos + 1;
  }
  return parts;
}

std::wstring QuoteArg(const std::wstring& arg) {
  std::wstring out = L"\"";
  std::size_t backslashes = 0;
  for (wchar_t c : arg) {
    if (c == L'\\') {
      ++backslashes;
    } else if (c == L'"') {
      out.append(backslashes * 2 + 1, L'\\');
      out.push_back(L'"');
      backslashes = 0;
    } else {
      out.append(backslashes, L'\\');
      backslashes = 0;
      out.push_back(c);
    }
  }
  out.append(backslashes * 2, L'\\');
  out.push_back(L'"');
  return out;
}

std::filesystem::path GetCurrentExecutablePath() {
  std::vector<wchar_t> buf(MAX_PATH);
  for (;;) {
    const DWORD copied =
        GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
    if (copied == 0) {
      return {};
    }
    if (copied < buf.size()) {
      return std::filesystem::path(std::wstring(buf.data(), copied));
    }
    if (buf.size() >= 32768) {
      return {};
    }
    buf.resize(buf.size() * 2);
  }
}

std::string FormatBytesMb(std::uint64_t bytes) {
  const double mb = static_cast<double>(bytes) / (1024.0 * 1024.0);
  std::ostringstream oss;
  oss << std::fixed << std::setprecision(1) << mb << " MB";
  return oss.str();
}

std::string FormatWinHttpError(DWORD err) {
  wchar_t* buf = nullptr;
  HMODULE winhttp_mod = GetModuleHandleW(L"winhttp.dll");
  DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                FORMAT_MESSAGE_IGNORE_INSERTS;
  if (winhttp_mod != nullptr) {
    flags |= FORMAT_MESSAGE_FROM_HMODULE;
  }
  const DWORD len = FormatMessageW(
      flags, winhttp_mod, err, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
  std::string msg = "Network error (" + std::to_string(err) + ")";
  if (len > 0 && buf != nullptr) {
    std::wstring text(buf, len);
    LocalFree(buf);
    while (!text.empty() &&
           (text.back() == L'\r' || text.back() == L'\n' || text.back() == L' ')) {
      text.pop_back();
    }
    if (!text.empty()) {
      msg += ": " + WideToUtf8(text);
    }
  }
  return msg;
}

// ---------------------------------------------------------------------------
// Minimal recursive-descent JSON parser (zero dependencies)
// ---------------------------------------------------------------------------

struct JsonValue;
using JsonObject = std::map<std::string, JsonValue>;
using JsonArray = std::vector<JsonValue>;

struct JsonValue {
  using Storage = std::variant<std::nullptr_t, bool, double, std::string, JsonArray, JsonObject>;
  Storage data = nullptr;

  bool IsObject() const { return std::holds_alternative<JsonObject>(data); }
  bool IsArray() const { return std::holds_alternative<JsonArray>(data); }
  bool IsString() const { return std::holds_alternative<std::string>(data); }
  bool IsBool() const { return std::holds_alternative<bool>(data); }
  bool IsNumber() const { return std::holds_alternative<double>(data); }

  const JsonObject* AsObject() const { return std::get_if<JsonObject>(&data); }
  const JsonArray* AsArray() const { return std::get_if<JsonArray>(&data); }
  const std::string* AsString() const { return std::get_if<std::string>(&data); }
  const bool* AsBool() const { return std::get_if<bool>(&data); }
  const double* AsNumber() const { return std::get_if<double>(&data); }
};

class JsonParser {
 public:
  explicit JsonParser(const std::string& input) : input_(input) {}

  bool Parse(JsonValue* out, std::string* error_out) {
    SkipWhitespace();
    if (!ParseValue(out, 0, error_out)) {
      return false;
    }
    SkipWhitespace();
    if (pos_ != input_.size()) {
      if (error_out) {
        *error_out = "Unexpected trailing data in JSON response.";
      }
      return false;
    }
    return true;
  }

 private:
  static constexpr int kMaxDepth = 64;

  void SkipWhitespace() {
    while (pos_ < input_.size()) {
      const unsigned char c = static_cast<unsigned char>(input_[pos_]);
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++pos_;
      } else {
        break;
      }
    }
  }

  bool MatchLiteral(const char* lit) {
    const std::size_t len = std::strlen(lit);
    if (pos_ + len <= input_.size() && input_.compare(pos_, len, lit) == 0) {
      pos_ += len;
      return true;
    }
    return false;
  }

  bool ParseHex4(std::uint32_t* out) {
    if (pos_ + 4 > input_.size()) {
      return false;
    }
    std::uint32_t val = 0;
    for (int i = 0; i < 4; ++i) {
      const char c = input_[pos_++];
      val <<= 4;
      if (c >= '0' && c <= '9') {
        val |= static_cast<std::uint32_t>(c - '0');
      } else if (c >= 'a' && c <= 'f') {
        val |= static_cast<std::uint32_t>(10 + (c - 'a'));
      } else if (c >= 'A' && c <= 'F') {
        val |= static_cast<std::uint32_t>(10 + (c - 'A'));
      } else {
        return false;
      }
    }
    *out = val;
    return true;
  }

  bool ParseString(std::string* out, std::string* error_out) {
    if (pos_ >= input_.size() || input_[pos_] != '"') {
      if (error_out) {
        *error_out = "Expected JSON string.";
      }
      return false;
    }
    ++pos_;
    std::string result;
    while (pos_ < input_.size()) {
      const char c = input_[pos_++];
      if (c == '"') {
        *out = std::move(result);
        return true;
      }
      if (c == '\\') {
        if (pos_ >= input_.size()) {
          if (error_out) {
            *error_out = "Unterminated escape sequence in JSON string.";
          }
          return false;
        }
        const char esc = input_[pos_++];
        switch (esc) {
          case '"':
          case '\\':
          case '/':
            result.push_back(esc);
            break;
          case 'b':
            result.push_back('\b');
            break;
          case 'f':
            result.push_back('\f');
            break;
          case 'n':
            result.push_back('\n');
            break;
          case 'r':
            result.push_back('\r');
            break;
          case 't':
            result.push_back('\t');
            break;
          case 'u': {
            std::uint32_t cp = 0;
            if (!ParseHex4(&cp)) {
              if (error_out) {
                *error_out = "Invalid unicode escape in JSON string.";
              }
              return false;
            }
            if (cp >= 0xD800U && cp <= 0xDBFFU) {
              if (pos_ + 2 <= input_.size() && input_[pos_] == '\\' && input_[pos_ + 1] == 'u') {
                pos_ += 2;
                std::uint32_t low = 0;
                if (ParseHex4(&low) && low >= 0xDC00U && low <= 0xDFFFU) {
                  cp = 0x10000U + (((cp - 0xD800U) << 10) | (low - 0xDC00U));
                }
              }
            }
            AppendUtf8Codepoint(result, cp);
            break;
          }
          default:
            if (error_out) {
              *error_out = "Invalid escape character in JSON string.";
            }
            return false;
        }
      } else {
        result.push_back(c);
      }
    }
    if (error_out) {
      *error_out = "Unterminated JSON string.";
    }
    return false;
  }

  bool ParseNumber(double* out, std::string* error_out) {
    const std::size_t start = pos_;
    if (pos_ < input_.size() && input_[pos_] == '-') {
      ++pos_;
    }
    if (pos_ >= input_.size()) {
      if (error_out) {
        *error_out = "Invalid JSON number.";
      }
      return false;
    }
    if (input_[pos_] == '0') {
      ++pos_;
    } else if (std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    } else {
      if (error_out) {
        *error_out = "Invalid JSON number.";
      }
      return false;
    }
    if (pos_ < input_.size() && input_[pos_] == '.') {
      ++pos_;
      if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        if (error_out) {
          *error_out = "Invalid fractional JSON number.";
        }
        return false;
      }
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    }
    if (pos_ < input_.size() && (input_[pos_] == 'e' || input_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < input_.size() && (input_[pos_] == '+' || input_[pos_] == '-')) {
        ++pos_;
      }
      if (pos_ >= input_.size() || !std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        if (error_out) {
          *error_out = "Invalid exponent in JSON number.";
        }
        return false;
      }
      while (pos_ < input_.size() && std::isdigit(static_cast<unsigned char>(input_[pos_]))) {
        ++pos_;
      }
    }
    const std::string num_str = input_.substr(start, pos_ - start);
    char* end_ptr = nullptr;
    const double val = std::strtod(num_str.c_str(), &end_ptr);
    if (end_ptr == num_str.c_str()) {
      if (error_out) {
        *error_out = "Failed to parse JSON number.";
      }
      return false;
    }
    *out = val;
    return true;
  }

  bool ParseArray(JsonArray* out, int depth, std::string* error_out) {
    ++pos_;  // '['
    SkipWhitespace();
    JsonArray arr;
    if (pos_ < input_.size() && input_[pos_] == ']') {
      ++pos_;
      *out = std::move(arr);
      return true;
    }
    for (;;) {
      SkipWhitespace();
      JsonValue elem;
      if (!ParseValue(&elem, depth + 1, error_out)) {
        return false;
      }
      arr.push_back(std::move(elem));
      SkipWhitespace();
      if (pos_ >= input_.size()) {
        if (error_out) {
          *error_out = "Unterminated JSON array.";
        }
        return false;
      }
      if (input_[pos_] == ']') {
        ++pos_;
        *out = std::move(arr);
        return true;
      }
      if (input_[pos_] != ',') {
        if (error_out) {
          *error_out = "Expected ',' or ']' in JSON array.";
        }
        return false;
      }
      ++pos_;
    }
  }

  bool ParseObject(JsonObject* out, int depth, std::string* error_out) {
    ++pos_;  // '{'
    SkipWhitespace();
    JsonObject obj;
    if (pos_ < input_.size() && input_[pos_] == '}') {
      ++pos_;
      *out = std::move(obj);
      return true;
    }
    for (;;) {
      SkipWhitespace();
      std::string key;
      if (!ParseString(&key, error_out)) {
        return false;
      }
      SkipWhitespace();
      if (pos_ >= input_.size() || input_[pos_] != ':') {
        if (error_out) {
          *error_out = "Expected ':' after JSON object key.";
        }
        return false;
      }
      ++pos_;
      SkipWhitespace();
      JsonValue val;
      if (!ParseValue(&val, depth + 1, error_out)) {
        return false;
      }
      obj[std::move(key)] = std::move(val);
      SkipWhitespace();
      if (pos_ >= input_.size()) {
        if (error_out) {
          *error_out = "Unterminated JSON object.";
        }
        return false;
      }
      if (input_[pos_] == '}') {
        ++pos_;
        *out = std::move(obj);
        return true;
      }
      if (input_[pos_] != ',') {
        if (error_out) {
          *error_out = "Expected ',' or '}' in JSON object.";
        }
        return false;
      }
      ++pos_;
    }
  }

  bool ParseValue(JsonValue* out, int depth, std::string* error_out) {
    if (depth > kMaxDepth) {
      if (error_out) {
        *error_out = "JSON nesting depth exceeded.";
      }
      return false;
    }
    SkipWhitespace();
    if (pos_ >= input_.size()) {
      if (error_out) {
        *error_out = "Unexpected end of JSON input.";
      }
      return false;
    }
    const char c = input_[pos_];
    if (c == '{') {
      JsonObject obj;
      if (!ParseObject(&obj, depth, error_out)) {
        return false;
      }
      out->data = std::move(obj);
      return true;
    }
    if (c == '[') {
      JsonArray arr;
      if (!ParseArray(&arr, depth, error_out)) {
        return false;
      }
      out->data = std::move(arr);
      return true;
    }
    if (c == '"') {
      std::string str;
      if (!ParseString(&str, error_out)) {
        return false;
      }
      out->data = std::move(str);
      return true;
    }
    if (c == 't' && MatchLiteral("true")) {
      out->data = true;
      return true;
    }
    if (c == 'f' && MatchLiteral("false")) {
      out->data = false;
      return true;
    }
    if (c == 'n' && MatchLiteral("null")) {
      out->data = nullptr;
      return true;
    }
    if (c == '-' || std::isdigit(static_cast<unsigned char>(c))) {
      double num = 0.0;
      if (!ParseNumber(&num, error_out)) {
        return false;
      }
      out->data = num;
      return true;
    }
    if (error_out) {
      *error_out = "Invalid JSON token.";
    }
    return false;
  }

  const std::string& input_;
  std::size_t pos_ = 0;
};

const JsonValue* FindMember(const JsonObject& obj, const char* key) {
  const auto it = obj.find(key);
  return it != obj.end() ? &it->second : nullptr;
}

std::string GetStringMember(const JsonObject& obj, const char* key) {
  if (const JsonValue* v = FindMember(obj, key)) {
    if (const std::string* s = v->AsString()) {
      return *s;
    }
  }
  return {};
}

bool GetBoolMember(const JsonObject& obj, const char* key) {
  if (const JsonValue* v = FindMember(obj, key)) {
    if (const bool* b = v->AsBool()) {
      return *b;
    }
  }
  return false;
}

std::uint64_t GetUint64Member(const JsonObject& obj, const char* key) {
  if (const JsonValue* v = FindMember(obj, key)) {
    if (const double* d = v->AsNumber()) {
      if (*d >= 0.0 && std::isfinite(*d)) {
        return static_cast<std::uint64_t>(*d);
      }
    }
  }
  return 0;
}

// ---------------------------------------------------------------------------
// WinHTTP helpers
// ---------------------------------------------------------------------------

class WinHttpHandle {
 public:
  WinHttpHandle() = default;
  explicit WinHttpHandle(HINTERNET h) : handle_(h) {}
  ~WinHttpHandle() { Reset(); }

  WinHttpHandle(const WinHttpHandle&) = delete;
  WinHttpHandle& operator=(const WinHttpHandle&) = delete;

  WinHttpHandle(WinHttpHandle&& other) noexcept : handle_(other.handle_) {
    other.handle_ = nullptr;
  }
  WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
    if (this != &other) {
      Reset();
      handle_ = other.handle_;
      other.handle_ = nullptr;
    }
    return *this;
  }

  void Reset(HINTERNET h = nullptr) {
    if (handle_) {
      WinHttpCloseHandle(handle_);
    }
    handle_ = h;
  }

  HINTERNET get() const { return handle_; }
  explicit operator bool() const { return handle_ != nullptr; }

 private:
  HINTERNET handle_ = nullptr;
};

struct ParsedHttpsUrl {
  std::wstring host;
  std::wstring path_and_query;
  INTERNET_PORT port = INTERNET_DEFAULT_HTTPS_PORT;
};

bool CrackHttpsUrl(const std::string& url_utf8,
                   ParsedHttpsUrl* out,
                   std::string* error_out) {
  const std::wstring url_w = Utf8ToWide(url_utf8);
  if (url_w.empty()) {
    if (error_out) {
      *error_out = "Empty URL.";
    }
    return false;
  }

  std::wstring host_buf(512, L'\0');
  std::wstring path_buf(4096, L'\0');
  std::wstring extra_buf(4096, L'\0');

  URL_COMPONENTS uc{};
  uc.dwStructSize = sizeof(uc);
  uc.lpszHostName = host_buf.data();
  uc.dwHostNameLength = static_cast<DWORD>(host_buf.size());
  uc.lpszUrlPath = path_buf.data();
  uc.dwUrlPathLength = static_cast<DWORD>(path_buf.size());
  uc.lpszExtraInfo = extra_buf.data();
  uc.dwExtraInfoLength = static_cast<DWORD>(extra_buf.size());

  if (!WinHttpCrackUrl(url_w.c_str(), static_cast<DWORD>(url_w.size()), 0, &uc)) {
    if (error_out) {
      *error_out = "Invalid URL: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  if (uc.nScheme != INTERNET_SCHEME_HTTPS) {
    if (error_out) {
      *error_out = "Refusing non-HTTPS update URL.";
    }
    return false;
  }
  host_buf.resize(uc.dwHostNameLength);
  path_buf.resize(uc.dwUrlPathLength);
  extra_buf.resize(uc.dwExtraInfoLength);

  out->host = std::move(host_buf);
  out->path_and_query = path_buf + extra_buf;
  if (out->path_and_query.empty()) {
    out->path_and_query = L"/";
  }
  out->port = uc.nPort != 0 ? uc.nPort : INTERNET_DEFAULT_HTTPS_PORT;
  return true;
}

WinHttpHandle OpenHttpSession(std::string* error_out) {
  const std::wstring ua =
      L"ACFA-Recomp-Launcher/" + Utf8ToWide(GetCurrentLauncherVersionString());
  HINTERNET raw = WinHttpOpen(
      ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
      WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  if (!raw) {
    raw = WinHttpOpen(
        ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
        WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
  }
  if (!raw) {
    if (error_out) {
      *error_out = "Failed to initialize WinHTTP: " + FormatWinHttpError(GetLastError());
    }
    return {};
  }
  WinHttpSetTimeouts(raw, kHttpTimeoutResolveMs, kHttpTimeoutConnectMs,
                     kHttpTimeoutSendMs, kHttpTimeoutReceiveMs);
  DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP;
  WinHttpSetOption(raw, WINHTTP_OPTION_REDIRECT_POLICY,
                   &redirect_policy, sizeof(redirect_policy));
  return WinHttpHandle(raw);
}

int QueryHttpStatusCode(HINTERNET request) {
  DWORD status = 0;
  DWORD size = sizeof(status);
  if (!WinHttpQueryHeaders(request,
                           WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                           WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
                           WINHTTP_NO_HEADER_INDEX)) {
    return 0;
  }
  return static_cast<int>(status);
}

std::uint64_t QueryContentLength(HINTERNET request) {
  wchar_t buf[64]{};
  DWORD size = sizeof(buf);
  if (!WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH,
                           WINHTTP_HEADER_NAME_BY_INDEX, buf, &size,
                           WINHTTP_NO_HEADER_INDEX)) {
    return 0;
  }
  return std::wcstoull(buf, nullptr, 10);
}

bool HttpGetToString(const std::string& url,
                     const wchar_t* extra_headers,
                     std::string* out_body,
                     int* out_status,
                     std::string* error_out) {
  if (out_status) {
    *out_status = 0;
  }
  ParsedHttpsUrl parsed;
  if (!CrackHttpsUrl(url, &parsed, error_out)) {
    return false;
  }
  WinHttpHandle session = OpenHttpSession(error_out);
  if (!session) {
    return false;
  }
  WinHttpHandle connect(WinHttpConnect(session.get(), parsed.host.c_str(), parsed.port, 0));
  if (!connect) {
    if (error_out) {
      *error_out = "Failed to connect to update server: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  WinHttpHandle request(WinHttpOpenRequest(
      connect.get(), L"GET", parsed.path_and_query.c_str(), nullptr,
      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
  if (!request) {
    if (error_out) {
      *error_out = "Failed to create HTTP request: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  if (!WinHttpSendRequest(request.get(), extra_headers,
                          extra_headers ? static_cast<DWORD>(-1) : 0,
                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
    if (error_out) {
      *error_out = "Failed to reach GitHub: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  if (!WinHttpReceiveResponse(request.get(), nullptr)) {
    if (error_out) {
      *error_out = "No response from GitHub: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }

  const int status = QueryHttpStatusCode(request.get());
  if (out_status) {
    *out_status = status;
  }
  if (status == 403 || status == 429) {
    if (error_out) {
      *error_out = "GitHub API rate limit exceeded (HTTP " + std::to_string(status) +
                   "). Please try again later.";
    }
    return false;
  }
  if (status == 404) {
    if (error_out) {
      *error_out = "No published releases were found on GitHub (HTTP 404).";
    }
    return false;
  }
  if (status < 200 || status >= 300) {
    if (error_out) {
      *error_out = "GitHub returned HTTP " + std::to_string(status) + ".";
    }
    return false;
  }

  std::string body;
  std::array<char, 16384> chunk{};
  for (;;) {
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request.get(), &available)) {
      if (error_out) {
        *error_out = "Failed reading response: " + FormatWinHttpError(GetLastError());
      }
      return false;
    }
    if (available == 0) {
      break;
    }
    const DWORD to_read =
        static_cast<DWORD>(std::min<std::size_t>(available, chunk.size()));
    DWORD read = 0;
    if (!WinHttpReadData(request.get(), chunk.data(), to_read, &read)) {
      if (error_out) {
        *error_out = "Failed reading response data: " + FormatWinHttpError(GetLastError());
      }
      return false;
    }
    if (read == 0) {
      break;
    }
    if (body.size() + read > kMaxApiResponseBytes) {
      if (error_out) {
        *error_out = "GitHub API response exceeded size limit.";
      }
      return false;
    }
    body.append(chunk.data(), read);
  }
  *out_body = std::move(body);
  return true;
}

bool HttpDownloadToFile(const std::string& url,
                        std::uint64_t expected_size_hint,
                        const std::filesystem::path& dest_file,
                        const std::atomic<bool>& cancel_requested,
                        const std::function<void(const DownloadProgress&)>& on_progress,
                        bool* out_cancelled,
                        std::string* error_out) {
  if (out_cancelled) {
    *out_cancelled = false;
  }
  ParsedHttpsUrl parsed;
  if (!CrackHttpsUrl(url, &parsed, error_out)) {
    return false;
  }
  WinHttpHandle session = OpenHttpSession(error_out);
  if (!session) {
    return false;
  }
  WinHttpHandle connect(WinHttpConnect(session.get(), parsed.host.c_str(), parsed.port, 0));
  if (!connect) {
    if (error_out) {
      *error_out = "Failed to connect to download server: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  WinHttpHandle request(WinHttpOpenRequest(
      connect.get(), L"GET", parsed.path_and_query.c_str(), nullptr,
      WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE));
  if (!request) {
    if (error_out) {
      *error_out = "Failed to create download request: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  if (!WinHttpSendRequest(request.get(),
                          L"Accept: application/octet-stream\r\n",
                          static_cast<DWORD>(-1),
                          WINHTTP_NO_REQUEST_DATA, 0, 0, 0)) {
    if (error_out) {
      *error_out = "Failed to start download: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }
  if (!WinHttpReceiveResponse(request.get(), nullptr)) {
    if (error_out) {
      *error_out = "No response from download server: " + FormatWinHttpError(GetLastError());
    }
    return false;
  }

  const int status = QueryHttpStatusCode(request.get());
  if (status < 200 || status >= 300) {
    if (error_out) {
      *error_out = "Download failed with HTTP " + std::to_string(status) + ".";
    }
    return false;
  }

  const std::uint64_t content_length = QueryContentLength(request.get());
  const std::uint64_t total_bytes =
      content_length > 0 ? content_length : expected_size_hint;

  std::error_code ec;
  std::filesystem::create_directories(dest_file.parent_path(), ec);
  std::ofstream out(dest_file, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    if (error_out) {
      *error_out = "Failed to create temporary update file.";
    }
    return false;
  }

  std::array<char, 65536> buffer{};
  std::uint64_t downloaded = 0;
  std::uint64_t last_reported_bytes = 0;
  auto last_report_time = std::chrono::steady_clock::now();

  auto emit_progress = [&](bool force) {
    if (!on_progress) {
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    const auto elapsed_ms =
        std::chrono::duration_cast<std::chrono::milliseconds>(now - last_report_time).count();
    if (!force && elapsed_ms < 100 && (downloaded - last_reported_bytes) < (256ULL * 1024ULL)) {
      return;
    }
    last_report_time = now;
    last_reported_bytes = downloaded;
    DownloadProgress p;
    p.bytes_downloaded = downloaded;
    p.total_bytes = total_bytes;
    p.unpacking = false;
    if (total_bytes > 0) {
      const int pct = static_cast<int>(
          std::min<std::uint64_t>(100, (downloaded * 100ULL) / total_bytes));
      p.status_text = FormatBytesMb(downloaded) + " / " + FormatBytesMb(total_bytes) +
                      " (" + std::to_string(pct) + "%)";
    } else {
      p.status_text = FormatBytesMb(downloaded);
    }
    on_progress(p);
  };

  emit_progress(true);

  for (;;) {
    if (cancel_requested.load()) {
      out.close();
      std::filesystem::remove(dest_file, ec);
      if (out_cancelled) {
        *out_cancelled = true;
      }
      if (error_out) {
        *error_out = "Update download cancelled.";
      }
      return false;
    }
    DWORD available = 0;
    if (!WinHttpQueryDataAvailable(request.get(), &available)) {
      if (error_out) {
        *error_out = "Download interrupted: " + FormatWinHttpError(GetLastError());
      }
      return false;
    }
    if (available == 0) {
      break;
    }
    const DWORD to_read =
        static_cast<DWORD>(std::min<std::size_t>(available, buffer.size()));
    DWORD read = 0;
    if (!WinHttpReadData(request.get(), buffer.data(), to_read, &read)) {
      if (error_out) {
        *error_out = "Download read error: " + FormatWinHttpError(GetLastError());
      }
      return false;
    }
    if (read == 0) {
      break;
    }
    out.write(buffer.data(), static_cast<std::streamsize>(read));
    if (!out.good()) {
      if (error_out) {
        *error_out = "Disk write error while downloading update.";
      }
      return false;
    }
    downloaded += read;
    emit_progress(false);
  }

  out.flush();
  out.close();
  emit_progress(true);

  if (downloaded == 0) {
    if (error_out) {
      *error_out = "Downloaded update file was empty.";
    }
    return false;
  }
  if (content_length > 0 && downloaded != content_length) {
    if (error_out) {
      *error_out = "Incomplete download (" + std::to_string(downloaded) + " / " +
                   std::to_string(content_length) + " bytes).";
    }
    return false;
  }
  return true;
}

// ---------------------------------------------------------------------------
// Subprocess helper for ZIP extraction
// ---------------------------------------------------------------------------

std::vector<wchar_t> BuildChildEnvWithOverrides(
    const std::vector<std::pair<std::wstring, std::wstring>>& overrides) {
  std::map<std::wstring, std::pair<std::wstring, std::wstring>> env_map;
  LPWCH raw_env = GetEnvironmentStringsW();
  if (raw_env != nullptr) {
    const wchar_t* p = raw_env;
    while (*p != L'\0') {
      const std::wstring entry(p);
      const std::size_t len = entry.size();
      const std::size_t eq = entry.find(L'=', entry.front() == L'=' ? 1 : 0);
      if (eq != std::wstring::npos && eq > 0) {
        const std::wstring name = entry.substr(0, eq);
        const std::wstring value = entry.substr(eq + 1);
        env_map[ToLowerWide(name)] = {name, value};
      }
      p += len + 1;
    }
    FreeEnvironmentStringsW(raw_env);
  }
  for (const auto& [k, v] : overrides) {
    env_map[ToLowerWide(k)] = {k, v};
  }
  std::vector<wchar_t> block;
  for (const auto& [_, kv] : env_map) {
    const std::wstring line = kv.first + L"=" + kv.second;
    block.insert(block.end(), line.begin(), line.end());
    block.push_back(L'\0');
  }
  block.push_back(L'\0');
  return block;
}

bool RunHiddenProcess(const std::wstring& exe_path,
                      const std::wstring& args,
                      void* env_block,
                      DWORD* out_exit_code,
                      std::string* error_out) {
  std::wstring cmdline = QuoteArg(exe_path) + L" " + args;
  std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
  cmd_buf.push_back(L'\0');

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};

  DWORD flags = CREATE_NO_WINDOW;
  if (env_block != nullptr) {
    flags |= CREATE_UNICODE_ENVIRONMENT;
  }

  const BOOL ok = CreateProcessW(
      exe_path.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
      flags, env_block, nullptr, &si, &pi);
  if (!ok) {
    if (error_out) {
      *error_out = "Failed to start helper process (error " +
                   std::to_string(GetLastError()) + ").";
    }
    return false;
  }
  WaitForSingleObject(pi.hProcess, INFINITE);
  DWORD code = 1;
  GetExitCodeProcess(pi.hProcess, &code);
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  if (out_exit_code) {
    *out_exit_code = code;
  }
  return true;
}

std::wstring GetSystem32File(const wchar_t* relative_path) {
  wchar_t sys_dir[MAX_PATH]{};
  const UINT n = GetSystemDirectoryW(sys_dir, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) {
    return relative_path;
  }
  return (std::filesystem::path(sys_dir) / relative_path).wstring();
}

}  // namespace

// ---------------------------------------------------------------------------
// Public identity
// ---------------------------------------------------------------------------

std::string GetCurrentLauncherVersionString() {
  return ACFA_LAUNCHER_VERSION_STR;
}

SemanticVersion GetCurrentLauncherVersion() {
  return ParseSemanticVersion(GetCurrentLauncherVersionString());
}

std::string GetGitHubRepoSlug() {
  return ACFA_GITHUB_REPO_STR;
}

// ---------------------------------------------------------------------------
// Version parsing & comparison
// ---------------------------------------------------------------------------

SemanticVersion ParseSemanticVersion(const std::string& text) {
  SemanticVersion v;
  v.raw = TrimAscii(text);
  if (v.raw.empty()) {
    return v;
  }

  std::string s = v.raw;
  if (s[0] == 'v' || s[0] == 'V') {
    s.erase(s.begin());
  }
  if (s.empty()) {
    return v;
  }

  // Strip +build metadata (ignored in precedence)
  const std::size_t plus = s.find('+');
  if (plus != std::string::npos) {
    s = s.substr(0, plus);
  }

  // Split optional -prerelease
  const std::size_t dash = s.find('-');
  std::string core = s;
  if (dash != std::string::npos) {
    core = s.substr(0, dash);
    v.prerelease = s.substr(dash + 1);
    if (v.prerelease.empty()) {
      return v;
    }
  }

  const auto parts = SplitChar(core, '.');
  if (parts.size() < 2 || parts.size() > 4) {
    return v;
  }

  int nums[4] = {0, 0, 0, 0};
  for (std::size_t i = 0; i < parts.size(); ++i) {
    if (!IsAllDigits(parts[i])) {
      return v;
    }
    try {
      nums[i] = std::stoi(parts[i]);
    } catch (...) {
      return v;
    }
  }

  v.major = nums[0];
  v.minor = nums[1];
  v.patch = nums[2];
  v.build = nums[3];
  v.valid = true;
  return v;
}

int CompareVersions(const SemanticVersion& a, const SemanticVersion& b) {
  auto cmp_int = [](int x, int y) { return (x < y) ? -1 : (x > y ? 1 : 0); };
  if (int c = cmp_int(a.major, b.major)) return c;
  if (int c = cmp_int(a.minor, b.minor)) return c;
  if (int c = cmp_int(a.patch, b.patch)) return c;
  if (int c = cmp_int(a.build, b.build)) return c;

  if (a.prerelease == b.prerelease) {
    return 0;
  }
  if (a.prerelease.empty()) {
    return 1;  // release > prerelease
  }
  if (b.prerelease.empty()) {
    return -1;
  }

  const auto ap = SplitChar(a.prerelease, '.');
  const auto bp = SplitChar(b.prerelease, '.');
  const std::size_t n = std::min(ap.size(), bp.size());
  for (std::size_t i = 0; i < n; ++i) {
    if (ap[i] == bp[i]) {
      continue;
    }
    const bool a_num = IsAllDigits(ap[i]);
    const bool b_num = IsAllDigits(bp[i]);
    if (a_num && b_num) {
      try {
        const unsigned long long av = std::stoull(ap[i]);
        const unsigned long long bv = std::stoull(bp[i]);
        if (av != bv) {
          return av < bv ? -1 : 1;
        }
      } catch (...) {
        return ap[i] < bp[i] ? -1 : 1;
      }
    } else if (a_num != b_num) {
      return a_num ? -1 : 1;
    } else {
      return ap[i] < bp[i] ? -1 : 1;
    }
  }
  if (ap.size() != bp.size()) {
    return ap.size() < bp.size() ? -1 : 1;
  }
  return 0;
}

// ---------------------------------------------------------------------------
// Asset selection & GitHub release JSON parsing
// ---------------------------------------------------------------------------

ReleaseAsset SelectBestReleaseAsset(const std::vector<ReleaseAsset>& assets) {
  int best_score = -1;
  ReleaseAsset best;
  for (const auto& asset : assets) {
    if (asset.download_url.empty() || !StartsWithInsensitive(asset.download_url, "https://")) {
      continue;
    }
    if (!EndsWithInsensitive(asset.name, ".zip")) {
      continue;
    }
    const std::string lower = ToLowerAscii(asset.name);
    int score = 10;
    const bool has_win = lower.find("win") != std::string::npos;
    const bool has_x64 = lower.find("x64") != std::string::npos ||
                         lower.find("amd64") != std::string::npos ||
                         lower.find("win64") != std::string::npos;
    if (has_win && has_x64) {
      score += 100;
    } else if (has_win || has_x64) {
      score += 40;
    }
    if (lower.find("acfa") != std::string::npos || lower.find("recomp") != std::string::npos) {
      score += 20;
    }
    if (score > best_score) {
      best_score = score;
      best = asset;
    }
  }
  return best;
}

bool ParseGitHubReleaseJson(const std::string& json_text,
                            ReleaseInfo* out,
                            std::string* error_out) {
  if (!out) {
    return false;
  }
  JsonValue root;
  JsonParser parser(json_text);
  if (!parser.Parse(&root, error_out)) {
    return false;
  }
  const JsonObject* obj = root.AsObject();
  if (!obj) {
    if (error_out) {
      *error_out = "GitHub release response is not a JSON object.";
    }
    return false;
  }

  ReleaseInfo info;
  info.tag_name = GetStringMember(*obj, "tag_name");
  info.name = GetStringMember(*obj, "name");
  info.html_url = GetStringMember(*obj, "html_url");
  info.body = GetStringMember(*obj, "body");
  info.draft = GetBoolMember(*obj, "draft");
  info.prerelease = GetBoolMember(*obj, "prerelease");

  if (info.tag_name.empty()) {
    if (error_out) {
      *error_out = "GitHub release JSON is missing tag_name.";
    }
    return false;
  }
  info.version = ParseSemanticVersion(info.tag_name);
  if (!info.version.valid) {
    if (error_out) {
      *error_out = "Release tag '" + info.tag_name + "' is not a valid version number.";
    }
    return false;
  }

  if (const JsonValue* assets_val = FindMember(*obj, "assets")) {
    if (const JsonArray* arr = assets_val->AsArray()) {
      for (const auto& elem : *arr) {
        if (const JsonObject* aobj = elem.AsObject()) {
          ReleaseAsset asset;
          asset.name = GetStringMember(*aobj, "name");
          asset.download_url = GetStringMember(*aobj, "browser_download_url");
          asset.size = GetUint64Member(*aobj, "size");
          if (!asset.name.empty() && !asset.download_url.empty()) {
            info.assets.push_back(std::move(asset));
          }
        }
      }
    }
  }
  info.selected_asset = SelectBestReleaseAsset(info.assets);
  *out = std::move(info);
  return true;
}

std::string FormatReleaseNotesForDisplay(const std::string& markdown_body) {
  const std::string trimmed = TrimAscii(markdown_body);
  if (trimmed.empty()) {
    return "No release notes were provided for this release.";
  }

  // Normalize CRLF / CR to LF.
  std::string normalized;
  normalized.reserve(trimmed.size());
  for (std::size_t i = 0; i < trimmed.size(); ++i) {
    if (trimmed[i] == '\r') {
      normalized.push_back('\n');
      if (i + 1 < trimmed.size() && trimmed[i + 1] == '\n') {
        ++i;
      }
    } else {
      normalized.push_back(trimmed[i]);
    }
  }

  auto strip_inline_markdown = [](const std::string& line) -> std::string {
    std::string out;
    out.reserve(line.size());
    std::size_t i = 0;
    while (i < line.size()) {
      // Convert [label](url) -> label (or url if label is empty).
      if (line[i] == '[') {
        const std::size_t close_br = line.find(']', i + 1);
        if (close_br != std::string::npos && close_br + 1 < line.size() &&
            line[close_br + 1] == '(') {
          const std::size_t close_paren = line.find(')', close_br + 2);
          if (close_paren != std::string::npos) {
            const std::string label = line.substr(i + 1, close_br - (i + 1));
            const std::string url =
                line.substr(close_br + 2, close_paren - (close_br + 2));
            out += label.empty() ? url : label;
            i = close_paren + 1;
            continue;
          }
        }
      }
      // Strip bold ** markers.
      if (line[i] == '*' && i + 1 < line.size() && line[i + 1] == '*') {
        i += 2;
        continue;
      }
      // Strip inline code backticks.
      if (line[i] == '`') {
        ++i;
        continue;
      }
      // Preserve single '_' so snake_case filenames/keys stay intact.
      out.push_back(line[i]);
      ++i;
    }
    return out;
  };

  auto is_horizontal_rule = [](const std::string& t) -> bool {
    if (t.size() < 3) {
      return false;
    }
    const char ch = t[0];
    if (ch != '-' && ch != '*' && ch != '_') {
      return false;
    }
    int count = 0;
    for (char c : t) {
      if (c == ch) {
        ++count;
      } else if (c != ' ' && c != '\t') {
        return false;
      }
    }
    return count >= 3;
  };

  const auto raw_lines = SplitChar(normalized, '\n');
  std::vector<std::string> out_lines;
  out_lines.reserve(raw_lines.size());

  auto push_blank = [&]() {
    if (!out_lines.empty() && !out_lines.back().empty()) {
      out_lines.emplace_back();
    }
  };

  for (const auto& raw_line : raw_lines) {
    // Trim trailing horizontal whitespace only; keep leading indentation.
    std::string line = raw_line;
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) {
      line.pop_back();
    }

    const std::string line_trimmed = TrimAscii(line);
    if (line_trimmed.empty()) {
      push_blank();
      continue;
    }

    // Skip code fence delimiter lines (``` or ```lang).
    if (line_trimmed.rfind("```", 0) == 0) {
      continue;
    }

    // Convert horizontal rules to blank line separators.
    if (is_horizontal_rule(line_trimmed)) {
      push_blank();
      continue;
    }

    // Convert ATX headings (# ...).
    if (line_trimmed[0] == '#') {
      std::size_t hashes = 0;
      while (hashes < line_trimmed.size() && line_trimmed[hashes] == '#') {
        ++hashes;
      }
      if (hashes <= 6 && (hashes == line_trimmed.size() || line_trimmed[hashes] == ' ' ||
                          line_trimmed[hashes] == '\t')) {
        std::string heading = TrimAscii(line_trimmed.substr(hashes));
        while (!heading.empty() && heading.back() == '#') {
          heading.pop_back();
        }
        heading = TrimAscii(strip_inline_markdown(heading));
        if (!heading.empty()) {
          push_blank();
          out_lines.push_back(std::move(heading));
        }
        continue;
      }
    }

    // Convert unordered list items (- , * , + ) while preserving indentation.
    std::size_t indent = 0;
    while (indent < line.size() && (line[indent] == ' ' || line[indent] == '\t')) {
      ++indent;
    }
    if (indent + 1 < line.size() &&
        (line[indent] == '-' || line[indent] == '*' || line[indent] == '+') &&
        line[indent + 1] == ' ') {
      const std::string item_text =
          TrimAscii(strip_inline_markdown(line.substr(indent + 2)));
      std::string prefix = line.substr(0, indent);
      prefix += "  \xE2\x80\xA2 ";  // UTF-8 bullet "• "
      out_lines.push_back(prefix + item_text);
      continue;
    }

    out_lines.push_back(strip_inline_markdown(line));
  }

  while (!out_lines.empty() && out_lines.back().empty()) {
    out_lines.pop_back();
  }
  if (out_lines.empty()) {
    return "No release notes were provided for this release.";
  }

  std::string result;
  for (std::size_t i = 0; i < out_lines.size(); ++i) {
    if (i > 0) {
      result += "\r\n";
    }
    result += out_lines[i];
  }
  return result;
}

// ---------------------------------------------------------------------------
// Archive unpacking & payload discovery
// ---------------------------------------------------------------------------

bool UnpackZipArchive(const std::filesystem::path& zip_path,
                      const std::filesystem::path& dest_dir,
                      std::string* error_out) {
  std::error_code ec;
  if (!std::filesystem::is_regular_file(zip_path, ec)) {
    if (error_out) {
      *error_out = "Update archive does not exist.";
    }
    return false;
  }
  std::filesystem::remove_all(dest_dir, ec);
  ec.clear();
  std::filesystem::create_directories(dest_dir, ec);
  if (ec) {
    if (error_out) {
      *error_out = "Failed to create unpack directory: " + ec.message();
    }
    return false;
  }

  // Attempt 1: Built-in Windows bsdtar (tar.exe).
  const std::wstring tar_exe = GetSystem32File(L"tar.exe");
  if (std::filesystem::is_regular_file(tar_exe, ec)) {
    DWORD exit_code = 1;
    std::string tar_err;
    const std::wstring args =
        L"-xf " + QuoteArg(zip_path.wstring()) + L" -C " + QuoteArg(dest_dir.wstring());
    if (RunHiddenProcess(tar_exe, args, nullptr, &exit_code, &tar_err) && exit_code == 0) {
      return true;
    }
  }

  // Attempt 2: PowerShell System.IO.Compression.ZipFile (paths passed via env vars).
  const std::wstring ps_exe =
      GetSystem32File(L"WindowsPowerShell\\v1.0\\powershell.exe");
  auto env_block = BuildChildEnvWithOverrides({
      {L"ACFA_UPD_ZIP", zip_path.wstring()},
      {L"ACFA_UPD_DEST", dest_dir.wstring()},
  });
  const std::wstring ps_args =
      L"-NoProfile -NonInteractive -ExecutionPolicy Bypass -Command "
      L"\"Add-Type -AssemblyName System.IO.Compression.FileSystem; "
      L"[System.IO.Compression.ZipFile]::ExtractToDirectory($env:ACFA_UPD_ZIP, $env:ACFA_UPD_DEST)\"";
  DWORD ps_exit = 1;
  std::string ps_err;
  if (RunHiddenProcess(ps_exe, ps_args, env_block.data(), &ps_exit, &ps_err) &&
      ps_exit == 0) {
    return true;
  }

  if (error_out) {
    *error_out = ps_err.empty()
                     ? ("Failed to unpack update archive (exit code " + std::to_string(ps_exit) + ").")
                     : ps_err;
  }
  return false;
}

std::filesystem::path FindExtractedPayloadRoot(const std::filesystem::path& extracted_dir) {
  std::error_code ec;
  if (!std::filesystem::is_directory(extracted_dir, ec)) {
    return {};
  }
  if (std::filesystem::is_regular_file(extracted_dir / "acfa_launcher.exe", ec)) {
    return extracted_dir;
  }

  std::vector<std::filesystem::path> subdirs;
  for (const auto& entry : std::filesystem::directory_iterator(extracted_dir, ec)) {
    if (entry.is_directory(ec)) {
      const std::wstring name = ToLowerWide(entry.path().filename().wstring());
      if (name != L"__macosx") {
        subdirs.push_back(entry.path());
      }
    }
  }
  if (subdirs.size() == 1 &&
      std::filesystem::is_regular_file(subdirs[0] / "acfa_launcher.exe", ec)) {
    return subdirs[0];
  }
  for (const auto& sub : subdirs) {
    if (std::filesystem::is_regular_file(sub / "acfa_launcher.exe", ec)) {
      return sub;
    }
  }
  return {};
}

// ---------------------------------------------------------------------------
// Staged file application & safety helpers
// ---------------------------------------------------------------------------

ApplyUpdateResult ApplyStagedUpdate(const ApplyUpdateOptions& opts) {
  ApplyUpdateResult result;
  std::error_code ec;

  if (!std::filesystem::is_regular_file(opts.source_dir / "acfa_launcher.exe", ec)) {
    result.error = "Staged update is missing acfa_launcher.exe.";
    return result;
  }

  std::filesystem::create_directories(opts.target_dir, ec);
  if (ec) {
    result.error = "Failed to access install folder: " + ec.message();
    return result;
  }

  for (const auto& entry : std::filesystem::recursive_directory_iterator(opts.source_dir, ec)) {
    if (ec) {
      result.error = "Failed enumerating staged update: " + ec.message();
      return result;
    }
    if (!entry.is_regular_file(ec)) {
      continue;
    }
    const std::filesystem::path rel =
        std::filesystem::relative(entry.path(), opts.source_dir, ec);
    if (ec || rel.empty()) {
      result.error = "Failed resolving relative update path.";
      return result;
    }

    // Reject path traversal components.
    bool unsafe = false;
    int component_count = 0;
    for (const auto& part : rel) {
      ++component_count;
      if (part == L"..") {
        unsafe = true;
        break;
      }
    }
    if (unsafe) {
      result.error = "Update archive contains an unsafe path.";
      return result;
    }

    const std::filesystem::path dest_file = opts.target_dir / rel;
    if (opts.preserve_existing_acfa_toml && component_count == 1 &&
        ToLowerWide(rel.filename().wstring()) == L"acfa.toml" &&
        std::filesystem::exists(dest_file, ec)) {
      ++result.files_skipped;
      continue;
    }

    std::filesystem::create_directories(dest_file.parent_path(), ec);
    if (ec) {
      result.error = "Failed creating directory: " + ec.message();
      return result;
    }

    bool copied = false;
    for (;;) {
      DWORD last_err = 0;
      const int retries = std::max(1, opts.max_retries_per_file);
      for (int attempt = 0; attempt < retries; ++attempt) {
        if (CopyFileW(entry.path().c_str(), dest_file.c_str(), FALSE)) {
          copied = true;
          break;
        }
        last_err = GetLastError();
        if (attempt + 1 < retries) {
          Sleep(static_cast<DWORD>(std::max(0, opts.retry_delay_ms)));
        }
      }
      if (copied) {
        break;
      }
      if (opts.on_locked_file && opts.on_locked_file(dest_file, last_err)) {
        continue;
      }
      result.error = "Failed updating '" + WideToUtf8(rel.wstring()) +
                     "' (Windows error " + std::to_string(last_err) + ").";
      return result;
    }
    ++result.files_copied;
  }

  result.ok = true;
  return result;
}

bool IsSafeTempCleanupPath(const std::filesystem::path& path) {
  if (path.empty()) {
    return false;
  }
  // Reject explicit parent-directory traversal segments.
  for (const auto& part : path) {
    if (part == L"..") {
      return false;
    }
  }
  std::error_code ec;
  const std::filesystem::path temp_root =
      std::filesystem::weakly_canonical(std::filesystem::temp_directory_path(), ec);
  if (ec || temp_root.empty()) {
    return false;
  }
  const std::filesystem::path candidate = std::filesystem::weakly_canonical(path, ec);
  if (ec || candidate.empty()) {
    return false;
  }
  const std::wstring name = candidate.filename().wstring();
  if (name.rfind(kStagingPrefix, 0) != 0) {
    return false;
  }
  const std::filesystem::path parent = candidate.parent_path();
  return ToLowerWide(parent.wstring()) == ToLowerWide(temp_root.wstring());
}

bool CheckDirectoryWritable(const std::filesystem::path& dir, std::string* error_out) {
  const std::filesystem::path probe = dir / ".acfa_update_write_test";
  std::ofstream out(probe, std::ios::binary | std::ios::trunc);
  if (!out.is_open()) {
    if (error_out) {
      *error_out = "The launcher folder is not writable. Try moving ACFA-Recomp to a writable folder.";
    }
    return false;
  }
  out << "ok";
  out.close();
  std::error_code ec;
  std::filesystem::remove(probe, ec);
  return true;
}

// ---------------------------------------------------------------------------
// Self-helper launch & CLI entrypoint
// ---------------------------------------------------------------------------

bool LaunchUpdateHelperAndPrepareExit(const std::filesystem::path& staging_root,
                                      const std::filesystem::path& payload_dir,
                                      const std::filesystem::path& target_dir,
                                      const std::string& new_version,
                                      std::string* error_out) {
  if (!CheckDirectoryWritable(target_dir, error_out)) {
    return false;
  }
  const std::filesystem::path self_exe = GetCurrentExecutablePath();
  if (self_exe.empty()) {
    if (error_out) {
      *error_out = "Failed to determine running launcher executable path.";
    }
    return false;
  }
  const std::filesystem::path helper_exe = staging_root / "acfa_updater_helper.exe";
  if (!CopyFileW(self_exe.c_str(), helper_exe.c_str(), FALSE)) {
    if (error_out) {
      *error_out = "Failed to stage updater helper (error " +
                   std::to_string(GetLastError()) + ").";
    }
    return false;
  }

  const DWORD my_pid = GetCurrentProcessId();
  std::wstring cmdline = QuoteArg(helper_exe.wstring()) +
                         L" --apply-update" +
                         L" --wait-pid " + std::to_wstring(my_pid) +
                         L" --source " + QuoteArg(payload_dir.wstring()) +
                         L" --target " + QuoteArg(target_dir.wstring()) +
                         L" --staging " + QuoteArg(staging_root.wstring()) +
                         L" --new-version " + QuoteArg(Utf8ToWide(new_version));
  std::vector<wchar_t> cmd_buf(cmdline.begin(), cmdline.end());
  cmd_buf.push_back(L'\0');

  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  const BOOL ok = CreateProcessW(
      helper_exe.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
      0, nullptr, staging_root.c_str(), &si, &pi);
  if (!ok) {
    if (error_out) {
      *error_out = "Failed to launch updater helper (error " +
                   std::to_string(GetLastError()) + ").";
    }
    return false;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  return true;
}

std::optional<int> HandleUpdaterCommandLine(int argc,
                                            wchar_t** argv,
                                            std::string* out_updated_version) {
  bool apply_mode = false;
  DWORD wait_pid = 0;
  std::filesystem::path source_dir;
  std::filesystem::path target_dir;
  std::filesystem::path staging_dir;
  std::filesystem::path cleanup_dir;
  std::string new_version;
  std::string updated_to;

  for (int i = 1; i < argc; ++i) {
    const std::wstring arg = argv[i];
    if (arg == L"--apply-update") {
      apply_mode = true;
    } else if (arg == L"--wait-pid" && i + 1 < argc) {
      wait_pid = static_cast<DWORD>(std::wcstoul(argv[++i], nullptr, 10));
    } else if (arg == L"--source" && i + 1 < argc) {
      source_dir = argv[++i];
    } else if (arg == L"--target" && i + 1 < argc) {
      target_dir = argv[++i];
    } else if (arg == L"--staging" && i + 1 < argc) {
      staging_dir = argv[++i];
    } else if (arg == L"--new-version" && i + 1 < argc) {
      new_version = WideToUtf8(argv[++i]);
    } else if (arg == L"--cleanup-update" && i + 1 < argc) {
      cleanup_dir = argv[++i];
    } else if (arg == L"--updated-to" && i + 1 < argc) {
      updated_to = WideToUtf8(argv[++i]);
    }
  }

  if (apply_mode) {
    if (wait_pid != 0) {
      HANDLE proc = OpenProcess(SYNCHRONIZE, FALSE, wait_pid);
      if (proc != nullptr) {
        WaitForSingleObject(proc, 30000);
        CloseHandle(proc);
      }
    }
    Sleep(250);

    ApplyUpdateOptions opts;
    opts.source_dir = source_dir;
    opts.target_dir = target_dir;
    opts.preserve_existing_acfa_toml = true;
    opts.max_retries_per_file = 12;
    opts.retry_delay_ms = 250;
    opts.on_locked_file = [](const std::filesystem::path& file, unsigned long err) -> bool {
      const std::wstring msg =
          L"Could not replace the following file because it is in use or locked:\n\n" +
          file.wstring() + L"\n\nError code: " + std::to_wstring(err) +
          L"\n\nClose acfa.exe or any program using it and click Retry.";
      return MessageBoxW(nullptr, msg.c_str(), L"AC:FA Updater",
                         MB_RETRYCANCEL | MB_ICONWARNING) == IDRETRY;
    };

    const ApplyUpdateResult apply_res = ApplyStagedUpdate(opts);

    std::error_code ec;
    if (!staging_dir.empty() && IsSafeTempCleanupPath(staging_dir)) {
      std::filesystem::remove(staging_dir / "update.zip", ec);
      ec.clear();
      std::filesystem::remove_all(staging_dir / "extracted", ec);
      ec.clear();
      const std::filesystem::path self_exe = GetCurrentExecutablePath();
      if (!self_exe.empty()) {
        MoveFileExW(self_exe.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
      }
      MoveFileExW(staging_dir.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }

    if (!apply_res.ok) {
      const std::wstring msg =
          L"Failed to apply the update:\n\n" + Utf8ToWide(apply_res.error);
      MessageBoxW(nullptr, msg.c_str(), L"AC:FA Updater Error", MB_OK | MB_ICONERROR);
    }

    const std::filesystem::path new_launcher = target_dir / "acfa_launcher.exe";
    if (std::filesystem::is_regular_file(new_launcher, ec)) {
      std::wstring relaunch_cmd = QuoteArg(new_launcher.wstring());
      if (!staging_dir.empty()) {
        relaunch_cmd += L" --cleanup-update " + QuoteArg(staging_dir.wstring());
      }
      if (apply_res.ok && !new_version.empty()) {
        relaunch_cmd += L" --updated-to " + QuoteArg(Utf8ToWide(new_version));
      }
      std::vector<wchar_t> cmd_buf(relaunch_cmd.begin(), relaunch_cmd.end());
      cmd_buf.push_back(L'\0');

      STARTUPINFOW si{};
      si.cb = sizeof(si);
      PROCESS_INFORMATION pi{};
      if (CreateProcessW(new_launcher.c_str(), cmd_buf.data(), nullptr, nullptr, FALSE,
                         0, nullptr, target_dir.c_str(), &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
      }
    }
    return apply_res.ok ? 0 : 1;
  }

  if (!cleanup_dir.empty() && IsSafeTempCleanupPath(cleanup_dir)) {
    std::error_code ec;
    for (int i = 0; i < 10; ++i) {
      if (!std::filesystem::exists(cleanup_dir, ec)) {
        break;
      }
      std::filesystem::remove_all(cleanup_dir, ec);
      if (!std::filesystem::exists(cleanup_dir, ec)) {
        break;
      }
      Sleep(100);
    }
  }

  if (!updated_to.empty() && out_updated_version) {
    *out_updated_version = updated_to;
  }
  return std::nullopt;
}

// ---------------------------------------------------------------------------
// Async LauncherUpdater
// ---------------------------------------------------------------------------

LauncherUpdater::~LauncherUpdater() {
  Cancel();
  if (worker_.joinable()) {
    worker_.join();
  }
}

bool LauncherUpdater::StartCheck(
    const std::string& repo_slug,
    const std::string& current_version,
    std::function<void(const UpdateCheckResult&)> on_complete) {
  bool expected = false;
  if (!busy_.compare_exchange_strong(expected, true)) {
    return false;
  }
  if (worker_.joinable()) {
    worker_.join();
  }
  cancel_requested_.store(false);

  worker_ = std::thread([this, repo_slug, current_version,
                         on_complete = std::move(on_complete)]() {
    UpdateCheckResult result;
    result.current_version = current_version;

    const std::string url =
        "https://api.github.com/repos/" + repo_slug + "/releases/latest";
    std::string body;
    std::string err;
    const wchar_t* headers =
        L"Accept: application/vnd.github+json\r\n"
        L"X-GitHub-Api-Version: 2022-11-28\r\n";

    if (!HttpGetToString(url, headers, &body, &result.http_status, &err)) {
      result.error = err;
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    ReleaseInfo info;
    if (!ParseGitHubReleaseJson(body, &info, &err)) {
      result.error = err;
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    const SemanticVersion cur = ParseSemanticVersion(current_version);
    result.ok = true;
    result.update_available =
        cur.valid && info.version.valid && CompareVersions(info.version, cur) > 0;
    result.release = std::move(info);

    busy_.store(false);
    if (on_complete) {
      on_complete(result);
    }
  });

  return true;
}

bool LauncherUpdater::StartDownloadAndUnpack(
    const ReleaseInfo& release,
    std::function<void(const DownloadProgress&)> on_progress,
    std::function<void(const UpdatePrepareResult&)> on_complete) {
  bool expected = false;
  if (!busy_.compare_exchange_strong(expected, true)) {
    return false;
  }
  if (worker_.joinable()) {
    worker_.join();
  }
  cancel_requested_.store(false);

  worker_ = std::thread([this, release,
                         on_progress = std::move(on_progress),
                         on_complete = std::move(on_complete)]() {
    UpdatePrepareResult result;
    result.target_version = release.tag_name;
    if (!result.target_version.empty() &&
        (result.target_version[0] == 'v' || result.target_version[0] == 'V')) {
      result.target_version.erase(result.target_version.begin());
    }

    std::error_code ec;
    const std::filesystem::path temp_root = std::filesystem::temp_directory_path(ec);
    if (ec || temp_root.empty()) {
      result.error = "Failed to locate Windows temp directory.";
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    const std::filesystem::path staging_root =
        temp_root / (std::wstring(kStagingPrefix) + std::to_wstring(GetCurrentProcessId()));
    std::filesystem::remove_all(staging_root, ec);
    ec.clear();
    std::filesystem::create_directories(staging_root, ec);
    if (ec) {
      result.error = "Failed to create staging directory: " + ec.message();
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    const std::filesystem::path zip_path = staging_root / "update.zip";
    const std::filesystem::path extracted_dir = staging_root / "extracted";

    bool cancelled = false;
    std::string err;
    if (!HttpDownloadToFile(release.selected_asset.download_url,
                            release.selected_asset.size,
                            zip_path,
                            cancel_requested_,
                            on_progress,
                            &cancelled,
                            &err)) {
      std::filesystem::remove_all(staging_root, ec);
      result.cancelled = cancelled;
      result.error = err;
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    if (cancel_requested_.load()) {
      std::filesystem::remove_all(staging_root, ec);
      result.cancelled = true;
      result.error = "Update cancelled.";
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    if (on_progress) {
      DownloadProgress p;
      p.bytes_downloaded = release.selected_asset.size;
      p.total_bytes = release.selected_asset.size;
      p.unpacking = true;
      p.status_text = "Unpacking update...";
      on_progress(p);
    }

    if (!UnpackZipArchive(zip_path, extracted_dir, &err)) {
      std::filesystem::remove_all(staging_root, ec);
      result.error = err;
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    const std::filesystem::path payload_dir = FindExtractedPayloadRoot(extracted_dir);
    if (payload_dir.empty()) {
      std::filesystem::remove_all(staging_root, ec);
      result.error = "Update archive does not contain acfa_launcher.exe.";
      busy_.store(false);
      if (on_complete) {
        on_complete(result);
      }
      return;
    }

    result.ok = true;
    result.staging_root = staging_root;
    result.payload_dir = payload_dir;

    busy_.store(false);
    if (on_complete) {
      on_complete(result);
    }
  });

  return true;
}

void LauncherUpdater::Cancel() {
  cancel_requested_.store(true);
}

}  // namespace acfa_launcher
