#pragma once
// ============================================================================
// FSS GPU Workbench v2.0 — Single-Header Live Proxy Control Plane SDK (C++17)
// Drop into any DX11 / DX12 / Vulkan proxy DLL. Zero external link dependencies.
//
// Pipe name: \\.\pipe\fss_gpu_ipc_<game_tag>
// Protocol : Newline-delimited JSON messages over Windows Named Pipe.
//
// Minimal integration (4 lines):
//   1. fss::ipc::Start("ac6", "DX12");                  // at proxy init
//   2. fss::ipc::InstallCrashHandler("config/crashes"); // SEH + DRED autopsy
//   3. fss::ipc::RegisterFloat("gtao_bias", &g_bias, 0.f, 1.f);
//   4. fss::ipc::PumpOnRenderThread();                  // once per frame (Present)
//   5. fss::ipc::Stop();                                // at shutdown
//
// Optional high-leverage hooks:
//   - RegisterShaderSlot("rtgi_cs", callback)           // live hot-reload bytecode
//   - RecordPassTiming("RubiconRTGI", ms, nans, infs)   // GPU perf + NaN radar
//   - RegisterFrameCaptureCallback(cb)                  // live frame readback
//   - RegisterPixelInspector(cb)                        // world-pos/depth/normal/draw/shader history
//   - PushAnnotation(...)                               // user F10 pin + 5-frame temporal strip
//   - WriteCrashBundle("GPU_TDR", hr, summary, dred)    // D3D12 DEVICE_REMOVED forensic dump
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
    // v2.0 Option A: Draw-call & shader-aware live pixel pick fields
    std::string vs_hash;
    std::string ps_hash;
    std::string bound_textures;
    std::string pixel_history_json;  // Optional valid JSON array string of draws modifying (x,y)
};

