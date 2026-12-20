#pragma once

#include "guikit/plot/plot_types.hpp"
#include "keel/arena.h"
#include "keel/core.h"

namespace guikit::plot {

/// Finalizes raw `FigureSceneView` scenes into render-ready views:
/// - resolves `ColorMode::Auto` series colors from the scientific color cycle
/// - computes finite auto-limits (`X`, `Y`, `Y2`, `Z`, `R`, `C`) when not explicitly specified
/// - populates named colormap LUTs when empty
/// - auto-builds legend entries from visible labeled series
/// - applies client-side 1D/2D LOD decimation for raw (`!isPreDecimated`) dense arrays
class SceneFinalizer {
public:
    static FigureSceneView FinalizeFigure(
        const FigureSceneView& raw,
        keel::Arena& arena,
        keel::u32 approxPlotWidthPx = 800u,
        bool runDecimation = true,
        keel::ArrayRef<AxesInteractiveState> interactiveStates = {}
    );

    static AxesSceneView FinalizeAxes(
        const AxesSceneView& raw,
        keel::Arena& arena,
        keel::u32 approxPlotWidthPx = 800u,
        bool runDecimation = true,
        const AxesInteractiveState* interactiveState = nullptr
    );
};

} // namespace guikit::plot
