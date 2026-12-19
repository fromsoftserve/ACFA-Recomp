// acfa - ReXGlue Recompiled Project

#include "generated/default/acfa_funcs.h"

#include <algorithm>
#include <cmath>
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
    target_bias[0] = orig_bias[0] * c0_scale;
    target_bias[1] = orig_bias[1] * c1_scale;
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
}

REX_DETOUR(sub_82716258, rex::u32, (rex::u32 shadow_mgr, rex::u32 cascade_idx)) {
  rex::gpu::AcfaFoundationBridge* bridge = GetBridge();
  if (bridge && cascade_idx <= 3u) {
    bridge->shadow_single_cascade_calls.fetch_add(1u, std::memory_order_relaxed);
    if (bridge->shadow_force_4cascade.load(std::memory_order_relaxed) != 0) {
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
