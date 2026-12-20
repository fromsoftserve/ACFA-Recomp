#pragma once

#include <cstdint>
#include <string>

#include "config_io.h"

namespace acfa_launcher {

struct GpuAdapterInfo {
  std::string name;
  uint64_t dedicated_vram_mb = 0;
  bool valid = false;
};

GpuAdapterInfo ProbePrimaryGpu();

AaMode RecommendAutoSsaaStep(ResolutionScale base_res,
                             uint64_t dedicated_vram_mb,
                             int calibrated_step = 0);

}  // namespace acfa_launcher
