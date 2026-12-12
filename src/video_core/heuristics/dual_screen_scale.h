// Licensed under GPLv3 or any later version.
#pragma once

#include <algorithm>
#include "common/resolution_scale.h"

namespace VideoCore::DualScreenScale {

// The renderer stores multipliers in quarter steps. Two formerly unused values
// below 1x select an adaptive cap. They are never used as actual scales.
constexpr float Fit = 0.25f;
constexpr float Economy = 0.5f;

template <typename Layout>
constexpr bool TopOnly(const Layout& layout) {
    return layout.top_screen_enabled && !layout.bottom_screen_enabled &&
           !layout.additional_screen_enabled && layout.width && layout.height &&
           layout.top_screen.GetWidth() && layout.top_screen.GetHeight();
}

template <typename Layout>
constexpr bool BottomOnly(const Layout& layout) {
    return !layout.top_screen_enabled && layout.bottom_screen_enabled &&
           !layout.additional_screen_enabled && layout.width && layout.height &&
           layout.bottom_screen.GetWidth() && layout.bottom_screen.GetHeight();
}

template <typename Layout>
Common::ResolutionScale Cap(Common::ResolutionScale top, float policy, const Layout& main,
                            const Layout& other) {
    using Scale = Common::ResolutionScale;
    const auto* target = TopOnly(main) && BottomOnly(other) ? &other
                         : TopOnly(other) && BottomOnly(main) ? &main
                                                             : nullptr;
    if (!target || (policy != Fit && policy != Economy)) {
        return top;
    }
    const auto& rect = target->bottom_screen;
    const auto width = target->is_rotated ? rect.GetWidth() : rect.GetHeight();
    const auto height = target->is_rotated ? rect.GetHeight() : rect.GetWidth();
    // Respect the actual content rectangle, not the panel including its borders.
    const auto fit = std::max(Scale::Covering(width, 320), Scale::Covering(height, 240));
    // Round the 75% cap up to a quarter step. Never raise a lower top scale.
    const auto steps = policy == Fit ? fit.Steps() : (fit.Steps() * 3 + 3) / 4;
    return std::min(top, Scale::FromSteps(std::max(Scale::STEPS, steps)));
}
} // namespace VideoCore::DualScreenScale