struct Annotation {
    uint64_t id = 0;
    uint64_t frame_index = 0;
    int x = 0;
    int y = 0;
    int radius = 32;
    std::string note;
    std::string screenshot_path;
    // v2.0 Option A: 5-frame temporal strip around pin + live flicker radar
    std::string temporal_strip_path;
    double temporal_flicker_mean = 0.0;
    double temporal_flicker_max = 0.0;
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

// Returns optional extra JSON object text (or plain text) embedded in crash bundles (e.g., DRED/camera/log tail).
using CrashContextCallback = std::function<std::string()>;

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

inline std::string Hex64(uint64_t v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%016llx", static_cast<unsigned long long>(v));
    return buf;
}

inline std::string Hex32(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return buf;
}

inline const char* ExceptionCodeName(DWORD code) {
    switch (code) {
        case EXCEPTION_ACCESS_VIOLATION: return "ACCESS_VIOLATION";
        case EXCEPTION_ARRAY_BOUNDS_EXCEEDED: return "ARRAY_BOUNDS_EXCEEDED";
        case EXCEPTION_DATATYPE_MISALIGNMENT: return "DATATYPE_MISALIGNMENT";
        case EXCEPTION_FLT_DIVIDE_BY_ZERO: return "FLT_DIVIDE_BY_ZERO";
        case EXCEPTION_ILLEGAL_INSTRUCTION: return "ILLEGAL_INSTRUCTION";
        case EXCEPTION_IN_PAGE_ERROR: return "IN_PAGE_ERROR";
        case EXCEPTION_INT_DIVIDE_BY_ZERO: return "INT_DIVIDE_BY_ZERO";
        case EXCEPTION_PRIV_INSTRUCTION: return "PRIV_INSTRUCTION";
        case EXCEPTION_STACK_OVERFLOW: return "STACK_OVERFLOW";
        case 0x887A0005u: return "DXGI_ERROR_DEVICE_REMOVED";
        case 0x887A0006u: return "DXGI_ERROR_DEVICE_HUNG";
        case 0x887A0007u: return "DXGI_ERROR_DEVICE_RESET";
        default: return "UNKNOWN_EXCEPTION";
    }
}

inline void EnsureDirRecursiveA(const std::string& dir) {
    if (dir.empty()) return;
    std::string cur;
    cur.reserve(dir.size());
    for (size_t i = 0; i < dir.size(); ++i) {
        char c = dir[i];
        cur.push_back(c);
        if ((c == '\\' || c == '/') && cur.size() > 3) {
            CreateDirectoryA(cur.c_str(), nullptr);
        }
    }
    CreateDirectoryA(cur.c_str(), nullptr);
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
    if (!p.vs_hash.empty()) oss << ",\"vs_hash\":\"" << JsonEscape(p.vs_hash) << "\"";
    if (!p.ps_hash.empty()) oss << ",\"ps_hash\":\"" << JsonEscape(p.ps_hash) << "\"";
    if (!p.bound_textures.empty()) oss << ",\"bound_textures\":\"" << JsonEscape(p.bound_textures) << "\"";
    if (!p.pixel_history_json.empty()) oss << ",\"pixel_history\":" << p.pixel_history_json;
    if (!p.error.empty()) oss << ",\"error\":\"" << JsonEscape(p.error) << "\"";
    oss << "}";
    return oss.str();
}

// Dynamic DbgHelp symbol resolution with zero static link dependency.
struct MiniSymbolInfo {
    ULONG SizeOfStruct;
    ULONG TypeIndex;
    ULONG64 Reserved[2];
    ULONG Index;
    ULONG Size;
    ULONG64 ModBase;
    ULONG Flags;
    ULONG64 Value;
    ULONG64 Address;
    ULONG Register;
    ULONG Scope;
    ULONG Tag;
    ULONG NameLen;
    ULONG MaxNameLen;
    char Name[256];
};

inline std::vector<std::string> CaptureResolvedStack(uint32_t skip_frames = 1, uint32_t max_frames = 20) {
    std::vector<std::string> out;
    void* addrs[32] = {};
    const USHORT n = CaptureStackBackTrace(skip_frames, (max_frames > 32 ? 32 : max_frames), addrs, nullptr);

    using SymSetOptionsFn = DWORD(WINAPI*)(DWORD);
    using SymInitializeFn = BOOL(WINAPI*)(HANDLE, PCSTR, BOOL);
    using SymFromAddrFn = BOOL(WINAPI*)(HANDLE, DWORD64, PDWORD64, MiniSymbolInfo*);

    HMODULE dbg = LoadLibraryA("dbghelp.dll");
    SymFromAddrFn sym_from_addr = nullptr;
    HANDLE proc = GetCurrentProcess();
    if (dbg) {
        auto sym_opts = reinterpret_cast<SymSetOptionsFn>(GetProcAddress(dbg, "SymSetOptions"));
        auto sym_init = reinterpret_cast<SymInitializeFn>(GetProcAddress(dbg, "SymInitialize"));
        sym_from_addr = reinterpret_cast<SymFromAddrFn>(GetProcAddress(dbg, "SymFromAddr"));
        if (sym_opts) sym_opts(0x00000002u /*SYMOPT_UNDNAME*/ | 0x00000004u /*SYMOPT_DEFERRED_LOADS*/);
        if (sym_init) sym_init(proc, nullptr, TRUE);
    }

    for (USHORT i = 0; i < n; ++i) {
        const uint64_t ip = reinterpret_cast<uint64_t>(addrs[i]);
        char mod_name[MAX_PATH] = "unknown";
        uint64_t rva = ip;
        HMODULE hm = nullptr;
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(ip), &hm) && hm) {
            char full[MAX_PATH] = {};
            if (GetModuleFileNameA(hm, full, MAX_PATH) > 0) {
                const char* slash = std::strrchr(full, '\\');
                std::snprintf(mod_name, sizeof(mod_name), "%s", slash ? (slash + 1) : full);
            }
            rva = ip - reinterpret_cast<uint64_t>(hm);
        }

