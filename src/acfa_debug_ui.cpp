#include "acfa_debug_ui.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <memory>

#include <imgui.h>
#include <rex/gpu/acfa_foundation_bridge.h>
#include <rex/input_keys.h>
#include <rex/ui/ui_system.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace acfa {
namespace {

using rex::gpu::AcfaFoundationBridge;

constexpr std::array<const char*, AcfaFoundationBridge::kDebugViewCount> kDebugViewNames = {
    "0: Final (Off)",
    "1: Linear Depth",
    "2: Normals",
    "3: 3D World Grid",
    "4: Motion Vectors",
    "5: Shadow Maps",
    "6: Scene Color",
    "7: Raw Depth",
    "8: Raw Bitmask GTAO",
    "9: Blurred Bitmask GTAO",
    "10: GTAO Split Wipe",
};

constexpr std::array<const char*, 3> kDepthZModeNames = {
    "Auto",
    "Force Reversed-Z",
    "Force Standard-Z",
};

AcfaFoundationBridge* GetBridge() {
#ifdef _WIN32
  static AcfaFoundationBridge* cached = nullptr;
  if (cached) {
    return cached;
  }
  HMODULE module = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
  if (!module) {
    return nullptr;
  }
  auto* proc = reinterpret_cast<rex::gpu::AcfaGetFoundationBridgeFn>(
      GetProcAddress(module, "AcfaGetFoundationBridge"));
  if (!proc) {
    return nullptr;
  }
  cached = proc();
  return cached;
#else
  return nullptr;
#endif
}

class AcfaDebugPanelOverlay final : public rex::ui::DialogBase {
 public:
  bool WantsExclusiveInput() const override { return false; }

