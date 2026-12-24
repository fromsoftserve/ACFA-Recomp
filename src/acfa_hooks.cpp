// acfa - ReXGlue Recompiled Project

#include "acfa_lod_state.h"
#include "acfa_smd4_synth.h"
#include "generated/default/acfa_funcs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <unordered_set>
#include <rex/gpu/acfa_foundation_bridge.h>
#include <rex/logging/log_category.h>
#include <rex/memory/endian.h>
#include <rex/ppc/call.h>
#include <rex/ppc/hook.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#endif

namespace {

rex::gpu::AcfaFoundationBridge* GetBridge() {
#ifdef _WIN32
  static rex::gpu::AcfaFoundationBridge* cached = nullptr;
  if (cached) {
    return cached;
  }
  HMODULE module = GetModuleHandleW(L"rexgpu-xenos-d3d12.dll");
  if (!module) {
    module = GetModuleHandleW(L"rexgpu-xenos-d3d12rd.dll");
  }
  if (!module) {
    module = GetModuleHandleW(L"rexgpu-xenos-d3d12d.dll");
  }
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

}  // namespace

namespace acfa {

MeshLodState& GetMeshLodState() {
  static MeshLodState s_state{};
  return s_state;
}

MapShadowState& GetMapShadowState() {
  static MapShadowState s_state{};
  return s_state;
}

}  // namespace acfa

REX_DETOUR(sub_82717A98, void, (rex::u32 shadow_mgr, rex::u32 camera, rex::u32 light_dir)) {
  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  if (shadow_mgr == 0 || !frame || !frame->base) {
    original(shadow_mgr, camera, light_dir);
    return;
  }

  rex::u8* base = frame->base;
  constexpr rex::u32 kCascadeSplitsOffset = 0xC530;
  constexpr rex::u32 kFadeOffset = 0xC548;  // 0xC548 = fade_start, 0xC54C = fade_range (meters)
  constexpr rex::u32 kBiasOffset = 0xC550;
  constexpr rex::u32 kCasterExtrusionOffset = 0xC570;
  constexpr rex::u32 kCameraFarOffset = 0x48;

  float cur[5];
  for (int i = 0; i < 5; ++i) {
    cur[i] = rex::memory::load_and_swap<rex::f32>(base + shadow_mgr + kCascadeSplitsOffset + i * 4);
  }
  float cur_fade[2];
  for (int i = 0; i < 2; ++i) {
    cur_fade[i] = rex::memory::load_and_swap<rex::f32>(base + shadow_mgr + kFadeOffset + i * 4);
  }
  float cur_bias[4];
  for (int i = 0; i < 4; ++i) {
    cur_bias[i] = rex::memory::load_and_swap<rex::f32>(base + shadow_mgr + kBiasOffset + i * 4);
  }
  const float cur_extrusion =
      rex::memory::load_and_swap<rex::f32>(base + shadow_mgr + kCasterExtrusionOffset);
  const float cam_far =
      (camera != 0) ? rex::memory::load_and_swap<rex::f32>(base + camera + kCameraFarOffset)
                    : 10000.0f;

  static rex::u32 last_mgr = 0;
  static float orig_splits[5] = {};
  static float last_written[5] = {};
  static float orig_fade[2] = {};
  static float last_written_fade[2] = {};
  static float orig_bias[4] = {};
  static float last_written_bias[4] = {};
  static float orig_extrusion = 0.0f;
  static float last_written_extrusion = 0.0f;
  static bool has_written = false;

  if (shadow_mgr != last_mgr || !has_written) {
    for (int i = 0; i < 5; ++i) {
      orig_splits[i] = cur[i];
    }
    for (int i = 0; i < 2; ++i) {
      orig_fade[i] = cur_fade[i];
    }
    for (int i = 0; i < 4; ++i) {
      orig_bias[i] = cur_bias[i];
    }
    orig_extrusion = cur_extrusion;
    last_mgr = shadow_mgr;
  } else {
    for (int i = 0; i < 5; ++i) {
      if (std::fabs(cur[i] - last_written[i]) > 1e-3f) {
        orig_splits[i] = cur[i];
      }
    }
    for (int i = 0; i < 2; ++i) {
      if (std::fabs(cur_fade[i] - last_written_fade[i]) > 1e-3f) {
        orig_fade[i] = cur_fade[i];
      }
    }
    for (int i = 0; i < 4; ++i) {
      if (std::fabs(cur_bias[i] - last_written_bias[i]) > 1e-6f) {
        orig_bias[i] = cur_bias[i];
      }
    }
    if (std::fabs(cur_extrusion - last_written_extrusion) > 1e-3f) {
      orig_extrusion = cur_extrusion;
    }
  }

  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  float target[5];
  float target_fade[2];
  float target_bias[4];
  float target_ext = orig_extrusion;
  if (bridge && bridge->shadow_override_enabled.load(std::memory_order_relaxed) != 0) {
    const float scale =
        std::clamp(bridge->shadow_cascade_scale.load(std::memory_order_relaxed), 1.0f, 4.0f);
    const float c0_split_scale =
        std::clamp(bridge->shadow_c0_split_scale.load(std::memory_order_relaxed), 0.25f, 4.0f);
    const float max_dist = std::max(cam_far, 1000.0f);
    target[0] = (orig_splits[0] <= 5.0f) ? orig_splits[0]
                                         : std::min(orig_splits[0] * c0_split_scale, max_dist);
    target[1] = std::max(std::min(orig_splits[1] * c0_split_scale, max_dist), target[0]);
    for (int i = 2; i < 5; ++i) {
      target[i] = std::max(std::min(orig_splits[i] * scale, max_dist), target[i - 1]);
    }
    // Scale shadow fade start/range (0xC548/0xC54C) in proportion to splits[4] so extended
    // cascades actually draw shadows further out instead of fading at vanilla 1700m while
    // wasting Cascade 3 resolution on faded-out distant geometry.
    const float far_scale =
        (orig_splits[4] > 1.0f) ? std::clamp(target[4] / orig_splits[4], 1.0f, 4.0f) : scale;
    target_fade[0] = (orig_fade[0] > 1.0f) ? std::min(orig_fade[0] * far_scale, max_dist)
                                           : orig_fade[0];
    target_fade[1] = (orig_fade[1] > 1.0f) ? std::min(orig_fade[1] * far_scale, max_dist)
                                           : orig_fade[1];
    const float c0_scale =
        std::clamp(bridge->shadow_c0_bias_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float c1_scale =
        std::clamp(bridge->shadow_c1_bias_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float param_a_scale =
        std::clamp(bridge->shadow_param_a_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float param_b_scale =
        std::clamp(bridge->shadow_param_b_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    // Account for host shadow atlas resolution scaling (e.g. 2x -> 3840x3840 = half world texel
    // size vs 720p Xbox 360) so Cascade Dist Scale does NOT over-inflate light-space depth bias
    // and peter-pan/erase shadows on mountains and distant cliffs!
    const float res_scale =
        std::clamp(bridge->active_draw_res_scale.load(std::memory_order_relaxed), 1.0f, 4.0f);
    const float orig_c0_span = std::max(orig_splits[1] - orig_splits[0], 1.0f);
    const float active_c0_span = std::max(target[1] - target[0], 1.0f);
    const float c0_auto_bias_scale =
        std::clamp((active_c0_span / orig_c0_span) / res_scale, 1.0f, 4.0f);

    const float orig_c1_span = std::max(orig_splits[2] - orig_splits[1], 1.0f);
    const float active_c1_span = std::max(target[2] - target[1], 1.0f);
    const float c1_span_ratio = active_c1_span / orig_c1_span;
    const float c1_far_ratio = (orig_splits[2] > 1.0f) ? (target[2] / orig_splits[2]) : scale;
    const float c1_auto_bias_scale =
        std::clamp(std::max(c1_span_ratio, c1_far_ratio) / res_scale, 1.0f, 4.0f);

    float base_c0_bias = orig_bias[0];
    if (orig_bias[1] != 0.0f && (orig_bias[0] * orig_bias[1]) > 0.0f &&
        std::fabs(orig_bias[0]) > std::fabs(orig_bias[1])) {
      base_c0_bias = orig_bias[1];
    }
    target_bias[0] = base_c0_bias * c0_auto_bias_scale * c0_scale;
    target_bias[1] = orig_bias[1] * c1_auto_bias_scale * c1_scale;
    target_bias[2] = orig_bias[2] * param_a_scale;
    target_bias[3] = orig_bias[3] * param_b_scale;
    const float req_ext = bridge->shadow_caster_extrusion.load(std::memory_order_relaxed);
    target_ext = (req_ext > 1.0f) ? std::max(orig_extrusion, req_ext) : orig_extrusion;
  } else {
    for (int i = 0; i < 5; ++i) {
      target[i] = orig_splits[i];
    }
    for (int i = 0; i < 2; ++i) {
      target_fade[i] = orig_fade[i];
    }
    for (int i = 0; i < 4; ++i) {
      target_bias[i] = orig_bias[i];
    }
    target_ext = orig_extrusion;
  }

  for (int i = 0; i < 5; ++i) {
    rex::memory::store_and_swap<rex::f32>(base + shadow_mgr + kCascadeSplitsOffset + i * 4,
                                          target[i]);
    last_written[i] = target[i];
  }
  for (int i = 0; i < 2; ++i) {
    rex::memory::store_and_swap<rex::f32>(base + shadow_mgr + kFadeOffset + i * 4, target_fade[i]);
    last_written_fade[i] = target_fade[i];
  }
  for (int i = 0; i < 4; ++i) {
    rex::memory::store_and_swap<rex::f32>(base + shadow_mgr + kBiasOffset + i * 4, target_bias[i]);
    last_written_bias[i] = target_bias[i];
  }
  rex::memory::store_and_swap<rex::f32>(base + shadow_mgr + kCasterExtrusionOffset, target_ext);
  last_written_extrusion = target_ext;
  has_written = true;

  if (bridge) {
    bridge->shadow_hook_active.store(1u, std::memory_order_relaxed);
    bridge->shadow_orig_split0.store(orig_splits[0], std::memory_order_relaxed);
    bridge->shadow_orig_split1.store(orig_splits[1], std::memory_order_relaxed);
    bridge->shadow_orig_split2.store(orig_splits[2], std::memory_order_relaxed);
    bridge->shadow_orig_split3.store(orig_splits[3], std::memory_order_relaxed);
    bridge->shadow_orig_split4.store(orig_splits[4], std::memory_order_relaxed);
    bridge->shadow_active_split0.store(target[0], std::memory_order_relaxed);
    bridge->shadow_active_split1.store(target[1], std::memory_order_relaxed);
    bridge->shadow_active_split2.store(target[2], std::memory_order_relaxed);
    bridge->shadow_active_split3.store(target[3], std::memory_order_relaxed);
    bridge->shadow_active_split4.store(target[4], std::memory_order_relaxed);
    bridge->shadow_orig_c0_bias.store(orig_bias[0], std::memory_order_relaxed);
    bridge->shadow_orig_c1_bias.store(orig_bias[1], std::memory_order_relaxed);
    bridge->shadow_active_c0_bias.store(target_bias[0], std::memory_order_relaxed);
    bridge->shadow_active_c1_bias.store(target_bias[1], std::memory_order_relaxed);
    bridge->shadow_orig_param_a.store(orig_bias[2], std::memory_order_relaxed);
    bridge->shadow_orig_param_b.store(orig_bias[3], std::memory_order_relaxed);
    bridge->shadow_orig_extrusion.store(orig_extrusion, std::memory_order_relaxed);
    bridge->shadow_active_extrusion.store(target_ext, std::memory_order_relaxed);
    const rex::u32 sc_calls =
        bridge->shadow_single_cascade_calls.exchange(0u, std::memory_order_relaxed);
    bridge->shadow_single_cascade_last_frame.store(sc_calls, std::memory_order_relaxed);
    const rex::u32 culled_calls =
        bridge->shadow_caster_culled_calls.exchange(0u, std::memory_order_relaxed);
    bridge->shadow_caster_culled_last_frame.store(culled_calls, std::memory_order_relaxed);
  }

  original(shadow_mgr, camera, light_dir);

  if (bridge && camera != 0) {
    float raw_v[16]{};
    float raw_vp[16]{};
    bool all_finite = true;
    for (rex::u32 i = 0; i < 16u; ++i) {
      raw_v[i] = rex::memory::load_and_swap<rex::f32>(base + camera + 0u + i * 4u);
      raw_vp[i] = rex::memory::load_and_swap<rex::f32>(base + camera + 336u + i * 4u);
      if (!std::isfinite(raw_v[i]) || !std::isfinite(raw_vp[i]) || std::fabs(raw_v[i]) > 1e7f ||
          std::fabs(raw_vp[i]) > 1e7f) {
        all_finite = false;
        break;
      }
    }
    if (all_finite) {
      auto transpose4 = [](const float src[16], float dst[16]) {
        for (int r = 0; r < 4; ++r) {
          for (int c = 0; c < 4; ++c) {
            dst[r * 4 + c] = src[c * 4 + r];
          }
        }
      };
      auto dot3 = [](const float* a, const float* b) {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
      };
      auto check_pair = [&](const float vp[16], const float v[16]) -> bool {
        if (std::fabs(v[12]) >= 1e-2f || std::fabs(v[13]) >= 1e-2f || std::fabs(v[14]) >= 1e-2f ||
            std::fabs(v[15] - 1.0f) >= 1e-2f) {
          return false;
        }
        float max_pos = 0.0f;
        float max_neg = 0.0f;
        for (int k = 0; k < 4; ++k) {
          max_pos = std::max(max_pos, std::fabs(vp[12 + k] - v[8 + k]));
          max_neg = std::max(max_neg, std::fabs(vp[12 + k] + v[8 + k]));
        }
        if (max_pos >= 0.05f && max_neg >= 0.05f) {
          return false;
        }
        const float fx = dot3(&vp[0], &v[0]);
        const float fy = dot3(&vp[4], &v[4]);
        return (fx > 0.2f && fy > 0.2f);
      };

      float v_t[16]{};
      float vp_t[16]{};
      transpose4(raw_v, v_t);
      transpose4(raw_vp, vp_t);

      const float* chosen_vp = nullptr;
      const float* chosen_v = nullptr;
      if (check_pair(vp_t, v_t)) {
        chosen_vp = vp_t;
        chosen_v = v_t;
      } else if (check_pair(raw_vp, raw_v)) {
        chosen_vp = raw_vp;
        chosen_v = raw_v;
      }

      if (chosen_vp && chosen_v) {
        bridge->cpu_cam_seq.fetch_add(1u, std::memory_order_acq_rel);
        std::memcpy(bridge->cpu_cam_vp, chosen_vp, sizeof(float) * 16u);
        std::memcpy(bridge->cpu_cam_v, chosen_v, sizeof(float) * 16u);
        bridge->cpu_cam_valid.store(1u, std::memory_order_release);
        bridge->cpu_cam_seq.fetch_add(1u, std::memory_order_release);
      }
    }
  }
}

REX_DETOUR(sub_82716258, rex::u32, (rex::u32 shadow_mgr, rex::u32 cascade_idx)) {
  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  if (bridge && cascade_idx <= 3u) {
    bridge->shadow_single_cascade_calls.fetch_add(1u, std::memory_order_relaxed);
    if (cascade_idx == 0u &&
        bridge->shadow_force_4cascade.load(std::memory_order_relaxed) != 0) {
      return original(shadow_mgr, 4u);
    }
  }
  return original(shadow_mgr, cascade_idx);
}

REX_DETOUR(sub_827119A8, rex::u32, (rex::u32 frustum, rex::u32 mat)) {
  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  if (bridge && bridge->shadow_disable_caster_cull.load(std::memory_order_relaxed) != 0) {
    return 1u;
  }
  const rex::u32 res = original(frustum, mat);
  if (bridge && res == 0u) {
    bridge->shadow_caster_culled_calls.fetch_add(1u, std::memory_order_relaxed);
  }
  return res;
}

REX_DETOUR(sub_82716FE8, void, (rex::u32 shadow_mgr, rex::u32 mode)) {
  original(shadow_mgr, mode);

  if (mode == 0xFFFFFFFFu) {
    return;
  }

  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  if (!frame || !frame->base || !bridge) {
    return;
  }

  rex::u8* base = frame->base;
  // sub_8263EB60() returns 0x82D7F550; sub_82716FE8 adds +16 -> 0x82D7F560.
  constexpr rex::u32 kGlobalShadowConstBase = 0x82D7F560u;

  float rows[16 * 4];
  float c73[4];
  float c74[4];
  float splits[4];
  float rects[4 * 4];

  for (rex::u32 i = 0; i < 64u; ++i) {
    rows[i] = rex::memory::load_and_swap<rex::f32>(base + kGlobalShadowConstBase + 16u + i * 4u);
    if (!std::isfinite(rows[i])) {
      return;
    }
  }
  for (rex::u32 i = 0; i < 4u; ++i) {
    c73[i] = rex::memory::load_and_swap<rex::f32>(base + kGlobalShadowConstBase + 272u + i * 4u);
    c74[i] = rex::memory::load_and_swap<rex::f32>(base + kGlobalShadowConstBase + 288u + i * 4u);
    splits[i] = rex::memory::load_and_swap<rex::f32>(base + kGlobalShadowConstBase + 320u + i * 4u);
    if (!std::isfinite(c73[i]) || !std::isfinite(c74[i]) || !std::isfinite(splits[i])) {
      return;
    }
  }
  if (c74[1] <= 10.0f || splits[1] <= 1.0f || splits[2] <= splits[1]) {
    return;
  }
  for (rex::u32 i = 0; i < 16u; ++i) {
    rects[i] = rex::memory::load_and_swap<rex::f32>(base + kGlobalShadowConstBase + 336u + i * 4u);
    if (!std::isfinite(rects[i])) {
      return;
    }
  }
  for (int c = 0; c < 4; ++c) {
    const float* r = &rects[c * 4];
    if (r[0] < -0.01f || r[1] < -0.01f || r[2] > 1.01f || r[3] > 1.01f ||
        (r[2] - r[0]) < 0.20f || (r[3] - r[1]) < 0.20f) {
      return;
    }
  }

  bridge->cpu_csm_seq.fetch_add(1u, std::memory_order_acq_rel);
  std::memcpy(bridge->cpu_csm_c73, c73, sizeof(c73));
  std::memcpy(bridge->cpu_csm_c74, c74, sizeof(c74));
  std::memcpy(bridge->cpu_csm_rows, rows, sizeof(rows));
  std::memcpy(bridge->cpu_csm_splits, splits, sizeof(splits));
  std::memcpy(bridge->cpu_csm_rects, rects, sizeof(rects));
  bridge->cpu_csm_valid.store(1u, std::memory_order_release);
  bridge->cpu_csm_seq.fetch_add(1u, std::memory_order_release);
}

// Wave 1B: Main Scene Predicated Tiling Elimination (1280x720 single-tile when disable_2x_msaa=true).
// sub_82640718(tiling_mgr, r4, r5) runs each frame before queueing BeginSceneTiling/EndSceneTiling
// and before sub_82640798(tiling_mgr) queries *(entry + 48). When *(entry + 48) == 0, AC:FA uses
// its built-in untiled 1x MSAA scene path (1280x720 = 1440 tiles <= 2048 EDRAM limit).
REX_DETOUR(sub_82640718, void, (rex::u32 tiling_mgr, rex::u32 arg1, rex::u32 arg2)) {
  {
    auto& lod_state = acfa::GetMeshLodState();
    lod_state.main_override_last_frame.store(
        lod_state.main_override_calls.exchange(0u, std::memory_order_relaxed),
        std::memory_order_relaxed);
    lod_state.shadow_override_last_frame.store(
        lod_state.shadow_override_calls.exchange(0u, std::memory_order_relaxed),
        std::memory_order_relaxed);
    lod_state.fallback_non_lod0_last_frame.store(
        lod_state.fallback_non_lod0_calls.exchange(0u, std::memory_order_relaxed),
        std::memory_order_relaxed);
  }
  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  if (tiling_mgr != 0u && frame && frame->base) {
    rex::u8* base = frame->base;
    const rex::i32 idx = rex::memory::load_and_swap<rex::i32>(base + tiling_mgr + 0u);
    const rex::i32 count = rex::memory::load_and_swap<rex::i32>(base + tiling_mgr + 6160u);
    if (idx >= 0 && idx < count && idx < 16) {
      // sub_82640E80 computes entry = (tiling_mgr + 16) + idx * 384.
      const rex::u32 entry = tiling_mgr + 16u + static_cast<rex::u32>(idx) * 384u;
      static rex::i32 orig_tiling_enabled[16] = {-1, -1, -1, -1, -1, -1, -1, -1,
                                                 -1, -1, -1, -1, -1, -1, -1, -1};
      const rex::u32 cur_flag = rex::memory::load_and_swap<rex::u32>(base + entry + 48u);
      if (orig_tiling_enabled[idx] < 0 || cur_flag != 0u) {
        orig_tiling_enabled[idx] = static_cast<rex::i32>(cur_flag);
      }
      const bool want_untiled =
          bridge && (bridge->xenos_disable_2x_msaa.load(std::memory_order_relaxed) != 0u) &&
          (bridge->single_tile_enabled.load(std::memory_order_relaxed) != 0u);
      if (want_untiled) {
        if (cur_flag != 0u) {
          rex::memory::store_and_swap<rex::u32>(base + entry + 48u, 0u);
        }
        bridge->single_tile_hook_active.store(1u, std::memory_order_relaxed);
      } else {
        if (orig_tiling_enabled[idx] > 0 && cur_flag == 0u) {
          rex::memory::store_and_swap<rex::u32>(
              base + entry + 48u, static_cast<rex::u32>(orig_tiling_enabled[idx]));
        }
        if (bridge) {
          bridge->single_tile_hook_active.store(0u, std::memory_order_relaxed);
        }
      }
    }
  }
  original(tiling_mgr, arg1, arg2);
}

// Telemetry-only detour on XDK D3DDevice::BeginTiling (sub_82750D08) to verify remaining tiled passes.
REX_DETOUR(sub_82750D08, void, (PPCContext& ctx)) {
  if (rex::gpu::AcfaFoundationBridge* bridge = GetBridge()) {
    bridge->perf_begin_tiling_calls.fetch_add(1u, std::memory_order_relaxed);
    const rex::u32 num_rects = ctx.r5.u32;
    const rex::u32 p_rects = ctx.r6.u32;
    bridge->perf_begin_tiling_last_rects.store(num_rects, std::memory_order_relaxed);
    rex::ppc::detail::DetourFrame* frame = ctx.detour_frame;
    if (num_rects > 0u && p_rects != 0u && frame && frame->base) {
      rex::u8* base = frame->base;
      const rex::i32 x1 = rex::memory::load_and_swap<rex::i32>(base + p_rects + 0u);
      const rex::i32 y1 = rex::memory::load_and_swap<rex::i32>(base + p_rects + 4u);
      const rex::i32 x2 = rex::memory::load_and_swap<rex::i32>(base + p_rects + 8u);
      const rex::i32 y2 = rex::memory::load_and_swap<rex::i32>(base + p_rects + 12u);
      if (x2 > x1 && y2 > y1) {
        bridge->perf_begin_tiling_last_w.store(static_cast<rex::u32>(x2 - x1),
                                               std::memory_order_relaxed);
        bridge->perf_begin_tiling_last_h.store(static_cast<rex::u32>(y2 - y1),
                                               std::memory_order_relaxed);
      }
    }
  }
  original(ctx);
}

// Planar Water Reflection Resolution Upgrade:
// sub_822020D0 (4-slot water reflection ring pool, fmt=57) and sub_821FA690 (HDR planar reflection,
// fmt=93) both call sub_82710220(obj, 512, 288, fmt, msaa=2, edram_base=0). Upgrading guest size
// 512x288 -> 640x360 makes the host reflection target exact half rendering resolution at every
// scale (960x540 @ 1080p, 1280x720 @ 1440p, 1920x1080 @ 4K) while staying well inside the
// 2048-tile EDRAM budget (360+360 = 720 tiles).
REX_DETOUR(sub_82710220, void, (PPCContext& ctx)) {
  if (ctx.r4.u32 == 512u && ctx.r5.u32 == 288u && (ctx.r6.u32 == 93u || ctx.r6.u32 == 57u)) {
    rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
    const bool half_res =
        !bridge || (bridge->planar_reflection_half_res.load(std::memory_order_relaxed) != 0u);
    if (half_res) {
      ctx.r4.u64 = 640u;
      ctx.r5.u64 = 360u;
    }
    if (bridge) {
      bridge->planar_reflection_active_w.store(ctx.r4.u32, std::memory_order_relaxed);
      bridge->planar_reflection_active_h.store(ctx.r5.u32, std::memory_order_relaxed);
    }
  }
  original(ctx);
}

namespace {

// Resolves the lowest existing non-null LOD (0..3) drawable pointer in a model
// instance's [state=0..2][lod=0..4][slot=0..3] table (matching sub_8254E1E0 and
// sub_8254EF80: byte offset = ((state * 5 + lod + 3) * 4 + slot) * 4).
// Returns false only if inputs are out of range so the caller can defer to original().
bool ResolveHighestDetailDrawable(const rex::u8* base, rex::u32 model_inst, rex::u32 state,
                                  rex::u32 slot, acfa::MeshLodState& lod_state,
                                  rex::u32& out_lod, rex::u32& out_drawable) {
  if (!base || model_inst == 0u || model_inst > 0xFFFFFE00u || slot >= 4u) {
    return false;
  }
  if (state == 4u) {
    state = rex::memory::load_and_swap<rex::u32>(base + model_inst + 288u);
  }
  if (state >= 3u) {
    return false;
  }
  for (rex::u32 lod = 0u; lod < 4u; ++lod) {
    const rex::u32 offset = ((state * 5u + lod + 3u) * 4u + slot) * 4u;
    const rex::u32 drawable = rex::memory::load_and_swap<rex::u32>(base + model_inst + offset);
    if (drawable != 0u) {
      if (lod > 0u) {
        lod_state.fallback_non_lod0_calls.fetch_add(1u, std::memory_order_relaxed);
      }
      out_lod = lod;
      out_drawable = drawable;
      return true;
    }
  }
  out_lod = 0u;
  out_drawable = 0u;
  return true;
}

}  // namespace

// Mesh LOD & Pop-In Override (Mode A: slots 0/1 main+reflection, Mode C: slot 3 shadow).
// Uses REX_HOOK_RAW (not REX_DETOUR) for three reasons:
// 1. REX_DETOUR asserts frame.ran_original in Debug builds when returning early without calling
//    original(); REX_HOOK_RAW cleanly forwards to __imp__sub_* only when disabled/fallback.
// 2. Callers sub_8254F5D0/sub_8254F460 rely on sub_8254EDF8 preserving r4/r6, and sub_8254F148
//    relies on sub_8254EF80 preserving r4/r7; updating only ctx.r3.u64 preserves all registers.
// 3. Avoids per-model RunDetour/DetourScope overhead on the hot visibility loop.
REX_EXTERN(__imp__sub_8254EDF8);
REX_HOOK_RAW(sub_8254EDF8) {
  const rex::u32 slot = ctx.r6.u32;
  auto& lod_state = acfa::GetMeshLodState();
  const bool is_shadow = (slot == 3u);
  const bool is_main_or_refl = (slot == 0u || slot == 1u);
  const bool enabled =
      (is_shadow && lod_state.disable_shadow_lod.load(std::memory_order_relaxed) != 0u) ||
      (is_main_or_refl && lod_state.disable_mesh_lod.load(std::memory_order_relaxed) != 0u);
  if (!enabled) {
    __imp__sub_8254EDF8(ctx, base);
    return;
  }

  rex::u32 best_lod = 0u;
  rex::u32 best_drawable = 0u;
  if (!ResolveHighestDetailDrawable(base, ctx.r3.u32, 4u, slot, lod_state, best_lod,
                                    best_drawable)) {
    __imp__sub_8254EDF8(ctx, base);
    return;
  }

  if (is_shadow) {
    lod_state.shadow_override_calls.fetch_add(1u, std::memory_order_relaxed);
  } else {
    lod_state.main_override_calls.fetch_add(1u, std::memory_order_relaxed);
  }
  ctx.r3.u64 = best_lod;
}

REX_EXTERN(__imp__sub_8254EF80);
REX_HOOK_RAW(sub_8254EF80) {
  const rex::u32 slot = ctx.r6.u32;
  auto& lod_state = acfa::GetMeshLodState();
  const bool is_shadow = (slot == 3u);
  const bool is_main_or_refl = (slot == 0u || slot == 1u);
  const bool enabled =
      (is_shadow && lod_state.disable_shadow_lod.load(std::memory_order_relaxed) != 0u) ||
      (is_main_or_refl && lod_state.disable_mesh_lod.load(std::memory_order_relaxed) != 0u);
  if (!enabled) {
    __imp__sub_8254EF80(ctx, base);
    return;
  }

  rex::u32 best_lod = 0u;
  rex::u32 best_drawable = 0u;
  if (!ResolveHighestDetailDrawable(base, ctx.r3.u32, ctx.r7.u32, slot, lod_state, best_lod,
                                    best_drawable)) {
    __imp__sub_8254EF80(ctx, base);
    return;
  }

  if (is_shadow) {
    lod_state.shadow_override_calls.fetch_add(1u, std::memory_order_relaxed);
  } else {
    lod_state.main_override_calls.fetch_add(1u, std::memory_order_relaxed);
  }
  ctx.r3.u64 = best_drawable;
}

// ============================================================================
// All-FLVER Map & Object Shadow Casting (Gate 1 MSB + Gate 2 FLVER0 -> SMD4)
// ============================================================================
namespace {

std::shared_mutex g_promoted_draw_infos_mtx;
std::unordered_set<rex::u32> g_promoted_draw_infos;

struct PendingSynthSmd {
  acfa::Smd4SynthResult synth;
};

thread_local int t_model_load_depth = 0;
thread_local std::unordered_map<rex::u32, PendingSynthSmd> t_pending_smds;

struct ModelLoadScope {
  ModelLoadScope() noexcept { ++t_model_load_depth; }
  ~ModelLoadScope() noexcept {
    if (--t_model_load_depth <= 0) {
      t_model_load_depth = 0;
      t_pending_smds.clear();
    }
  }
};

// Inspects an existing slot-3 SMD4 resource's trueFaceCount (+0x38 in SMD4 header)
// for optional sparse-retail replacement (e.g., m060 stripped 152-tri hallway shadows).
bool TryReadRetailSmd4TriCount(const rex::u8* base, rex::u32 slot3_res,
                               uint32_t& out_tris) noexcept {
  if (!base || slot3_res < 0x10000u || slot3_res > 0xFFFFFE00u) {
    return false;
  }
  // smd_obj + 16 is inner SMD4 object; +40 is pointer to 96B SMD4 header ("SMD4").
  const rex::u32 hdr_ptr = rex::memory::load_and_swap<rex::u32>(base + slot3_res + 16u + 40u);
  if (hdr_ptr < 0x10000u || hdr_ptr > 0xFFFFFE00u) {
    return false;
  }
  if (std::memcmp(base + hdr_ptr, "SMD4", 4) != 0) {
    return false;
  }
  out_tris = rex::memory::load_and_swap<rex::u32>(base + hdr_ptr + 0x38u);
  return true;
}

}  // namespace

// Gate 1: MSB PARTS_PARAM_ST unpacker -> draw_info + 6 (u16 flags).
// Bit 6 (0x0040) = IsShadowSrc, Bit 5 (0x0020) = IsShadowDest,
// Bit 4 (0x0010) = vis1 (visible in main pass), Bits 14..15 (0xC000) = skybox/backdrop.
REX_DETOUR(sub_822B0AB8, void, (rex::u32 draw_info, rex::u32 msb_part)) {
  original(draw_info, msb_part);

  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  if (!frame || !frame->base || draw_info < 0x10000u || draw_info > 0xFFFFFE00u) {
    return;
  }
  rex::u8* base = frame->base;
  auto& ms = acfa::GetMapShadowState();

  const rex::u8 part_type = base[draw_info + 0u];
  rex::u16 flags = rex::memory::load_and_swap<rex::u16>(base + draw_info + 6u);

  const bool is_map_piece = (part_type == 0u);
  const bool is_object = (part_type == 1u);
  const bool want_type =
      is_map_piece || (is_object && ms.enable_object_shadows.load(std::memory_order_relaxed) != 0u);

  // Never promote invisible parts (!vis1) or skyboxes/backdrops (0xC000).
  const bool eligible = want_type && ((flags & 0x0010u) != 0u) && ((flags & 0xC000u) == 0u);
  const bool already_caster = ((flags & 0x0040u) != 0u);

  if (!eligible || already_caster) {
    // Clear stale tracking if this guest address was recycled across missions.
    std::unique_lock<std::shared_mutex> lk(g_promoted_draw_infos_mtx);
    g_promoted_draw_infos.erase(draw_info);
    return;
  }

  // Always promote at load time when enabled (or keep tracked so live A/B toggle in
  // sub_8229CD10 can flip promoted casters ON/OFF in real time without mission reload).
  if (ms.enable_all_map_shadows.load(std::memory_order_relaxed) != 0u) {
    flags |= 0x0040u;
    if (ms.promote_shadow_receiver.load(std::memory_order_relaxed) != 0u) {
      flags |= 0x0020u;
    }
    rex::memory::store_and_swap<rex::u16>(base + draw_info + 6u, flags);

    if (is_map_piece) {
      ms.promoted_map_parts.fetch_add(1u, std::memory_order_relaxed);
    } else {
      ms.promoted_obj_parts.fetch_add(1u, std::memory_order_relaxed);
    }
    std::unique_lock<std::shared_mutex> lk(g_promoted_draw_infos_mtx);
    g_promoted_draw_infos.insert(draw_info);
  }
}

// Live A/B toggle for Gate 1 promoted casters:
// When enable_all_map_shadows == 1 (default), tail-calls original with ~1ns overhead.
// When unchecked in F6, suppresses promoted draw_infos during pass_type == 3 (shadow pass)
// so you can compare vanilla vs all-FLVER shadows live without reloading the mission.
REX_EXTERN(__imp__sub_8229CD10);
REX_HOOK_RAW(sub_8229CD10) {
  auto& ms = acfa::GetMapShadowState();
  if (ms.enable_all_map_shadows.load(std::memory_order_relaxed) != 0u) {
    __imp__sub_8229CD10(ctx, base);
    return;
  }

  const rex::u32 obj = ctx.r3.u32;
  const rex::u32 render_ctx = ctx.r4.u32;
  __imp__sub_8229CD10(ctx, base);
  if (ctx.r3.u32 == 0u || obj < 0x10000u || render_ctx < 0x10000u) {
    return;
  }

  // Only inspect pass_type if this object's draw_info (obj + 320) was promoted by us.
  const rex::u32 draw_info = obj + 320u;
  bool was_promoted = false;
  {
    std::shared_lock<std::shared_mutex> lk(g_promoted_draw_infos_mtx);
    was_promoted = (g_promoted_draw_infos.find(draw_info) != g_promoted_draw_infos.end());
  }
  if (!was_promoted) {
    return;
  }

  const rex::u32 pass_info = rex::ppc::Call<rex::u32>(ctx, base, sub_821B45D0, render_ctx);
  if (pass_info >= 0x10000u && pass_info <= 0xFFFFFE00u) {
    const rex::u32 pass_type = rex::memory::load_and_swap<rex::u32>(base + pass_info + 12u);
    if (pass_type == 3u) {
      ctx.r3.u64 = 0u;
    }
  }
}

// Gate 2A: Capture raw FLVER0 bytes inside sub_825327F8 before the BND/loose loader
// frees them via sub_821D0608, synthesize single-sided SMD4, and key by slot0_res.
REX_DETOUR(sub_825327F8, rex::u32, (rex::u32 raw_flv_ptr, rex::u32 arg1, rex::u32 arg2)) {
  PendingSynthSmd pending{};
  bool have_pending = false;

  auto& ms = acfa::GetMapShadowState();
  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  if (t_model_load_depth > 0 && ms.enable_all_map_shadows.load(std::memory_order_relaxed) != 0u &&
      frame && frame->base && raw_flv_ptr >= 0x10000u && raw_flv_ptr <= 0xFFFF0000u) {
    const rex::u8* flv = frame->base + raw_flv_ptr;
    if (std::memcmp(flv, "FLVER\0", 6) == 0 && flv[6] == 'B') {
      const rex::u32 data_off = rex::memory::load_and_swap<rex::u32>(flv + 0x0Cu);
      const rex::u32 data_sz = rex::memory::load_and_swap<rex::u32>(flv + 0x10u);
      const uint64_t total_sz = static_cast<uint64_t>(data_off) + static_cast<uint64_t>(data_sz);
      if (data_off >= 0x80u && data_sz > 0u && total_sz <= (64ull * 1024ull * 1024ull) &&
          static_cast<uint64_t>(raw_flv_ptr) + total_sz <= 0xFFFFFFFFull) {
        acfa::Smd4SynthOptions opts{};
        opts.filter_translucent_mtd = true;
        opts.allow_multibone_rigid = true;
        if (acfa::SynthesizeSmd4FromFlver0(flv, static_cast<size_t>(total_sz), opts,
                                           pending.synth)) {
          have_pending = true;
        } else {
          ms.skipped_translucent_meshes.fetch_add(pending.synth.skipped_translucent,
                                                  std::memory_order_relaxed);
          ms.skipped_skinned_meshes.fetch_add(pending.synth.skipped_skinned,
                                              std::memory_order_relaxed);
        }
      }
    }
  }

  const rex::u32 slot0_res = original(raw_flv_ptr, arg1, arg2);
  if (have_pending && slot0_res != 0u) {
    t_pending_smds[slot0_res] = std::move(pending);
  }
  return slot0_res;
}

// Gate 2B: Populate missing (or optionally sparse retail) slot 3 SMD4 shadow drawables
// on every loaded model resource right after sub_825529B0 finishes loading its MLB files.
REX_DETOUR(sub_825529B0, rex::u32, (rex::u32 model_res, rex::u32 loader_ctx)) {
  ModelLoadScope scope{};
  const rex::u32 ret = original(model_res, loader_ctx);

  auto& ms = acfa::GetMapShadowState();
  if (ret == 0u || model_res < 0x10000u || model_res > 0xFFFFFE00u || t_pending_smds.empty() ||
      ms.enable_all_map_shadows.load(std::memory_order_relaxed) == 0u) {
    return ret;
  }

  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  if (!frame || !frame->base) {
    return ret;
  }
  rex::u8* base = frame->base;
  const bool replace_sparse = ms.replace_sparse_retail_smd.load(std::memory_order_relaxed) != 0u;

  bool injected_this_model = false;
  bool injected_multibone = false;

  for (rex::u32 state = 0u; state < 3u; ++state) {
    const rex::u32 state_table =
        rex::memory::load_and_swap<rex::u32>(base + model_res + (state + 8u) * 4u);
    if (state_table < 0x10000u || state_table > 0xFFFFFE00u) {
      continue;
    }
    for (rex::u32 lod = 0u; lod < 5u; ++lod) {
      const rex::u32 lod_ptr = rex::memory::load_and_swap<rex::u32>(base + state_table + lod * 4u);
      if (lod_ptr < 0x10000u || lod_ptr > 0xFFFFFE00u) {
        continue;
      }
      const rex::u32 slot0_res = rex::memory::load_and_swap<rex::u32>(base + lod_ptr + 0u);
      const rex::u32 slot3_res = rex::memory::load_and_swap<rex::u32>(base + lod_ptr + 12u);
      if (slot0_res == 0u) {
        continue;
      }

      auto it = t_pending_smds.find(slot0_res);
      if (it == t_pending_smds.end()) {
        continue;
      }
      const auto& synth = it->second.synth;

      bool is_sparse_replacement = false;
      if (slot3_res != 0u) {
        if (!replace_sparse) {
          continue;
        }
        uint32_t retail_tris = 0u;
        if (!TryReadRetailSmd4TriCount(base, slot3_res, retail_tris)) {
          continue;
        }
        // Only replace retail *_s.smd when it has < 85% of the FLVER0's opaque triangles.
        if (synth.opaque_tri_count < 32u || retail_tris * 100u >= synth.opaque_tri_count * 85u) {
          continue;
        }
        is_sparse_replacement = true;
      }

      // Allocate 128-byte SMD4 resource wrapper + temporary guest buffer on heap 0.
      const rex::u32 heap0 = rex::ppc::HostToGuestCall<rex::u32>(&sub_821D0240, 0u);
      if (heap0 == 0u) {
        REXSYS_WARN("AcfaMapShadows: heap0 null");
        ms.synth_failures.fetch_add(1u, std::memory_order_relaxed);
        continue;
      }
      const rex::u32 smd_raw =
          rex::ppc::HostToGuestCall<rex::u32>(&sub_821D05F8, heap0, 128u, 0u, 0u);
      if (smd_raw == 0u) {
        REXSYS_WARN("AcfaMapShadows: heap0 OOM allocating 128B smd_obj");
        ms.synth_failures.fetch_add(1u, std::memory_order_relaxed);
        continue;
      }
      const rex::u32 smd_obj = rex::ppc::HostToGuestCall<rex::u32>(&sub_8255B3F8, smd_raw);
      if (smd_obj == 0u) {
        rex::ppc::HostToGuestCall<void>(&sub_821D0388, smd_raw);
        ms.synth_failures.fetch_add(1u, std::memory_order_relaxed);
        continue;
      }

      const rex::u32 smd_size = static_cast<rex::u32>(synth.smd_bytes.size());
      const rex::u32 smd_buf =
          rex::ppc::HostToGuestCall<rex::u32>(&sub_821D0600, heap0, smd_size, 16u, 0u, 0u);
      if (smd_buf == 0u) {
        REXSYS_WARN("AcfaMapShadows: heap0 OOM allocating {}B smd_buf", smd_size);
        rex::ppc::HostToGuestCall<void>(&sub_8255B540, smd_obj, 1u);
        ms.synth_failures.fetch_add(1u, std::memory_order_relaxed);
        continue;
      }

      std::memcpy(base + smd_buf, synth.smd_bytes.data(), smd_size);
      const rex::u32 parse_ok =
          rex::ppc::HostToGuestCall<rex::u32>(&sub_82720EF0, smd_obj + 16u, smd_buf, 0u, 0u);
      rex::ppc::HostToGuestCall<void>(&sub_821D0388, smd_buf);

      if ((parse_ok & 0xFFu) == 0u) {
        REXSYS_WARN("AcfaMapShadows: sub_82720EF0 failed ({}B, {} meshes, {} bones)", smd_size,
                    synth.mesh_count, synth.bone_count);
        rex::ppc::HostToGuestCall<void>(&sub_8255B540, smd_obj, 1u);
        ms.synth_failures.fetch_add(1u, std::memory_order_relaxed);
        continue;
      }

      rex::ppc::HostToGuestCall<void>(&sub_825389C8, smd_obj);
      // sub_825511F0 safely destroys any existing slot 3 before attaching smd_obj and
      // copying the 8-byte mlb_entry from slot0_res + 4 (44B sub_82532BC8 wrapper).
      rex::ppc::HostToGuestCall<void>(&sub_825511F0, lod_ptr, 3u, smd_obj, slot0_res + 4u);

      // Copy slot 0 LOD distance -> slot 3 LOD distance on state 0 (matches sub_825529B0).
      if (state == 0u && lod < 4u) {
        const rex::u32 slot0_dist_off = (lod * 4u + 11u) * 4u;
        const rex::u32 slot3_dist_off = (lod * 4u + 14u) * 4u;
        const rex::f32 slot0_dist =
            rex::memory::load_and_swap<rex::f32>(base + model_res + slot0_dist_off);
        rex::memory::store_and_swap<rex::f32>(base + model_res + slot3_dist_off, slot0_dist);
      }

      injected_this_model = true;
      if (synth.is_multibone) {
        injected_multibone = true;
      }
      ms.synth_lods.fetch_add(1u, std::memory_order_relaxed);
      ms.synth_meshes.fetch_add(synth.mesh_count, std::memory_order_relaxed);
      ms.skipped_translucent_meshes.fetch_add(synth.skipped_translucent, std::memory_order_relaxed);
      ms.skipped_skinned_meshes.fetch_add(synth.skipped_skinned, std::memory_order_relaxed);
      if (is_sparse_replacement) {
        ms.replaced_sparse_smds.fetch_add(1u, std::memory_order_relaxed);
      }
    }
  }

  if (injected_this_model) {
    const uint32_t total_m = ms.synth_models.fetch_add(1u, std::memory_order_relaxed) + 1u;
    if (injected_multibone) {
      ms.synth_multibone_models.fetch_add(1u, std::memory_order_relaxed);
    }
    if (total_m <= 5u || (total_m % 25u) == 0u) {
      REXSYS_INFO(
          "AcfaMapShadows: models={} lods={} meshes={} multibone={} sparse_rep={} fails={}",
          total_m, ms.synth_lods.load(std::memory_order_relaxed),
          ms.synth_meshes.load(std::memory_order_relaxed),
          ms.synth_multibone_models.load(std::memory_order_relaxed),
          ms.replaced_sparse_smds.load(std::memory_order_relaxed),
          ms.synth_failures.load(std::memory_order_relaxed));
    }
  }
  return ret;
}
