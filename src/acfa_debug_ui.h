#pragma once

#include <rex/result.h>

namespace rex::ui {
class IUISystem;
}  // namespace rex::ui

namespace acfa {

[[nodiscard]] rex::Result<void> RegisterAcfaDebugOverlays(rex::ui::IUISystem& ui);

}  // namespace acfa
