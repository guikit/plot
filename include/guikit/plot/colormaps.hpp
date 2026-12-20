#pragma once

#include "guikit/graphics/color.hpp"
#include "guikit/graphics/colormap.hpp"
#include "keel/core.h"
#include "keel/ref.h"

namespace guikit::plot {

/// Returns a static 256-entry scientific colormap LUT by name (case-insensitive, zero allocation).
/// Falls back to `"parula"` for unknown or empty names.
[[nodiscard]] keel::ArrayRef<Color> ResolveNamedColormapLut(keel::StringRef name) noexcept;

/// Returns a static 256-entry `Color` LUT corresponding to a `guikit::Colormap` enum value.
[[nodiscard]] keel::ArrayRef<Color> ResolveGuiColormapLut(Colormap map) noexcept;

/// Returns the list of built-in scientific colormap names in display order.
[[nodiscard]] keel::ArrayRef<keel::StringRef> ListBuiltinColormapNames() noexcept;

/// Returns the default 7-color scientific series cycle color at `index` (MATLAB default order).
[[nodiscard]] constexpr Color DefaultSeriesColor(keel::usize index) noexcept {
    constexpr Color kCycle[7] = {
        Color(0u, 114u, 189u, 255u),
        Color(217u, 83u, 25u, 255u),
        Color(237u, 177u, 32u, 255u),
        Color(126u, 47u, 142u, 255u),
        Color(119u, 172u, 48u, 255u),
        Color(77u, 190u, 238u, 255u),
        Color(162u, 20u, 47u, 255u),
    };
    return kCycle[index % 7u];
}

} // namespace guikit::plot
