#pragma once

#include "guikit/core/geometry.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/core.h"

namespace guikit::plot {

/// Fast local screen-space hit-tester across 2D Cartesian, Statistical, Image/Heatmap, and Polar series.
class HitTester {
public:
    [[nodiscard]] static HitTestResult FindNearestPoint(
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        Rect plotRect,
        Vec2 cursorPx,
        keel::f32 maxRadiusPx = 24.0f,
        bool showTickLabels = true
    ) noexcept;
};

} // namespace guikit::plot
