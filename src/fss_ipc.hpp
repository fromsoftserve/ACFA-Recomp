#pragma once
// ============================================================================
// FSS GPU Workbench — Single-Header Live Proxy Control Plane SDK (C++17)
// Drop into any DX11 / DX12 / Vulkan proxy DLL. Zero external dependencies.
// ============================================================================

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <queue>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fss::ipc {

struct PassTiming {
    std::string name;
    double gpu_ms = 0.0;
    double avg_ms = 0.0;
    uint32_t nan_count = 0;
    uint32_t inf_count = 0;
    uint64_t frame_index = 0;
};

struct FrameCaptureResult {
    bool ok = false;
    std::string path;
    std::string error;
    uint32_t width = 0;
    uint32_t height = 0;
    std::string format;
    float inv_view_proj[16] = {};
    bool has_inv_view_proj = false;
};

struct PixelInfo {
    bool ok = false;
    std::string error;
    int x = 0;
    int y = 0;
    float depth = 0.0f;
    float linear_z = 0.0f;
    float world_pos[3] = {};
    float normal[3] = {};
    float color[4] = {};
    uint32_t draw_id = 0;
    std::string pass_name;
    std::string shader_hash;
};

struct Annotation {
    uint64_t id = 0;
    uint64_t frame_index = 0;
    int x = 0;
    int y = 0;
    int radius = 32;
    std::string note;
    std::string screenshot_path;
    PixelInfo pixel;
};

struct ShaderReloadResult {
    bool ok = false;
    std::string message;
    uint64_t bytecode_hash = 0;
};

using ShaderReloadCallback = std::function<ShaderReloadResult(
    const std::string& slot,
    const std::vector<uint8_t>& bytecode,
    const std::string& entry,
    const std::string& profile)>;

using FrameCaptureCallback = std::function<FrameCaptureResult(
    const std::string& target,
    const std::string& out_path)>;

using PixelInspectCallback = std::function<PixelInfo(int x, int y)>;

namespace detail {

inline std::string JsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '\"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out.push_back(static_cast<char>(c));
                }
        }
    }
    return out;
}

inline std::string FloatStr(double v) {
    if (!std::isfinite(v)) return "null";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return buf;
}

inline std::string ExtractJsonString(const std::string& json, const std::string& key, const std::string& def = "") {
    const std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return def;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return def;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size() || json[pos] != '\"') return def;
    ++pos;
    std::string out;
    while (pos < json.size()) {
        char c = json[pos++];
        if (c == '\"') return out;
        if (c == '\\' && pos < json.size()) {
            char e = json[pos++];
            switch (e) {
                case '\"': out.push_back('\"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                default: out.push_back(e); break;
            }
        } else {
            out.push_back(c);
        }
    }
    return def;
}

inline bool ExtractJsonNumber(const std::string& json, const std::string& key, double& out) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (pos >= json.size()) return false;
    char* end = nullptr;
    out = std::strtod(json.c_str() + pos, &end);
    return end != (json.c_str() + pos);
}

inline bool ExtractJsonBool(const std::string& json, const std::string& key, bool& out) {
    const std::string pat = "\"" + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    if (json.compare(pos, 4, "true") == 0) { out = true; return true; }
    if (json.compare(pos, 5, "false") == 0) { out = false; return true; }
    return false;
}

