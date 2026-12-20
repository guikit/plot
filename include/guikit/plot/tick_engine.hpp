#pragma once

#include "guikit/core/geometry.hpp"
#include "keel/array.h"
#include "keel/core.h"
#include "keel/ref.h"
#include "keel/string.h"

namespace guikit::plot {

/// Major & minor tick values, formatted labels, and optional scientific `×10^k` scale factor.
struct ComputedAxisTicks {
    keel::Array<keel::f64> majorValues{};
    keel::Array<keel::String> majorLabels{};
    keel::Array<keel::f64> minorValues{};
    keel::i32 sciExponent = 0;
};

/// Polar radius & angular tick specification.
struct ComputedPolarTicks {
    keel::Array<keel::f64> rValues{};
    keel::Array<keel::String> rLabels{};
    keel::Array<keel::f64> thetaDeg{};
    keel::Array<keel::String> thetaLabels{};
};

/// Scientific coordinate mapping and adaptive linear / logarithmic / polar tick generator.
class TickEngine {
public:
    [[nodiscard]] static ComputedAxisTicks ComputeLinear(
        keel::f64 lo,
        keel::f64 hi,
        keel::f32 spanPx,
        bool isHorizontal,
        keel::ArrayRef<keel::f64> manualTicks = {},
        keel::ArrayRef<keel::StringRef> manualLabels = {}
    );

    [[nodiscard]] static ComputedAxisTicks ComputeLog10(
        keel::f64 lo,
        keel::f64 hi,
        keel::f32 spanPx,
        keel::ArrayRef<keel::f64> manualTicks = {},
        keel::ArrayRef<keel::StringRef> manualLabels = {}
    );

    [[nodiscard]] static ComputedPolarTicks ComputePolar(
        keel::f64 rLo,
        keel::f64 rHi,
        keel::f32 radiusPx,
        keel::ArrayRef<keel::f64> manualR = {},
        keel::ArrayRef<keel::f64> manualThetaDeg = {},
        keel::ArrayRef<keel::StringRef> manualThetaLabels = {}
    );

    [[nodiscard]] static keel::String FormatValueCompact(keel::f64 v);

    /// Maps data `x` into screen X inside `plotRect` (supports linear, log10, and `xReverse`).
    [[nodiscard]] static keel::f32 DataToScreenX(
        keel::f64 x,
        keel::f64 xLo,
        keel::f64 xHi,
        bool xLog,
        bool xReverse,
        Rect plotRect
    ) noexcept;

    /// Maps data `y` into screen Y inside `plotRect` (normal = bottom-up, `yReverse` = top-down).
    [[nodiscard]] static keel::f32 DataToScreenY(
        keel::f64 y,
        keel::f64 yLo,
        keel::f64 yHi,
        bool yLog,
        bool yReverse,
        Rect plotRect
    ) noexcept;

    /// Inverse mapping from screen X inside `plotRect` back to data X.
    [[nodiscard]] static keel::f64 ScreenToDataX(
        keel::f32 sx,
        keel::f64 xLo,
        keel::f64 xHi,
        bool xLog,
        bool xReverse,
        Rect plotRect
    ) noexcept;

    /// Inverse mapping from screen Y inside `plotRect` back to data Y.
    [[nodiscard]] static keel::f64 ScreenToDataY(
        keel::f32 sy,
        keel::f64 yLo,
        keel::f64 yHi,
        bool yLog,
        bool yReverse,
        Rect plotRect
    ) noexcept;

    /// Zooms `[lo, hi]` around normalized anchor `t` in `[0, 1]` (`factor < 1` zooms in, `> 1` zooms out).
    static void ZoomInterval(
        keel::f64& lo,
        keel::f64& hi,
        keel::f64 anchorNorm,
        keel::f64 factor,
        bool isLog,
        bool isReverse
    ) noexcept;

    /// Pans `[lo, hi]` by normalized delta `deltaNorm` (`dxPx / w` or `dyPx / h`).
    static void PanInterval(
        keel::f64& lo,
        keel::f64& hi,
        keel::f64 deltaNorm,
        bool isLog,
        bool isReverse
    ) noexcept;
};

} // namespace guikit::plot
