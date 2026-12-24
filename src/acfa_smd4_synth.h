#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace acfa {

struct Smd4SynthOptions {
  // Skip translucent / non-shadow-casting materials (alpha, blend, water, nolight).
  bool filter_translucent_mtd = true;
  // Support multi-bone rigid FLVER0 meshes (bone_cnt > 1, dyn == 0) by copying the
  // FLVER0 bone hierarchy and extracting per-vertex bone slot indices from NORMAL.w.
  bool allow_multibone_rigid = true;
};

struct Smd4SynthResult {
  std::vector<uint8_t> smd_bytes;
  uint32_t mesh_count = 0;
  uint32_t bone_count = 0;
  uint32_t opaque_tri_count = 0;
  uint32_t skipped_translucent = 0;
  uint32_t skipped_skinned = 0;
  bool is_multibone = false;
};

// Synthesizes a retail-identical AC:FA SMD4 (v0x00040001) single-sided shadow mesh
// from an in-memory big-endian FLVER0 (v0x12 / v0x14) buffer.
//
// All 686 map + 276 object retail *_s.smd files use:
//   - mat[0] = 0 (single-sided, NEVER D3DCULL_NONE -> zero self-shadow acne flicker)
//   - mesh.fmt = 0 (16-byte vertex: BE float3 pos + BE u16 bone_slot + u16 0)
//   - mesh.cull = 1 (identical front-face-culled shadow rasterizer state as retail)
//   - Identical triangle-strip winding order to FLVER0 (0xFFFF strip restart).
//
// Returns true iff at least one valid opaque mesh was emitted into out.smd_bytes.
bool SynthesizeSmd4FromFlver0(const uint8_t* flv, size_t max_bytes,
                              const Smd4SynthOptions& opts, Smd4SynthResult& out);

}  // namespace acfa