  bool Draw(ImGuiIO& /*io*/) override {
    bool open = true;
    ImGui::SetNextWindowSize(ImVec2(360.0f, 480.0f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("AC:FA Phase 2 Foundation (F6)", &open)) {
      ImGui::End();
      return open;
    }

    AcfaFoundationBridge* bridge = GetBridge();
    if (!bridge) {
      ImGui::TextColored(ImVec4(1.0f, 0.7f, 0.2f, 1.0f), "D3D12 Foundation: Not loaded");
      ImGui::TextDisabled("Waiting for rexgpu-xenos-d3d12.dll...");
      ImGui::End();
      return open;
    }

    const bool active = bridge->foundation_active.load(std::memory_order_relaxed) != 0;
    if (active) {
      ImGui::TextColored(ImVec4(0.3f, 1.0f, 0.4f, 1.0f), "D3D12 Foundation: Active");
    } else {
      ImGui::TextColored(ImVec4(1.0f, 0.85f, 0.3f, 1.0f), "Waiting for first frame...");
    }

    ImGui::Separator();

    // Debug View selector + F8 hint
    int debug_view = static_cast<int>(bridge->debug_view.load(std::memory_order_relaxed));
    if (debug_view < 0 || debug_view >= static_cast<int>(AcfaFoundationBridge::kDebugViewCount)) {
      debug_view = 0;
    }
    if (ImGui::Combo("Debug View", &debug_view, kDebugViewNames.data(),
                     static_cast<int>(kDebugViewNames.size()))) {
      bridge->debug_view.store(static_cast<uint32_t>(debug_view), std::memory_order_relaxed);
      if (debug_view == 10 && bridge->split_pos.load(std::memory_order_relaxed) >= 0.99f) {
        bridge->split_pos.store(0.5f, std::memory_order_relaxed);
      }
    }
    ImGui::SameLine();
    ImGui::TextDisabled("(F8 to cycle)");

    // Split wipe slider
    float split_pos = bridge->split_pos.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Split Wipe", &split_pos, 0.0f, 1.0f, "%.2f")) {
      bridge->split_pos.store(split_pos, std::memory_order_relaxed);
    }

    ImGui::Separator();

    // Bitmask GTAO (Effect #1)
    if (ImGui::CollapsingHeader("Bitmask GTAO (Effect #1)", ImGuiTreeNodeFlags_DefaultOpen)) {
      bool gtao_enabled = bridge->gtao_enabled.load(std::memory_order_relaxed) != 0;
      if (ImGui::Checkbox("Enable Bitmask GTAO", &gtao_enabled)) {
        bridge->gtao_enabled.store(gtao_enabled ? 1u : 0u, std::memory_order_relaxed);
      }
      float gtao_strength = bridge->gtao_strength.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Strength", &gtao_strength, 0.0f, 2.0f, "%.2f")) {
        bridge->gtao_strength.store(gtao_strength, std::memory_order_relaxed);
      }
      float gtao_power = bridge->gtao_power.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Power", &gtao_power, 0.5f, 3.0f, "%.2f")) {
        bridge->gtao_power.store(gtao_power, std::memory_order_relaxed);
      }
      float gtao_radius = bridge->gtao_radius.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Radius (m)", &gtao_radius, 0.3f, 8.0f, "%.2f")) {
        bridge->gtao_radius.store(gtao_radius, std::memory_order_relaxed);
      }
      float gtao_distance_scale = bridge->gtao_distance_scale.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Dist Scale", &gtao_distance_scale, 0.0f, 0.10f, "%.3f")) {
        bridge->gtao_distance_scale.store(gtao_distance_scale, std::memory_order_relaxed);
      }
      float gtao_thickness = bridge->gtao_thickness.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Thickness", &gtao_thickness, 0.1f, 1.0f, "%.2f")) {
        bridge->gtao_thickness.store(gtao_thickness, std::memory_order_relaxed);
      }
      float gtao_multi_bounce = bridge->gtao_multi_bounce.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Multi-Bounce", &gtao_multi_bounce, 0.0f, 1.0f, "%.2f")) {
        bridge->gtao_multi_bounce.store(gtao_multi_bounce, std::memory_order_relaxed);
      }
      float gtao_emissive_protect = bridge->gtao_emissive_protect.load(std::memory_order_relaxed);
      if (ImGui::SliderFloat("Emissive Protect", &gtao_emissive_protect, 0.05f, 2.0f, "%.2f")) {
        bridge->gtao_emissive_protect.store(gtao_emissive_protect, std::memory_order_relaxed);
      }
      int gtao_slices = static_cast<int>(bridge->gtao_slices.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Slices", &gtao_slices, 1, 3)) {
        bridge->gtao_slices.store(static_cast<uint32_t>(gtao_slices), std::memory_order_relaxed);
      }
      int gtao_steps = static_cast<int>(bridge->gtao_steps.load(std::memory_order_relaxed));
      if (ImGui::SliderInt("Steps", &gtao_steps, 4, 8)) {
        bridge->gtao_steps.store(static_cast<uint32_t>(gtao_steps), std::memory_order_relaxed);
      }
      const bool gtao_applied = bridge->gtao_applied_this_frame.load(std::memory_order_relaxed) != 0;
      const uint32_t gtao_w = bridge->gtao_width.load(std::memory_order_relaxed);
      const uint32_t gtao_h = bridge->gtao_height.load(std::memory_order_relaxed);
      if (gtao_applied) {
        ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f), "GTAO: Applied (%ux%u)", gtao_w,
                           gtao_h);
      } else {
        ImGui::TextDisabled("GTAO: Idle");
      }
    }

    ImGui::Separator();

    // Depth Z Mode + live auto-detect readout
    int depth_mode = static_cast<int>(bridge->depth_reversed_mode.load(std::memory_order_relaxed));
    if (depth_mode < 0 || depth_mode >= static_cast<int>(kDepthZModeNames.size())) {
      depth_mode = 0;
    }
    if (ImGui::Combo("Depth Z Mode", &depth_mode, kDepthZModeNames.data(),
                     static_cast<int>(kDepthZModeNames.size()))) {
      bridge->depth_reversed_mode.store(static_cast<uint32_t>(depth_mode),
                                        std::memory_order_relaxed);
    }
    const bool detected_reversed =
        bridge->detected_reversed_z.load(std::memory_order_relaxed) != 0;
    ImGui::Text("Auto-Detected Z: %s", detected_reversed ? "Reversed-Z" : "Standard-Z");

    // Near / Far / Vis Scale
    bool auto_planes = bridge->auto_camera_planes.load(std::memory_order_relaxed) != 0;
    if (ImGui::Checkbox("Auto Camera Planes", &auto_planes)) {
      bridge->auto_camera_planes.store(auto_planes ? 1u : 0u, std::memory_order_relaxed);
    }
    const bool pair_locked = bridge->camera_pair_locked.load(std::memory_order_relaxed) != 0;
    const float auto_near = bridge->auto_near.load(std::memory_order_relaxed);
    const float auto_far = bridge->auto_far.load(std::memory_order_relaxed);
    const float auto_vfov = bridge->auto_vfov_deg.load(std::memory_order_relaxed);
    const uint32_t locked_reg = bridge->active_matrix_reg.load(std::memory_order_relaxed);
    if (pair_locked) {
      ImGui::TextColored(ImVec4(0.35f, 1.0f, 0.45f, 1.0f),
                         "Locked: c%u | Near %.2f | Far %.0f | VFOV %.1f", locked_reg, auto_near,
                         auto_far, auto_vfov);
    } else {
      ImGui::TextDisabled("Unlocked | Near %.2f | Far %.0f | VFOV %.1f", auto_near, auto_far,
                          auto_vfov);
    }

    float depth_near = bridge->depth_near.load(std::memory_order_relaxed);
    if (ImGui::DragFloat("Near", &depth_near, 0.05f, 0.01f, 100.0f, "%.2f")) {
      bridge->depth_near.store(depth_near, std::memory_order_relaxed);
    }
    float depth_far = bridge->depth_far.load(std::memory_order_relaxed);
    if (ImGui::DragFloat("Far", &depth_far, 10.0f, 1.0f, 100000.0f, "%.1f")) {
      bridge->depth_far.store(depth_far, std::memory_order_relaxed);
    }
    float vis_scale = bridge->depth_vis_scale.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Vis Scale", &vis_scale, 1.0f, 2000.0f, "%.1f",
                           ImGuiSliderFlags_Logarithmic)) {
      bridge->depth_vis_scale.store(vis_scale, std::memory_order_relaxed);
    }

    bool decode_7e3 = bridge->decode_scene_7e3.load(std::memory_order_relaxed) != 0;
    if (ImGui::Checkbox("Decode 7e3 HDR (View 6)", &decode_7e3)) {
      bridge->decode_scene_7e3.store(decode_7e3 ? 1u : 0u, std::memory_order_relaxed);
    }
    float shadow_contrast = bridge->shadow_contrast.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Shadow Contrast", &shadow_contrast, 1.0f, 100.0f, "%.1f")) {
      bridge->shadow_contrast.store(shadow_contrast, std::memory_order_relaxed);
    }

    ImGui::Separator();

    // 3D Grid / Camera Matrix
    ImGui::TextUnformatted("3D Grid / Camera Matrix");
    const uint32_t cand_count = bridge->matrix_candidate_count.load(std::memory_order_relaxed);
    const int max_cand = cand_count > 0 ? static_cast<int>(cand_count - 1) : 0;
    int cand_idx = static_cast<int>(bridge->matrix_candidate_index.load(std::memory_order_relaxed));
    cand_idx = std::clamp(cand_idx, 0, max_cand);
    if (ImGui::SliderInt("Matrix Candidate", &cand_idx, 0, max_cand)) {
      bridge->matrix_candidate_index.store(static_cast<uint32_t>(cand_idx),
                                           std::memory_order_relaxed);
    }
    const uint32_t active_reg = bridge->active_matrix_reg.load(std::memory_order_relaxed);
    const bool active_valid = bridge->active_matrix_valid.load(std::memory_order_relaxed) != 0;
    ImGui::Text("Active Matrix: VS c%u (%s, %u candidates)", active_reg,
                active_valid ? "Valid" : "None", cand_count);

    bool transpose = bridge->matrix_transpose.load(std::memory_order_relaxed) != 0;
    if (ImGui::Checkbox("Transpose Matrix", &transpose)) {
      bridge->matrix_transpose.store(transpose ? 1u : 0u, std::memory_order_relaxed);
    }

    float grid_scale = bridge->grid_scale.load(std::memory_order_relaxed);
    if (ImGui::SliderFloat("Grid Scale", &grid_scale, 0.5f, 200.0f, "%.1f",
                           ImGuiSliderFlags_Logarithmic)) {
      bridge->grid_scale.store(grid_scale, std::memory_order_relaxed);
    }

    ImGui::Separator();

    // Frame dump trigger
    if (ImGui::Button("Dump Frame Passes (F9)")) {
      bridge->request_frame_dump.store(1u, std::memory_order_relaxed);
    }
    const uint32_t dumps_written = bridge->dump_completed_count.load(std::memory_order_relaxed);
    ImGui::Text("Dumps written: %u (out/acfa_frame_dump.txt)", dumps_written);

    ImGui::Separator();

    // Live Telemetry
    if (ImGui::CollapsingHeader("Live Telemetry", ImGuiTreeNodeFlags_DefaultOpen)) {
      const uint64_t frame_idx = bridge->frame_index.load(std::memory_order_relaxed);
      const uint32_t draws = bridge->draws_this_frame.load(std::memory_order_relaxed);
      const uint32_t resolves = bridge->resolves_this_frame.load(std::memory_order_relaxed);
      const uint32_t depth_addr = bridge->scene_depth_addr.load(std::memory_order_relaxed);
      const uint32_t depth_w = bridge->scene_depth_w.load(std::memory_order_relaxed);
      const uint32_t depth_h = bridge->scene_depth_h.load(std::memory_order_relaxed);
      const uint32_t depth_fmt = bridge->scene_depth_fmt.load(std::memory_order_relaxed);
      const uint32_t color_addr = bridge->scene_color_addr.load(std::memory_order_relaxed);
      const uint32_t color_w = bridge->scene_color_w.load(std::memory_order_relaxed);
      const uint32_t color_h = bridge->scene_color_h.load(std::memory_order_relaxed);
      const uint32_t color_fmt = bridge->scene_color_fmt.load(std::memory_order_relaxed);
      const uint32_t s0_addr = bridge->shadow0_addr.load(std::memory_order_relaxed);
      const uint32_t s0_w = bridge->shadow0_w.load(std::memory_order_relaxed);
      const uint32_t s0_h = bridge->shadow0_h.load(std::memory_order_relaxed);
      const uint32_t s1_addr = bridge->shadow1_addr.load(std::memory_order_relaxed);
      const uint32_t s1_w = bridge->shadow1_w.load(std::memory_order_relaxed);
      const uint32_t s1_h = bridge->shadow1_h.load(std::memory_order_relaxed);

      ImGui::Text("Frame #: %llu", static_cast<unsigned long long>(frame_idx));
      ImGui::Text("Draws / Resolves: %u / %u", draws, resolves);
      ImGui::Text("Scene Depth: 0x%08X %ux%u fmt %u", depth_addr, depth_w, depth_h, depth_fmt);
      ImGui::Text("Scene Color: 0x%08X %ux%u fmt %u", color_addr, color_w, color_h, color_fmt);
      ImGui::Text("Shadow 0: 0x%08X %ux%u", s0_addr, s0_w, s0_h);
      ImGui::Text("Shadow 1: 0x%08X %ux%u", s1_addr, s1_w, s1_h);
    }

    ImGui::End();
    return open;
  }
};

