// acfa - ReXGlue Recompiled Project

#include "generated/default/acfa_funcs.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <rex/gpu/acfa_foundation_bridge.h>
#include <rex/memory/endian.h>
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

REX_DETOUR(sub_82717A98, void, (rex::u32 shadow_mgr, rex::u32 camera, rex::u32 light_dir)) {
  rex::ppc::detail::DetourFrame* frame = rex::ppc::detail::GetInnermostDetourFrame();
  if (shadow_mgr == 0 || !frame || !frame->base) {
    original(shadow_mgr, camera, light_dir);
    return;
  }

  rex::u8* base = frame->base;
  constexpr rex::u32 kCascadeSplitsOffset = 0xC530;
  constexpr rex::u32 kBiasOffset = 0xC550;
  constexpr rex::u32 kCasterExtrusionOffset = 0xC570;
  constexpr rex::u32 kCameraFarOffset = 0x48;

  float cur[5];
  for (int i = 0; i < 5; ++i) {
    cur[i] = rex::memory::load_and_swap<rex::f32>(base + shadow_mgr + kCascadeSplitsOffset + i * 4);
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
  static float orig_bias[4] = {};
  static float last_written_bias[4] = {};
  static float orig_extrusion = 0.0f;
  static float last_written_extrusion = 0.0f;
  static bool has_written = false;

  if (shadow_mgr != last_mgr || !has_written) {
    for (int i = 0; i < 5; ++i) {
      orig_splits[i] = cur[i];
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
    const float c0_scale =
        std::clamp(bridge->shadow_c0_bias_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float c1_scale =
        std::clamp(bridge->shadow_c1_bias_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float param_a_scale =
        std::clamp(bridge->shadow_param_a_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float param_b_scale =
        std::clamp(bridge->shadow_param_b_scale.load(std::memory_order_relaxed), 0.0f, 4.0f);
    const float orig_c0_span = std::max(orig_splits[1] - orig_splits[0], 1.0f);
    const float active_c0_span = std::max(target[1] - target[0], 1.0f);
    const float c0_auto_bias_scale = std::clamp(active_c0_span / orig_c0_span, 1.0f, 4.0f);

    const float orig_c1_span = std::max(orig_splits[2] - orig_splits[1], 1.0f);
    const float active_c1_span = std::max(target[2] - target[1], 1.0f);
    const float c1_span_ratio = active_c1_span / orig_c1_span;
    const float c1_far_ratio = (orig_splits[2] > 1.0f) ? (target[2] / orig_splits[2]) : scale;
    const float c1_auto_bias_scale =
        std::clamp(std::max(c1_span_ratio, c1_far_ratio), 1.0f, 4.0f);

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
