#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/plot/plot_types.hpp"

namespace guikit::plot {

/// Renders polar axes (circular backdrop, radial rings, angular spokes, labels,
/// polar lines, scatter, histogram, and stem).
class PolarRenderer {
public:
    static void DrawPolarAxes(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        bool isActiveAxes,
        Color figBg,
        Color activeAccent = Color(0u, 122u, 204u, 150u)
    );

    /// Computes the rendered polar disk radius in pixels inside `plotRect`.
    [[nodiscard]] static keel::f32 ComputeRadiusPx(Rect plotRect, bool showTickLabels = true) noexcept;

    /// Converts polar coordinates `(thetaRad, rVal)` into screen pixels inside `plotRect`.
    [[nodiscard]] static Vec2 PolarToScreen(
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        Rect plotRect,
        bool showTickLabels,
        keel::f64 thetaRad,
        keel::f64 rVal
    ) noexcept;

    /// Converts screen coordinates inside `box.plotRect` into polar `(thetaDeg, r)`.
    [[nodiscard]] static bool ScreenToPolar(
        Vec2 pt,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        keel::f64& outThetaDeg,
        keel::f64& outR
    ) noexcept;
};

} // namespace guikit::plot
