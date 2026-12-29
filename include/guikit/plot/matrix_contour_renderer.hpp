#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/optional.h"

namespace guikit::plot {

/// Renders 2D matrix, field, geometric, and scatter series:
/// `ImageIndexed`, `ImageRgb`, `Heatmap`, 2D `Surface`, `Contour`/`Contourf`,
/// `Patch`, `Rectangle`, `Scatter`, and `Quiver`.
class MatrixContourRenderer {
public:
    static void DrawMatrixAndContourSeries(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        Color figBg = Color::DefaultLightInk(),
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt,
        keel::u64 sceneGeneration = 0u
    );

    static void DrawScatterAndQuiverSeries(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt,
        keel::u64 sceneGeneration = 0u
    );
};

} // namespace guikit::plot
