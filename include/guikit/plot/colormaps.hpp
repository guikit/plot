#pragma once

#include "guikit/graphics/color.hpp"
#include "guikit/graphics/colormap.hpp"
#include "keel/core.h"
#include "keel/ref.h"

namespace guikit::plot {

/// Semantic grouping for built-in scientific colormaps inside toolbar selectors.
enum class ColormapCategory : keel::u8 {
    Perceptual = 0u,
    Sequential = 1u,
    DivergingCyclic = 2u,
};

/// Metadata describing a built-in scientific colormap entry.
struct ColormapDescriptor {
    keel::StringRef id{};
    keel::StringRef label{};
    ColormapCategory category = ColormapCategory::Perceptual;
};

/// Built-in categorical series color cycles (`ColorOrder` presets).
enum class SeriesPalette : keel::u8 {
    Classic = 0u,
    Modern = 1u,
    OkabeIto = 2u,
    HighContrast = 3u,
    Monochrome = 4u,
};

/// Returns a static 256-entry scientific colormap LUT by name (case-insensitive, zero allocation).
/// Falls back to `"parula"` for unknown or empty names.
[[nodiscard]] keel::ArrayRef<Color> ResolveNamedColormapLut(keel::StringRef name) noexcept;

/// Returns a static 256-entry `Color` LUT corresponding to a `guikit::Colormap` enum value.
[[nodiscard]] keel::ArrayRef<Color> ResolveGuiColormapLut(Colormap map) noexcept;

/// Returns the list of built-in scientific colormap names in display order.
[[nodiscard]] keel::ArrayRef<keel::StringRef> ListBuiltinColormapNames() noexcept;

/// Returns categorized descriptors for all 20 built-in scientific colormaps.
[[nodiscard]] keel::ArrayRef<ColormapDescriptor> ListBuiltinColormaps() noexcept;

/// Returns the 7-color series cycle for `pal`, adapted for dark or light canvas surfaces when needed.
[[nodiscard]] keel::ArrayRef<Color> SeriesPaletteColors(SeriesPalette pal, bool darkSurface = false) noexcept;

/// Returns the human-readable UI label for a `SeriesPalette` preset.
[[nodiscard]] keel::StringRef SeriesPaletteLabel(SeriesPalette pal) noexcept;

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
