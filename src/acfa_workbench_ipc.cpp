// acfa - FSS GPU Workbench Live IPC Bridge, WIC PNG Capture & Pin-Artifact Handoff

#include "acfa_workbench_ipc.h"

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <wincodec.h>
#include <wrl/client.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

#include <rex/gpu/acfa_foundation_bridge.h>
#include <rex/logging/log_category.h>
#include <rex/platform/file.h>
#include <rex/ui/ui_system.h>

#include "fss_ipc.hpp"

namespace acfa {
namespace {

using Microsoft::WRL::ComPtr;
using rex::gpu::AcfaFoundationBridge;
using rex::gpu::AcfaPixelProbeResult;
using rex::gpu::AcfaShaderReloadStatus;

HMODULE GetD3d12Module() {
  static HMODULE cached = nullptr;
  if (cached) return cached;
  HMODULE mod = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
  if (!mod) mod = GetModuleHandleW(L"rexgpu-xenos-d3d12rd.dll");
  if (!mod) mod = GetModuleHandleW(L"rexgpu-xenos-d3d12d.dll");
  cached = mod;
  return cached;
}

AcfaFoundationBridge* GetBridge() {
  static AcfaFoundationBridge* cached = nullptr;
  if (cached) return cached;
  HMODULE mod = GetD3d12Module();
  if (!mod) return nullptr;
  auto* fn = reinterpret_cast<rex::gpu::AcfaGetFoundationBridgeFn>(
      GetProcAddress(mod, "AcfaGetFoundationBridge"));
  if (!fn) return nullptr;
  cached = fn();
  return cached;
}

uint64_t InvokeRequestPixelProbe(float u, float v) noexcept {
  static rex::gpu::AcfaWorkbenchRequestPixelProbeFn fn = nullptr;
  if (!fn) {
    if (HMODULE mod = GetD3d12Module()) {
      fn = reinterpret_cast<rex::gpu::AcfaWorkbenchRequestPixelProbeFn>(
          GetProcAddress(mod, "AcfaWorkbenchRequestPixelProbe"));
    }
  }
  return fn ? fn(u, v) : 0;
}

bool InvokeTryReadPixelProbe(AcfaPixelProbeResult& out) noexcept {
  static rex::gpu::AcfaWorkbenchTryReadPixelProbeFn fn = nullptr;
  if (!fn) {
    if (HMODULE mod = GetD3d12Module()) {
      fn = reinterpret_cast<rex::gpu::AcfaWorkbenchTryReadPixelProbeFn>(
          GetProcAddress(mod, "AcfaWorkbenchTryReadPixelProbe"));
    }
  }
  return fn ? fn(&out) : false;
}

uint64_t InvokeSubmitShaderReload(const char* slot, const uint8_t* bytes, size_t size) noexcept {
  static rex::gpu::AcfaWorkbenchSubmitShaderReloadFn fn = nullptr;
  if (!fn) {
    if (HMODULE mod = GetD3d12Module()) {
      fn = reinterpret_cast<rex::gpu::AcfaWorkbenchSubmitShaderReloadFn>(
          GetProcAddress(mod, "AcfaWorkbenchSubmitShaderReload"));
    }
  }
  return fn ? fn(slot, bytes, size) : 0;
}

bool InvokeTryReadShaderReloadStatus(uint64_t seq, AcfaShaderReloadStatus& out) noexcept {
  static rex::gpu::AcfaWorkbenchTryReadShaderReloadStatusFn fn = nullptr;
  if (!fn) {
    if (HMODULE mod = GetD3d12Module()) {
      fn = reinterpret_cast<rex::gpu::AcfaWorkbenchTryReadShaderReloadStatusFn>(
          GetProcAddress(mod, "AcfaWorkbenchTryReadShaderReloadStatus"));
    }
  }
  return fn ? fn(seq, &out) : false;
}

std::filesystem::path GetPinsDirectory() {
  std::error_code ec;
  const auto exe_dir = rex::platform::GetExecutableFolder();
  for (auto cur = exe_dir; !cur.empty();) {
    const bool has_manifest =
        std::filesystem::is_regular_file(cur / "acfa_manifest.toml", ec) && !ec;
    ec.clear();
    if (has_manifest) {
      auto dir = cur / "config" / "pins";
      std::filesystem::create_directories(dir, ec);
      return dir;
    }
    const auto parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }
  auto fallback = exe_dir / "pins";
  std::filesystem::create_directories(fallback, ec);
  return fallback;
}

std::filesystem::path GetCrashesDirectory() {
  std::error_code ec;
  const auto exe_dir = rex::platform::GetExecutableFolder();
  for (auto cur = exe_dir; !cur.empty();) {
    const bool has_manifest =
        std::filesystem::is_regular_file(cur / "acfa_manifest.toml", ec) && !ec;
    ec.clear();
    if (has_manifest) {
      auto dir = cur / "config" / "crashes";
      std::filesystem::create_directories(dir, ec);
      return dir;
    }
    const auto parent = cur.parent_path();
    if (parent == cur) break;
    cur = parent;
  }
  auto fallback = exe_dir / "crashes";
  std::filesystem::create_directories(fallback, ec);
  return fallback;
}

uint64_t RequestPixelHistoryUv(float u, float v) noexcept {
  AcfaFoundationBridge* b = GetBridge();
  if (!b) return 0;
  b->pixel_history_req_u.store(std::clamp(u, 0.0f, 1.0f), std::memory_order_relaxed);
  b->pixel_history_req_v.store(std::clamp(v, 0.0f, 1.0f), std::memory_order_relaxed);
  return b->pixel_history_req_seq.fetch_add(1u, std::memory_order_acq_rel) + 1u;
}

bool TryReadPixelHistory(uint64_t min_seq, rex::gpu::AcfaPixelHistoryResult& out) noexcept {
  AcfaFoundationBridge* b = GetBridge();
  if (!b) return false;
  for (int attempt = 0; attempt < 4; ++attempt) {
    const uint64_t s1 = b->pixel_history_seqlock.load(std::memory_order_acquire);
    if (s1 == 0 || (s1 & 1u) != 0) continue;
    out = b->pixel_history_data;
    std::atomic_thread_fence(std::memory_order_acquire);
    const uint64_t s2 = b->pixel_history_seqlock.load(std::memory_order_acquire);
    if (s1 == s2) return out.valid && out.seq >= min_seq;
  }
  return false;
}

bool WaitForPixelHistory(uint64_t seq, rex::gpu::AcfaPixelHistoryResult& out,
                         uint32_t timeout_ms = 450) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (TryReadPixelHistory(seq, out)) return true;
    Sleep(5);
  }
  return false;
}

bool SaveBgraToPngWic(const std::filesystem::path& path, const uint8_t* bgra, uint32_t w,
                      uint32_t h, std::string& err_out);

