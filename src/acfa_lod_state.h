#pragma once

#include <atomic>
#include <cstdint>

namespace acfa {

// Live-toggleable Mesh LOD / Pop-In override state shared between acfa_hooks.cpp
// (guest PPC detours on sub_8254EDF8 and sub_8254EF80) and acfa_debug_ui.cpp
// (F6 Debug UI controls + INI persistence).
struct MeshLodState {
  // Mode A: Force highest-detail mesh LOD (LOD 0, with null-LOD0 fallback to
  // lowest existing LOD 1..3) and disable distance pop-out on main & reflection
  // passes (model slots 0 and 1).
  std::atomic<uint32_t> disable_mesh_lod{1u};

  // Mode C: Force highest-detail shadow caster LOD (LOD 0, with null-LOD0
  // fallback) and disable shadow-slot distance pop-out (model slot 3).
  std::atomic<uint32_t> disable_shadow_lod{1u};

  // Per-frame telemetry (accumulated in hooks, snapshotted once/frame in sub_82717A98).
  std::atomic<uint32_t> main_override_calls{0u};
  std::atomic<uint32_t> shadow_override_calls{0u};
  std::atomic<uint32_t> fallback_non_lod0_calls{0u};

  std::atomic<uint32_t> main_override_last_frame{0u};
  std::atomic<uint32_t> shadow_override_last_frame{0u};
  std::atomic<uint32_t> fallback_non_lod0_last_frame{0u};
};

MeshLodState& GetMeshLodState();

}  // namespace acfa
