#pragma once

#include <cstdint>
#include <string>

#include <rex/gpu/acfa_foundation_bridge.h>

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace acfa {

struct PinArtifactSubmissionResult {
  bool ok = false;
  uint64_t pin_id = 0;
  std::string screenshot_path;
  std::string summary;
};

void StartWorkbenchIpc(rex::ui::IUISystem& ui);
void StopWorkbenchIpc();
bool IsWorkbenchIpcRunning() noexcept;

uint64_t RequestLivePixelProbeUv(float u, float v) noexcept;
bool TryReadLivePixelProbe(rex::gpu::AcfaPixelProbeResult& out) noexcept;

PinArtifactSubmissionResult SubmitPinArtifact(
    int center_x, int center_y, int radius, int viewport_w, int viewport_h,
    const std::string& user_note,
    const rex::gpu::AcfaPixelProbeResult* preprobed = nullptr);

}  // namespace acfa
