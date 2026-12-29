#pragma once

#include "guikit/backend/i_canvas.hpp"
#include "guikit/plot/plot_types.hpp"
#include "keel/optional.h"

namespace guikit::plot {

/// Renders 2D statistical chart series (`Bar` / `Barh` grouped & stacked, `Histogram`, 2D `Histogram2`, `BoxChart`).
class StatisticalRenderer {
public:
    static void DrawStatisticalSeries(
        ICanvas& canvas,
        const AxesSceneView& ax,
        const AxesInteractiveState& state,
        const ResolvedAxesBox& box,
        Color figBg = Color::DefaultLightInk(),
        keel::Optional<PlotSurfaceCache&> surfaceCache = keel::kNullOpt,
        keel::u64 sceneGeneration = 0u
    );
};

} // namespace guikit::plot
