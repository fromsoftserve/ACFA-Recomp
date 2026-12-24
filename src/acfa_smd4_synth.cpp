#include "acfa_smd4_synth.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string>
#include <string_view>

namespace acfa {
namespace {

inline uint16_t ReadBE16(const uint8_t* p) noexcept {
  return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) |
                               static_cast<uint16_t>(p[1]));
}

inline int16_t ReadBES16(const uint8_t* p) noexcept {
  return static_cast<int16_t>(ReadBE16(p));
}

inline uint32_t ReadBE32(const uint8_t* p) noexcept {
  return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
         (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline float ReadBEF32(const uint8_t* p) noexcept {
  const uint32_t u = ReadBE32(p);
  float f = 0.0f;
  std::memcpy(&f, &u, sizeof(f));
  return f;
}

inline void WriteBE16(uint8_t* p, uint16_t v) noexcept {
  p[0] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  p[1] = static_cast<uint8_t>(v & 0xFFu);
}

inline void WriteBES16(uint8_t* p, int16_t v) noexcept {
  WriteBE16(p, static_cast<uint16_t>(v));
}

inline void WriteBE32(uint8_t* p, uint32_t v) noexcept {
  p[0] = static_cast<uint8_t>((v >> 24) & 0xFFu);
  p[1] = static_cast<uint8_t>((v >> 16) & 0xFFu);
  p[2] = static_cast<uint8_t>((v >> 8) & 0xFFu);
  p[3] = static_cast<uint8_t>(v & 0xFFu);
}

inline void WriteBEF32(uint8_t* p, float f) noexcept {
  uint32_t u = 0;
  std::memcpy(&u, &f, sizeof(u));
  WriteBE32(p, u);
}

inline size_t AlignUp(size_t v, size_t align) noexcept {
  return (v + align - 1u) & ~(align - 1u);
}

std::string ReadCStringBounded(const uint8_t* base, size_t limit, uint32_t off,
                               size_t max_len = 256) {
  if (off == 0 || off >= limit) {
    return {};
  }
  const size_t avail = std::min(limit - off, max_len);
  size_t len = 0;
  while (len < avail && base[off + len] != 0) {
    ++len;
  }
  return std::string(reinterpret_cast<const char*>(base + off), len);
}

bool IsTranslucentMtd(std::string_view mtd_path) {
  // Extract basename after last '/' or '\\'
  size_t slash = mtd_path.find_last_of("/\\");
  std::string_view base = (slash == std::string_view::npos) ? mtd_path : mtd_path.substr(slash + 1);
  std::string lower;
  lower.reserve(base.size());
  for (char c : base) {
    lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  return lower.find("alpha") != std::string::npos || lower.find("blend") != std::string::npos ||
         lower.find("water") != std::string::npos || lower.find("nolight") != std::string::npos;
}

struct MaterialLayoutInfo {
  bool translucent = false;
  int pos_off = 0;
  int rigid_bone_byte_off = -1;  // Offset of NORMAL.w (BYTE4N) or BONEINDICES byte 0
};

MaterialLayoutInfo ParseMaterialInfo(const uint8_t* flv, uint32_t data_off, uint32_t mat_off) {
  MaterialLayoutInfo info{};
  if (mat_off + 0x20u > data_off) {
    return info;
  }
  const uint32_t mtd_off = ReadBE32(flv + mat_off + 0x04u);
  if (mtd_off > 0 && mtd_off < data_off) {
    const std::string mtd = ReadCStringBounded(flv, data_off, mtd_off);
    info.translucent = IsTranslucentMtd(mtd);
  }

  // Parse FLVER0 vdesc layout table from mat + 0x14:
  //   layout_hdr: u32 count, u32 offset -> layout_table[0] -> u32 layout_off, u16 elem_cnt, u16 stride
  //   Or directly: mat+0x14 points to { u32 count, u32 list_off }, where list_off has
  //   { u32 layout_off_or_count, ... } -> elements of 16 bytes:
  //     +0x00 u32 unk0, +0x04 u32 struct_off, +0x08 u32 type, +0x0C u32 semantic
  // Note: AC:FA FLVER0 v0x12/v0x14 layout header at mat+0x14:
  //   +0x00: u32 layout_count (usually 1)
  //   +0x04: u32 layout_off_table
  //   at layout_off_table: u32 first_layout_off (e.g. 0x07e1)
  //   at first_layout_off: u16 elem_count, u16 stride, 12B pad, then elem_count * 16B:
  //     u32 unk0, u32 offset, u32 type, u32 semantic (verified on o1210.flv!)
  const uint32_t lhdr_off = ReadBE32(flv + mat_off + 0x14u);
  if (lhdr_off > 0 && lhdr_off + 8u <= data_off) {
    const uint32_t lcnt = ReadBE32(flv + lhdr_off + 0u);
    const uint32_t ltbl = ReadBE32(flv + lhdr_off + 4u);
    if (lcnt >= 1u && lcnt <= 8u && ltbl > 0 && ltbl + 4u <= data_off) {
      const uint32_t layout_off = ReadBE32(flv + ltbl);
      if (layout_off > 0 && layout_off + 16u <= data_off) {
        const uint16_t elem_cnt = ReadBE16(flv + layout_off + 0u);
        const uint16_t stride = ReadBE16(flv + layout_off + 2u);
        if (elem_cnt >= 1u && elem_cnt <= 16u && stride >= 12u &&
            layout_off + 16u + static_cast<size_t>(elem_cnt) * 16u <= data_off) {
          for (uint16_t ei = 0; ei < elem_cnt; ++ei) {
            const uint32_t eo = layout_off + 16u + static_cast<uint32_t>(ei) * 16u;
            const uint32_t voff = ReadBE32(flv + eo + 4u);
            const uint32_t vtype = ReadBE32(flv + eo + 8u);
            const uint32_t vsem = ReadBE32(flv + eo + 12u);
            if (vsem == 0u && vtype == 2u && voff + 12u <= stride) {
              info.pos_off = static_cast<int>(voff);
            } else if (vsem == 2u && voff < stride) {
              // Explicit BONEINDICES (takes priority over NORMAL.w)
              info.rigid_bone_byte_off = static_cast<int>(voff);
            } else if (vsem == 3u && (vtype == 0x12u || vtype == 0x13u) && voff < stride &&
                       info.rigid_bone_byte_off < 0) {
              // NORMAL packed BYTE4N/UBYTE4N: big-endian byte 0 (w) holds rigid bone slot index
              info.rigid_bone_byte_off = static_cast<int>(voff);
            }
          }
        }
      }
    }
  }
  return info;
}

uint32_t CountRealStripTriangles(const uint8_t* ib_be16, uint32_t icnt) noexcept {
  if (icnt < 3u) {
    return 0u;
  }
  uint32_t tris = 0u;
  for (uint32_t i = 0; i + 2u < icnt; ++i) {
    const uint16_t a = ReadBE16(ib_be16 + i * 2u);
    const uint16_t b = ReadBE16(ib_be16 + (i + 1u) * 2u);
    const uint16_t c = ReadBE16(ib_be16 + (i + 2u) * 2u);
    if (a == 0xFFFFu || b == 0xFFFFu || c == 0xFFFFu) {
      continue;
    }
    if (a == b || b == c || a == c) {
      continue;
    }
    ++tris;
  }
  return tris;
}

struct InputMesh {
  uint32_t icnt = 0;
  uint32_t vcnt = 0;
  uint32_t stride = 0;
  uint32_t ib_sz = 0;
  uint32_t ib_off = 0;
  uint32_t vb_sz = 0;
  uint32_t vb_off = 0;
  int pos_off = 0;
  int rigid_bone_byte_off = -1;
  int16_t bones[28]{};
  uint32_t active_bone_count = 0;
  uint32_t out_ib_off = 0;
  uint32_t out_vb_off = 0;
  uint32_t out_vb_sz = 0;
};

}  // namespace

bool SynthesizeSmd4FromFlver0(const uint8_t* flv, size_t max_bytes,
                              const Smd4SynthOptions& opts, Smd4SynthResult& out) {
  out = {};
  if (!flv || max_bytes < 0x80u) {
    return false;
  }
  // Magic: "FLVER\0" + endian 'B'
  if (std::memcmp(flv, "FLVER\0", 6) != 0 || flv[6] != 'B') {
    return false;
  }
  const uint32_t ver = ReadBE32(flv + 0x08u);
  if (ver != 0x12u && ver != 0x14u) {
    return false;
  }
  const uint32_t data_off = ReadBE32(flv + 0x0Cu);
  const uint32_t data_sz = ReadBE32(flv + 0x10u);
  const uint32_t dum_cnt = ReadBE32(flv + 0x14u);
  const uint32_t mat_cnt = ReadBE32(flv + 0x18u);
  const uint32_t bone_cnt = ReadBE32(flv + 0x1Cu);
  const uint32_t mesh_cnt = ReadBE32(flv + 0x20u);

  if (data_off < 0x80u || data_sz == 0u || mesh_cnt == 0u || mesh_cnt > 1024u ||
      mat_cnt > 1024u || bone_cnt > 1024u || dum_cnt > 2048u) {
    return false;
  }
  const size_t total_flv_size = static_cast<size_t>(data_off) + static_cast<size_t>(data_sz);
  if (total_flv_size > max_bytes || total_flv_size > (64u * 1024u * 1024u)) {
    return false;
  }

  // Verified across 5,932/5,932 map.bnd + 1,088/1,088 obj.bnd FLVER0s:
  // Header=0x80, Dummy=0x40, Material=0x20, Bone=0x80, Mesh=0x64.
  constexpr size_t kDummyStride = 0x40u;
  constexpr size_t kMatStride = 0x20u;
  constexpr size_t kBoneStride = 0x80u;
  constexpr size_t kMeshStride = 0x64u;

  const size_t mats_off = 0x80u + static_cast<size_t>(dum_cnt) * kDummyStride;
  const size_t bones_off = mats_off + static_cast<size_t>(mat_cnt) * kMatStride;
  const size_t meshes_off = bones_off + static_cast<size_t>(bone_cnt) * kBoneStride;
  if (meshes_off + static_cast<size_t>(mesh_cnt) * kMeshStride > data_off) {
    return false;
  }

  // Parse material translucency & vertex layout descriptors.
  std::vector<MaterialLayoutInfo> materials(mat_cnt);
  for (uint32_t mi = 0; mi < mat_cnt; ++mi) {
    materials[mi] =
        ParseMaterialInfo(flv, data_off, static_cast<uint32_t>(mats_off + mi * kMatStride));
  }

  const bool is_multibone = (bone_cnt > 1u);
  if (is_multibone && !opts.allow_multibone_rigid) {
    return false;
  }

  // Collect valid opaque rigid meshes.
  std::vector<InputMesh> kept_meshes;
  kept_meshes.reserve(mesh_cnt);
  uint32_t total_real_tris = 0u;
  uint32_t total_strip_tris = 0u;

  for (uint32_t mi = 0; mi < mesh_cnt; ++mi) {
    const uint8_t* m = flv + meshes_off + static_cast<size_t>(mi) * kMeshStride;
    const uint8_t dyn = m[0];
    const uint8_t mat_idx = m[1];
    // m[2] is FLVER0 backface_cull; retail SMD4 always uses mat[0]=0 (single-sided), cull=1.
    const uint32_t icnt = ReadBE32(m + 0x04u);
    const uint32_t vcnt = ReadBE32(m + 0x08u);
    const uint32_t ib_sz = ReadBE32(m + 0x48u);
    const uint32_t ib_off = ReadBE32(m + 0x4Cu);
    const uint32_t vb_sz = ReadBE32(m + 0x50u);
    const uint32_t vb_off = ReadBE32(m + 0x54u);

    if (dyn != 0u) {
      ++out.skipped_skinned;
      continue;
    }
    if (mat_idx < mat_cnt && opts.filter_translucent_mtd && materials[mat_idx].translucent) {
      ++out.skipped_translucent;
      continue;
    }
    if (icnt < 3u || icnt > 65535u || vcnt == 0u || ib_sz != icnt * 2u) {
      continue;
    }
    if ((vb_sz % vcnt) != 0u) {
      continue;
    }
    const uint32_t stride = vb_sz / vcnt;
    if (stride < 12u) {
      continue;
    }
    if (static_cast<size_t>(ib_off) + ib_sz > data_sz ||
        static_cast<size_t>(vb_off) + vb_sz > data_sz) {
      continue;
    }

    const int pos_off = (mat_idx < mat_cnt) ? materials[mat_idx].pos_off : 0;
    if (pos_off < 0 || static_cast<uint32_t>(pos_off) + 12u > stride) {
      continue;
    }

    InputMesh im{};
    im.icnt = icnt;
    im.vcnt = vcnt;
    im.stride = stride;
    im.ib_sz = ib_sz;
    im.ib_off = ib_off;
    im.vb_sz = vb_sz;
    im.vb_off = vb_off;
    im.pos_off = pos_off;
    im.rigid_bone_byte_off = (mat_idx < mat_cnt) ? materials[mat_idx].rigid_bone_byte_off : -1;

    for (int k = 0; k < 28; ++k) {
      im.bones[k] = -1;
    }
    if (!is_multibone) {
      im.bones[0] = 0;
      im.active_bone_count = 1u;
    } else {
      // FLVER0 mesh bone table starts at +0x10 (28 x s16), verified 1:1 with retail SMD4!
      uint32_t active = 0u;
      for (int k = 0; k < 28; ++k) {
        const int16_t b = ReadBES16(m + 0x10u + static_cast<size_t>(k) * 2u);
        if (b < 0 || static_cast<uint32_t>(b) >= bone_cnt) {
          break;
        }
        im.bones[active++] = b;
      }
      if (active == 0u) {
        im.bones[0] = 0;
        active = 1u;
      }
      im.active_bone_count = active;
    }

    total_real_tris += CountRealStripTriangles(flv + data_off + ib_off, icnt);
    total_strip_tris += (icnt - 2u);
    kept_meshes.push_back(im);
  }

  if (kept_meshes.empty()) {
    return false;
  }

  const uint32_t out_mat_cnt = 1u;
  const uint32_t out_bone_cnt = std::max(bone_cnt, 1u);
  const uint32_t out_mesh_cnt = static_cast<uint32_t>(kept_meshes.size());

  const size_t hdr_end = 96u + static_cast<size_t>(out_mat_cnt) * 36u +
                         static_cast<size_t>(out_bone_cnt) * 144u +
                         static_cast<size_t>(out_mesh_cnt) * 80u;
  const size_t out_data_off = AlignUp(hdr_end, 32u);

  // Lay out IB & VB in SMD4 data section (32-byte aligned blocks).
  size_t cursor = 0u;
  for (auto& im : kept_meshes) {
    cursor = AlignUp(cursor, 32u);
    im.out_ib_off = static_cast<uint32_t>(cursor);
    cursor += im.ib_sz;

    cursor = AlignUp(cursor, 32u);
    im.out_vb_off = static_cast<uint32_t>(cursor);
    im.out_vb_sz = im.vcnt * 16u;
    cursor += im.out_vb_sz;
  }
  const size_t out_data_sz = AlignUp(cursor, 32u);
  const size_t total_out_sz = out_data_off + out_data_sz;

  out.smd_bytes.assign(total_out_sz, 0u);
  uint8_t* dst = out.smd_bytes.data();

  // ---- 1. 96-byte SMD4 Header (exact match to retail m0010_s.smd / o1210_s.smd) ----
  std::memcpy(dst + 0x00u, "SMD4", 4);
  WriteBE32(dst + 0x04u, 0x00040001u);
  WriteBE32(dst + 0x08u, static_cast<uint32_t>(out_data_off));
  WriteBE32(dst + 0x0Cu, static_cast<uint32_t>(out_data_sz));
  WriteBE32(dst + 0x10u, out_mat_cnt);
  WriteBE32(dst + 0x14u, out_bone_cnt);
  WriteBE32(dst + 0x18u, out_mesh_cnt);
  WriteBE32(dst + 0x1Cu, out_mesh_cnt);  // vb_count (1 VB per fmt=0 mesh; never hardcode 1u)
  // Copy FLVER0 header bbox_min (+0x28..+0x33) & bbox_max (+0x34..+0x3F) verbatim
  std::memcpy(dst + 0x20u, flv + 0x28u, 24u);
  WriteBE32(dst + 0x38u, total_real_tris);
  WriteBE32(dst + 0x3Cu, total_strip_tris);

  // ---- 2. Material[0] (36 bytes, all zero -> mat[0] = 0 = single-sided, NEVER CULL_NONE) ----
  size_t pos = 96u + static_cast<size_t>(out_mat_cnt) * 36u;

  // ---- 3. Bones (out_bone_cnt * 144 bytes) ----
  const float hdr_bmin[3] = {ReadBEF32(flv + 0x28u), ReadBEF32(flv + 0x2Cu),
                             ReadBEF32(flv + 0x30u)};
  const float hdr_bmax[3] = {ReadBEF32(flv + 0x34u), ReadBEF32(flv + 0x38u),
                             ReadBEF32(flv + 0x3Cu)};

  for (uint32_t bi = 0; bi < out_bone_cnt; ++bi) {
    uint8_t* db = dst + pos + static_cast<size_t>(bi) * 144u;
    if (bi < bone_cnt) {
      const uint8_t* sb = flv + bones_off + static_cast<size_t>(bi) * kBoneStride;
      // Inline 32-byte bone name at +0x00
      const uint32_t name_off = ReadBE32(sb + 0x0Cu);
      const std::string bname = ReadCStringBounded(flv, data_off, name_off, 31u);
      if (!bname.empty()) {
        std::memcpy(db + 0x00u, bname.data(), std::min<size_t>(bname.size(), 31u));
      }
      // Translation (+0x20), Rotation (+0x2C), Scale (+0x38)
      std::memcpy(db + 0x20u, sb + 0x00u, 12u);
      std::memcpy(db + 0x2Cu, sb + 0x10u, 12u);
      const float sx = ReadBEF32(sb + 0x20u);
      const float sy = ReadBEF32(sb + 0x24u);
      const float sz = ReadBEF32(sb + 0x28u);
      if (sx == 0.0f && sy == 0.0f && sz == 0.0f) {
        WriteBEF32(db + 0x38u, 1.0f);
        WriteBEF32(db + 0x3Cu, 1.0f);
        WriteBEF32(db + 0x40u, 1.0f);
      } else {
        std::memcpy(db + 0x38u, sb + 0x20u, 12u);
      }
      // BBox min (+0x44) & max (+0x50); fallback to FLVER0 header bbox if degenerate on 1-bone
      const float bmin_x = ReadBEF32(sb + 0x30u);
      const float bmax_x = ReadBEF32(sb + 0x40u);
      if (!is_multibone && bmin_x >= bmax_x) {
        for (int c = 0; c < 3; ++c) {
          WriteBEF32(db + 0x44u + c * 4u, hdr_bmin[c]);
          WriteBEF32(db + 0x50u + c * 4u, hdr_bmax[c]);
        }
      } else {
        std::memcpy(db + 0x44u, sb + 0x30u, 12u);
        std::memcpy(db + 0x50u, sb + 0x40u, 12u);
      }
      // Hierarchy indices: parent (+0x5C), first_child (+0x5E), next_sib (+0x60), prev_sib (+0x62)
      WriteBES16(db + 0x5Cu, ReadBES16(sb + 0x1Cu));
      WriteBES16(db + 0x5Eu, ReadBES16(sb + 0x1Eu));
      WriteBES16(db + 0x60u, ReadBES16(sb + 0x2Cu));
      WriteBES16(db + 0x62u, ReadBES16(sb + 0x2Eu));
    } else {
      WriteBEF32(db + 0x38u, 1.0f);
      WriteBEF32(db + 0x3Cu, 1.0f);
      WriteBEF32(db + 0x40u, 1.0f);
      for (int c = 0; c < 3; ++c) {
        WriteBEF32(db + 0x44u + c * 4u, hdr_bmin[c]);
        WriteBEF32(db + 0x50u + c * 4u, hdr_bmax[c]);
      }
      WriteBES16(db + 0x5Cu, -1);
      WriteBES16(db + 0x5Eu, -1);
      WriteBES16(db + 0x60u, -1);
      WriteBES16(db + 0x62u, -1);
    }
    // Tail padding (+0x70..+0x8F) = 0xFF (matches retail SMD4 byte-for-byte)
    std::memset(db + 0x70u, 0xFF, 0x20u);
  }
  pos += static_cast<size_t>(out_bone_cnt) * 144u;

  // ---- 4. Meshes (out_mesh_cnt * 80 bytes) + Data Buffers ----
  for (uint32_t mi = 0; mi < out_mesh_cnt; ++mi) {
    const auto& im = kept_meshes[mi];
    uint8_t* dm = dst + pos + static_cast<size_t>(mi) * 80u;
    dm[0] = 0u;  // fmt = 0 (rigid 16B float3 + u16 bone_slot)
    dm[1] = 0u;  // mat = 0 (single-sided)
    dm[2] = 1u;  // cull = 1 (retail shadow front-face cull)
    dm[3] = 0u;
    WriteBE16(dm + 0x04u, static_cast<uint16_t>(im.icnt));
    WriteBE16(dm + 0x06u, 0u);
    for (int k = 0; k < 28; ++k) {
      WriteBES16(dm + 0x08u + static_cast<size_t>(k) * 2u, im.bones[k]);
    }
    WriteBE32(dm + 0x40u, im.ib_sz);
    WriteBE32(dm + 0x44u, im.out_ib_off);
    WriteBE32(dm + 0x48u, im.out_vb_sz);
    WriteBE32(dm + 0x4Cu, im.out_vb_off);

    // Copy IB verbatim (BE u16 triangle strip with 0xFFFF restart)
    std::memcpy(dst + out_data_off + im.out_ib_off, flv + data_off + im.ib_off, im.ib_sz);

    // Pack 16-byte VB: BE float3 pos + BE u16 bone_slot + u16 0
    const uint8_t* src_vb = flv + data_off + im.vb_off;
    uint8_t* dst_vb = dst + out_data_off + im.out_vb_off;
    const bool read_vtx_bone = is_multibone && im.active_bone_count > 1u &&
                               im.rigid_bone_byte_off >= 0 &&
                               static_cast<uint32_t>(im.rigid_bone_byte_off) < im.stride;
    for (uint32_t vi = 0; vi < im.vcnt; ++vi) {
      const uint8_t* sv = src_vb + static_cast<size_t>(vi) * im.stride;
      uint8_t* dv = dst_vb + static_cast<size_t>(vi) * 16u;
      std::memcpy(dv, sv + im.pos_off, 12u);
      uint16_t bone_slot = 0u;
      if (read_vtx_bone) {
        const uint8_t raw_b = sv[im.rigid_bone_byte_off];
        if (raw_b < im.active_bone_count) {
          bone_slot = raw_b;
        }
      }
      WriteBE16(dv + 12u, bone_slot);
      WriteBE16(dv + 14u, 0u);
    }
  }

  out.mesh_count = out_mesh_cnt;
  out.bone_count = out_bone_cnt;
  out.opaque_tri_count = total_real_tris;
  out.is_multibone = is_multibone;
  return true;
}

}  // namespace acfa