bool CaptureTemporalStrip(HWND hwnd, const std::filesystem::path& strip_path, int cx, int cy,
                          int ui_w, int ui_h, double& out_mean_flicker, double& out_max_flicker) {
  out_mean_flicker = 0.0;
  out_max_flicker = 0.0;
  if (!hwnd || !IsWindow(hwnd)) return false;
  RECT rc = {};
  if (!GetClientRect(hwnd, &rc)) return false;
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  if (w < 64 || h < 64) return false;

  const float sx = (ui_w > 0) ? (static_cast<float>(w) / static_cast<float>(ui_w)) : 1.0f;
  const float sy = (ui_h > 0) ? (static_cast<float>(h) / static_cast<float>(ui_h)) : 1.0f;
  const int scx = static_cast<int>(std::lround(cx * sx));
  const int scy = static_cast<int>(std::lround(cy * sy));
  constexpr int kFrames = 5;
  const int tile = std::min({256, w, h});
  const int x0 = std::clamp(scx - tile / 2, 0, w - tile);
  const int y0 = std::clamp(scy - tile / 2, 0, h - tile);

  HDC wnd_dc = GetDC(hwnd);
  if (!wnd_dc) return false;
  HDC mem_dc = CreateCompatibleDC(wnd_dc);
  BITMAPINFO bmi = {};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = w;
  bmi.bmiHeader.biHeight = -h;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;
  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(wnd_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp || !bits) {
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(hwnd, wnd_dc);
    return false;
  }
  HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);

  const int strip_w = tile * kFrames;
  std::vector<uint8_t> strip(static_cast<size_t>(strip_w) * static_cast<size_t>(tile) * 4u, 255u);
  std::vector<uint8_t> prev_tile;
  double sum_pair_mean = 0.0;
  double max_pair_mean = 0.0;
  int valid_pairs = 0;

  constexpr UINT kPwFlags = 0x00000001u | 0x00000002u;
  for (int fi = 0; fi < kFrames; ++fi) {
    if (fi > 0) Sleep(20);
    BOOL ok = PrintWindow(hwnd, mem_dc, kPwFlags);
    if (!ok) ok = BitBlt(mem_dc, 0, 0, w, h, wnd_dc, 0, 0, SRCCOPY);
    if (!ok) continue;

    std::vector<uint8_t> cur_tile(static_cast<size_t>(tile) * static_cast<size_t>(tile) * 4u);
    const uint8_t* src_base = static_cast<const uint8_t*>(bits);
    for (int ty = 0; ty < tile; ++ty) {
      const uint8_t* srow = src_base + (static_cast<size_t>(y0 + ty) * static_cast<size_t>(w) +
                                        static_cast<size_t>(x0)) * 4u;
      uint8_t* trow = cur_tile.data() + static_cast<size_t>(ty) * static_cast<size_t>(tile) * 4u;
      std::memcpy(trow, srow, static_cast<size_t>(tile) * 4u);
      for (int tx = 0; tx < tile; ++tx) trow[tx * 4 + 3] = 255u;

      uint8_t* drow = strip.data() + (static_cast<size_t>(ty) * static_cast<size_t>(strip_w) +
                                      static_cast<size_t>(fi * tile)) * 4u;
      std::memcpy(drow, trow, static_cast<size_t>(tile) * 4u);
    }

    if (!prev_tile.empty()) {
      double acc = 0.0;
      const size_t n_px = static_cast<size_t>(tile) * static_cast<size_t>(tile);
      for (size_t i = 0; i < n_px * 4u; i += 4u) {
        const double la = 0.0722 * prev_tile[i] + 0.7152 * prev_tile[i + 1] + 0.2126 * prev_tile[i + 2];
        const double lb = 0.0722 * cur_tile[i] + 0.7152 * cur_tile[i + 1] + 0.2126 * cur_tile[i + 2];
        acc += std::fabs(lb - la);
      }
      const double pm = acc / static_cast<double>(n_px);
      sum_pair_mean += pm;
      if (pm > max_pair_mean) max_pair_mean = pm;
      ++valid_pairs;
    }
    prev_tile = std::move(cur_tile);
  }

  SelectObject(mem_dc, old_bmp);
  DeleteObject(bmp);
  DeleteDC(mem_dc);
  ReleaseDC(hwnd, wnd_dc);

  if (valid_pairs > 0) {
    out_mean_flicker = sum_pair_mean / static_cast<double>(valid_pairs);
    out_max_flicker = max_pair_mean;
  }
  std::string err;
  return SaveBgraToPngWic(strip_path, strip.data(), static_cast<uint32_t>(strip_w),
                          static_cast<uint32_t>(tile), err);
}

const char* NormalClassName(uint32_t cls) {
  switch (cls) {
    case 1: return "Native";
    case 2: return "HeuristicSynth";
    case 3: return "NeuralOrOverride";
    default: return "Empty";
  }
}

const char* UpscalerBackendName(uint32_t be) {
  switch (be) {
    case 1: return "RUBICON-SR";
    case 2: return "DLSS";
    case 3: return "FSR";
    case 4: return "XeSS";
    default: return "Off";
  }
}

const char* ShadowFilterName(uint32_t m) {
  switch (m) {
    case 0: return "Native3x3";
    case 1: return "TentPCF5x5";
    case 2: return "PCSS";
    default: return "Unknown";
  }
}

