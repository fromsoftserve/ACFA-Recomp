#include "gpu_probe.h"

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <dxgi.h>
#include <windows.h>

#include <string>

namespace acfa_launcher {
namespace {

std::string WideToUtf8(const wchar_t* wide) {
  if (!wide || wide[0] == L'\0') {
    return {};
  }
  const int needed = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
  if (needed <= 1) {
    return {};
  }
  std::string out(static_cast<std::size_t>(needed - 1), '\0');
  WideCharToMultiByte(CP_UTF8, 0, wide, -1, out.data(), needed - 1, nullptr, nullptr);
  return out;
}

}  // namespace

GpuAdapterInfo ProbePrimaryGpu() {
  GpuAdapterInfo best;
  IDXGIFactory1* factory = nullptr;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory))) || !factory) {
    return best;
  }

  for (UINT i = 0;; ++i) {
    IDXGIAdapter1* adapter = nullptr;
    if (factory->EnumAdapters1(i, &adapter) == DXGI_ERROR_NOT_FOUND || !adapter) {
      break;
    }
    DXGI_ADAPTER_DESC1 desc{};
    if (SUCCEEDED(adapter->GetDesc1(&desc))) {
      if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) == 0) {
        const uint64_t vram_mb =
            static_cast<uint64_t>(desc.DedicatedVideoMemory) / (1024ULL * 1024ULL);
        if (!best.valid || vram_mb > best.dedicated_vram_mb) {
          best.name = WideToUtf8(desc.Description);
          best.dedicated_vram_mb = vram_mb;
          best.vendor_id = static_cast<uint32_t>(desc.VendorId);
          best.valid = true;
        }
      }
    }
    adapter->Release();
  }

  factory->Release();
  return best;
}

AaMode RecommendAutoSsaaStep(ResolutionScale base_res,
                             uint64_t dedicated_vram_mb,
                             int calibrated_step) {
  if (calibrated_step == 1) {
    return AaMode::kSsaa125x;
  }
  if (calibrated_step == 2) {
    return AaMode::kSsaa150x;
  }
  if (calibrated_step == 3) {
    return AaMode::kSsaa200x;
  }

  if (dedicated_vram_mb >= 12000ULL) {
    switch (base_res) {
      case ResolutionScale::k720p_1x:
      case ResolutionScale::k800p_SteamDeck:
      case ResolutionScale::k900p_1_25x:
      case ResolutionScale::k1080p_1_5x:
        return AaMode::kSsaa200x;
      case ResolutionScale::k1440p_2x:
        return AaMode::kSsaa150x;
      case ResolutionScale::k2160p_3x:
        return AaMode::kSsaa125x;
    }
  }
  if (dedicated_vram_mb >= 7500ULL) {
    switch (base_res) {
      case ResolutionScale::k720p_1x:
      case ResolutionScale::k800p_SteamDeck:
      case ResolutionScale::k900p_1_25x:
      case ResolutionScale::k1080p_1_5x:
        return AaMode::kSsaa150x;
      case ResolutionScale::k1440p_2x:
      case ResolutionScale::k2160p_3x:
        return AaMode::kSsaa125x;
    }
  }
  return AaMode::kSsaa125x;
}

}  // namespace acfa_launcher