inline std::vector<uint8_t> Base64Decode(const std::string& in) {
    static const int8_t kDec[256] = {
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,62,-1,-1,-1,63,
        52,53,54,55,56,57,58,59,60,61,-1,-1,-1,-1,-1,-1,
        -1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9,10,11,12,13,14,
        15,16,17,18,19,20,21,22,23,24,25,-1,-1,-1,-1,-1,
        -1,26,27,28,29,30,31,32,33,34,35,36,37,38,39,40,
        41,42,43,44,45,46,47,48,49,50,51,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,
        -1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1,-1
    };
    std::vector<uint8_t> out;
    out.reserve((in.size() * 3) / 4);
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (c == '=') break;
        int d = kDec[c];
        if (d == -1) continue;
        val = (val << 6) + d;
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

inline uint64_t Fnv1a64(const uint8_t* data, size_t len) {
    uint64_t h = 14695981039346656037ULL;
    for (size_t i = 0; i < len; ++i) {
        h ^= data[i];
        h *= 1099511628211ULL;
    }
    return h;
}

inline std::string PixelToJson(const PixelInfo& p) {
    std::ostringstream oss;
    oss << "{\"ok\":" << (p.ok ? "true" : "false")
        << ",\"x\":" << p.x << ",\"y\":" << p.y
        << ",\"depth\":" << FloatStr(p.depth)
        << ",\"linear_z\":" << FloatStr(p.linear_z)
        << ",\"world_pos\":[" << FloatStr(p.world_pos[0]) << "," << FloatStr(p.world_pos[1]) << "," << FloatStr(p.world_pos[2]) << "]"
        << ",\"normal\":[" << FloatStr(p.normal[0]) << "," << FloatStr(p.normal[1]) << "," << FloatStr(p.normal[2]) << "]"
        << ",\"color\":[" << FloatStr(p.color[0]) << "," << FloatStr(p.color[1]) << "," << FloatStr(p.color[2]) << "," << FloatStr(p.color[3]) << "]"
        << ",\"draw_id\":" << p.draw_id
        << ",\"pass_name\":\"" << JsonEscape(p.pass_name) << "\""
        << ",\"shader_hash\":\"" << JsonEscape(p.shader_hash) << "\"";
    if (!p.error.empty()) oss << ",\"error\":\"" << JsonEscape(p.error) << "\"";
    oss << "}";
    return oss.str();
}

enum class TunableKind { Float, Int, Bool };

struct Tunable {
    TunableKind kind = TunableKind::Float;
    void* ptr = nullptr;
    double min_val = 0.0;
    double max_val = 1.0;
    std::string description;
};

struct RenderJob {
    std::function<std::string()> fn;
    std::mutex mtx;
    std::condition_variable cv;
    bool done = false;
    std::string response;
};

struct State {
    std::atomic<bool> running{false};
    std::atomic<bool> has_jobs{false};
    std::atomic<uint64_t> frame_index{0};
    std::atomic<uint64_t> next_annotation_id{1};

    std::string game_tag;
    std::string api_name;
    std::string pipe_name;
    std::thread worker;
    HANDLE active_pipe = INVALID_HANDLE_VALUE;

    std::mutex data_mtx;
    std::map<std::string, Tunable> tunables;
    std::map<std::string, PassTiming> timings;
    std::map<std::string, ShaderReloadCallback> shader_slots;
    FrameCaptureCallback capture_cb;
    PixelInspectCallback pixel_cb;
    std::vector<Annotation> annotations;

    std::mutex job_mtx;
    std::queue<std::shared_ptr<RenderJob>> jobs;

    std::string RunOnRenderThread(std::function<std::string()> fn, uint32_t timeout_ms = 3000) {
        auto job = std::make_shared<RenderJob>();
        job->fn = std::move(fn);
        {
            std::lock_guard<std::mutex> lk(job_mtx);
            jobs.push(job);
            has_jobs.store(true, std::memory_order_release);
        }
        std::unique_lock<std::mutex> lk(job->mtx);
        if (!job->cv.wait_for(lk, std::chrono::milliseconds(timeout_ms), [&] { return job->done; })) {
            return "{\"ok\":false,\"error\":\"render_thread_timeout\"}";
        }
        return job->response;
    }

    std::string HandleRequest(const std::string& req) {
        const std::string cmd = ExtractJsonString(req, "cmd");
        if (cmd == "ping") {
            return "{\"ok\":true,\"pong\":true,\"game\":\"" + JsonEscape(game_tag) +
                   "\",\"api\":\"" + JsonEscape(api_name) +
                   "\",\"frame\":" + std::to_string(frame_index.load()) + "}";
        }
        if (cmd == "status") {
            std::lock_guard<std::mutex> lk(data_mtx);
            std::ostringstream oss;
            oss << "{\"ok\":true,\"game\":\"" << JsonEscape(game_tag)
                << "\",\"api\":\"" << JsonEscape(api_name)
                << "\",\"pid\":" << GetCurrentProcessId()
                << ",\"frame\":" << frame_index.load()
                << ",\"tunable_count\":" << tunables.size()
                << ",\"shader_slots\":[";
            bool first = true;
            for (const auto& kv : shader_slots) {
                if (!first) oss << ",";
                first = false;
                oss << "\"" << JsonEscape(kv.first) << "\"";
            }
            oss << "],\"pass_count\":" << timings.size()
                << ",\"annotation_count\":" << annotations.size()
                << ",\"has_capture\":" << (capture_cb ? "true" : "false")
                << ",\"has_pixel_inspector\":" << (pixel_cb ? "true" : "false") << "}";
            return oss.str();
        }
        if (cmd == "list_tunables") {
            std::lock_guard<std::mutex> lk(data_mtx);
            std::ostringstream oss;
            oss << "{\"ok\":true,\"tunables\":{";
            bool first = true;
            for (const auto& kv : tunables) {
                if (!first) oss << ",";
                first = false;
                const auto& t = kv.second;
                oss << "\"" << JsonEscape(kv.first) << "\":{";
                if (t.kind == TunableKind::Float) {
                    oss << "\"type\":\"float\",\"value\":" << FloatStr(*static_cast<float*>(t.ptr))
                        << ",\"min\":" << FloatStr(t.min_val) << ",\"max\":" << FloatStr(t.max_val);
                } else if (t.kind == TunableKind::Int) {
                    oss << "\"type\":\"int\",\"value\":" << *static_cast<int*>(t.ptr)
                        << ",\"min\":" << static_cast<int>(t.min_val) << ",\"max\":" << static_cast<int>(t.max_val);
                } else {
                    oss << "\"type\":\"bool\",\"value\":" << (*static_cast<bool*>(t.ptr) ? "true" : "false");
                }
                if (!t.description.empty()) {
                    oss << ",\"desc\":\"" << JsonEscape(t.description) << "\"";
                }
                oss << "}";
            }
            oss << "}}";
            return oss.str();
        }
        if (cmd == "set_tunable") {
            const std::string name = ExtractJsonString(req, "name");
            std::lock_guard<std::mutex> lk(data_mtx);
            auto it = tunables.find(name);
            if (it == tunables.end()) {
                return "{\"ok\":false,\"error\":\"unknown_tunable\",\"name\":\"" + JsonEscape(name) + "\"}";
            }
            auto& t = it->second;
            if (t.kind == TunableKind::Bool) {
                bool b = false;
                double num = 0.0;
                if (ExtractJsonBool(req, "value", b)) {
                    *static_cast<bool*>(t.ptr) = b;
                } else if (ExtractJsonNumber(req, "value", num)) {
                    *static_cast<bool*>(t.ptr) = (num != 0.0);
                } else {
                    return "{\"ok\":false,\"error\":\"invalid_bool_value\"}";
                }
                return std::string("{\"ok\":true,\"name\":\"") + JsonEscape(name) +
                       "\",\"value\":" + (*static_cast<bool*>(t.ptr) ? "true" : "false") + "}";
            }
            double v = 0.0;
            if (!ExtractJsonNumber(req, "value", v)) {
                return "{\"ok\":false,\"error\":\"invalid_numeric_value\"}";
            }
            if (v < t.min_val) v = t.min_val;
            if (v > t.max_val) v = t.max_val;
            if (t.kind == TunableKind::Float) {
                *static_cast<float*>(t.ptr) = static_cast<float>(v);
                return "{\"ok\":true,\"name\":\"" + JsonEscape(name) + "\",\"value\":" + FloatStr(v) + "}";
            } else {
                int iv = static_cast<int>(std::llround(v));
                *static_cast<int*>(t.ptr) = iv;
                return "{\"ok\":true,\"name\":\"" + JsonEscape(name) + "\",\"value\":" + std::to_string(iv) + "}";
            }
        }
        if (cmd == "get_timings") {
            std::lock_guard<std::mutex> lk(data_mtx);
            std::ostringstream oss;
            oss << "{\"ok\":true,\"frame\":" << frame_index.load() << ",\"passes\":[";
            bool first = true;
            for (const auto& kv : timings) {
                if (!first) oss << ",";
                first = false;
                const auto& p = kv.second;
                oss << "{\"name\":\"" << JsonEscape(p.name)
                    << "\",\"gpu_ms\":" << FloatStr(p.gpu_ms)
                    << ",\"avg_ms\":" << FloatStr(p.avg_ms)
                    << ",\"nan_count\":" << p.nan_count
                    << ",\"inf_count\":" << p.inf_count
                    << ",\"frame\":" << p.frame_index << "}";
            }
            oss << "]}";
            return oss.str();
        }
        if (cmd == "reload_shader") {
            const std::string slot = ExtractJsonString(req, "slot");
            const std::string b64 = ExtractJsonString(req, "bytecode_b64");
            const std::string entry = ExtractJsonString(req, "entry", "main");
            const std::string profile = ExtractJsonString(req, "profile", "");
            ShaderReloadCallback cb;
            {
                std::lock_guard<std::mutex> lk(data_mtx);
                auto it = shader_slots.find(slot);
                if (it == shader_slots.end()) {
                    return "{\"ok\":false,\"error\":\"unknown_shader_slot\",\"slot\":\"" + JsonEscape(slot) + "\"}";
                }
                cb = it->second;
            }
            auto bytes = Base64Decode(b64);
            if (bytes.empty()) {
                return "{\"ok\":false,\"error\":\"empty_bytecode\"}";
            }
            const uint64_t hash = Fnv1a64(bytes.data(), bytes.size());
            return RunOnRenderThread([cb, slot, bytes = std::move(bytes), entry, profile, hash]() -> std::string {
                ShaderReloadResult r = cb(slot, bytes, entry, profile);
                uint64_t h = r.bytecode_hash ? r.bytecode_hash : hash;
                char hbuf[32];
                std::snprintf(hbuf, sizeof(hbuf), "0x%016llx", static_cast<unsigned long long>(h));
                return std::string("{\"ok\":") + (r.ok ? "true" : "false") +
                       ",\"slot\":\"" + JsonEscape(slot) +
                       "\",\"bytes\":" + std::to_string(bytes.size()) +
                       ",\"hash\":\"" + hbuf +
                       "\",\"message\":\"" + JsonEscape(r.message) + "\"}";
            });
        }
        if (cmd == "capture_frame") {
            const std::string target = ExtractJsonString(req, "target", "backbuffer");
            const std::string out_path = ExtractJsonString(req, "out_path", "");
            FrameCaptureCallback cb;
            {
                std::lock_guard<std::mutex> lk(data_mtx);
                cb = capture_cb;
            }
            if (!cb) return "{\"ok\":false,\"error\":\"no_capture_callback_registered\"}";
            return RunOnRenderThread([cb, target, out_path]() -> std::string {
                FrameCaptureResult r = cb(target, out_path);
                std::ostringstream oss;
                oss << "{\"ok\":" << (r.ok ? "true" : "false")
                    << ",\"path\":\"" << JsonEscape(r.path)
                    << "\",\"width\":" << r.width
                    << ",\"height\":" << r.height
                    << ",\"format\":\"" << JsonEscape(r.format) << "\"";
                if (r.has_inv_view_proj) {
                    oss << ",\"inv_view_proj\":[";
                    for (int i = 0; i < 16; ++i) {
                        if (i) oss << ",";
                        oss << FloatStr(r.inv_view_proj[i]);
                    }
                    oss << "]";
                }
                if (!r.error.empty()) oss << ",\"error\":\"" << JsonEscape(r.error) << "\"";
                oss << "}";
                return oss.str();
            }, 5000);
        }
        if (cmd == "inspect_pixel") {
            double xd = 0.0, yd = 0.0;
            if (!ExtractJsonNumber(req, "x", xd) || !ExtractJsonNumber(req, "y", yd)) {
                return "{\"ok\":false,\"error\":\"missing_xy\"}";
            }
            PixelInspectCallback cb;
            {
                std::lock_guard<std::mutex> lk(data_mtx);
                cb = pixel_cb;
            }
            if (!cb) return "{\"ok\":false,\"error\":\"no_pixel_inspector_registered\"}";
            const int x = static_cast<int>(xd), y = static_cast<int>(yd);
            return RunOnRenderThread([cb, x, y]() -> std::string {
                return PixelToJson(cb(x, y));
            });
        }
        if (cmd == "get_annotations") {
            std::lock_guard<std::mutex> lk(data_mtx);
            std::ostringstream oss;
            oss << "{\"ok\":true,\"annotations\":[";
            for (size_t i = 0; i < annotations.size(); ++i) {
                if (i) oss << ",";
                const auto& a = annotations[i];
                oss << "{\"id\":" << a.id
                    << ",\"frame\":" << a.frame_index
                    << ",\"x\":" << a.x << ",\"y\":" << a.y << ",\"radius\":" << a.radius
                    << ",\"note\":\"" << JsonEscape(a.note)
                    << "\",\"screenshot_path\":\"" << JsonEscape(a.screenshot_path)
                    << "\",\"pixel\":" << PixelToJson(a.pixel) << "}";
            }
            oss << "]}";
            return oss.str();
        }
        if (cmd == "clear_annotations") {
            std::lock_guard<std::mutex> lk(data_mtx);
            annotations.clear();
            return "{\"ok\":true}";
        }
        return "{\"ok\":false,\"error\":\"unknown_cmd\",\"cmd\":\"" + JsonEscape(cmd) + "\"}";
    }

    void WorkerLoop() {
        while (running.load(std::memory_order_acquire)) {
            HANDLE pipe = CreateNamedPipeA(
                pipe_name.c_str(),
                PIPE_ACCESS_DUPLEX,
                PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT,
                4,
                65536,
                65536,
                0,
                nullptr);
            if (pipe == INVALID_HANDLE_VALUE) {
                Sleep(200);
                continue;
            }
            active_pipe = pipe;
            BOOL connected = ConnectNamedPipe(pipe, nullptr) ? TRUE : (GetLastError() == ERROR_PIPE_CONNECTED);
            if (!connected || !running.load(std::memory_order_acquire)) {
                active_pipe = INVALID_HANDLE_VALUE;
                CloseHandle(pipe);
                continue;
            }

            std::string buffer;
            char chunk[8192];
            while (running.load(std::memory_order_acquire)) {
                DWORD bytesRead = 0;
                if (!ReadFile(pipe, chunk, sizeof(chunk), &bytesRead, nullptr) || bytesRead == 0) {
                    break;
                }
                buffer.append(chunk, bytesRead);
                size_t nl = std::string::npos;
                while ((nl = buffer.find('\n')) != std::string::npos) {
                    std::string line = buffer.substr(0, nl);
                    buffer.erase(0, nl + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    std::string resp = HandleRequest(line);
                    resp.push_back('\n');
                    DWORD written = 0;
                    const char* p = resp.data();
                    size_t rem = resp.size();
                    while (rem > 0) {
                        DWORD toWrite = rem > 65536 ? 65536 : static_cast<DWORD>(rem);
                        if (!WriteFile(pipe, p, toWrite, &written, nullptr)) break;
                        p += written;
                        rem -= written;
                    }
                    FlushFileBuffers(pipe);
                }
            }
            DisconnectNamedPipe(pipe);
            active_pipe = INVALID_HANDLE_VALUE;
            CloseHandle(pipe);
        }
    }
};

inline State& GetState() {
    static State s;
    return s;
}

} // namespace detail

inline bool Start(const std::string& game_tag, const std::string& api_name = "DX12") {
    auto& s = detail::GetState();
    bool expected = false;
    if (!s.running.compare_exchange_strong(expected, true)) return true;
    s.game_tag = game_tag;
    s.api_name = api_name;
    s.pipe_name = "\\\\.\\pipe\\fss_gpu_ipc_" + game_tag;
    s.worker = std::thread([&s] { s.WorkerLoop(); });
    return true;
}

inline void Stop() {
    auto& s = detail::GetState();
    if (!s.running.exchange(false)) return;
    HANDLE wake = CreateFileA(s.pipe_name.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (wake != INVALID_HANDLE_VALUE) CloseHandle(wake);
    if (s.worker.joinable()) s.worker.join();
}

inline void PumpOnRenderThread() {
    auto& s = detail::GetState();
    s.frame_index.fetch_add(1, std::memory_order_relaxed);
    if (!s.has_jobs.load(std::memory_order_acquire)) return;

    std::queue<std::shared_ptr<detail::RenderJob>> local;
    {
        std::lock_guard<std::mutex> lk(s.job_mtx);
        local.swap(s.jobs);
        s.has_jobs.store(false, std::memory_order_release);
    }
    while (!local.empty()) {
        auto job = std::move(local.front());
        local.pop();
        std::string res = job->fn();
        {
            std::lock_guard<std::mutex> lk(job->mtx);
            job->response = std::move(res);
            job->done = true;
        }
        job->cv.notify_one();
    }
}

inline void RegisterFloat(const std::string& name, float* ptr, float min_v, float max_v, const std::string& desc = "") {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.tunables[name] = {detail::TunableKind::Float, ptr, min_v, max_v, desc};
}

inline void RegisterInt(const std::string& name, int* ptr, int min_v, int max_v, const std::string& desc = "") {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.tunables[name] = {detail::TunableKind::Int, ptr, static_cast<double>(min_v), static_cast<double>(max_v), desc};
}

inline void RegisterBool(const std::string& name, bool* ptr, const std::string& desc = "") {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.tunables[name] = {detail::TunableKind::Bool, ptr, 0.0, 1.0, desc};
}

inline void RegisterShaderSlot(const std::string& slot_name, ShaderReloadCallback cb) {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.shader_slots[slot_name] = std::move(cb);
}

inline void RegisterFrameCaptureCallback(FrameCaptureCallback cb) {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.capture_cb = std::move(cb);
}

inline void RegisterPixelInspector(PixelInspectCallback cb) {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    s.pixel_cb = std::move(cb);
}

inline void RecordPassTiming(const std::string& pass_name, double gpu_ms, uint32_t nan_count = 0, uint32_t inf_count = 0) {
    auto& s = detail::GetState();
    std::lock_guard<std::mutex> lk(s.data_mtx);
    auto& p = s.timings[pass_name];
    p.name = pass_name;
    p.gpu_ms = gpu_ms;
    p.avg_ms = (p.frame_index == 0) ? gpu_ms : (p.avg_ms * 0.9 + gpu_ms * 0.1);
    p.nan_count = nan_count;
    p.inf_count = inf_count;
    p.frame_index = s.frame_index.load(std::memory_order_relaxed);
}

inline uint64_t PushAnnotation(Annotation ann) {
    auto& s = detail::GetState();
    ann.id = s.next_annotation_id.fetch_add(1, std::memory_order_relaxed);
    ann.frame_index = s.frame_index.load(std::memory_order_relaxed);
    std::lock_guard<std::mutex> lk(s.data_mtx);
    if (s.annotations.size() >= 16) s.annotations.erase(s.annotations.begin());
    s.annotations.push_back(std::move(ann));
    return ann.id;
}

} // namespace fss::ipc