bool Invert4x4(const float m[16], float out[16]) noexcept {
  double inv[16];
  double d[16];
  for (int i = 0; i < 16; ++i) d[i] = static_cast<double>(m[i]);

  inv[0] = d[5]*d[10]*d[15] - d[5]*d[11]*d[14] - d[9]*d[6]*d[15] + d[9]*d[7]*d[14] + d[13]*d[6]*d[11] - d[13]*d[7]*d[10];
  inv[4] = -d[4]*d[10]*d[15] + d[4]*d[11]*d[14] + d[8]*d[6]*d[15] - d[8]*d[7]*d[14] - d[12]*d[6]*d[11] + d[12]*d[7]*d[10];
  inv[8] = d[4]*d[9]*d[15] - d[4]*d[11]*d[13] - d[8]*d[5]*d[15] + d[8]*d[7]*d[13] + d[12]*d[5]*d[11] - d[12]*d[7]*d[9];
  inv[12] = -d[4]*d[9]*d[14] + d[4]*d[10]*d[13] + d[8]*d[5]*d[14] - d[8]*d[6]*d[13] - d[12]*d[5]*d[10] + d[12]*d[6]*d[9];

  inv[1] = -d[1]*d[10]*d[15] + d[1]*d[11]*d[14] + d[9]*d[2]*d[15] - d[9]*d[3]*d[14] - d[13]*d[2]*d[11] + d[13]*d[3]*d[10];
  inv[5] = d[0]*d[10]*d[15] - d[0]*d[11]*d[14] - d[8]*d[2]*d[15] + d[8]*d[3]*d[14] + d[12]*d[2]*d[11] - d[12]*d[3]*d[10];
  inv[9] = -d[0]*d[9]*d[15] + d[0]*d[11]*d[13] + d[8]*d[1]*d[15] - d[8]*d[3]*d[13] - d[12]*d[1]*d[11] + d[12]*d[3]*d[9];
  inv[13] = d[0]*d[9]*d[14] - d[0]*d[10]*d[13] - d[8]*d[1]*d[14] + d[8]*d[2]*d[13] + d[12]*d[1]*d[10] - d[12]*d[2]*d[9];

  inv[2] = d[1]*d[6]*d[15] - d[1]*d[7]*d[14] - d[5]*d[2]*d[15] + d[5]*d[3]*d[14] + d[13]*d[2]*d[7] - d[13]*d[3]*d[6];
  inv[6] = -d[0]*d[6]*d[15] + d[0]*d[7]*d[14] + d[4]*d[2]*d[15] - d[4]*d[3]*d[14] - d[12]*d[2]*d[7] + d[12]*d[3]*d[6];
  inv[10] = d[0]*d[5]*d[15] - d[0]*d[7]*d[13] - d[4]*d[1]*d[15] + d[4]*d[3]*d[13] + d[12]*d[1]*d[7] - d[12]*d[3]*d[5];
  inv[14] = -d[0]*d[5]*d[14] + d[0]*d[6]*d[13] + d[4]*d[1]*d[14] - d[4]*d[2]*d[13] - d[12]*d[1]*d[6] + d[12]*d[2]*d[5];

  inv[3] = -d[1]*d[6]*d[11] + d[1]*d[7]*d[10] + d[5]*d[2]*d[11] - d[5]*d[3]*d[10] - d[9]*d[2]*d[7] + d[9]*d[3]*d[6];
  inv[7] = d[0]*d[6]*d[11] - d[0]*d[7]*d[10] - d[4]*d[2]*d[11] + d[4]*d[3]*d[10] + d[8]*d[2]*d[7] - d[8]*d[3]*d[6];
  inv[11] = -d[0]*d[5]*d[11] + d[0]*d[7]*d[9] + d[4]*d[1]*d[11] - d[4]*d[3]*d[9] - d[8]*d[1]*d[7] + d[8]*d[3]*d[5];
  inv[15] = d[0]*d[5]*d[10] - d[0]*d[6]*d[9] - d[4]*d[1]*d[10] + d[4]*d[2]*d[9] + d[8]*d[1]*d[6] - d[8]*d[2]*d[5];

  double det = d[0]*inv[0] + d[1]*inv[4] + d[2]*inv[8] + d[3]*inv[12];
  if (!std::isfinite(det) || std::fabs(det) < 1e-12) return false;
  det = 1.0 / det;
  for (int i = 0; i < 16; ++i) out[i] = static_cast<float>(inv[i] * det);
  return true;
}

bool TryReadCpuCameraVp(const AcfaFoundationBridge& b, float out_vp[16]) noexcept {
  for (int attempt = 0; attempt < 4; ++attempt) {
    const uint32_t s1 = b.cpu_cam_seq.load(std::memory_order_acquire);
    if (s1 == 0 || (s1 & 1u) != 0) continue;
    if (b.cpu_cam_valid.load(std::memory_order_relaxed) == 0u) return false;
    std::memcpy(out_vp, b.cpu_cam_vp, sizeof(float) * 16);
    std::atomic_thread_fence(std::memory_order_acquire);
    const uint32_t s2 = b.cpu_cam_seq.load(std::memory_order_acquire);
    if (s1 == s2) return true;
  }
  return false;
}

void DrawCircleOnBgra(uint8_t* bgra, int w, int h, int cx, int cy, int radius) {
  if (!bgra || w <= 0 || h <= 0 || radius <= 0) return;
  auto set_px = [&](int x, int y, uint8_t r, uint8_t g, uint8_t b) {
    if (x < 0 || y < 0 || x >= w || y >= h) return;
    uint8_t* p = bgra + (static_cast<size_t>(y) * static_cast<size_t>(w) + static_cast<size_t>(x)) * 4;
    p[0] = b;
    p[1] = g;
    p[2] = r;
    p[3] = 255;
  };
  const int r_outer = radius + 2;
  const int y0 = std::max(0, cy - r_outer - 2);
  const int y1 = std::min(h - 1, cy + r_outer + 2);
  const int x0 = std::max(0, cx - r_outer - 2);
  const int x1 = std::min(w - 1, cx + r_outer + 2);
  for (int y = y0; y <= y1; ++y) {
    for (int x = x0; x <= x1; ++x) {
      const float dist = std::hypot(static_cast<float>(x - cx), static_cast<float>(y - cy));
      const float dr = std::fabs(dist - static_cast<float>(radius));
      if (dr <= 1.8f) {
        set_px(x, y, 255, 64, 48);
      } else if (dr <= 3.0f) {
        set_px(x, y, 100, 220, 255);  // Rubicon cyan-gold accent rim
      }
    }
  }
  for (int d = -10; d <= 10; ++d) {
    if (std::abs(d) >= 3) {
      set_px(cx + d, cy, 120, 235, 255);
      set_px(cx, cy + d, 120, 235, 255);
    }
  }
}

bool SaveBgraToPngWic(const std::filesystem::path& path, const uint8_t* bgra, uint32_t w,
                      uint32_t h, std::string& err_out) {
  const HRESULT co_hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
  const bool need_uninit = SUCCEEDED(co_hr);

  ComPtr<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory));
  if (FAILED(hr) || !factory) {
    err_out = "WIC CoCreateInstance failed";
    if (need_uninit) CoUninitialize();
    return false;
  }

  ComPtr<IWICStream> stream;
  hr = factory->CreateStream(&stream);
  if (SUCCEEDED(hr)) hr = stream->InitializeFromFilename(path.wstring().c_str(), GENERIC_WRITE);
  ComPtr<IWICBitmapEncoder> encoder;
  if (SUCCEEDED(hr)) hr = factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder);
  if (SUCCEEDED(hr)) hr = encoder->Initialize(stream.Get(), WICBitmapEncoderNoCache);
  ComPtr<IWICBitmapFrameEncode> frame;
  if (SUCCEEDED(hr)) hr = encoder->CreateNewFrame(&frame, nullptr);
  if (SUCCEEDED(hr)) hr = frame->Initialize(nullptr);
  if (SUCCEEDED(hr)) hr = frame->SetSize(w, h);
  WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
  if (SUCCEEDED(hr)) hr = frame->SetPixelFormat(&fmt);
  if (SUCCEEDED(hr)) {
    const UINT stride = w * 4;
    hr = frame->WritePixels(h, stride, stride * h, const_cast<BYTE*>(bgra));
  }
  if (SUCCEEDED(hr)) hr = frame->Commit();
  if (SUCCEEDED(hr)) hr = encoder->Commit();

  if (need_uninit) CoUninitialize();
  if (FAILED(hr)) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "WIC PNG encode failed (hr=0x%08X)", static_cast<uint32_t>(hr));
    err_out = buf;
    return false;
  }
  return true;
}

