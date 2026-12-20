#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/plot/plot_types.hpp"

namespace guikit::plot {

/// Renders 3D Cartesian axes (`view(az, el)`), back-facing 3D box walls & grids,
/// outward projected X/Y/Z ticks & labels, and depth-sorted 3D series.
class Surface3DRenderer {
public:
    static void DrawAxes3D(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        bool isActiveAxes,
        Color figBg,
        Color activeAccent = Color(0u, 122u, 204u, 120u)
    );
};

} // namespace guikit::plot