        char sym_part[320] = {};
        if (sym_from_addr) {
            MiniSymbolInfo si = {};
            si.SizeOfStruct = offsetof(MiniSymbolInfo, Name) + 1;
            si.MaxNameLen = sizeof(si.Name) - 1;
            DWORD64 disp = 0;
            if (sym_from_addr(proc, ip, &disp, &si) && si.Name[0]) {
                std::snprintf(sym_part, sizeof(sym_part), " (%s+0x%llx)",
                              si.Name, static_cast<unsigned long long>(disp));
            }
        }
        char line[512];
        std::snprintf(line, sizeof(line), "%s+0x%llx%s", mod_name,
                      static_cast<unsigned long long>(rva), sym_part);
        out.emplace_back(line);
    }
    return out;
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
    std::atomic<bool> seh_written{false};

    std::string game_tag = "unknown";
    std::string api_name = "DX12";
    std::string pipe_name;
    std::string crash_dir;
    CrashContextCallback crash_ctx_cb;
    LPTOP_LEVEL_EXCEPTION_FILTER prev_exception_filter = nullptr;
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

    std::string BuildCrashBundleJson(const std::string& kind, uint32_t code,
                                     const std::string& summary,
                                     const EXCEPTION_POINTERS* ep,
                                     const std::string& extra_json) {
        SYSTEMTIME st = {};
        GetLocalTime(&st);
        char ts[64];
        std::snprintf(ts, sizeof(ts), "%04u-%02u-%02uT%02u:%02u:%02u.%03u",
                      st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

        std::ostringstream oss;
        oss << "{\n"
            << "  \"game\": \"" << JsonEscape(game_tag) << "\",\n"
            << "  \"api\": \"" << JsonEscape(api_name) << "\",\n"
            << "  \"pid\": " << GetCurrentProcessId() << ",\n"
            << "  \"tid\": " << GetCurrentThreadId() << ",\n"
            << "  \"timestamp\": \"" << ts << "\",\n"
            << "  \"frame\": " << frame_index.load(std::memory_order_relaxed) << ",\n"
            << "  \"kind\": \"" << JsonEscape(kind) << "\",\n"
            << "  \"exception_code\": \"" << Hex32(code) << "\",\n"
            << "  \"exception_name\": \"" << ExceptionCodeName(code) << "\",\n"
            << "  \"summary\": \"" << JsonEscape(summary) << "\",\n";

        if (ep && ep->ExceptionRecord) {
            const auto* er = ep->ExceptionRecord;
            oss << "  \"fault_address\": \"" << Hex64(reinterpret_cast<uint64_t>(er->ExceptionAddress)) << "\",\n";
            if (er->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && er->NumberParameters >= 2) {
                const char* op = (er->ExceptionInformation[0] == 0) ? "READ"
                               : (er->ExceptionInformation[0] == 1) ? "WRITE" : "EXEC";
                oss << "  \"av_operation\": \"" << op << "\",\n"
                    << "  \"av_target\": \"" << Hex64(static_cast<uint64_t>(er->ExceptionInformation[1])) << "\",\n";
            }
        }
#if defined(_M_X64) || defined(__x86_64__)
        if (ep && ep->ContextRecord) {
            const auto* c = ep->ContextRecord;
            oss << "  \"registers\": {"
                << "\"RIP\":\"" << Hex64(c->Rip) << "\","
                << "\"RSP\":\"" << Hex64(c->Rsp) << "\","
                << "\"RBP\":\"" << Hex64(c->Rbp) << "\","
                << "\"RAX\":\"" << Hex64(c->Rax) << "\","
                << "\"RBX\":\"" << Hex64(c->Rbx) << "\","
                << "\"RCX\":\"" << Hex64(c->Rcx) << "\","
                << "\"RDX\":\"" << Hex64(c->Rdx) << "\","
                << "\"RSI\":\"" << Hex64(c->Rsi) << "\","
                << "\"RDI\":\"" << Hex64(c->Rdi) << "\","
                << "\"R8\":\"" << Hex64(c->R8) << "\","
                << "\"R9\":\"" << Hex64(c->R9) << "\""
                << "},\n";
        }
#endif

        auto frames = CaptureResolvedStack(ep ? 2 : 1, 20);
        oss << "  \"stack\": [";
        for (size_t i = 0; i < frames.size(); ++i) {
            if (i) oss << ", ";
            oss << "\"" << JsonEscape(frames[i]) << "\"";
        }
        oss << "],\n";

        // Best-effort non-blocking snapshot of tunables & timings (never deadlock on SEH).
        if (data_mtx.try_lock()) {
            oss << "  \"tunables\": {";
            bool first = true;
            for (const auto& kv : tunables) {
                if (!first) oss << ", ";
                first = false;
                oss << "\"" << JsonEscape(kv.first) << "\": ";
                const auto& t = kv.second;
                if (t.kind == TunableKind::Float) oss << FloatStr(*static_cast<float*>(t.ptr));
                else if (t.kind == TunableKind::Int) oss << *static_cast<int*>(t.ptr);
                else oss << (*static_cast<bool*>(t.ptr) ? "true" : "false");
            }
            oss << "},\n  \"timings\": {";
            first = true;
            for (const auto& kv : timings) {
                if (!first) oss << ", ";
                first = false;
                oss << "\"" << JsonEscape(kv.first) << "\": " << FloatStr(kv.second.avg_ms);
            }
            oss << "},\n";
            data_mtx.unlock();
        }

        std::string extra = extra_json;
        if (extra.empty() && crash_ctx_cb) {
            try { extra = crash_ctx_cb(); } catch (...) {}
        }
        if (!extra.empty() && extra.front() == '{' && extra.back() == '}') {
            oss << "  \"context\": " << extra << "\n";
        } else {
            oss << "  \"context\": \"" << JsonEscape(extra) << "\"\n";
        }
        oss << "}\n";
        return oss.str();
    }

    std::string SaveCrashBundleFile(const std::string& json_payload) {
        std::string dir = crash_dir;
        if (dir.empty()) {
            char tmp[MAX_PATH] = {};
            GetTempPathA(MAX_PATH, tmp);
            dir = std::string(tmp) + "fss_crashes";
        }
        EnsureDirRecursiveA(dir);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();
        const std::string path = dir + "\\crash_" + game_tag + "_" + std::to_string(ms) + ".json";
        HANDLE hf = CreateFileA(path.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (hf != INVALID_HANDLE_VALUE) {
            DWORD written = 0;
            WriteFile(hf, json_payload.data(), static_cast<DWORD>(json_payload.size()), &written, nullptr);
            FlushFileBuffers(hf);
            CloseHandle(hf);
            return path;
        }
        return "";
    }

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
                << ",\"has_pixel_inspector\":" << (pixel_cb ? "true" : "false")
                << ",\"crash_dir\":\"" << JsonEscape(crash_dir) << "\"}";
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
                    << "\",\"screenshot_path\":\"" << JsonEscape(a.screenshot_path) << "\"";
                if (!a.temporal_strip_path.empty()) {
                    oss << ",\"temporal_strip_path\":\"" << JsonEscape(a.temporal_strip_path) << "\""
                        << ",\"temporal_flicker_mean\":" << FloatStr(a.temporal_flicker_mean)
                        << ",\"temporal_flicker_max\":" << FloatStr(a.temporal_flicker_max);
                }
                oss << ",\"pixel\":" << PixelToJson(a.pixel) << "}";
            }
            oss << "]}";
            return oss.str();
        }
        if (cmd == "clear_annotations") {
            std::lock_guard<std::mutex> lk(data_mtx);
            annotations.clear();
            return "{\"ok\":true}";
        }
        if (cmd == "test_crash_bundle") {
            const std::string summary = ExtractJsonString(req, "summary", "Synthetic selftest bundle");
            const std::string payload = BuildCrashBundleJson("TEST_BUNDLE", 0, summary, nullptr, "");
            const std::string saved = SaveCrashBundleFile(payload);
            return "{\"ok\":" + std::string(saved.empty() ? "false" : "true") +
                   ",\"path\":\"" + JsonEscape(saved) + "\"}";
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

inline LONG WINAPI UnhandledExceptionHandler(EXCEPTION_POINTERS* ep) {
    auto& s = GetState();
    if (!s.seh_written.exchange(true, std::memory_order_acq_rel)) {
        const DWORD code = (ep && ep->ExceptionRecord) ? ep->ExceptionRecord->ExceptionCode : 0u;
        const std::string payload = s.BuildCrashBundleJson("CPU_SEH", code, "Unhandled Win32 exception", ep, "");
        s.SaveCrashBundleFile(payload);
    }
    if (s.prev_exception_filter) {
        return s.prev_exception_filter(ep);
    }
    return EXCEPTION_CONTINUE_SEARCH;
}

} // namespace detail

// --- Lifecycle ---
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

// Install Win32 SEH unhandled-exception crash bundler (writes crash_<game>_<ts>.json on fault).
inline void InstallCrashHandler(const std::string& crash_dir, CrashContextCallback extra_ctx_cb = nullptr) {
    auto& s = detail::GetState();
    s.crash_dir = crash_dir;
    detail::EnsureDirRecursiveA(crash_dir);
    s.crash_ctx_cb = std::move(extra_ctx_cb);
    s.seh_written.store(false, std::memory_order_relaxed);
    s.prev_exception_filter = SetUnhandledExceptionFilter(&detail::UnhandledExceptionHandler);
}

// Explicitly flush a forensic crash bundle (e.g. on D3D12 DXGI_ERROR_DEVICE_REMOVED / DRED).
inline std::string WriteCrashBundle(const std::string& kind, uint32_t code,
                                    const std::string& summary,
                                    const std::string& extra_json = "") {
    auto& s = detail::GetState();
    const std::string payload = s.BuildCrashBundleJson(kind, code, summary, nullptr, extra_json);
    return s.SaveCrashBundleFile(payload);
}

// Call once per frame on the render/Present thread. O(1) atomic load when idle.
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

// --- Registration Helpers ---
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