bool CaptureWindowToPng(HWND hwnd, const std::filesystem::path& out_path, uint32_t& out_w,
                        uint32_t& out_h, std::string& err_out, bool draw_circle = false,
                        int cx = 0, int cy = 0, int radius = 0, int ui_w = 0, int ui_h = 0) {
  if (!hwnd || !IsWindow(hwnd)) {
    err_out = "No active AC:FA Win32 window";
    return false;
  }
  RECT rc = {};
  if (!GetClientRect(hwnd, &rc)) {
    err_out = "GetClientRect failed";
    return false;
  }
  const int w = rc.right - rc.left;
  const int h = rc.bottom - rc.top;
  if (w <= 0 || h <= 0) {
    err_out = "Window client rect is empty (minimized?)";
    return false;
  }

  HDC wnd_dc = GetDC(hwnd);
  if (!wnd_dc) {
    err_out = "GetDC failed";
    return false;
  }
  HDC mem_dc = CreateCompatibleDC(wnd_dc);
  BITMAPINFO bmi = {};
  bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
  bmi.bmiHeader.biWidth = w;
  bmi.bmiHeader.biHeight = -h;
  bmi.bmiHeader.biPlanes = 1;
  bmi.bmiHeader.biBitCount = 32;
  bmi.bmiHeader.biCompression = BI_RGB;

  void* bits = nullptr;
  HBITMAP bmp = CreateDIBSection(wnd_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
  if (!bmp || !bits) {
    if (bmp) DeleteObject(bmp);
    DeleteDC(mem_dc);
    ReleaseDC(hwnd, wnd_dc);
    err_out = "CreateDIBSection failed";
    return false;
  }

  HGDIOBJ old_bmp = SelectObject(mem_dc, bmp);
  constexpr UINT kPwClientOnly = 0x00000001u;
  constexpr UINT kPwRenderFullContent = 0x00000002u;
  BOOL captured = PrintWindow(hwnd, mem_dc, kPwClientOnly | kPwRenderFullContent);
  if (!captured) {
    captured = BitBlt(mem_dc, 0, 0, w, h, wnd_dc, 0, 0, SRCCOPY);
  }

  std::vector<uint8_t> pixels(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u);
  if (captured) {
    std::memcpy(pixels.data(), bits, pixels.size());
    for (size_t i = 3; i < pixels.size(); i += 4) pixels[i] = 255;
  }

  SelectObject(mem_dc, old_bmp);
  DeleteObject(bmp);
  DeleteDC(mem_dc);
  ReleaseDC(hwnd, wnd_dc);

  if (!captured) {
    err_out = "PrintWindow and BitBlt both failed";
    return false;
  }

  if (draw_circle && radius > 0) {
    const float sx = (ui_w > 0) ? (static_cast<float>(w) / static_cast<float>(ui_w)) : 1.0f;
    const float sy = (ui_h > 0) ? (static_cast<float>(h) / static_cast<float>(ui_h)) : 1.0f;
    const int scx = static_cast<int>(std::lround(cx * sx));
    const int scy = static_cast<int>(std::lround(cy * sy));
    const int sr = std::max(6, static_cast<int>(std::lround(radius * 0.5f * (sx + sy))));
    DrawCircleOnBgra(pixels.data(), w, h, scx, scy, sr);
  }

  std::error_code ec;
  if (!out_path.parent_path().empty()) {
    std::filesystem::create_directories(out_path.parent_path(), ec);
  }
  if (!SaveBgraToPngWic(out_path, pixels.data(), static_cast<uint32_t>(w),
                        static_cast<uint32_t>(h), err_out)) {
    return false;
  }
  out_w = static_cast<uint32_t>(w);
  out_h = static_cast<uint32_t>(h);
  return true;
}

// Generic bidirectional atomic<->IPC mirror descriptors so we stay clean & DRY.
struct BoolBind {
  const char* name;
  std::atomic<uint32_t> AcfaFoundationBridge::*member;
  const char* desc;
  bool cur = false;
  bool prev = false;
};

struct IntBind {
  const char* name;
  std::atomic<uint32_t> AcfaFoundationBridge::*member;
  int min_v;
  int max_v;
  const char* desc;
  int cur = 0;
  int prev = 0;
};

struct FloatBind {
  const char* name;
  std::atomic<float> AcfaFoundationBridge::*member;
  float min_v;
  float max_v;
  const char* desc;
  float cur = 0.0f;
  float prev = 0.0f;
};

struct WorkbenchState {
  std::atomic<bool> running{false};
  std::atomic<uint64_t> capture_counter{0};
  std::atomic<uint64_t> pin_counter{0};
  rex::ui::IUISystem* ui = nullptr;
  std::thread sync_thread;
  bool bridge_pulled = false;
  uint64_t last_timing_frame = 0;

  std::vector<BoolBind> bools = {
      {"gtao_enabled", &AcfaFoundationBridge::gtao_enabled, "Bitmask GTAO"},
      {"gtao_half_res", &AcfaFoundationBridge::gtao_half_res, "GTAO half-resolution"},
      {"contact_shadow_enabled", &AcfaFoundationBridge::contact_shadow_enabled, "Screen-space contact shadows"},
      {"shadow_override_enabled", &AcfaFoundationBridge::shadow_override_enabled, "CSM shadow cascade upgrade"},
      {"shadow_pancaking_enabled", &AcfaFoundationBridge::shadow_pancaking_enabled, "Shadow pancaking"},
      {"gi_enabled", &AcfaFoundationBridge::gi_enabled, "RUBICON-GI world hash-grid GI"},
      {"gi_csm_seed_enabled", &AcfaFoundationBridge::gi_csm_seed_enabled, "GI CSM direct-sun seed"},
      {"gi_checkerboard_enabled", &AcfaFoundationBridge::gi_checkerboard_enabled, "GI 120Hz checkerboard"},
      {"gbuf_enabled", &AcfaFoundationBridge::gbuf_enabled, "Host G-Buffer (Albedo+Bumped Normal)"},
      {"volfog_enabled", &AcfaFoundationBridge::volfog_enabled, "Volumetric fog / light shafts"},
      {"volfog_froxel_enabled", &AcfaFoundationBridge::volfog_froxel_enabled, "3D Froxel VolFog"},
      {"ggx_enabled", &AcfaFoundationBridge::ggx_enabled, "GGX specular + Hammon diffuse"},
      {"ggx_water_enabled", &AcfaFoundationBridge::ggx_water_enabled, "GGX water sun specular"},
      {"synth_normal_enabled", &AcfaFoundationBridge::synth_normal_enabled, "Synthetic normal maps (Auto-BC5)"},
      {"synth_normal_neural_enabled", &AcfaFoundationBridge::synth_normal_neural_enabled, "DirectML neural normal refiner"},
      {"smaa_enabled", &AcfaFoundationBridge::smaa_enabled, "SMAA 1x morphological AA"},
      {"image_grade_enabled", &AcfaFoundationBridge::image_grade_enabled, "Post-tonemap image grading"},
      {"zprepass_enabled", &AcfaFoundationBridge::zprepass_enabled, "Host Z-Prepass"},
      {"shadow_mask_enabled", &AcfaFoundationBridge::shadow_mask_enabled, "8x8 compute shadow mask"},
      {"planar_reflection_half_res", &AcfaFoundationBridge::planar_reflection_half_res, "640x360 half-res planar water reflection"},
      {"perf_show_mini_hud", &AcfaFoundationBridge::perf_show_mini_hud, "Corner mini perf HUD"},
      {"request_frame_dump", &AcfaFoundationBridge::request_frame_dump, "Trigger 1-frame dump to out/acfa_frame_dump.txt"},
  };

  std::vector<IntBind> ints = {
      {"debug_view", &AcfaFoundationBridge::debug_view, 0,
       static_cast<int>(AcfaFoundationBridge::kDebugViewCount) - 1,
       "0=Off,1=LinZ,2=Normals,3=Grid,4=MV,5=Shadows,8/9=GTAO,14=VolFog,19/20=GI,22=Albedo,23=BumpedN,24=SynthClass,25=WaterRefl,26=UpscalerWipe"},
      {"shadow_filter_mode", &AcfaFoundationBridge::shadow_filter_mode, 0, 2,
       "0=Native3x3,1=HW 5x5 Tent PCF,2=NVIDIA PCSS"},
      {"upscaler_backend", &AcfaFoundationBridge::upscaler_backend, 0, 4,
       "0=Off,1=RUBICON-SR,2=DLSS,3=FSR,4=XeSS"},
      {"upscaler_mode", &AcfaFoundationBridge::upscaler_mode, 0, 3,
       "0=Perf,1=Balanced,2=Quality,3=NativeAA"},
      {"sharpen_mode", &AcfaFoundationBridge::sharpen_mode, 0, 2,
       "0=Off,1=AMD CAS,2=Intelligent"},
      {"volfog_debug_mode", &AcfaFoundationBridge::volfog_debug_mode, 0, 5,
       "0=Final,1=CsmCov,2=Raw3dVis,3=DepthOcc,4=SSOnly,5=WorldGrid"},
  };

  std::vector<FloatBind> floats = {
      {"split_pos", &AcfaFoundationBridge::split_pos, 0.0f, 1.0f, "Debug split wipe position"},
      {"gtao_strength", &AcfaFoundationBridge::gtao_strength, 0.0f, 3.0f, "GTAO strength"},
      {"gtao_radius", &AcfaFoundationBridge::gtao_radius, 0.5f, 32.0f, "GTAO world radius"},
      {"gtao_power", &AcfaFoundationBridge::gtao_power, 0.25f, 4.0f, "GTAO power curve"},
      {"contact_shadow_strength", &AcfaFoundationBridge::contact_shadow_strength, 0.0f, 2.0f, "Contact shadow strength"},
      {"shadow_cascade_scale", &AcfaFoundationBridge::shadow_cascade_scale, 0.5f, 4.0f, "CSM cascade scale"},
      {"shadow_c0_split_scale", &AcfaFoundationBridge::shadow_c0_split_scale, 0.25f, 3.0f, "Cascade 0 split scale"},
      {"shadow_darkness_scale", &AcfaFoundationBridge::shadow_darkness_scale, 0.5f, 3.0f, "Shadow darkness scale"},
      {"shadow_pcss_light_size", &AcfaFoundationBridge::shadow_pcss_light_size, 0.001f, 0.05f, "PCSS light size"},
      {"gi_intensity", &AcfaFoundationBridge::gi_intensity, 0.0f, 3.0f, "RUBICON-GI intensity"},
      {"gi_near_bounce", &AcfaFoundationBridge::gi_near_bounce, 0.0f, 3.0f, "GI near bounce"},
      {"gi_world_bounce", &AcfaFoundationBridge::gi_world_bounce, 0.0f, 3.0f, "GI world hash bounce"},
      {"gi_sky_rebalance", &AcfaFoundationBridge::gi_sky_rebalance, 0.0f, 1.0f, "GI sky rebalance"},
      {"gi_shadow_lift", &AcfaFoundationBridge::gi_shadow_lift, 0.0f, 1.0f, "GI shadow lift"},
      {"volfog_density", &AcfaFoundationBridge::volfog_density, 0.00005f, 0.006f, "VolFog density"},
      {"volfog_sun_intensity", &AcfaFoundationBridge::volfog_sun_intensity, 0.0f, 6.0f, "VolFog sun intensity"},
      {"volfog_anisotropy", &AcfaFoundationBridge::volfog_anisotropy, 0.0f, 0.88f, "VolFog Mie g"},
      {"ggx_strength", &AcfaFoundationBridge::ggx_strength, 0.0f, 1.0f, "GGX specular blend"},
      {"ggx_env_strength", &AcfaFoundationBridge::ggx_env_strength, 0.0f, 1.0f, "GGX env split-sum"},
      {"ggx_diffuse_strength", &AcfaFoundationBridge::ggx_diffuse_strength, 0.0f, 1.0f, "Hammon rough diffuse"},
      {"synth_normal_strength", &AcfaFoundationBridge::synth_normal_strength, 0.0f, 4.0f, "Synth normal strength"},
      {"sharpen_strength", &AcfaFoundationBridge::sharpen_strength, 0.0f, 1.0f, "Sharpen strength"},
      {"image_exposure", &AcfaFoundationBridge::image_exposure, 0.25f, 2.5f, "Image exposure"},
      {"image_contrast", &AcfaFoundationBridge::image_contrast, 0.25f, 2.5f, "Image contrast"},
      {"image_saturation", &AcfaFoundationBridge::image_saturation, 0.0f, 2.5f, "Image saturation"},
  };

  void PullFromBridge(const AcfaFoundationBridge& b) {
    for (auto& x : bools) {
      x.cur = x.prev = ((b.*(x.member)).load(std::memory_order_relaxed) != 0u);
    }
    for (auto& x : ints) {
      x.cur = x.prev = static_cast<int>((b.*(x.member)).load(std::memory_order_relaxed));
    }
    for (auto& x : floats) {
      x.cur = x.prev = (b.*(x.member)).load(std::memory_order_relaxed);
    }
    bridge_pulled = true;
  }

  void SyncBidirectional(AcfaFoundationBridge& b) {
    if (!bridge_pulled) {
      PullFromBridge(b);
      return;
    }
    for (auto& x : bools) {
      if (x.cur != x.prev) {
        (b.*(x.member)).store(x.cur ? 1u : 0u, std::memory_order_relaxed);
        x.prev = x.cur;
      } else {
        x.cur = x.prev = ((b.*(x.member)).load(std::memory_order_relaxed) != 0u);
      }
    }
    for (auto& x : ints) {
      if (x.cur != x.prev) {
        (b.*(x.member)).store(static_cast<uint32_t>(std::max(0, x.cur)), std::memory_order_relaxed);
        x.prev = x.cur;
      } else {
        x.cur = x.prev = static_cast<int>((b.*(x.member)).load(std::memory_order_relaxed));
      }
    }
    for (auto& x : floats) {
      if (std::fabs(x.cur - x.prev) > 1e-6f) {
        (b.*(x.member)).store(x.cur, std::memory_order_relaxed);
        x.prev = x.cur;
      } else {
        x.cur = x.prev = (b.*(x.member)).load(std::memory_order_relaxed);
      }
    }
  }

  HWND ResolveHwnd() const {
    if (!ui) return nullptr;
    auto res = ui->GetNativeWindow();
    if (!res) return nullptr;
    if (res->type == rex::NativeWindow::Type::kWin32 && res->window) {
      return static_cast<HWND>(res->window);
    }
    return nullptr;
  }
};

WorkbenchState& GetWb() {
  static WorkbenchState wb;
  return wb;
}

bool WaitForPixelProbe(uint64_t seq, AcfaPixelProbeResult& out, uint32_t timeout_ms = 400) {
  const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
  while (std::chrono::steady_clock::now() < deadline) {
    if (InvokeTryReadPixelProbe(out) && out.seq >= seq) {
      return true;
    }
    Sleep(4);
  }
  return false;
}

fss::ipc::PixelInfo BuildPixelInfo(int x, int y, const AcfaPixelProbeResult* probe,
                                   const rex::gpu::AcfaPixelHistoryResult* hist = nullptr) {
  fss::ipc::PixelInfo info;
  info.x = x;
  info.y = y;

  if (AcfaFoundationBridge* b = GetBridge()) {
    const uint32_t dv = b->debug_view.load(std::memory_order_relaxed);
    const uint32_t sh = b->shadow_filter_mode.load(std::memory_order_relaxed);
    const uint32_t up = b->upscaler_backend.load(std::memory_order_relaxed);
    char pbuf[192];
    std::snprintf(pbuf, sizeof(pbuf), "AcfaFoundation (View=%u, Shadow=%s, Upscaler=%s, NormClass=%s)",
                  dv, ShadowFilterName(sh), UpscalerBackendName(up),
                  probe ? NormalClassName(probe->normal_class) : "N/A");
    info.pass_name = pbuf;
  }

  if (probe && probe->valid) {
    info.ok = true;
    info.linear_z = probe->linear_z;
    info.depth = (probe->has_depth && probe->linear_z < 60000.0f) ? 1.0f : 0.0f;
    for (int i = 0; i < 3; ++i) {
      info.world_pos[i] = probe->world_pos[i];
      info.normal[i] = probe->world_normal[i];
    }
    for (int i = 0; i < 4; ++i) {
      info.color[i] = probe->albedo[i];
    }
    info.draw_id = static_cast<uint32_t>(probe->frame_id & 0xFFFFFFFFu);
  } else {
    info.ok = false;
    info.error = "GPU pixel probe timed out (not in 3D scene or LinearZ/GBuf inactive)";
  }

  if (hist && hist->valid && hist->hit_count > 0u) {
    info.ok = true;
    const auto& last = hist->hits[hist->hit_count - 1u];
    info.draw_id = last.draw_id;
    char hbuf[32];
    std::snprintf(hbuf, sizeof(hbuf), "0x%016llX", static_cast<unsigned long long>(last.vs_hash));
    info.vs_hash = hbuf;
    std::snprintf(hbuf, sizeof(hbuf), "0x%016llX", static_cast<unsigned long long>(last.ps_hash));
    info.ps_hash = hbuf;
    info.shader_hash = info.ps_hash;
    info.bound_textures = last.bound_textures;

    std::ostringstream hoss;
    hoss << "[";
    for (uint32_t i = 0; i < hist->hit_count; ++i) {
      if (i) hoss << ",";
      const auto& d = hist->hits[i];
      char vsb[32], psb[32];
      std::snprintf(vsb, sizeof(vsb), "0x%016llX", static_cast<unsigned long long>(d.vs_hash));
      std::snprintf(psb, sizeof(psb), "0x%016llX", static_cast<unsigned long long>(d.ps_hash));
      hoss << "{\"draw\":" << d.draw_id << ",\"rt\":\"" << d.rt_w << "x" << d.rt_h
           << "\",\"vs\":\"" << vsb << "\",\"ps\":\"" << psb
           << "\",\"tex\":\"" << fss::ipc::detail::JsonEscape(d.bound_textures) << "\"}";
    }
    hoss << "]";
    info.pixel_history_json = hoss.str();
  }
  return info;
}

constexpr const char* kAcfaShaderSlots[] = {
    "acfa_debug_view_cs",
    "acfa_linear_z_hiz_cs",
    "acfa_gtao_trace_cs",
    "acfa_gtao_trace_gi_cs",
    "acfa_gtao_blur_cs",
    "acfa_gtao_blur_v_cs",
    "acfa_gtao_composite_cs",
    "acfa_gtao_composite_inplace_cs",
    "acfa_contact_shadow_cs",
    "acfa_gi_inject_cs",
    "acfa_gi_csm_seed_cs",
    "acfa_gi_hash_resolve_cs",
    "acfa_gi_gather_cs",
    "acfa_gi_temporal_cs",
    "acfa_gi_blur_h_cs",
    "acfa_gi_blur_v_cs",
    "acfa_volfog_inject_cs",
    "acfa_volfog_integrate_cs",
    "acfa_volfog_composite_cs",
    "acfa_froxel_inject_cs",
    "acfa_froxel_integrate_cs",
    "acfa_froxel_sample_cs",
    "acfa_image_grade_cs",
    "acfa_image_grade_inplace_cs",
    "acfa_sharpen_cas_cs",
    "acfa_sharpen_intelligent_cs",
    "acfa_shadow_mask_cs",
    "acfa_rubicon_aa_prep_cs",
    "acfa_rubicon_aa_resolve_cs",
    "acfa_smaa_edges_cs",
    "acfa_smaa_weights_cs",
    "acfa_smaa_blend_cs",
};

}  // namespace