class AcfaDebugViewCyclerOverlay final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& /*io*/) override { return false; }

  bool OnToggle() override {
    if (AcfaFoundationBridge* bridge = GetBridge()) {
      const uint32_t cur = bridge->debug_view.load(std::memory_order_relaxed);
      const uint32_t next = (cur + 1u) % AcfaFoundationBridge::kDebugViewCount;
      bridge->debug_view.store(next, std::memory_order_relaxed);
    }
    return true;
  }
};

class AcfaFrameDumperOverlay final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& /*io*/) override { return false; }

  bool OnToggle() override {
    if (AcfaFoundationBridge* bridge = GetBridge()) {
      bridge->request_frame_dump.store(1u, std::memory_order_relaxed);
    }
    return true;
  }
};

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugPanelOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaDebugPanelOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaDebugViewCyclerOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaDebugViewCyclerOverlay>();
}

std::unique_ptr<rex::ui::IDialog> CreateAcfaFrameDumperOverlay(rex::ui::IUISystem& /*ui*/) {
  return std::make_unique<AcfaFrameDumperOverlay>();
}

}  // namespace

rex::Result<void> RegisterAcfaDebugOverlays(rex::ui::IUISystem& ui) {
  static constexpr std::array<rex::ui::OverlayConfig, 3> kOverlays = {{
      {"acfa_debug", {rex::VirtualKey::kF6}, &CreateAcfaDebugPanelOverlay},
      {"acfa_debug_view_cycle", {rex::VirtualKey::kF8}, &CreateAcfaDebugViewCyclerOverlay},
      {"acfa_frame_dump", {rex::VirtualKey::kF9}, &CreateAcfaFrameDumperOverlay},
  }};
  return ui.AddOverlays(kOverlays);
}

}  // namespace acfa
