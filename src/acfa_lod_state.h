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

// Live-toggleable All-FLVER Map & Object Shadow Casting state (Gate 1 MSB IsShadowSrc
// promotion + Gate 2 runtime FLVER0 -> SMD4 single-sided shadow mesh synthesis).
struct MapShadowState {
  // Master toggle: promotes MapPieces (and optionally Objects) in Gate 1 and
  // synthesizes single-sided SMD4 shadow meshes for models lacking slot 3.
  // Can be toggled LIVE in-mission for instant A/B comparison of promoted casters.
  std::atomic<uint32_t> enable_all_map_shadows{1u};

  // Include MSB Objects (part_type == 1: cranes, destructible towers, props)
  // alongside MapPieces (part_type == 0).
  std::atomic<uint32_t> enable_object_shadows{1u};

  // Optional: when a retail *_s.smd already exists in slot 3 but has < 25% of the
  // FLVER0's opaque triangles (e.g. heavily stripped Xbox 360 hallway shadows like m060),
  // replace it with the full synthesized SMD4 on load.
  std::atomic<uint32_t> replace_sparse_retail_smd{0u};

  // Optional: also set IsShadowDest (bit 0x0020) on promoted parts so non-receiving
  // map pieces can receive shadows too (takes effect on mission load).
  std::atomic<uint32_t> promote_shadow_receiver{0u};

  // Cumulative load-time telemetry (reset on map/mission reload isn't required;
  // displays lifetime counts since launch + live promoted set size).
  std::atomic<uint32_t> promoted_map_parts{0u};
  std::atomic<uint32_t> promoted_obj_parts{0u};
  std::atomic<uint32_t> synth_models{0u};
  std::atomic<uint32_t> synth_lods{0u};
  std::atomic<uint32_t> synth_meshes{0u};
  std::atomic<uint32_t> synth_multibone_models{0u};
  std::atomic<uint32_t> replaced_sparse_smds{0u};
  std::atomic<uint32_t> skipped_translucent_meshes{0u};
  std::atomic<uint32_t> skipped_skinned_meshes{0u};
  std::atomic<uint32_t> synth_failures{0u};
};

MapShadowState& GetMapShadowState();

}  // namespace acfa