void StartWorkbenchIpc(rex::ui::IUISystem& ui) {
  auto& wb = GetWb();
  bool expected = false;
  if (!wb.running.compare_exchange_strong(expected, true)) return;
  wb.ui = &ui;

  if (AcfaFoundationBridge* b = GetBridge()) {
    wb.PullFromBridge(*b);
  }

  fss::ipc::Start("acfa", "DX12-ReXGlue");
  fss::ipc::InstallCrashHandler(GetCrashesDirectory().string(), []() -> std::string {
    if (AcfaFoundationBridge* b = GetBridge()) {
      char buf[256];
      std::snprintf(buf, sizeof(buf),
                    "{\"cam\":[%.1f,%.1f,%.1f],\"shadow_mode\":%u,\"upscaler\":%u,\"debug_view\":%u}",
                    b->volfog_cam_x.load(std::memory_order_relaxed),
                    b->volfog_cam_y.load(std::memory_order_relaxed),
                    b->volfog_cam_z.load(std::memory_order_relaxed),
                    b->shadow_filter_mode.load(std::memory_order_relaxed),
                    b->upscaler_backend.load(std::memory_order_relaxed),
                    b->debug_view.load(std::memory_order_relaxed));
      return buf;
    }
    return "{}";
  });
  if (AcfaFoundationBridge* b = GetBridge()) {
    b->gpu_crash_cb.store(
        [](uint32_t hr, const char* summary, const char* dred_json) {
          fss::ipc::WriteCrashBundle("GPU_TDR", hr, summary ? summary : "D3D12 device removed",
                                     dred_json ? dred_json : "{}");
        },
        std::memory_order_release);
  }

  for (auto& x : wb.bools) fss::ipc::RegisterBool(x.name, &x.cur, x.desc);
  for (auto& x : wb.ints) fss::ipc::RegisterInt(x.name, &x.cur, x.min_v, x.max_v, x.desc);
  for (auto& x : wb.floats) fss::ipc::RegisterFloat(x.name, &x.cur, x.min_v, x.max_v, x.desc);

  auto hot_reload_cb = [](const std::string& slot, const std::vector<uint8_t>& bytes,
                          const std::string& /*entry*/,
                          const std::string& /*profile*/) -> fss::ipc::ShaderReloadResult {
    fss::ipc::ShaderReloadResult res;
    AcfaFoundationBridge* b = GetBridge();
    if (!b) {
      res.ok = false;
      res.message = "AcfaFoundationBridge not loaded yet";
      return res;
    }
    const uint64_t seq = InvokeSubmitShaderReload(slot.c_str(), bytes.data(), bytes.size());
    if (seq == 0) {
      res.ok = false;
      res.message = "Shader bytecode rejected (empty or >256 KiB, or D3D12 DLL not ready)";
      return res;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(1500);
    AcfaShaderReloadStatus st = {};
    while (std::chrono::steady_clock::now() < deadline) {
      if (InvokeTryReadShaderReloadStatus(seq, st)) {
        res.ok = st.ok;
        res.message = st.message;
        return res;
      }
      Sleep(5);
    }
    res.ok = false;
    res.message = "Timed out waiting for AcfaRenderFoundation::OnSwapComposite() to swap PSO";
    return res;
  };
  for (const char* slot_name : kAcfaShaderSlots) {
    fss::ipc::RegisterShaderSlot(slot_name, hot_reload_cb);
  }

  fss::ipc::RegisterFrameCaptureCallback([](const std::string& /*target*/,
                                            const std::string& out_path) {
    fss::ipc::FrameCaptureResult r;
    auto& state = GetWb();
    const uint64_t idx = state.capture_counter.fetch_add(1) + 1;
    const std::filesystem::path dest =
        out_path.empty() ? (GetPinsDirectory() / ("frame_" + std::to_string(idx) + ".png"))
                         : std::filesystem::path(out_path);

    std::string err;
    uint32_t w = 0, h = 0;
    if (!CaptureWindowToPng(state.ResolveHwnd(), dest, w, h, err)) {
      r.ok = false;
      r.error = err;
      return r;
    }
    r.ok = true;
    r.path = dest.string();
    r.width = w;
    r.height = h;
    r.format = "PNG";

    if (AcfaFoundationBridge* b = GetBridge()) {
      float vp[16] = {};
      if (TryReadCpuCameraVp(*b, vp)) {
        r.has_inv_view_proj = Invert4x4(vp, r.inv_view_proj);
      }
    }
    return r;
  });

  fss::ipc::RegisterPixelInspector([](int x, int y) {
    auto& state = GetWb();
    HWND hwnd = state.ResolveHwnd();
    int w = 1280, h = 720;
    if (hwnd && IsWindow(hwnd)) {
      RECT rc = {};
      if (GetClientRect(hwnd, &rc) && (rc.right - rc.left) > 0 && (rc.bottom - rc.top) > 0) {
        w = rc.right - rc.left;
        h = rc.bottom - rc.top;
      }
    }
    const float u = std::clamp((static_cast<float>(x) + 0.5f) / static_cast<float>(w), 0.0f, 1.0f);
    const float v = std::clamp((static_cast<float>(y) + 0.5f) / static_cast<float>(h), 0.0f, 1.0f);
    const uint64_t seq = RequestLivePixelProbeUv(u, v);
    const uint64_t hseq = RequestPixelHistoryUv(u, v);
    AcfaPixelProbeResult probe = {};
    rex::gpu::AcfaPixelHistoryResult hist = {};
    const bool ok = (seq != 0) && WaitForPixelProbe(seq, probe, 400);
    const bool hok = (hseq != 0) && WaitForPixelHistory(hseq, hist, 400);
    return BuildPixelInfo(x, y, ok ? &probe : nullptr, hok ? &hist : nullptr);
  });

  wb.sync_thread = std::thread([] {
    auto& state = GetWb();
    while (state.running.load(std::memory_order_acquire)) {
      if (AcfaFoundationBridge* b = GetBridge()) {
        state.SyncBidirectional(*b);

        const uint64_t fi = b->frame_index.load(std::memory_order_relaxed);
        if (fi != state.last_timing_frame &&
            b->perf_profiler_valid.load(std::memory_order_relaxed) != 0u) {
          state.last_timing_frame = fi;
          fss::ipc::RecordPassTiming("Total GPU", b->gpu_frame_ms_avg.load(std::memory_order_relaxed));
          fss::ipc::RecordPassTiming("Engine GPU", b->perf_engine_total_ms.load(std::memory_order_relaxed));
          fss::ipc::RecordPassTiming("FX GPU", b->perf_fx_total_ms.load(std::memory_order_relaxed));
          fss::ipc::RecordPassTiming("CPU Frame", b->perf_cpu_frame_ms.load(std::memory_order_relaxed));
          fss::ipc::RecordPassTiming("CPU Fence Wait", b->perf_cpu_fence_wait_ms.load(std::memory_order_relaxed));
          for (uint32_t i = 0; i < rex::gpu::kAcfaPerfPassCount; ++i) {
            const float avg = b->perf_pass_avg_ms[i].load(std::memory_order_relaxed);
            if (avg > 0.0005f) {
              fss::ipc::RecordPassTiming(rex::gpu::AcfaPerfPassName(i), avg);
            }
          }
        }
      }
      fss::ipc::PumpOnRenderThread();
      Sleep(16);
    }
  });

  REXSYS_INFO("FSS GPU Workbench IPC started on \\\\.\\pipe\\fss_gpu_ipc_acfa");
}

void StopWorkbenchIpc() {
  auto& wb = GetWb();
  if (!wb.running.exchange(false)) return;
  if (wb.sync_thread.joinable()) wb.sync_thread.join();
  fss::ipc::Stop();
  wb.ui = nullptr;
}

bool IsWorkbenchIpcRunning() noexcept {
  return GetWb().running.load(std::memory_order_acquire);
}

uint64_t RequestLivePixelProbeUv(float u, float v) noexcept {
  return InvokeRequestPixelProbe(std::clamp(u, 0.0f, 1.0f), std::clamp(v, 0.0f, 1.0f));
}

bool TryReadLivePixelProbe(AcfaPixelProbeResult& out) noexcept {
  return InvokeTryReadPixelProbe(out);
}

PinArtifactSubmissionResult SubmitPinArtifact(int center_x, int center_y, int radius,
                                              int viewport_w, int viewport_h,
                                              const std::string& user_note,
                                              const AcfaPixelProbeResult* preprobed) {
  PinArtifactSubmissionResult out;
  auto& wb = GetWb();
  AcfaFoundationBridge* b = GetBridge();

  const uint64_t pin_num = wb.pin_counter.fetch_add(1) + 1;
  const auto png_path = GetPinsDirectory() / ("pin_" + std::to_string(pin_num) + ".png");

  std::string cap_err;
  uint32_t cap_w = 0, cap_h = 0;
  const bool cap_ok = CaptureWindowToPng(wb.ResolveHwnd(), png_path, cap_w, cap_h, cap_err, true,
                                         center_x, center_y, radius, viewport_w, viewport_h);

  AcfaPixelProbeResult probe = {};
  rex::gpu::AcfaPixelHistoryResult hist = {};
  bool have_probe = false;
  bool have_hist = false;
  const float pin_u = (viewport_w > 0) ? std::clamp((static_cast<float>(center_x) + 0.5f) / static_cast<float>(viewport_w), 0.0f, 1.0f) : 0.5f;
  const float pin_v = (viewport_h > 0) ? std::clamp((static_cast<float>(center_y) + 0.5f) / static_cast<float>(viewport_h), 0.0f, 1.0f) : 0.5f;
  const uint64_t hseq = RequestPixelHistoryUv(pin_u, pin_v);
  if (preprobed && preprobed->valid) {
    probe = *preprobed;
    have_probe = true;
  } else if (viewport_w > 0 && viewport_h > 0) {
    const uint64_t seq = RequestLivePixelProbeUv(pin_u, pin_v);
    have_probe = (seq != 0) && WaitForPixelProbe(seq, probe, 250);
  }

  // Option A: capture 5-frame 256x256 temporal strip around pin while GPU pixel history runs!
  const auto strip_path = GetPinsDirectory() / ("pin_" + std::to_string(pin_num) + "_temporal.png");
  double flicker_mean = 0.0, flicker_max = 0.0;
  const bool strip_ok = CaptureTemporalStrip(wb.ResolveHwnd(), strip_path, center_x, center_y,
                                             viewport_w, viewport_h, flicker_mean, flicker_max);
  have_hist = (hseq != 0) && WaitForPixelHistory(hseq, hist, 350);

  std::ostringstream note_oss;
  note_oss << (user_note.empty() ? "(no note)" : user_note);
  if (b) {
    char cbuf[384];
    std::snprintf(
        cbuf, sizeof(cbuf),
        " | Cam=(%.1f,%.1f,%.1f) FOV=%.1fdeg Near=%.2f Far=%.0f RevZ=%u"
        " | Sun=(%.2f,%.2f,%.2f) Splits=[%.0f,%.0f,%.0f,%.0f] Shadow=%s"
        " | Upscaler=%s GI=%u GTAO=%u VolFog=%u SynthN=%u",
        b->volfog_cam_x.load(std::memory_order_relaxed),
        b->volfog_cam_y.load(std::memory_order_relaxed),
        b->volfog_cam_z.load(std::memory_order_relaxed),
        b->auto_vfov_deg.load(std::memory_order_relaxed),
        b->auto_near.load(std::memory_order_relaxed),
        b->auto_far.load(std::memory_order_relaxed),
        b->detected_reversed_z.load(std::memory_order_relaxed),
        b->sun_dir_world_x.load(std::memory_order_relaxed),
        b->sun_dir_world_y.load(std::memory_order_relaxed),
        b->sun_dir_world_z.load(std::memory_order_relaxed),
        b->shadow_active_split0.load(std::memory_order_relaxed),
        b->shadow_active_split1.load(std::memory_order_relaxed),
        b->shadow_active_split2.load(std::memory_order_relaxed),
        b->shadow_active_split3.load(std::memory_order_relaxed),
        ShadowFilterName(b->shadow_filter_mode.load(std::memory_order_relaxed)),
        UpscalerBackendName(b->upscaler_backend.load(std::memory_order_relaxed)),
        b->gi_enabled.load(std::memory_order_relaxed),
        b->gtao_enabled.load(std::memory_order_relaxed),
        b->volfog_enabled.load(std::memory_order_relaxed),
        b->synth_normal_enabled.load(std::memory_order_relaxed));
    note_oss << cbuf;
    if (have_probe && probe.has_gbuf) {
      char gbuf_str[128];
      std::snprintf(gbuf_str, sizeof(gbuf_str), " | Albedo=(%.2f,%.2f,%.2f) NormClass=%s",
                    probe.albedo[0], probe.albedo[1], probe.albedo[2],
                    NormalClassName(probe.normal_class));
      note_oss << gbuf_str;
    }
  }

  fss::ipc::Annotation ann;
  ann.x = center_x;
  ann.y = center_y;
  ann.radius = radius;
  ann.note = note_oss.str();
  ann.screenshot_path = cap_ok ? png_path.string() : "";
  if (strip_ok) {
    ann.temporal_strip_path = strip_path.string();
    ann.temporal_flicker_mean = flicker_mean;
    ann.temporal_flicker_max = flicker_max;
  }
  ann.pixel = BuildPixelInfo(center_x, center_y, have_probe ? &probe : nullptr,
                             have_hist ? &hist : nullptr);

  out.pin_id = fss::ipc::PushAnnotation(std::move(ann));
  out.ok = true;
  out.screenshot_path = cap_ok ? png_path.string() : "";
  out.summary = cap_ok ? ("Pinned #" + std::to_string(out.pin_id) + " -> " + png_path.filename().string())
                       : ("Pinned #" + std::to_string(out.pin_id) + " (no screenshot: " + cap_err + ")");
  REXSYS_INFO("FSS GPU Workbench (ACFA): {}", out.summary);
  return out;
}

}  // namespace acfa

#else

namespace acfa {
void StartWorkbenchIpc(rex::ui::IUISystem&) {}
void StopWorkbenchIpc() {}
bool IsWorkbenchIpcRunning() noexcept { return false; }
uint64_t RequestLivePixelProbeUv(float, float) noexcept { return 0; }
bool TryReadLivePixelProbe(rex::gpu::AcfaPixelProbeResult&) noexcept { return false; }
PinArtifactSubmissionResult SubmitPinArtifact(int, int, int, int, int, const std::string&,
                                              const rex::gpu::AcfaPixelProbeResult*) {
  return {};
}
}  // namespace acfa

#endif
